#include "recorder.h"

#include <QDateTime>
#include <QDir>
#include <QEventLoopLocker>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

bool writeAllFd(int fd, const char *data, size_t len, const std::atomic<bool> &abortFlag) {
    size_t offset = 0;
    while (offset < len) {
        if (abortFlag.load(std::memory_order_relaxed))
            return false;
        const ssize_t n = ::write(fd, data + offset, len - offset);
        if (n > 0) {
            offset += static_cast<size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            struct pollfd pfd{};
            pfd.fd = fd;
            pfd.events = POLLOUT;
            const int pr = ::poll(&pfd, 1, 100);
            if (pr < 0 && errno != EINTR)
                return false;
            if (pr > 0 && (pfd.revents & (POLLERR | POLLNVAL)))
                return false;
        } else {
            return false;
        }
    }
    return true;
}

void pumpPipeQueue(int fd, std::mutex &mtx, std::condition_variable &cv, std::deque<QByteArray> &queue,
                   bool &stopFlag, const std::atomic<bool> &abortFlag) {
    while (true) {
        QByteArray chunk;
        {
            std::unique_lock<std::mutex> lock(mtx);
            cv.wait(lock, [&]() { return abortFlag.load(std::memory_order_relaxed) || stopFlag || !queue.empty(); });
            if (abortFlag.load(std::memory_order_relaxed) || (queue.empty() && stopFlag))
                break;
            chunk = std::move(queue.front());
            queue.pop_front();
        }
        if (!chunk.isEmpty() && fd >= 0) {
            if (!writeAllFd(fd, chunk.constData(), static_cast<size_t>(chunk.size()), abortFlag))
                break;
        }
    }
    if (fd >= 0)
        ::close(fd);
}

int normalizeTargetLufs(int lufs) {
    if (lufs == 0)
        return 0;
    if (lufs > 0)
        lufs = -lufs;
    return std::clamp(lufs, -30, -5);
}

} // namespace

Recorder::Recorder(QObject *parent) : QObject(parent) {
    m_tickTimer.setTimerType(Qt::PreciseTimer);
    m_tickTimer.setInterval(8);
    connect(&m_tickTimer, &QTimer::timeout, this, &Recorder::onTick);

    m_clockDisplayTimer.setInterval(200);
    connect(&m_clockDisplayTimer, &QTimer::timeout, this, &Recorder::elapsedChanged);
}

Recorder::~Recorder() {
    stopWritersAndClosePipes(true);
    joinWriters();
    if (m_ffmpeg) {
        m_ffmpeg->kill();
        m_ffmpeg->waitForFinished(1500);
        m_ffmpeg->deleteLater();
        m_ffmpeg = nullptr;
    }
    if (m_measure) {
        m_measure->kill();
        m_measure->waitForFinished(1500);
        m_measure->deleteLater();
        m_measure = nullptr;
    }
    if (m_remux) {
        m_remux->kill();
        m_remux->waitForFinished(1500);
        m_remux->deleteLater();
        m_remux = nullptr;
    }
    cleanupRuntime();
}

void Recorder::setSuppliers(FrameSupplier frameSupplier, AudioSupplier audioSupplier) {
    m_frameSupplier = std::move(frameSupplier);
    m_audioSupplier = std::move(audioSupplier);
}

qint64 Recorder::elapsedMs() const {
    qint64 totalUs = m_accumulatedUs;
    if (m_state == Recording && m_segmentTimer.isValid())
        totalUs += m_segmentTimer.nsecsElapsed() / 1000LL;
    return totalUs / 1000LL;
}

QString Recorder::formattedDuration() const {
    const qint64 secs = elapsedMs() / 1000;
    const qint64 h = secs / 3600;
    const qint64 m = (secs % 3600) / 60;
    const qint64 s = secs % 60;
    return QStringLiteral("%1:%2:%3")
        .arg(h, 2, 10, QLatin1Char('0'))
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'));
}

