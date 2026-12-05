#pragma once

#include <QAudioBuffer>
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QTimer>
#include <atomic>
#include <deque>
#include <memory>
#include <vector>

#include "audiodsp.h"
#include "scenemodel.h"

class AudioCapture;
class DeviceManager;

// Manages per-source audio capture, 5-stage DSP filtering, dB metering, and master 48 kHz mixing.
class AudioMixer : public QObject {
    Q_OBJECT

public:
    explicit AudioMixer(SceneModel *scene, DeviceManager *devices, QObject *parent = nullptr);
    ~AudioMixer() override;

    void start();
    void stop();
    void setRecordingActive(bool recording);
    void setSyntheticMetering(bool synthetic);

    // Feeds decoded MediaClip audio into a source's mixer slot.
    void pushMediaAudio(const QString &sourceId, const QAudioBuffer &buffer);

    // Pulls exact stereo 48 kHz float frames (frameCount * 2 floats) for the Recorder.
    std::vector<float> mixFrames(int frameCount);

    // Resets queued audio buffers on recording start/resume so stale audio never leaks in.
    void flushMixQueues();

signals:
    void captureError(const QString &message);

private slots:
    void syncSources();
    void publishMeters();

private:
    struct Slot {
        QString id;
        SourceItem::Type type = SourceItem::Type::MicrophoneAudio;
        QString resolvedDevice;
        std::atomic<bool> visible{true};
        std::atomic<bool> muted{false};
        std::atomic<float> volume{1.0f};
        bool filtersEnabled = false;
        AudioFilterChain chain;

        QMutex dspMutex;
        std::unique_ptr<AudioDspProcessor> dsp;
        std::unique_ptr<AudioCapture> capture;

        QMutex queueMutex;
        std::deque<float> mixQueue;
        AudioMeterReading meter;
    };

    void processSlotSamples(const std::shared_ptr<Slot> &slot, const float *interleavedStereo, int frames);

    SceneModel *m_scene = nullptr;
    DeviceManager *m_devices = nullptr;
    bool m_running = false;
    bool m_recording = false;
    bool m_synthetic = false;

    mutable QMutex m_slotsMutex;
    QHash<QString, std::shared_ptr<Slot>> m_slots;
    QTimer m_meterTimer;
};
