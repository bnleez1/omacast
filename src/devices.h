#pragma once

#include <QMutex>
#include <QObject>
#include <QVariantList>
#include <pulse/pulseaudio.h>

class QMediaDevices;

// Event-driven PipeWire/PulseAudio audio device and V4L2/Qt camera discovery.
class DeviceManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList audioInputs READ audioInputs NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList desktopOutputs READ desktopOutputs NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList cameras READ cameras NOTIFY devicesChanged)

public:
    explicit DeviceManager(QObject *parent = nullptr);
    ~DeviceManager() override;

    void start();
    void stop();
    void refreshOnceSync(int timeoutMs = 600);

    QVariantList audioInputs() const;
    QVariantList desktopOutputs() const;
    QVariantList cameras() const;

    QString resolveAudioDevice(const QString &configuredId, bool isDesktop) const;
    QString resolveCameraId(const QString &configuredId) const;
    Q_INVOKABLE QString describeDevice(const QString &configuredId, int sourceType) const;

signals:
    void devicesChanged();

private:
    void startPulse();
    void stopPulse();
    void queryPulseInfoLocked();
    void applyPulseResults(QVariantList inputs, QVariantList outputs, const QString &defaultSink,
                           const QString &defaultSource);
    void refreshCameras();

    struct PulseQueryState {
        DeviceManager *self = nullptr;
        QString defaultSink;
        QString defaultSource;
        QVariantList inputs;
        QVariantList outputs;
        int pending = 0;
    };
    void maybeFinishPulseQuery(PulseQueryState *state);

    mutable QMutex m_mutex;
    QVariantList m_audioInputs;
    QVariantList m_desktopOutputs;
    QVariantList m_cameras;
    QString m_defaultSink;
    QString m_defaultSource;

    pa_threaded_mainloop *m_paLoop = nullptr;
    pa_context *m_paCtx = nullptr;
    bool m_paStarted = false;
    bool m_paRefreshPending = false;
    bool m_shuttingDown = false;

    QMediaDevices *m_mediaDevices = nullptr;
};