QString Recorder::buildRtmpTarget(const QString &serverUrl, const QString &streamKey) {
    QString url = serverUrl.trimmed();
    QString key = streamKey.trimmed();
    if (url.isEmpty() || key.isEmpty())
        return {};
    const QString lower = url.toLower();
    if (!lower.startsWith(QLatin1String("rtmp://")) && !lower.startsWith(QLatin1String("rtmps://")))
        return {};
    for (const QChar c : url) {
        if (c.isSpace() || c.unicode() < 32)
            return {};
    }
    for (const QChar c : key) {
        if (c.isSpace() || c.unicode() < 32)
            return {};
    }
    while (url.endsWith(QLatin1Char('/')))
        url.chop(1);
    while (key.startsWith(QLatin1Char('/')))
        key.remove(0, 1);
    if (key.isEmpty())
        return {};
    return url + QLatin1Char('/') + key;
}

QString Recorder::redactSecret(const QString &text, const QString &secret) {
    if (secret.isEmpty() || text.isEmpty())
        return text;
    QString out = text;
    out.replace(secret, QStringLiteral("[REDACTED]"));
    return out;
}

QStringList Recorder::buildFfmpegArgs(const QString &videoPipePath, const QString &audioPipePath, int width, int height,
                                      int fps, bool useVaapi, OutputMode mode, const QString &partPath,
                                      const QString &rtmpTarget, int videoBitrateKbps) {
    const int bitrate = std::clamp(videoBitrateKbps, 1500, 8000);
    const int gop = fps * 2;
    const QString bitrateArg = QStringLiteral("%1k").arg(bitrate);
    const QString bufsizeArg = QStringLiteral("%1k").arg(bitrate * 2);

    QStringList args;
    args << QStringLiteral("-y") << QStringLiteral("-hide_banner") << QStringLiteral("-loglevel") << QStringLiteral("error");
    if (useVaapi) {
        args << QStringLiteral("-init_hw_device") << QStringLiteral("vaapi=va:/dev/dri/renderD128")
             << QStringLiteral("-filter_hw_device") << QStringLiteral("va");
    }
    args << QStringLiteral("-f") << QStringLiteral("rawvideo")
         << QStringLiteral("-pix_fmt") << QStringLiteral("bgra")
         << QStringLiteral("-s") << QStringLiteral("%1x%2").arg(width).arg(height)
         << QStringLiteral("-r") << QString::number(fps)
         << QStringLiteral("-i") << videoPipePath
         << QStringLiteral("-f") << QStringLiteral("f32le")
         << QStringLiteral("-ar") << QStringLiteral("48000")
         << QStringLiteral("-ac") << QStringLiteral("2")
         << QStringLiteral("-i") << audioPipePath;

    if (mode == RecordOnly) {
        if (useVaapi) {
            args << QStringLiteral("-vf") << QStringLiteral("format=nv12,hwupload")
                 << QStringLiteral("-c:v") << QStringLiteral("h264_vaapi")
                 << QStringLiteral("-qp") << QStringLiteral("20");
        } else {
            args << QStringLiteral("-c:v") << QStringLiteral("libx264")
                 << QStringLiteral("-preset") << QStringLiteral("veryfast")
                 << QStringLiteral("-crf") << QStringLiteral("20")
                 << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
        }
        args << QStringLiteral("-c:a") << QStringLiteral("aac")
             << QStringLiteral("-b:a") << QStringLiteral("320k")
             << QStringLiteral("-ar") << QStringLiteral("48000")
             << QStringLiteral("-ac") << QStringLiteral("2")
             << QStringLiteral("-movflags") << QStringLiteral("+frag_keyframe+empty_moov+default_base_moof")
             << QStringLiteral("-f") << QStringLiteral("mp4")
             << partPath;
        return args;
    }

    // Live RTMP/RTMPS (Substack/Mux compliant: H.264 CBR, 2-second keyframes, AAC-LC 160k 48kHz stereo).
    if (useVaapi) {
        args << QStringLiteral("-vf") << QStringLiteral("format=nv12,hwupload")
             << QStringLiteral("-c:v") << QStringLiteral("h264_vaapi")
             << QStringLiteral("-rc_mode") << QStringLiteral("CBR")
             << QStringLiteral("-b:v") << bitrateArg
             << QStringLiteral("-maxrate") << bitrateArg
             << QStringLiteral("-bufsize") << bufsizeArg
             << QStringLiteral("-g") << QString::number(gop);
    } else {
        args << QStringLiteral("-c:v") << QStringLiteral("libx264")
             << QStringLiteral("-preset") << QStringLiteral("veryfast")
             << QStringLiteral("-tune") << QStringLiteral("zerolatency")
             << QStringLiteral("-profile:v") << QStringLiteral("high")
             << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p")
             << QStringLiteral("-b:v") << bitrateArg
             << QStringLiteral("-minrate") << bitrateArg
             << QStringLiteral("-maxrate") << bitrateArg
             << QStringLiteral("-bufsize") << bufsizeArg
             << QStringLiteral("-g") << QString::number(gop)
             << QStringLiteral("-keyint_min") << QString::number(gop)
             << QStringLiteral("-sc_threshold") << QStringLiteral("0");
    }

    args << QStringLiteral("-c:a") << QStringLiteral("aac")
         << QStringLiteral("-b:a") << QStringLiteral("160k")
         << QStringLiteral("-ar") << QStringLiteral("48000")
         << QStringLiteral("-ac") << QStringLiteral("2");

    if (mode == StreamOnly) {
        args << QStringLiteral("-f") << QStringLiteral("flv")
             << rtmpTarget;
    } else {
        // Simultaneous RTMP live stream + local fragmented MP4 backup with zero double-encoding.
        auto escapeTee = [](QString s) {
            s.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
            s.replace(QLatin1Char('|'), QStringLiteral("\\|"));
            s.replace(QLatin1Char('['), QStringLiteral("\\["));
            s.replace(QLatin1Char(']'), QStringLiteral("\\]"));
            return s;
        };
        const QString teeSpec = QStringLiteral("[f=flv:onfail=ignore]%1|[f=mp4:movflags=+frag_keyframe+empty_moov+default_base_moof]%2")
                                    .arg(escapeTee(rtmpTarget), escapeTee(partPath));
        args << QStringLiteral("-map") << QStringLiteral("0:v")
             << QStringLiteral("-map") << QStringLiteral("1:a")
             << QStringLiteral("-flags") << QStringLiteral("+global_header")
             << QStringLiteral("-f") << QStringLiteral("tee")
             << teeSpec;
    }
    return args;
}

