#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <functional>
#include <pulse/pulseaudio.h>

// Real-time 48 kHz stereo float capture stream backed by PulseAudio/PipeWire.
class AudioCapture : public QObject {
    Q_OBJECT

public:
    using SampleCallback = std::function<void(const float *interleavedStereo, int frameCount)>;

    explicit AudioCapture(QObject *parent = nullptr);
    ~AudioCapture() override;

    bool start(const QString &deviceId, const QString &streamLabel, SampleCallback callback);
    void stop();
    QString deviceId() const { return m_deviceId; }

signals:
    void failed(const QString &message);

private:
    void setupStreamLocked();
    void readAvailableLocked();
    void teardownStreamLocked();

    QString m_deviceId;
    QString m_streamLabel;
    SampleCallback m_callback;

    pa_threaded_mainloop *m_loop = nullptr;
    pa_context *m_context = nullptr;
    pa_stream *m_stream = nullptr;
    bool m_started = false;
    bool m_stopping = false;
};
