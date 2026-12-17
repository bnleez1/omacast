#include "backend.h"

#include "portalfilepicker.h"

#include <QFileInfo>
#include <QMutexLocker>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

PreviewImageProvider::PreviewImageProvider(std::shared_ptr<PreviewFrameStore> store)
    : QQuickImageProvider(QQmlImageProviderBase::Image), m_store(std::move(store)) {}

QImage PreviewImageProvider::requestImage(const QString &, QSize *size, const QSize &requestedSize) {
    QImage img;
    if (m_store) {
        QMutexLocker locker(&m_store->mutex);
        img = m_store->frame;
    }
    if (img.isNull()) {
        img = QImage(1920, 1080, QImage::Format_ARGB32);
        img.fill(QColor(QStringLiteral("#0b0c10")));
    }
    if (requestedSize.isValid() && !requestedSize.isEmpty())
        img = img.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (size)
        *size = img.size();
    return img;
}

Backend::Backend(const QString &configDir, std::unique_ptr<FilePicker> filePicker, QObject *parent)
    : QObject(parent),
      m_frameStore(std::make_shared<PreviewFrameStore>()),
      m_scene(configDir),
      m_mixer(&m_scene, &m_devices),
      m_compositor(&m_scene, &m_devices, &m_wayland, &m_mixer),
      m_filePicker(filePicker ? std::move(filePicker) : std::make_unique<PortalFilePicker>()) {
    m_audioProxy.setSourceModel(&m_scene);

    m_recorder.setSuppliers(
        [this]() { return m_compositor.renderNow(); },
        [this](int frameCount) { return m_mixer.mixFrames(frameCount); });

    connect(&m_compositor, &Compositor::frameReady, this, [this](const QImage &frame) {
        {
            QMutexLocker locker(&m_frameStore->mutex);
            m_frameStore->frame = frame;
        }
        ++m_frameRevision;
        emit frameRevisionChanged();
    });

    connect(&m_wayland, &WaylandCaptureManager::monitorsChanged, this, &Backend::monitorsChanged);
    connect(&m_wayland, &WaylandCaptureManager::windowsChanged, this, &Backend::windowsChanged);
    connect(&m_wayland, &WaylandCaptureManager::regionPicked, this,
            [this](int sourceIndex, const QString &monitorName, const QRect &region) {
                if (!monitorName.isEmpty())
                    m_scene.setSourceProperty(sourceIndex, QStringLiteral("deviceId"), monitorName);
                m_scene.setRegionRect(sourceIndex, region.x(), region.y(), region.width(), region.height());
            });
    connect(&m_wayland, &WaylandCaptureManager::errorOccurred, this, &Backend::setNotice);
    connect(&m_mixer, &AudioMixer::captureError, this, &Backend::setNotice);
    connect(&m_compositor, &Compositor::captureError, this, &Backend::setNotice);

    connect(&m_recorder, &Recorder::stateChanged, this, [this]() {
        const bool activeRec = (m_recorder.state() == Recorder::Recording);
        m_compositor.setRecording(activeRec);
        m_mixer.setRecordingActive(activeRec);
        emit statusChanged();
    });
    connect(&m_recorder, &Recorder::elapsedChanged, this, &Backend::statusChanged);
    connect(&m_recorder, &Recorder::lastRecordingChanged, this, &Backend::lastRecordingChanged);
    connect(&m_recorder, &Recorder::recordingSaved, this, [this](const QString &path) {
        setNotice(tr("Saved recording: %1").arg(QFileInfo(path).fileName()));
    });
    connect(&m_recorder, &Recorder::streamEnded, this, [this]() {
        setNotice(tr("Live stream ended."));
    });
    connect(&m_recorder, &Recorder::recordingFailed, this, &Backend::setNotice);

    connect(m_filePicker.get(), &FilePicker::imageSelected, this, [this](const QString &path) {
        if (m_pendingPickIndex >= 0 && m_pendingPickIndex < m_scene.count()) {
            m_scene.setSourceProperty(m_pendingPickIndex, QStringLiteral("filePath"), path);
        } else {
            m_scene.addSource(SceneModel::ImageOverlay, QString(), QString(), path, m_pendingDropX, m_pendingDropY);
        }
        m_pendingPickIndex = -1;
    });
    connect(m_filePicker.get(), &FilePicker::mediaSelected, this, [this](const QString &path) {
        if (m_pendingPickIndex >= 0 && m_pendingPickIndex < m_scene.count()) {
            m_scene.setSourceProperty(m_pendingPickIndex, QStringLiteral("filePath"), path);
        } else {
            m_scene.addSource(SceneModel::MediaClip, QString(), QString(), path, m_pendingDropX, m_pendingDropY);
        }
        m_pendingPickIndex = -1;
    });
    connect(m_filePicker.get(), &FilePicker::directorySelected, this, [this](const QString &path) {
        m_scene.setOutputDir(path);
    });
    connect(m_filePicker.get(), &FilePicker::failed, this, &Backend::setNotice);

    connect(&m_scene, &SceneModel::activeSceneChanged, this, [this]() {
        if (m_liveStarted)
            applyActiveSceneWorkspaces();
    });

    // Seed initial placeholder/frame immediately.
    m_frameStore->frame = m_compositor.renderNow();
}