bool Recorder::start(const QString &outputDir, int width, int height, int fps, const QString &encoderPref,
                     int targetLufs) {
    if (m_state != Idle)
        return false;

    const QString ffmpegBin = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpegBin.isEmpty()) {
        finishWithError(tr("FFmpeg was not found in PATH."));
        return false;
    }

    m_outputMode = RecordOnly;
    m_rtmpTarget.clear();
    m_streamKey.clear();
    m_outputDir = outputDir.isEmpty() ? (QDir::homePath() + QStringLiteral("/Videos")) : outputDir;
    if (!QDir().mkpath(m_outputDir)) {
        finishWithError(tr("Could not create output folder: %1").arg(m_outputDir));
        return false;
    }

    m_width = std::clamp(width, 640, 3840) & ~1;
    m_height = std::clamp(height, 360, 2160) & ~1;
    m_fps = (fps <= 30) ? 30 : 60;
    m_encoderPref = encoderPref;
    m_targetLufs = normalizeTargetLufs(targetLufs);
    m_activeLoudnormFilter.clear();
    m_retriedSoftware = false;
    m_errorMessage.clear();
    emit errorChanged();

    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss"));
    m_finalPath = m_outputDir + QStringLiteral("/omacast-%1.mp4").arg(stamp);
    m_partPath = m_outputDir + QStringLiteral("/.omacast-%1.part.mp4").arg(stamp);

    const QString runtimeBase = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    m_fifoDir = std::make_unique<QTemporaryDir>(
        (runtimeBase.isEmpty() ? QDir::tempPath() : runtimeBase) + QStringLiteral("/omacast-rec-XXXXXX"));
    if (!m_fifoDir->isValid()) {
        finishWithError(tr("Could not create temporary recording pipes."));
        return false;
    }
    ::chmod(m_fifoDir->path().toUtf8().constData(), 0700);

    m_videoPipePath = m_fifoDir->filePath(QStringLiteral("video.pipe"));
    m_audioPipePath = m_fifoDir->filePath(QStringLiteral("audio.pipe"));
    if (::mkfifo(m_videoPipePath.toUtf8().constData(), 0600) != 0
        || ::mkfifo(m_audioPipePath.toUtf8().constData(), 0600) != 0) {
        finishWithError(tr("Could not initialize recording named pipes."));
        return false;
    }

    const bool wantVaapi = (m_encoderPref == QLatin1String("vaapi"))
                        || (m_encoderPref == QLatin1String("auto") && QFileInfo::exists(QStringLiteral("/dev/dri/renderD128")));

    if (!launchFfmpeg(wantVaapi))
        return false;

    m_accumulatedUs = 0;
    m_framesSubmitted = 0;
    m_segmentTimer.start();
    m_state = Recording;
    m_locker = std::make_unique<QEventLoopLocker>();
    m_tickTimer.start();
    m_clockDisplayTimer.start();

    emit stateChanged();
    emit elapsedChanged();
    return true;
}

