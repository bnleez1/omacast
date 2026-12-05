#pragma once

#include <QImage>
#include <QMutex>
#include <QObject>
#include <QRect>
#include <QVariantList>
#include <QVector>
#include <atomic>
#include <memory>

class QMediaCaptureSession;
class QProcess;
class QScreenCapture;
class QThread;
class QVideoSink;

struct CaptureTargetSpec {
    QString sourceId;
    int sourceType = 0; // SceneModel::ScreenCapture or WindowCapture
    QString deviceId;
    QRect regionRect;
};

// Worker-thread Wayland capture client (wlr-screencopy + wlr-foreign-toplevel + hyprland-toplevel-export)
// with QScreenCapture fallback when wlroots screencopy is unavailable.
class WaylandCaptureManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList monitors READ monitors NOTIFY monitorsChanged)
    Q_PROPERTY(QVariantList windows READ windows NOTIFY windowsChanged)
    Q_PROPERTY(bool nativeWaylandAvailable READ nativeWaylandAvailable NOTIFY monitorsChanged)

public:
    explicit WaylandCaptureManager(QObject *parent = nullptr);
    ~WaylandCaptureManager() override;

    void start();
    void stop();

    void setTargets(const QVector<CaptureTargetSpec> &targets);
    void setRecording(bool recording);
    void setPreviewPaused(bool paused);

    QVariantList monitors() const;
    QVariantList windows() const;
    bool nativeWaylandAvailable() const { return m_nativeAvailable; }

    // Launches omarchy-capture-region/slurp asynchronously and reports chosen region.
    void pickRegion(int sourceIndex);

    // One-shot synchronous probe used by CLI `devices` / `check`.
    void probeOnceSync(int timeoutMs = 400);

signals:
    void monitorsChanged();
    void windowsChanged();
    void frameCaptured(const QString &sourceId, const QImage &image);
    void regionPicked(int sourceIndex, const QString &monitorName, const QRect &region);
    void errorOccurred(const QString &message);

private:
    void runWorker();
    void wakeWorker();
    void setupFallbackScreenCapture();

    mutable QMutex m_stateMutex;
    QVector<CaptureTargetSpec> m_targets;
    QVariantList m_monitors;
    QVariantList m_windows;

    std::atomic<bool> m_running{false};
    std::atomic<bool> m_recording{false};
    std::atomic<bool> m_previewPaused{false};
    std::atomic<bool> m_nativeAvailable{false};

    int m_wakeFd = -1;
    QThread *m_workerThread = nullptr;

    QProcess *m_regionPicker = nullptr;
    QMediaCaptureSession *m_fallbackSession = nullptr;
    QScreenCapture *m_fallbackCapture = nullptr;
    QVideoSink *m_fallbackSink = nullptr;
};