Backend::~Backend() {
    m_scene.save();
    stopLive();
}

QQuickImageProvider *Backend::createImageProvider() const {
    return new PreviewImageProvider(m_frameStore);
}

void Backend::startLive() {
    m_liveStarted = true;
    m_devices.start();
    m_wayland.start();
    m_mixer.start();
    m_compositor.startLive();
    applyActiveSceneWorkspaces();
}

void Backend::stopLive() {
    m_liveStarted = false;
    m_compositor.stopLive();
    m_mixer.stop();
    m_wayland.stop();
    m_devices.stop();
}

void Backend::setSyntheticLookMode(bool enabled) {
    m_syntheticLookMode = enabled;
    m_mixer.setSyntheticMetering(enabled);
    m_compositor.setSyntheticPreview(enabled);
}

void Backend::setOwnScreen(const QString &connector) {
    m_ownScreen = connector;
    m_wayland.setAvoidOutput(connector);
}

void Backend::applySourceWorkspace(int index) {
    const SourceItem *src = m_scene.sourceAt(index);
    if (!src || src->type != SourceItem::Type::ScreenCapture || !src->visible || src->workspace <= 0)
        return;
    switchMonitorWorkspace(src->deviceId, src->workspace);
}

void Backend::applyActiveSceneWorkspaces() {
    for (const SourceItem &src : m_scene.sources()) {
        if (src.type == SourceItem::Type::ScreenCapture && src.visible && src.workspace > 0)
            switchMonitorWorkspace(src.deviceId, src.workspace);
    }
}