bool Recorder::startStream(const QString &serverUrl, const QString &streamKey, int width, int height, int fps,
                           const QString &encoderPref, int videoBitrateKbps, bool recordBackup,
                           const QString &outputDir, int targetLufs) {
    if (m_state != Idle)
        return false;

    const QString ffmpegBin = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpegBin.isEmpty()) {
        finishWithError(tr("FFmpeg was not found in PATH."));
        return false;
    }

    const QString target = buildRtmpTarget(serverUrl, streamKey);
    if (target.isEmpty()) {
        finishWithError(tr("Enter a valid RTMP/RTMPS server URL and stream key in Studio Settings."));
        return false;
    }

    m_outputMode = recordBackup ? StreamAndRecord : StreamOnly;
    m_rtmpTarget = target;
    m_streamKey = streamKey.trimmed();
    m_videoBitrateKbps = std::clamp(videoBitrateKbps, 1500, 8000);
    m_partPath.clear();
    m_finalPath.clear();

    if (recordBackup) {
        m_outputDir = outputDir.isEmpty() ? (QDir::homePath() + QStringLiteral("/Videos")) : outputDir;
        if (!QDir().mkpath(m_outputDir)) {
            finishWithError(tr("Could not create output folder: %1").arg(m_outputDir));
            return false;
        }
        const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss"));
        m_finalPath = m_outputDir + QStringLiteral("/omacast-live-%1.mp4").arg(stamp);
        m_partPath = m_outputDir + QStringLiteral("/.omacast-live-%1.part.mp4").arg(stamp);
    }

    m_width = std::clamp(width, 640, 3840) & ~1;
    m_height = std::clamp(height, 360, 2160) & ~1;
    m_fps = (fps <= 30) ? 30 : 60;
    m_encoderPref = encoderPref;
    m_targetLufs = normalizeTargetLufs(targetLufs);
    m_activeLoudnormFilter.clear();
    m_retriedSoftware = false;
    m_errorMessage.clear();
    emit errorChanged();

    const QString runtimeBase = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    m_fifoDir = std::make_unique<QTemporaryDir>(
        (runtimeBase.isEmpty() ? QDir::tempPath() : runtimeBase) + QStringLiteral("/omacast-rec-XXXXXX"));
    if (!m_fifoDir->isValid()) {
        finishWithError(tr("Could not create temporary recording pipes."));
        return false;
    }
    ::chmod(m_fifoDir->path().toUtf8().constData(), 0700);

    m_videoPipePath = m_fifoDir->filePath(QStringLiteral("video.pipe"));
    m_audioPipePath = m_fifoDir->filePath(QStringLiteral("audio.pipe"));
    if (::mkfifo(m_videoPipePath.toUtf8().constData(), 0600) != 0
        || ::mkfifo(m_audioPipePath.toUtf8().constData(), 0600) != 0) {
        finishWithError(tr("Could not initialize recording named pipes."));
        return false;
    }

    const bool wantVaapi = (m_encoderPref == QLatin1String("vaapi"))
                        || (m_encoderPref == QLatin1String("auto") && QFileInfo::exists(QStringLiteral("/dev/dri/renderD128")));

    if (!launchFfmpeg(wantVaapi))
        return false;

    m_accumulatedUs = 0;
    m_framesSubmitted = 0;
    m_segmentTimer.start();
    m_state = Recording;
    m_locker = std::make_unique<QEventLoopLocker>();
    m_tickTimer.start();
    m_clockDisplayTimer.start();

    emit stateChanged();
    emit elapsedChanged();
    return true;
}

