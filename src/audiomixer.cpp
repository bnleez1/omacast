#include "audiomixer.h"

#include "audiocapture.h"
#include "devices.h"

#include <QAudioFormat>
#include <QMutexLocker>
#include <algorithm>
#include <cmath>

namespace {

constexpr size_t kMaxMixQueueSamples = 24000 * 2; // 500 ms stereo safety cap

} // namespace

AudioMixer::AudioMixer(SceneModel *scene, DeviceManager *devices, QObject *parent)
    : QObject(parent), m_scene(scene), m_devices(devices) {
    m_meterTimer.setInterval(33); // ~30 Hz UI meter refresh
    connect(&m_meterTimer, &QTimer::timeout, this, &AudioMixer::publishMeters);

    connect(m_scene, &SceneModel::sceneChanged, this, &AudioMixer::syncSources);
    connect(m_scene, &SceneModel::audioConfigChanged, this, &AudioMixer::syncSources);
    if (m_devices)
        connect(m_devices, &DeviceManager::devicesChanged, this, &AudioMixer::syncSources);
}

AudioMixer::~AudioMixer() {
    stop();
}

void AudioMixer::start() {
    if (m_running)
        return;
    m_running = true;
    syncSources();
    m_meterTimer.start();
}

void AudioMixer::stop() {
    if (!m_running)
        return;
    m_running = false;
    m_meterTimer.stop();

    QHash<QString, std::shared_ptr<Slot>> toStop;
    {
        QMutexLocker locker(&m_slotsMutex);
        toStop = std::move(m_slots);
        m_slots.clear();
    }
    for (auto &slot : toStop) {
        if (slot->capture)
            slot->capture->stop();
    }
}

void AudioMixer::setRecordingActive(bool recording) {
    m_recording = recording;
    if (recording)
        flushMixQueues();
}

void AudioMixer::setSyntheticMetering(bool synthetic) {
    m_synthetic = synthetic;
    if (synthetic)
        publishMeters();
}

void AudioMixer::flushMixQueues() {
    QMutexLocker locker(&m_slotsMutex);
    for (auto &slot : m_slots) {
        QMutexLocker ql(&slot->queueMutex);
        slot->mixQueue.clear();
    }
}

void AudioMixer::syncSources() {
    if (!m_running || !m_scene)
        return;

    QHash<QString, SourceItem> wanted;
    for (const SourceItem &s : m_scene->sources()) {
        if (s.hasAudio())
            wanted.insert(s.id, s);
    }

    QList<std::shared_ptr<Slot>> capturesToStop;
    struct StartTask {
        std::shared_ptr<Slot> slot;
        QString device;
        QString label;
    };
    QList<StartTask> capturesToStart;

    {
        QMutexLocker locker(&m_slotsMutex);
        for (auto it = m_slots.begin(); it != m_slots.end();) {
            if (!wanted.contains(it.key())) {
                if (it.value()->capture)
                    capturesToStop.append(it.value());
                it = m_slots.erase(it);
            } else {
                ++it;
            }
        }

        for (auto it = wanted.begin(); it != wanted.end(); ++it) {
            const SourceItem &src = it.value();
            auto slot = m_slots.value(src.id);
            if (!slot) {
                slot = std::make_shared<Slot>();
                slot->id = src.id;
                slot->type = src.type;
                slot->dsp = std::make_unique<AudioDspProcessor>(2);
                m_slots.insert(src.id, slot);
            }

            slot->visible.store(src.visible, std::memory_order_relaxed);
            slot->muted.store(src.muted, std::memory_order_relaxed);
            slot->volume.store(static_cast<float>(src.volume), std::memory_order_relaxed);
            slot->filtersEnabled = src.filtersEnabled;
            slot->chain = src.filters;

            {
                QMutexLocker dl(&slot->dspMutex);
                slot->dsp->setBypassed(!src.filtersEnabled);
                slot->dsp->setChain(src.filters);
            }

            if (src.type == SourceItem::Type::MicrophoneAudio || src.type == SourceItem::Type::DesktopAudio) {
                const bool isDesktop = (src.type == SourceItem::Type::DesktopAudio);
                const QString resolved = m_devices ? m_devices->resolveAudioDevice(src.deviceId, isDesktop) : QString();
                const bool shouldRun = src.visible && !resolved.isEmpty();

                if (!shouldRun) {
                    if (slot->capture) {
                        capturesToStop.append(slot);
                    }
                    slot->resolvedDevice.clear();
                } else if (!slot->capture || slot->resolvedDevice != resolved) {
                    if (slot->capture)
                        capturesToStop.append(slot);
                    slot->resolvedDevice = resolved;
                    capturesToStart.append({slot, resolved, src.name});
                }
            }
        }
    }

    for (auto &slot : capturesToStop) {
        if (slot->capture) {
            slot->capture->stop();
            if (slot->resolvedDevice.isEmpty())
                slot->capture.reset();
        }
    }

    for (const auto &task : capturesToStart) {
        auto cap = std::make_unique<AudioCapture>(this);
        connect(cap.get(), &AudioCapture::failed, this, &AudioMixer::captureError);
        std::weak_ptr<Slot> weakSlot = task.slot;
        if (cap->start(task.device, task.label, [this, weakSlot](const float *samples, int frames) {
                if (auto s = weakSlot.lock())
                    processSlotSamples(s, samples, frames);
            })) {
            task.slot->capture = std::move(cap);
        }
    }
}

