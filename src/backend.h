#pragma once

#include <QColor>
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QQuickImageProvider>
#include <QVariantList>
#include <memory>

#include "audiomixer.h"
#include "compositor.h"
#include "devices.h"
#include "filepicker.h"
#include "recorder.h"
#include "scenemodel.h"
#include "waylandcapture.h"

struct PreviewFrameStore {
    QMutex mutex;
    QImage frame;
};

class PreviewImageProvider : public QQuickImageProvider {
public:
    explicit PreviewImageProvider(std::shared_ptr<PreviewFrameStore> store);
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    std::shared_ptr<PreviewFrameStore> m_store;
};

// Root QObject bridging SceneModel, Devices, WaylandCapture, AudioMixer, Compositor, and Recorder to QML.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(SceneModel *scene READ scene CONSTANT)
    Q_PROPERTY(AudioSourcesProxyModel *audioSources READ audioSources CONSTANT)
    Q_PROPERTY(DeviceManager *devices READ devices CONSTANT)
    Q_PROPERTY(Recorder *recorder READ recorder CONSTANT)
    Q_PROPERTY(QVariantList monitors READ monitors NOTIFY monitorsChanged)
    Q_PROPERTY(QVariantList windows READ windows NOTIFY windowsChanged)
    Q_PROPERTY(QString autoMonitor READ autoMonitor NOTIFY monitorsChanged)
    Q_PROPERTY(bool recording READ recording NOTIFY statusChanged)
    Q_PROPERTY(bool streaming READ streaming NOTIFY statusChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY statusChanged)
    Q_PROPERTY(bool finalizing READ finalizing NOTIFY statusChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
    Q_PROPERTY(QString noticeMessage READ noticeMessage NOTIFY noticeChanged)
    Q_PROPERTY(bool hasNewRecording READ hasNewRecording NOTIFY lastRecordingChanged)
    Q_PROPERTY(int frameRevision READ frameRevision NOTIFY frameRevisionChanged)

public:
    explicit Backend(const QString &configDir = {}, std::unique_ptr<FilePicker> filePicker = nullptr,
                     QObject *parent = nullptr);
    ~Backend() override;

    SceneModel *scene() { return &m_scene; }
    AudioSourcesProxyModel *audioSources() { return &m_audioProxy; }
    DeviceManager *devices() { return &m_devices; }
    Recorder *recorder() { return &m_recorder; }

    QVariantList monitors() const { return m_wayland.monitors(); }
    QVariantList windows() const { return m_wayland.windows(); }
    QString autoMonitor() const { return m_wayland.autoMonitorId(); }

    bool recording() const { return m_recorder.state() == Recorder::Recording && !m_recorder.streaming(); }
    bool streaming() const { return m_recorder.streaming(); }
    bool paused() const { return m_recorder.state() == Recorder::Paused; }
    bool finalizing() const { return m_recorder.state() == Recorder::Finalizing; }
    QString statusText() const;
    QString noticeMessage() const { return m_noticeMessage; }
    bool hasNewRecording() const { return !m_recorder.lastRecordingPath().isEmpty(); }
    int frameRevision() const { return m_frameRevision; }

    // Ownership transfers to QQmlEngine::addImageProvider.
    QQuickImageProvider *createImageProvider() const;

    void startLive();
    void stopLive();
    void setSyntheticLookMode(bool enabled);
    void setAccentColor(const QColor &accent);

    Q_INVOKABLE void setPreviewActive(bool active);
    Q_INVOKABLE QSize sourceFrameSize(const QString &sourceId) { return m_compositor.sourceFrameSize(sourceId); }
    Q_INVOKABLE void setOwnScreen(const QString &connector);
    Q_INVOKABLE void applySourceWorkspace(int index);
    Q_INVOKABLE void toggleRecordPause();
    Q_INVOKABLE void stopRecording();
    Q_INVOKABLE void toggleStream();
    Q_INVOKABLE void stopStream();
    Q_INVOKABLE void pickImageForSource(int targetIndex = -1, double dropX = -1.0, double dropY = -1.0);
    Q_INVOKABLE void pickMediaForSource(int targetIndex = -1, double dropX = -1.0, double dropY = -1.0);
    Q_INVOKABLE void addDroppedFile(const QString &fileUrlOrPath, double canvasX, double canvasY);
    Q_INVOKABLE void pickRegionForSource(int index);
    Q_INVOKABLE void chooseOutputDirectory();
    Q_INVOKABLE void restartMedia(const QString &sourceId);
    Q_INVOKABLE void openLastRecording();
    Q_INVOKABLE void trimLastRecording();
    Q_INVOKABLE void clearNotice();

signals:
    void monitorsChanged();
    void windowsChanged();
    void statusChanged();
    void noticeChanged();
    void lastRecordingChanged();
    void frameRevisionChanged();

private:
    void setNotice(const QString &msg);
    void applyActiveSceneWorkspaces();
    void switchMonitorWorkspace(const QString &monitorName, int workspaceId);

    std::shared_ptr<PreviewFrameStore> m_frameStore;
    SceneModel m_scene;
    AudioSourcesProxyModel m_audioProxy;
    DeviceManager m_devices;
    WaylandCaptureManager m_wayland;
    AudioMixer m_mixer;
    Compositor m_compositor;
    Recorder m_recorder;
    std::unique_ptr<FilePicker> m_filePicker;

    int m_pendingPickIndex = -1;
    double m_pendingDropX = -1.0;
    double m_pendingDropY = -1.0;
    int m_frameRevision = 0;
    QString m_noticeMessage;
    QString m_ownScreen;
    bool m_liveStarted = false;
    bool m_syntheticLookMode = false;
};