bool Recorder::launchFfmpeg(bool useVaapi) {
    stopWritersAndClosePipes(true);
    joinWriters();

    const int vFd = ::open(m_videoPipePath.toUtf8().constData(), O_RDWR | O_CLOEXEC | O_NONBLOCK);
    const int aFd = ::open(m_audioPipePath.toUtf8().constData(), O_RDWR | O_CLOEXEC | O_NONBLOCK);
    if (vFd < 0 || aFd < 0) {
        if (vFd >= 0)
            ::close(vFd);
        if (aFd >= 0)
            ::close(aFd);
        finishWithError(tr("Could not open recording named pipes."));
        return false;
    }

    m_abortWriters.store(false, std::memory_order_relaxed);
    m_videoStop = false;
    m_audioStop = false;
    m_videoQueue.clear();
    m_audioQueue.clear();
    m_videoFd = vFd;
    m_audioFd = aFd;

    m_videoThread = std::thread([this, vFd]() {
        pumpPipeQueue(vFd, m_videoMutex, m_videoCv, m_videoQueue, m_videoStop, m_abortWriters);
    });
    m_audioThread = std::thread([this, aFd]() {
        pumpPipeQueue(aFd, m_audioMutex, m_audioCv, m_audioQueue, m_audioStop, m_abortWriters);
    });
    // Ownership of vFd / aFd transfers to the writer threads, which close them cleanly on exit.
    m_videoFd = -1;
    m_audioFd = -1;

    m_usingVaapi = useVaapi;
    m_activeEncoderLabel = useVaapi ? QStringLiteral("VA-API H.264") : QStringLiteral("x264");

    if (m_ffmpeg) {
        m_ffmpeg->disconnect();
        m_ffmpeg->deleteLater();
        m_ffmpeg = nullptr;
    }
    m_ffmpegStderr.clear();
    m_ffmpeg = new QProcess(this);
    connect(m_ffmpeg, &QProcess::readyReadStandardError, this, [this]() {
        if (m_ffmpeg)
            m_ffmpegStderr.append(m_ffmpeg->readAllStandardError());
    });
    connect(m_ffmpeg, &QProcess::errorOccurred, this, [this](QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart && m_state != Idle)
            finishWithError(tr("Failed to start FFmpeg."));
    });
    connect(m_ffmpeg, &QProcess::finished, this, &Recorder::onCaptureProcessFinished);

    const QStringList args = buildFfmpegArgs(m_videoPipePath, m_audioPipePath, m_width, m_height, m_fps, useVaapi,
                                             m_outputMode, m_partPath, m_rtmpTarget, m_videoBitrateKbps);
    m_ffmpeg->start(QStringLiteral("ffmpeg"), args);
    return true;
}

void Recorder::pause() {
    if (m_state != Recording || m_outputMode != RecordOnly)
        return;
    m_accumulatedUs += m_segmentTimer.nsecsElapsed() / 1000LL;
    m_segmentTimer.invalidate();
    m_tickTimer.stop();
    m_state = Paused;
    emit stateChanged();
    emit elapsedChanged();
}

void Recorder::resume() {
    if (m_state != Paused)
        return;
    m_segmentTimer.start();
    m_state = Recording;
    m_tickTimer.start();
    emit stateChanged();
}

void Recorder::stop() {
    if (m_state != Recording && m_state != Paused)
        return;
    if (m_state == Recording && m_segmentTimer.isValid())
        m_accumulatedUs += m_segmentTimer.nsecsElapsed() / 1000LL;
    m_segmentTimer.invalidate();
    m_tickTimer.stop();
    m_clockDisplayTimer.stop();

    m_state = Finalizing;
    emit stateChanged();
    emit elapsedChanged();

    // Signal writer threads to drain queued frames and close their fds without blocking the GUI thread.
    stopWritersAndClosePipes(false);
}

