#include "devices.h"

#include "scenemodel.h"

#include <QCameraDevice>
#include <QCoreApplication>
#include <QMediaDevices>
#include <QMetaObject>
#include <QMutexLocker>
#include <QThread>

DeviceManager::DeviceManager(QObject *parent) : QObject(parent) {}

DeviceManager::~DeviceManager() {
    stop();
}

void DeviceManager::start() {
    if (!m_mediaDevices) {
        m_mediaDevices = new QMediaDevices(this);
        connect(m_mediaDevices, &QMediaDevices::videoInputsChanged, this, &DeviceManager::refreshCameras);
        refreshCameras();
    }
    startPulse();
}

void DeviceManager::stop() {
    m_shuttingDown = true;
    stopPulse();
}

void DeviceManager::refreshOnceSync(int timeoutMs) {
    if (!m_mediaDevices)
        m_mediaDevices = new QMediaDevices(this);
    refreshCameras();

    pa_mainloop *loop = pa_mainloop_new();
    if (!loop)
        return;
    pa_context *ctx = pa_context_new(pa_mainloop_get_api(loop), "omacast-probe");
    if (!ctx) {
        pa_mainloop_free(loop);
        return;
    }

    struct Probe {
        bool done = false;
        bool failed = false;
        int pending = 2;
        QString defaultSink;
        QString defaultSource;
        QVariantList inputs;
        QVariantList outputs;
    } probe;

    pa_context_set_state_callback(ctx, [](pa_context *c, void *opaque) {
        auto *p = static_cast<Probe *>(opaque);
        const auto st = pa_context_get_state(c);
        if (st == PA_CONTEXT_FAILED || st == PA_CONTEXT_TERMINATED) {
            p->failed = true;
            p->done = true;
            return;
        }
        if (st != PA_CONTEXT_READY)
            return;

        pa_operation_unref(pa_context_get_server_info(c, [](pa_context *, const pa_server_info *info, void *ud) {
            auto *p2 = static_cast<Probe *>(ud);
            if (info) {
                p2->defaultSink = QString::fromUtf8(info->default_sink_name);
                p2->defaultSource = QString::fromUtf8(info->default_source_name);
            }
            if (--p2->pending <= 0)
                p2->done = true;
        }, p));

        pa_operation_unref(pa_context_get_source_info_list(c, [](pa_context *, const pa_source_info *info, int eol, void *ud) {
            auto *p2 = static_cast<Probe *>(ud);
            if (eol > 0) {
                if (--p2->pending <= 0)
                    p2->done = true;
                return;
            }
            if (!info)
                return;
            const QString id = QString::fromUtf8(info->name);
            const QString desc = QString::fromUtf8(info->description);
            const QVariantMap item{
                {"id", id},
                {"name", desc.isEmpty() ? id : desc},
                {"isMonitor", info->monitor_of_sink != PA_INVALID_INDEX},
            };
            if (info->monitor_of_sink == PA_INVALID_INDEX)
                p2->inputs.append(item);
            else
                p2->outputs.append(item);
        }, p));
    }, &probe);

    if (pa_context_connect(ctx, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) >= 0) {
        for (int elapsed = 0; !probe.done && elapsed < timeoutMs; elapsed += 10) {
            pa_mainloop_iterate(loop, 0, nullptr);
            if (!probe.done)
                QThread::msleep(10);
        }
    }

    pa_context_set_state_callback(ctx, nullptr, nullptr);
    pa_context_disconnect(ctx);
    pa_context_unref(ctx);
    pa_mainloop_free(loop);

    if (!probe.failed)
        applyPulseResults(probe.inputs, probe.outputs, probe.defaultSink, probe.defaultSource);
}