void Backend::switchMonitorWorkspace(const QString &monitorName, int workspaceId) {
    if (workspaceId <= 0 || m_syntheticLookMode || qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE"))
        return;
    const QString hyprctl = QStandardPaths::findExecutable(QStringLiteral("hyprctl"));
    if (hyprctl.isEmpty())
        return;

    auto safeName = [](const QString &s) {
        QString out;
        out.reserve(s.size());
        for (const QChar c : s) {
            if (c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_') ||
                c == QLatin1Char('.') || c == QLatin1Char(':'))
                out.append(c);
        }
        return out;
    };

    QString targetMonitor = monitorName.trimmed();
    if (targetMonitor.isEmpty() || targetMonitor == QLatin1String("auto_monitor"))
        targetMonitor = m_wayland.autoMonitorId();
    targetMonitor = safeName(targetMonitor);
    const QString ownMonitor = safeName(m_ownScreen.trimmed());

    // Omarchy's Hyprland uses Lua dispatchers via `hyprctl eval`.
    QString code;
    if (!targetMonitor.isEmpty()) {
        code = QStringLiteral("hl.dispatch(hl.dsp.focus({ monitor = '%1' })); hl.dispatch(hl.dsp.focus({ workspace = '%2' }))")
                   .arg(targetMonitor)
                   .arg(workspaceId);
        if (!ownMonitor.isEmpty() && ownMonitor != targetMonitor)
            code += QStringLiteral("; hl.dispatch(hl.dsp.focus({ monitor = '%1' }))").arg(ownMonitor);
    } else {
        code = QStringLiteral("hl.dispatch(hl.dsp.focus({ workspace = '%1' }))").arg(workspaceId);
    }
    QProcess::startDetached(hyprctl, {QStringLiteral("eval"), code});
}

void Backend::setAccentColor(const QColor &accent) {
    m_compositor.setAccentColor(accent);
}

QString Backend::statusText() const {
    switch (m_recorder.state()) {
    case Recorder::Recording:
        if (m_recorder.streaming()) {
            return m_recorder.outputMode() == Recorder::StreamAndRecord
                       ? tr("LIVE + REC %1").arg(m_recorder.formattedDuration())
                       : tr("LIVE %1").arg(m_recorder.formattedDuration());
        }
        return tr("REC %1").arg(m_recorder.formattedDuration());
    case Recorder::Paused:
        return tr("PAUSED %1").arg(m_recorder.formattedDuration());
    case Recorder::Finalizing:
        return m_scene.targetLufs() < 0
            ? tr("Saving MP4 (%1 LUFS)...").arg(m_scene.targetLufs())
            : tr("Saving MP4...");
    case Recorder::Idle:
        break;
    }
    return tr("Ready");
}

void Backend::setPreviewActive(bool active) {
    m_compositor.setPreviewPaused(!active);
}

void Backend::toggleRecordPause() {
    if (m_recorder.streaming())
        return;
    switch (m_recorder.state()) {
    case Recorder::Idle:
        clearNotice();
        m_mixer.flushMixQueues();
        m_recorder.start(m_scene.outputDir(), m_scene.canvasWidth(), m_scene.canvasHeight(), m_scene.fps(),
                         m_scene.encoder(), m_scene.targetLufs());
        break;
    case Recorder::Recording:
        m_recorder.pause();
        break;
    case Recorder::Paused:
        m_mixer.flushMixQueues();
        m_recorder.resume();
        break;
    case Recorder::Finalizing:
        break;
    }
}

void Backend::stopRecording() {
    m_recorder.stop();
}

void Backend::toggleStream() {
    if (m_recorder.streaming()) {
        m_recorder.stop();
        return;
    }
    if (m_recorder.state() != Recorder::Idle)
        return;
    clearNotice();
    m_mixer.flushMixQueues();
    m_recorder.startStream(m_scene.streamServerUrl(), m_scene.streamKey(), m_scene.canvasWidth(),
                           m_scene.canvasHeight(), m_scene.fps(), m_scene.encoder(), m_scene.streamBitrateKbps(),
                           m_scene.streamRecordBackup(), m_scene.outputDir(), m_scene.targetLufs());
}

void Backend::stopStream() {
    if (m_recorder.streaming())
        m_recorder.stop();
}

void Backend::pickImageForSource(int targetIndex, double dropX, double dropY) {
    m_pendingPickIndex = targetIndex;
    m_pendingDropX = dropX;
    m_pendingDropY = dropY;
    m_filePicker->openImage();
}

void Backend::pickMediaForSource(int targetIndex, double dropX, double dropY) {
    m_pendingPickIndex = targetIndex;
    m_pendingDropX = dropX;
    m_pendingDropY = dropY;
    m_filePicker->openMedia();
}

void Backend::addDroppedFile(const QString &fileUrlOrPath, double canvasX, double canvasY) {
    const QUrl url(fileUrlOrPath);
    const QString path = url.isLocalFile() ? url.toLocalFile() : fileUrlOrPath;
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == QLatin1String("png") || ext == QLatin1String("jpg") || ext == QLatin1String("jpeg")
        || ext == QLatin1String("webp") || ext == QLatin1String("svg") || ext == QLatin1String("bmp")) {
        m_scene.addSource(SceneModel::ImageOverlay, QString(), QString(), path, canvasX, canvasY);
    } else if (ext == QLatin1String("mp4") || ext == QLatin1String("webm") || ext == QLatin1String("mkv")
               || ext == QLatin1String("mov") || ext == QLatin1String("mp3") || ext == QLatin1String("wav")) {
        m_scene.addSource(SceneModel::MediaClip, QString(), QString(), path, canvasX, canvasY);
    } else {
        setNotice(tr("Unsupported dropped file type: .%1").arg(ext));
    }
}

void Backend::pickRegionForSource(int index) {
    m_wayland.pickRegion(index);
}

void Backend::chooseOutputDirectory() {
    m_filePicker->chooseOutputDirectory(m_scene.outputDir());
}

void Backend::restartMedia(const QString &sourceId) {
    m_compositor.restartMedia(sourceId);
}

void Backend::openLastRecording() {
    const QString path = m_recorder.lastRecordingPath();
    if (path.isEmpty())
        return;
    if (!QStandardPaths::findExecutable(QStringLiteral("omaview")).isEmpty())
        QProcess::startDetached(QStringLiteral("omaview"), {QStringLiteral("open"), path});
    else
        QProcess::startDetached(QStringLiteral("xdg-open"), {path});
}

void Backend::trimLastRecording() {
    const QString path = m_recorder.lastRecordingPath();
    if (path.isEmpty())
        return;
    if (!QStandardPaths::findExecutable(QStringLiteral("omacut")).isEmpty())
        QProcess::startDetached(QStringLiteral("omacut"), {path});
    else
        setNotice(tr("Omacut is not installed."));
}

void Backend::clearNotice() {
    if (!m_noticeMessage.isEmpty()) {
        m_noticeMessage.clear();
        emit noticeChanged();
    }
}

void Backend::setNotice(const QString &msg) {
    if (msg != m_noticeMessage) {
        m_noticeMessage = msg;
        emit noticeChanged();
    }
}