void Recorder::pushFrameAndAudio(const QImage &frame, const std::vector<float> &audioStereo) {
    if (m_state != Recording)
        return;

    QImage img = frame;
    if (img.isNull()) {
        img = QImage(m_width, m_height, QImage::Format_ARGB32);
        img.fill(Qt::black);
    } else {
        if (img.size() != QSize(m_width, m_height))
            img = img.scaled(m_width, m_height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        if (img.format() != QImage::Format_ARGB32)
            img = img.convertToFormat(QImage::Format_ARGB32);
    }

    const int expectedBytes = m_width * m_height * 4;
    QByteArray vBytes(expectedBytes, Qt::Uninitialized);
    if (img.bytesPerLine() == m_width * 4) {
        std::memcpy(vBytes.data(), img.constBits(), static_cast<size_t>(expectedBytes));
    } else {
        for (int y = 0; y < m_height; ++y)
            std::memcpy(vBytes.data() + y * m_width * 4, img.constScanLine(y), static_cast<size_t>(m_width * 4));
    }
    enqueueVideoBytes(std::move(vBytes));

    const int audioFramesPerVideo = 48000 / m_fps;
    const size_t expectedSamples = static_cast<size_t>(audioFramesPerVideo) * 2;
    QByteArray aBytes(static_cast<qsizetype>(expectedSamples * sizeof(float)), 0);
    if (!audioStereo.empty()) {
        const size_t copyCount = std::min(expectedSamples, audioStereo.size());
        std::memcpy(aBytes.data(), audioStereo.data(), copyCount * sizeof(float));
    }
    enqueueAudioBytes(std::move(aBytes));
    ++m_framesSubmitted;
}

void Recorder::onTick() {
    if (m_state != Recording || !m_frameSupplier)
        return;

    const qint64 activeUs = m_accumulatedUs + (m_segmentTimer.isValid() ? m_segmentTimer.nsecsElapsed() / 1000LL : 0);
    const qint64 expectedFrames = (activeUs * m_fps) / 1000000LL;
    const int audioFramesPerVideo = 48000 / m_fps;

    int catchUp = 0;
    while (m_framesSubmitted <= expectedFrames && catchUp < 3) {
        const QImage frame = m_frameSupplier();
        const std::vector<float> audio = m_audioSupplier
                                             ? m_audioSupplier(audioFramesPerVideo)
                                             : std::vector<float>(static_cast<size_t>(audioFramesPerVideo) * 2, 0.0f);
        pushFrameAndAudio(frame, audio);
        ++catchUp;
    }
}

void Recorder::enqueueVideoBytes(QByteArray bytes) {
    {
        std::lock_guard<std::mutex> lock(m_videoMutex);
        if (m_videoQueue.size() >= 30)
            m_videoQueue.pop_front();
        m_videoQueue.push_back(std::move(bytes));
    }
    m_videoCv.notify_one();
}

void Recorder::enqueueAudioBytes(QByteArray bytes) {
    {
        std::lock_guard<std::mutex> lock(m_audioMutex);
        if (m_audioQueue.size() >= 45)
            m_audioQueue.pop_front();
        m_audioQueue.push_back(std::move(bytes));
    }
    m_audioCv.notify_one();
}

void Recorder::stopWritersAndClosePipes(bool abortImmediately) {
    if (abortImmediately)
        m_abortWriters.store(true, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(m_videoMutex);
        m_videoStop = true;
    }
    m_videoCv.notify_all();
    {
        std::lock_guard<std::mutex> lock(m_audioMutex);
        m_audioStop = true;
    }
    m_audioCv.notify_all();
}

void Recorder::joinWriters() {
    if (m_videoThread.joinable())
        m_videoThread.join();
    if (m_audioThread.joinable())
        m_audioThread.join();
    if (m_videoFd >= 0) {
        ::close(m_videoFd);
        m_videoFd = -1;
    }
    if (m_audioFd >= 0) {
        ::close(m_audioFd);
        m_audioFd = -1;
    }
}

void Recorder::onCaptureProcessFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    if (m_state == Idle)
        return;

    // Auto-fallback to software x264 if VA-API failed immediately while recording/streaming.
    if (m_usingVaapi && m_encoderPref == QLatin1String("auto") && !m_retriedSoftware && m_state == Recording
        && (exitCode != 0 || exitStatus != QProcess::NormalExit) && m_framesSubmitted < 15) {
        m_retriedSoftware = true;
        stopWritersAndClosePipes(true);
        joinWriters();
        if (!m_partPath.isEmpty())
            QFile::remove(m_partPath);
        if (launchFfmpeg(false)) {
            emit stateChanged();
            return;
        }
    }

    stopWritersAndClosePipes(exitCode != 0);
    joinWriters();

    if (m_outputMode == StreamOnly) {
        if (exitCode != 0 || exitStatus != QProcess::NormalExit) {
            const QString rawErr = m_ffmpegStderr.isEmpty()
                                       ? tr("Live stream disconnected.")
                                       : QString::fromUtf8(m_ffmpegStderr).trimmed();
            finishWithError(redactSecret(rawErr, m_streamKey));
            return;
        }
        m_state = Idle;
        m_outputMode = RecordOnly;
        m_activeEncoderLabel.clear();
        m_locker.reset();
        cleanupRuntime();
        emit stateChanged();
        emit streamEnded();
        return;
    }

    if (exitCode != 0 || exitStatus != QProcess::NormalExit || !QFileInfo::exists(m_partPath)) {
        const QString rawErr = m_ffmpegStderr.isEmpty()
                                   ? (m_outputMode == StreamAndRecord ? tr("Live stream disconnected.") : tr("FFmpeg encoding failed."))
                                   : QString::fromUtf8(m_ffmpegStderr).trimmed();
        finishWithError(redactSecret(rawErr, m_streamKey));
        return;
    }

    if (m_outputMode == StreamAndRecord)
        emit streamEnded();

    if (m_state != Finalizing) {
        m_state = Finalizing;
        emit stateChanged();
    }
    if (m_targetLufs < 0)
        startLoudnessMeasure();
    else
        startRemux();
}