void DeviceManager::startPulse() {
    if (m_paStarted)
        return;
    m_shuttingDown = false;
    m_paLoop = pa_threaded_mainloop_new();
    if (!m_paLoop)
        return;
    m_paCtx = pa_context_new(pa_threaded_mainloop_get_api(m_paLoop), "omacast");
    if (!m_paCtx) {
        pa_threaded_mainloop_free(m_paLoop);
        m_paLoop = nullptr;
        return;
    }

    pa_context_set_state_callback(m_paCtx, [](pa_context *ctx, void *opaque) {
        auto *self = static_cast<DeviceManager *>(opaque);
        if (self->m_shuttingDown)
            return;
        if (pa_context_get_state(ctx) == PA_CONTEXT_READY) {
            pa_context_set_subscribe_callback(ctx, [](pa_context *, pa_subscription_event_type_t, uint32_t, void *ud) {
                auto *s = static_cast<DeviceManager *>(ud);
                if (!s->m_shuttingDown && !s->m_paRefreshPending) {
                    s->m_paRefreshPending = true;
                    s->queryPulseInfoLocked();
                }
            }, self);
            pa_operation *sub = pa_context_subscribe(
                ctx,
                static_cast<pa_subscription_mask_t>(PA_SUBSCRIPTION_MASK_SOURCE | PA_SUBSCRIPTION_MASK_SINK
                                                    | PA_SUBSCRIPTION_MASK_SERVER),
                nullptr, nullptr);
            if (sub)
                pa_operation_unref(sub);
            self->queryPulseInfoLocked();
        }
    }, this);

    pa_threaded_mainloop_lock(m_paLoop);
    if (pa_context_connect(m_paCtx, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0) {
        pa_threaded_mainloop_unlock(m_paLoop);
        stopPulse();
        return;
    }
    if (pa_threaded_mainloop_start(m_paLoop) < 0) {
        pa_threaded_mainloop_unlock(m_paLoop);
        stopPulse();
        return;
    }
    pa_threaded_mainloop_unlock(m_paLoop);
    m_paStarted = true;
}

void DeviceManager::stopPulse() {
    if (m_paLoop) {
        pa_threaded_mainloop_lock(m_paLoop);
        if (m_paCtx) {
            pa_context_set_state_callback(m_paCtx, nullptr, nullptr);
            pa_context_set_subscribe_callback(m_paCtx, nullptr, nullptr);
            pa_context_disconnect(m_paCtx);
            pa_context_unref(m_paCtx);
            m_paCtx = nullptr;
        }
        pa_threaded_mainloop_unlock(m_paLoop);
        if (m_paStarted)
            pa_threaded_mainloop_stop(m_paLoop);
        pa_threaded_mainloop_free(m_paLoop);
        m_paLoop = nullptr;
    }
    m_paStarted = false;
}

void DeviceManager::queryPulseInfoLocked() {
    if (!m_paCtx || pa_context_get_state(m_paCtx) != PA_CONTEXT_READY)
        return;

    auto *state = new PulseQueryState();
    state->self = this;
    state->pending = 2;

    pa_operation *opServer = pa_context_get_server_info(m_paCtx, [](pa_context *, const pa_server_info *info, void *ud) {
        auto *st = static_cast<PulseQueryState *>(ud);
        if (info) {
            st->defaultSink = QString::fromUtf8(info->default_sink_name);
            st->defaultSource = QString::fromUtf8(info->default_source_name);
        }
        st->self->maybeFinishPulseQuery(st);
    }, state);
    if (opServer)
        pa_operation_unref(opServer);
    else
        --state->pending;

    pa_operation *opSources = pa_context_get_source_info_list(m_paCtx, [](pa_context *, const pa_source_info *info, int eol, void *ud) {
        auto *st = static_cast<PulseQueryState *>(ud);
        if (eol != 0) {
            st->self->maybeFinishPulseQuery(st);
            return;
        }
        if (!info)
            return;
        const QString id = QString::fromUtf8(info->name);
        const QString desc = QString::fromUtf8(info->description);
        const QVariantMap item{
            {"id", id},
            {"name", desc.isEmpty() ? id : desc},
            {"isMonitor", info->monitor_of_sink != PA_INVALID_INDEX},
        };
        if (info->monitor_of_sink == PA_INVALID_INDEX)
            st->inputs.append(item);
        else
            st->outputs.append(item);
    }, state);
    if (opSources)
        pa_operation_unref(opSources);
    else
        --state->pending;

    if (state->pending <= 0)
        maybeFinishPulseQuery(state);
}

void DeviceManager::maybeFinishPulseQuery(PulseQueryState *state) {
    if (--state->pending > 0)
        return;
    m_paRefreshPending = false;
    QVariantList inputs = std::move(state->inputs);
    QVariantList outputs = std::move(state->outputs);
    QString defSink = state->defaultSink;
    QString defSource = state->defaultSource;
    delete state;

    if (m_shuttingDown)
        return;

    QMetaObject::invokeMethod(
        this,
        [this, inputs = std::move(inputs), outputs = std::move(outputs), defSink, defSource]() {
            applyPulseResults(inputs, outputs, defSink, defSource);
        },
        Qt::QueuedConnection);
}

void DeviceManager::applyPulseResults(QVariantList inputs, QVariantList outputs, const QString &defaultSink,
                                      const QString &defaultSource) {
    for (int i = 0; i < inputs.size(); ++i) {
        QVariantMap m = inputs[i].toMap();
        m.insert(QStringLiteral("isDefault"), m.value("id").toString() == defaultSource);
        inputs[i] = m;
    }

    const QString defaultMonitor = defaultSink.isEmpty() ? QString() : defaultSink + QStringLiteral(".monitor");
    for (int i = 0; i < outputs.size(); ++i) {
        QVariantMap m = outputs[i].toMap();
        m.insert(QStringLiteral("isDefault"), m.value("id").toString() == defaultMonitor);
        outputs[i] = m;
    }

    {
        QMutexLocker locker(&m_mutex);
        m_audioInputs = inputs;
        m_desktopOutputs = outputs;
        m_defaultSink = defaultSink;
        m_defaultSource = defaultSource;
    }
    emit devicesChanged();
}

void DeviceManager::refreshCameras() {
    QVariantList cams;
    const QCameraDevice defaultCam = QMediaDevices::defaultVideoInput();
    for (const QCameraDevice &cam : QMediaDevices::videoInputs()) {
        cams.append(QVariantMap{
            {"id", QString::fromUtf8(cam.id())},
            {"name", cam.description()},
            {"isDefault", cam.id() == defaultCam.id()},
        });
    }
    {
        QMutexLocker locker(&m_mutex);
        m_cameras = cams;
    }
    emit devicesChanged();
}

QVariantList DeviceManager::audioInputs() const {
    QMutexLocker locker(&m_mutex);
    return m_audioInputs;
}

QVariantList DeviceManager::desktopOutputs() const {
    QMutexLocker locker(&m_mutex);
    return m_desktopOutputs;
}

QVariantList DeviceManager::cameras() const {
    QMutexLocker locker(&m_mutex);
    return m_cameras;
}

QString DeviceManager::resolveAudioDevice(const QString &configuredId, bool isDesktop) const {
    QMutexLocker locker(&m_mutex);
    if (isDesktop) {
        if (configuredId.isEmpty() || configuredId == QLatin1String("default_desktop")) {
            if (!m_defaultSink.isEmpty()) {
                const QString defMon = m_defaultSink + QStringLiteral(".monitor");
                for (const QVariant &v : m_desktopOutputs) {
                    if (v.toMap().value("id").toString() == defMon)
                        return defMon;
                }
            }
            if (!m_desktopOutputs.isEmpty())
                return m_desktopOutputs.first().toMap().value("id").toString();
            return {};
        }
        return configuredId;
    }

    if (configuredId.isEmpty() || configuredId == QLatin1String("auto_mv7")) {
        for (const QVariant &v : m_audioInputs) {
            const QVariantMap m = v.toMap();
            const QString id = m.value("id").toString();
            const QString name = m.value("name").toString();
            if (id.contains(QLatin1String("MV7"), Qt::CaseInsensitive)
                || name.contains(QLatin1String("MV7"), Qt::CaseInsensitive))
                return id;
        }
        if (!m_defaultSource.isEmpty() && !m_defaultSource.endsWith(QLatin1String(".monitor")))
            return m_defaultSource;
        if (!m_audioInputs.isEmpty())
            return m_audioInputs.first().toMap().value("id").toString();
        return {};
    }
    return configuredId;
}

QString DeviceManager::resolveCameraId(const QString &configuredId) const {
    QMutexLocker locker(&m_mutex);
    if (configuredId.isEmpty() || configuredId == QLatin1String("auto_camera")) {
        for (const QVariant &v : m_cameras) {
            const QVariantMap m = v.toMap();
            if (m.value("name").toString().contains(QLatin1String("C922"), Qt::CaseInsensitive))
                return m.value("id").toString();
        }
        for (const QVariant &v : m_cameras) {
            const QVariantMap m = v.toMap();
            if (m.value("isDefault").toBool())
                return m.value("id").toString();
        }
        if (!m_cameras.isEmpty())
            return m_cameras.first().toMap().value("id").toString();
        return {};
    }
    return configuredId;
}

QString DeviceManager::describeDevice(const QString &configuredId, int sourceType) const {
    if (sourceType == SceneModel::MicrophoneAudio) {
        const QString resolved = resolveAudioDevice(configuredId, false);
        QMutexLocker locker(&m_mutex);
        for (const QVariant &v : m_audioInputs) {
            const QVariantMap m = v.toMap();
            if (m.value("id").toString() == resolved)
                return m.value("name").toString();
        }
        return configuredId == QLatin1String("auto_mv7") ? tr("Default Microphone (Auto)") : resolved;
    }
    if (sourceType == SceneModel::DesktopAudio) {
        const QString resolved = resolveAudioDevice(configuredId, true);
        QMutexLocker locker(&m_mutex);
        for (const QVariant &v : m_desktopOutputs) {
            const QVariantMap m = v.toMap();
            if (m.value("id").toString() == resolved)
                return m.value("name").toString();
        }
        return tr("Default Desktop Audio");
    }
    if (sourceType == SceneModel::CameraCapture) {
        const QString resolved = resolveCameraId(configuredId);
        QMutexLocker locker(&m_mutex);
        for (const QVariant &v : m_cameras) {
            const QVariantMap m = v.toMap();
            if (m.value("id").toString() == resolved)
                return m.value("name").toString();
        }
        return configuredId == QLatin1String("auto_camera") ? tr("Default Webcam (Auto)") : resolved;
    }
    return configuredId;
}
