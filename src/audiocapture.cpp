#include "audiocapture.h"

#include <QMetaObject>
#include <algorithm>
#include <cstring>
#include <limits>
#include <vector>

AudioCapture::AudioCapture(QObject *parent) : QObject(parent) {}

AudioCapture::~AudioCapture() {
    stop();
}

bool AudioCapture::start(const QString &deviceId, const QString &streamLabel, SampleCallback callback) {
    stop();
    m_deviceId = deviceId;
    m_streamLabel = streamLabel;
    m_callback = std::move(callback);
    m_stopping = false;

    m_loop = pa_threaded_mainloop_new();
    if (!m_loop) {
        emit failed(tr("Could not allocate the audio capture mainloop."));
        return false;
    }

    m_context = pa_context_new(pa_threaded_mainloop_get_api(m_loop), "omacast-capture");
    if (!m_context) {
        stop();
        emit failed(tr("Could not create the audio capture context."));
        return false;
    }

    pa_context_set_state_callback(m_context, [](pa_context *ctx, void *opaque) {
        auto *self = static_cast<AudioCapture *>(opaque);
        if (self->m_stopping)
            return;
        switch (pa_context_get_state(ctx)) {
        case PA_CONTEXT_READY:
            self->setupStreamLocked();
            break;
        case PA_CONTEXT_FAILED:
        case PA_CONTEXT_TERMINATED: {
            const QString msg = tr("Audio capture server disconnected.");
            QMetaObject::invokeMethod(self, [self, msg]() { emit self->failed(msg); }, Qt::QueuedConnection);
            break;
        }
        default:
            break;
        }
    }, this);

    pa_threaded_mainloop_lock(m_loop);
    if (pa_context_connect(m_context, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0) {
        pa_threaded_mainloop_unlock(m_loop);
        stop();
        emit failed(tr("Could not connect to PipeWire/PulseAudio for audio capture."));
        return false;
    }
    if (pa_threaded_mainloop_start(m_loop) < 0) {
        pa_threaded_mainloop_unlock(m_loop);
        stop();
        emit failed(tr("Could not start audio capture thread."));
        return false;
    }
    pa_threaded_mainloop_unlock(m_loop);
    m_started = true;
    return true;
}

void AudioCapture::setupStreamLocked() {
    if (m_stopping || !m_context)
        return;

    pa_sample_spec spec{};
    spec.format = PA_SAMPLE_FLOAT32LE;
    spec.rate = 48000;
    spec.channels = 2;

    const QByteArray labelBytes = m_streamLabel.toUtf8();
    m_stream = pa_stream_new(m_context, labelBytes.constData(), &spec, nullptr);
    if (!m_stream) {
        const QString msg = tr("Could not create the audio stream.");
        QMetaObject::invokeMethod(this, [this, msg]() { emit failed(msg); }, Qt::QueuedConnection);
        return;
    }

    pa_stream_set_state_callback(m_stream, [](pa_stream *s, void *opaque) {
        auto *self = static_cast<AudioCapture *>(opaque);
        if (self->m_stopping)
            return;
        const auto st = pa_stream_get_state(s);
        if (st == PA_STREAM_FAILED || st == PA_STREAM_TERMINATED) {
            const QString msg = tr("The selected audio device disconnected.");
            QMetaObject::invokeMethod(self, [self, msg]() { emit self->failed(msg); }, Qt::QueuedConnection);
        }
    }, this);

    pa_stream_set_read_callback(m_stream, [](pa_stream *, size_t, void *opaque) {
        static_cast<AudioCapture *>(opaque)->readAvailableLocked();
    }, this);

    pa_buffer_attr attr{};
    attr.maxlength = static_cast<uint32_t>(48000 * 2 * sizeof(float)); // 1 second max
    attr.fragsize = static_cast<uint32_t>(480 * 2 * sizeof(float));  // 10 ms chunks
    attr.tlength = attr.prebuf = attr.minreq = std::numeric_limits<uint32_t>::max();

    const QByteArray devBytes = m_deviceId.toUtf8();
    const char *devPtr = devBytes.isEmpty() ? nullptr : devBytes.constData();
    const auto flags = static_cast<pa_stream_flags_t>(PA_STREAM_ADJUST_LATENCY | PA_STREAM_DONT_MOVE);
    if (pa_stream_connect_record(m_stream, devPtr, &attr, flags) < 0) {
        const QString msg = tr("Could not open the selected audio device.");
        QMetaObject::invokeMethod(this, [this, msg]() { emit failed(msg); }, Qt::QueuedConnection);
    }
}

void AudioCapture::readAvailableLocked() {
    if (m_stopping || !m_stream || pa_stream_get_state(m_stream) != PA_STREAM_READY)
        return;

    while (!m_stopping) {
        const size_t available = pa_stream_readable_size(m_stream);
        if (available == 0 || available == static_cast<size_t>(-1))
            break;

        const void *data = nullptr;
        size_t bytes = 0;
        if (pa_stream_peek(m_stream, &data, &bytes) < 0)
            break;
        if (bytes == 0)
            break;

        const size_t frameBytes = 2 * sizeof(float);
        const int frames = static_cast<int>(bytes / frameBytes);
        if (frames > 0 && m_callback) {
            if (data) {
                m_callback(static_cast<const float *>(data), frames);
            } else {
                std::vector<float> silence(static_cast<size_t>(frames) * 2, 0.0f);
                m_callback(silence.data(), frames);
            }
        }
        pa_stream_drop(m_stream);
    }
}

void AudioCapture::teardownStreamLocked() {
    if (m_stream) {
        pa_stream_set_state_callback(m_stream, nullptr, nullptr);
        pa_stream_set_read_callback(m_stream, nullptr, nullptr);
        pa_stream_disconnect(m_stream);
        pa_stream_unref(m_stream);
        m_stream = nullptr;
    }
    if (m_context) {
        pa_context_set_state_callback(m_context, nullptr, nullptr);
        pa_context_disconnect(m_context);
        pa_context_unref(m_context);
        m_context = nullptr;
    }
}

void AudioCapture::stop() {
    m_stopping = true;
    if (m_loop) {
        pa_threaded_mainloop_lock(m_loop);
        teardownStreamLocked();
        pa_threaded_mainloop_unlock(m_loop);
        if (m_started)
            pa_threaded_mainloop_stop(m_loop);
        pa_threaded_mainloop_free(m_loop);
        m_loop = nullptr;
    }
    m_started = false;
    m_callback = nullptr;
}