QString Recorder::buildLoudnormFilter(const QByteArray &ffmpegStderr, int targetLufs) {
    const int normalizedLufs = normalizeTargetLufs(targetLufs);
    if (normalizedLufs >= 0)
        return {};

    const qsizetype keyPos = ffmpegStderr.lastIndexOf("\"input_i\"");
    if (keyPos < 0)
        return {};
    const qsizetype openPos = ffmpegStderr.lastIndexOf('{', keyPos);
    const qsizetype closePos = ffmpegStderr.indexOf('}', keyPos);
    if (openPos < 0 || closePos <= openPos)
        return {};

    const QJsonDocument doc = QJsonDocument::fromJson(ffmpegStderr.mid(openPos, closePos - openPos + 1));
    if (!doc.isObject())
        return {};
    const QJsonObject obj = doc.object();

    auto parseFinite = [&](const char *key, double *out) -> bool {
        const QJsonValue v = obj.value(QLatin1String(key));
        if (v.isDouble()) {
            *out = v.toDouble();
            return std::isfinite(*out);
        }
        if (!v.isString())
            return false;
        bool ok = false;
        const double d = v.toString().trimmed().toDouble(&ok);
        if (!ok || !std::isfinite(d))
            return false;
        *out = d;
        return true;
    };

    double inputI = 0.0;
    double inputTp = 0.0;
    double inputLra = 0.0;
    double inputThresh = 0.0;
    double targetOffset = 0.0;
    if (!parseFinite("input_i", &inputI) || !parseFinite("input_tp", &inputTp)
        || !parseFinite("input_lra", &inputLra) || !parseFinite("input_thresh", &inputThresh)
        || !parseFinite("target_offset", &targetOffset)) {
        return {};
    }
    // Digital silence or sub-400 ms recordings fall below EBU R128 gating; skip normalization safely.
    if (inputI <= -70.0)
        return {};

    return QStringLiteral(
               "loudnorm=I=%1:TP=-1.0:LRA=11:measured_I=%2:measured_TP=%3:measured_LRA=%4:measured_thresh=%5:offset=%6:linear=true")
        .arg(normalizedLufs)
        .arg(QString::number(inputI, 'f', 2), QString::number(inputTp, 'f', 2), QString::number(inputLra, 'f', 2),
             QString::number(inputThresh, 'f', 2), QString::number(targetOffset, 'f', 2));
}

void Recorder::startLoudnessMeasure() {
    if (m_measure) {
        m_measure->disconnect();
        m_measure->deleteLater();
        m_measure = nullptr;
    }
    m_measureStderr.clear();
    m_measure = new QProcess(this);
    connect(m_measure, &QProcess::readyReadStandardError, this, [this]() {
        if (m_measure)
            m_measureStderr.append(m_measure->readAllStandardError());
    });
    connect(m_measure, &QProcess::errorOccurred, this, [this](QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart && m_state == Finalizing) {
            if (m_measure)
                m_measure->disconnect();
            startRemux();
        }
    });
    connect(m_measure, &QProcess::finished, this, &Recorder::onMeasureProcessFinished);
    m_measure->start(QStringLiteral("ffmpeg"),
                     {QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("info"),
                      QStringLiteral("-nostats"), QStringLiteral("-i"), m_partPath, QStringLiteral("-vn"),
                      QStringLiteral("-af"),
                      QStringLiteral("loudnorm=I=%1:TP=-1.0:LRA=11:print_format=json").arg(m_targetLufs),
                      QStringLiteral("-f"), QStringLiteral("null"), QStringLiteral("-")});
}