void AudioMixer::processSlotSamples(const std::shared_ptr<Slot> &slot, const float *interleavedStereo, int frames) {
    if (!slot || !interleavedStereo || frames <= 0)
        return;

    std::vector<float> processed;
    AudioMeterReading reading;
    {
        QMutexLocker dl(&slot->dspMutex);
        processed = slot->dsp->process(interleavedStereo, frames, &reading);
    }

    if (processed.empty())
        return;

    const float gain = (slot->muted.load(std::memory_order_relaxed) || !slot->visible.load(std::memory_order_relaxed))
                           ? 0.0f
                           : slot->volume.load(std::memory_order_relaxed);
    if (gain == 0.0f) {
        reading.peakDb = -60.0;
        reading.rmsDb = -60.0;
    } else if (!qFuzzyCompare(gain, 1.0f)) {
        double maxPeak = 0.0;
        double sumSq = 0.0;
        for (float &s : processed) {
            s *= gain;
            maxPeak = std::max(maxPeak, std::abs(static_cast<double>(s)));
            sumSq += static_cast<double>(s) * static_cast<double>(s);
        }
        reading.peakDb = maxPeak <= 1e-6 ? -60.0 : std::clamp(20.0 * std::log10(maxPeak), -60.0, 0.0);
        const double rms = std::sqrt(sumSq / static_cast<double>(processed.size()));
        reading.rmsDb = rms <= 1e-6 ? -60.0 : std::clamp(20.0 * std::log10(rms), -60.0, 0.0);
    }

    QMutexLocker ql(&slot->queueMutex);
    slot->meter = reading;
    if (m_recording && gain > 0.0f) {
        slot->mixQueue.insert(slot->mixQueue.end(), processed.begin(), processed.end());
        if (slot->mixQueue.size() > kMaxMixQueueSamples) {
            const size_t drop = slot->mixQueue.size() - kMaxMixQueueSamples;
            slot->mixQueue.erase(slot->mixQueue.begin(), slot->mixQueue.begin() + static_cast<ptrdiff_t>(drop));
        }
    } else if (!m_recording && !slot->mixQueue.empty()) {
        slot->mixQueue.clear();
    }
}

