#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QTemporaryDir>
#include <QTimer>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class QEventLoopLocker;

// Asynchronous dual-FIFO FFmpeg MP4 recorder & RTMP/RTMPS live streamer with Pause/Resume and crash-safe capture.
class Recorder : public QObject {
    Q_OBJECT
    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    Q_PROPERTY(OutputMode outputMode READ outputMode NOTIFY stateChanged)
    Q_PROPERTY(bool streaming READ streaming NOTIFY stateChanged)
    Q_PROPERTY(qint64 elapsedMs READ elapsedMs NOTIFY elapsedChanged)
    Q_PROPERTY(QString formattedDuration READ formattedDuration NOTIFY elapsedChanged)
    Q_PROPERTY(QString lastRecordingPath READ lastRecordingPath NOTIFY lastRecordingChanged)
    Q_PROPERTY(QString activeEncoderLabel READ activeEncoderLabel NOTIFY stateChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorChanged)

public:
    enum State {
        Idle = 0,
        Recording,
        Paused,
        Finalizing
    };
    Q_ENUM(State)

    enum OutputMode {
        RecordOnly = 0,
        StreamOnly,
        StreamAndRecord
    };
    Q_ENUM(OutputMode)

    using FrameSupplier = std::function<QImage()>;
    using AudioSupplier = std::function<std::vector<float>(int frameCount)>;

    explicit Recorder(QObject *parent = nullptr);
    ~Recorder() override;

    State state() const { return m_state; }
    OutputMode outputMode() const { return m_outputMode; }
    bool streaming() const { return m_state == Recording && m_outputMode != RecordOnly; }
    qint64 elapsedMs() const;
    QString formattedDuration() const;
    QString lastRecordingPath() const { return m_lastRecordingPath; }
    QString activeEncoderLabel() const { return m_activeEncoderLabel; }
    QString errorMessage() const { return m_errorMessage; }

    void setSuppliers(FrameSupplier frameSupplier, AudioSupplier audioSupplier);

    Q_INVOKABLE bool start(const QString &outputDir, int width, int height, int fps, const QString &encoderPref,
                           int targetLufs = -14);
    Q_INVOKABLE bool startStream(const QString &serverUrl, const QString &streamKey, int width, int height, int fps,
                                 const QString &encoderPref, int videoBitrateKbps = 4500, bool recordBackup = false,
                                 const QString &outputDir = {}, int targetLufs = -14);
    int targetLufs() const { return m_targetLufs; }
    static QString buildLoudnormFilter(const QByteArray &ffmpegStderr, int targetLufs);
    static QString buildRtmpTarget(const QString &serverUrl, const QString &streamKey);
    static QString redactSecret(const QString &text, const QString &secret);
    static QStringList buildFfmpegArgs(const QString &videoPipePath, const QString &audioPipePath, int width,
                                       int height, int fps, bool useVaapi, OutputMode mode, const QString &partPath,
                                       const QString &rtmpTarget, int videoBitrateKbps);
    Q_INVOKABLE void pause();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void stop();

    // Synchronous test helper to enqueue one explicit frame + matching audio chunk.
    void pushFrameAndAudio(const QImage &frame, const std::vector<float> &audioStereo);

signals:
    void stateChanged();
    void elapsedChanged();
    void lastRecordingChanged();
    void errorChanged();
    void recordingSaved(const QString &path);
    void streamEnded();
    void recordingFailed(const QString &message);

private slots:
    void onTick();
    void onCaptureProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void onMeasureProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void onRemuxProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);

private:
    bool launchFfmpeg(bool useVaapi);
    void enqueueVideoBytes(QByteArray bytes);
    void enqueueAudioBytes(QByteArray bytes);
    void stopWritersAndClosePipes(bool abortImmediately);
    void joinWriters();
    void startLoudnessMeasure();
    void startRemux(const QString &loudnormFilter = {});
    void finishWithError(const QString &message);
    void cleanupRuntime();

    State m_state = Idle;
    OutputMode m_outputMode = RecordOnly;
    QString m_outputDir;
    QString m_partPath;
    QString m_finalPath;
    QString m_rtmpTarget;
    QString m_streamKey;
    QString m_lastRecordingPath;
    QString m_encoderPref = QStringLiteral("auto");
    QString m_activeEncoderLabel;
    QString m_errorMessage;

    int m_width = 1920;
    int m_height = 1080;
    int m_fps = 60;
    int m_targetLufs = -14;
    int m_videoBitrateKbps = 4500;
    bool m_usingVaapi = false;
    bool m_retriedSoftware = false;
    QString m_activeLoudnormFilter;

    FrameSupplier m_frameSupplier;
    AudioSupplier m_audioSupplier;

    QElapsedTimer m_segmentTimer;
    qint64 m_accumulatedUs = 0;
    qint64 m_framesSubmitted = 0;
    QTimer m_tickTimer;
    QTimer m_clockDisplayTimer;

    std::unique_ptr<QTemporaryDir> m_fifoDir;
    QString m_videoPipePath;
    QString m_audioPipePath;
    int m_videoFd = -1;
    int m_audioFd = -1;
    std::atomic<bool> m_abortWriters{false};

    std::mutex m_videoMutex;
    std::condition_variable m_videoCv;
    std::deque<QByteArray> m_videoQueue;
    bool m_videoStop = false;
    std::thread m_videoThread;

    std::mutex m_audioMutex;
    std::condition_variable m_audioCv;
    std::deque<QByteArray> m_audioQueue;
    bool m_audioStop = false;
    std::thread m_audioThread;

    QProcess *m_ffmpeg = nullptr;
    QProcess *m_measure = nullptr;
    QProcess *m_remux = nullptr;
    QByteArray m_ffmpegStderr;
    QByteArray m_measureStderr;
    QByteArray m_remuxStderr;
    std::unique_ptr<QEventLoopLocker> m_locker;
};