void Recorder::onMeasureProcessFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    if (m_state == Idle)
        return;
    if (m_measure)
        m_measureStderr.append(m_measure->readAllStandardError());
    QString filter;
    if (exitCode == 0 && exitStatus == QProcess::NormalExit)
        filter = buildLoudnormFilter(m_measureStderr, m_targetLufs);
    startRemux(filter);
}

void Recorder::startRemux(const QString &loudnormFilter) {
    if (m_remux) {
        m_remux->disconnect();
        m_remux->deleteLater();
        m_remux = nullptr;
    }
    m_activeLoudnormFilter = loudnormFilter;
    m_remuxStderr.clear();
    m_remux = new QProcess(this);
    connect(m_remux, &QProcess::readyReadStandardError, this, [this]() {
        if (m_remux)
            m_remuxStderr.append(m_remux->readAllStandardError());
    });
    connect(m_remux, &QProcess::errorOccurred, this, [this](QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart && m_state == Finalizing) {
            if (m_remux)
                m_remux->disconnect();
            onRemuxProcessFinished(-1, QProcess::CrashExit);
        }
    });
    connect(m_remux, &QProcess::finished, this, &Recorder::onRemuxProcessFinished);

    QStringList args{QStringLiteral("-y"), QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"),
                     QStringLiteral("error"), QStringLiteral("-i"), m_partPath};
    if (!loudnormFilter.isEmpty()) {
        // loudnorm upsamples internally to 192 kHz, so force 48 kHz stereo for AAC encoding.
        args << QStringLiteral("-c:v") << QStringLiteral("copy")
             << QStringLiteral("-af") << loudnormFilter
             << QStringLiteral("-c:a") << QStringLiteral("aac")
             << QStringLiteral("-b:a") << QStringLiteral("320k")
             << QStringLiteral("-ar") << QStringLiteral("48000")
             << QStringLiteral("-ac") << QStringLiteral("2");
    } else {
        args << QStringLiteral("-c") << QStringLiteral("copy");
    }
    args << QStringLiteral("-movflags") << QStringLiteral("+faststart") << m_finalPath;
    m_remux->start(QStringLiteral("ffmpeg"), args);
}

void Recorder::onRemuxProcessFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    if (m_state == Idle)
        return;
    const bool ok = (exitCode == 0 && exitStatus == QProcess::NormalExit && QFileInfo::exists(m_finalPath));
    if (!ok && !m_activeLoudnormFilter.isEmpty() && QFileInfo::exists(m_partPath)) {
        QFile::remove(m_finalPath);
        startRemux(QString());
        return;
    }
    if (ok) {
        QFile::remove(m_partPath);
    } else if (QFileInfo::exists(m_partPath)) {
        QFile::remove(m_finalPath);
        QFile::rename(m_partPath, m_finalPath);
    }

    m_activeLoudnormFilter.clear();
    m_lastRecordingPath = m_finalPath;
    m_state = Idle;
    m_outputMode = RecordOnly;
    m_activeEncoderLabel.clear();
    m_locker.reset();
    cleanupRuntime();

    emit lastRecordingChanged();
    emit stateChanged();
    emit recordingSaved(m_lastRecordingPath);
}

void Recorder::finishWithError(const QString &message) {
    m_tickTimer.stop();
    m_clockDisplayTimer.stop();
    stopWritersAndClosePipes(true);
    joinWriters();
    m_state = Idle;
    m_outputMode = RecordOnly;
    m_activeEncoderLabel.clear();
    m_errorMessage = message;
    m_locker.reset();
    cleanupRuntime();

    emit errorChanged();
    emit stateChanged();
    emit recordingFailed(message);
}

void Recorder::cleanupRuntime() {
    m_fifoDir.reset();
    m_rtmpTarget.clear();
    m_streamKey.clear();
}