void AudioMixer::pushMediaAudio(const QString &sourceId, const QAudioBuffer &buffer) {
    if (!buffer.isValid() || buffer.frameCount() <= 0)
        return;

    std::shared_ptr<Slot> slot;
    {
        QMutexLocker locker(&m_slotsMutex);
        slot = m_slots.value(sourceId);
    }
    if (!slot)
        return;

    const QAudioFormat fmt = buffer.format();
    const int inFrames = buffer.frameCount();
    const int chCount = std::max(1, fmt.channelCount());
    std::vector<float> stereo(static_cast<size_t>(inFrames) * 2, 0.0f);

    auto sampleAsFloat = [&](const uchar *ptr, QAudioFormat::SampleFormat sf) -> float {
        switch (sf) {
        case QAudioFormat::UInt8: return (static_cast<float>(*ptr) - 128.0f) / 128.0f;
        case QAudioFormat::Int16: return static_cast<float>(*reinterpret_cast<const qint16 *>(ptr)) / 32768.0f;
        case QAudioFormat::Int32: return static_cast<float>(*reinterpret_cast<const qint32 *>(ptr)) / 2147483648.0f;
        case QAudioFormat::Float: return *reinterpret_cast<const float *>(ptr);
        default: return 0.0f;
        }
    };

    const int bps = fmt.bytesPerSample();
    const uchar *raw = buffer.constData<uchar>();
    for (int f = 0; f < inFrames; ++f) {
        const uchar *framePtr = raw + f * chCount * bps;
        const float l = sampleAsFloat(framePtr, fmt.sampleFormat());
        const float r = (chCount > 1) ? sampleAsFloat(framePtr + bps, fmt.sampleFormat()) : l;
        stereo[static_cast<size_t>(f) * 2] = l;
        stereo[static_cast<size_t>(f) * 2 + 1] = r;
    }

    const int srcRate = fmt.sampleRate();
    if (srcRate > 0 && srcRate != 48000 && inFrames >= 2) {
        const int outFrames = std::max(1, static_cast<int>(std::llround(static_cast<double>(inFrames) * 48000.0 / srcRate)));
        std::vector<float> resampled(static_cast<size_t>(outFrames) * 2, 0.0f);
        const double step = static_cast<double>(inFrames - 1) / std::max(1, outFrames - 1);
        for (int i = 0; i < outFrames; ++i) {
            const double pos = i * step;
            const int idx0 = static_cast<int>(pos);
            const int idx1 = std::min(inFrames - 1, idx0 + 1);
            const float frac = static_cast<float>(pos - idx0);
            resampled[static_cast<size_t>(i) * 2] = stereo[static_cast<size_t>(idx0) * 2] * (1.0f - frac)
                                                  + stereo[static_cast<size_t>(idx1) * 2] * frac;
            resampled[static_cast<size_t>(i) * 2 + 1] = stereo[static_cast<size_t>(idx0) * 2 + 1] * (1.0f - frac)
                                                      + stereo[static_cast<size_t>(idx1) * 2 + 1] * frac;
        }
        processSlotSamples(slot, resampled.data(), outFrames);
    } else {
        processSlotSamples(slot, stereo.data(), inFrames);
    }
}

std::vector<float> AudioMixer::mixFrames(int frameCount) {
    const size_t needSamples = static_cast<size_t>(std::max(0, frameCount)) * 2;
    std::vector<float> mixed(needSamples, 0.0f);
    if (needSamples == 0)
        return mixed;

    QList<std::shared_ptr<Slot>> activeSlots;
    {
        QMutexLocker locker(&m_slotsMutex);
        activeSlots = m_slots.values();
    }

    for (const auto &slot : activeSlots) {
        QMutexLocker ql(&slot->queueMutex);
        if (slot->mixQueue.empty())
            continue;
        const size_t avail = std::min(needSamples, slot->mixQueue.size());
        for (size_t i = 0; i < avail; ++i)
            mixed[i] += slot->mixQueue[i];
        slot->mixQueue.erase(slot->mixQueue.begin(), slot->mixQueue.begin() + static_cast<ptrdiff_t>(avail));
    }

    for (float &s : mixed)
        s = std::clamp(s, -1.0f, 1.0f);

    return mixed;
}

void AudioMixer::publishMeters() {
    if (!m_scene)
        return;

    if (m_synthetic) {
        for (const SourceItem &s : m_scene->sources()) {
            if (!s.hasAudio())
                continue;
            if (s.muted || !s.visible) {
                m_scene->updateAudioMeters(s.id, -60.0, -60.0, false);
            } else if (s.type == SourceItem::Type::MicrophoneAudio) {
                m_scene->updateAudioMeters(s.id, -16.4, -12.8, true);
            } else {
                m_scene->updateAudioMeters(s.id, -28.0, -24.0, true);
            }
        }
        return;
    }

    struct Update {
        QString id;
        AudioMeterReading meter;
    };
    QList<Update> updates;
    {
        QMutexLocker locker(&m_slotsMutex);
        for (auto it = m_slots.begin(); it != m_slots.end(); ++it) {
            QMutexLocker ql(&it.value()->queueMutex);
            updates.append({it.key(), it.value()->meter});
        }
    }
    for (const Update &u : updates)
        m_scene->updateAudioMeters(u.id, u.meter.rmsDb, u.meter.peakDb, u.meter.gateOpen);
}
