#pragma once

#include <QImage>
#include <QMutex>
#include <QObject>
#include <QRect>
#include <QStringList>
#include <QVariantList>
#include <QVector>
#include <atomic>
#include <memory>

class QMediaCaptureSession;
class QProcess;
class QScreenCapture;
class QThread;
class QVideoSink;

// The monitor "Auto" captures: the first one that is not `avoid` (the monitor Omacast's own
// window is on), so a multi-monitor setup does not record the app into itself.
QString chooseAutoMonitor(const QStringList &connectors, const QString &avoid);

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
    // Connector of the monitor Omacast's window is on (e.g. HDMI-A-1); Auto skips it.
    void setAvoidOutput(const QString &connector);
    QString autoMonitorId() const;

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
    QString m_avoidOutput;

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
