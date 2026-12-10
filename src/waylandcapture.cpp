#include "waylandcapture.h"

#include "scenemodel.h"

#include <QGuiApplication>
#include <QMediaCaptureSession>
#include <QMetaObject>
#include <QMutexLocker>
#include <QProcess>
#include <QRegularExpression>
#include <QScreen>
#include <QScreenCapture>
#include <QStandardPaths>
#include <QThread>
#include <QVideoFrame>
#include <QVideoSink>

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

#include <algorithm>
#include <chrono>
#include <cstring>

extern "C" {
#include "hyprland-toplevel-export-v1-client-protocol.h"
#include "wlr-foreign-toplevel-management-unstable-v1-client-protocol.h"
#include "wlr-screencopy-unstable-v1-client-protocol.h"
#include "xdg-output-unstable-v1-client-protocol.h"
}

namespace {

struct ShmBuffer {
    int fd = -1;
    void *data = nullptr;
    size_t size = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    uint32_t format = 0;
    wl_shm_pool *pool = nullptr;
    wl_buffer *buffer = nullptr;

    ~ShmBuffer() { release(); }

    void release() {
        if (buffer) {
            wl_buffer_destroy(buffer);
            buffer = nullptr;
        }
        if (pool) {
            wl_shm_pool_destroy(pool);
            pool = nullptr;
        }
        if (data && data != MAP_FAILED) {
            munmap(data, size);
            data = nullptr;
        }
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
        size = width = height = stride = format = 0;
    }

    bool ensure(wl_shm *shm, uint32_t fmt, uint32_t w, uint32_t h, uint32_t str) {
        if (buffer && format == fmt && width == w && height == h && stride == str)
            return true;
        release();
        if (!shm || w == 0 || h == 0 || str == 0)
            return false;

        const size_t bytes = static_cast<size_t>(str) * static_cast<size_t>(h);
        const int mfd = memfd_create("omacast-shm", MFD_CLOEXEC);
        if (mfd < 0)
            return false;
        if (ftruncate(mfd, static_cast<off_t>(bytes)) < 0) {
            ::close(mfd);
            return false;
        }
        void *ptr = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, 0);
        if (ptr == MAP_FAILED) {
            ::close(mfd);
            return false;
        }

        wl_shm_pool *p = wl_shm_create_pool(shm, mfd, static_cast<int32_t>(bytes));
        if (!p) {
            munmap(ptr, bytes);
            ::close(mfd);
            return false;
        }
        wl_buffer *b = wl_shm_pool_create_buffer(p, 0, static_cast<int32_t>(w), static_cast<int32_t>(h),
                                                 static_cast<int32_t>(str), fmt);
        if (!b) {
            wl_shm_pool_destroy(p);
            munmap(ptr, bytes);
            ::close(mfd);
            return false;
        }

        fd = mfd;
        data = ptr;
        size = bytes;
        width = w;
        height = h;
        stride = str;
        format = fmt;
        pool = p;
        buffer = b;
        return true;
    }
};

bool isSupportedShmFormat(uint32_t fmt) {
    return fmt == WL_SHM_FORMAT_ARGB8888 || fmt == WL_SHM_FORMAT_XRGB8888
        || fmt == WL_SHM_FORMAT_ABGR8888 || fmt == WL_SHM_FORMAT_XBGR8888;
}

QImage shmToImage(const ShmBuffer &shm, bool yInvert) {
    if (!shm.data || shm.width == 0 || shm.height == 0)
        return {};
    const auto *src = static_cast<const uchar *>(shm.data);
    const int w = static_cast<int>(shm.width);
    const int h = static_cast<int>(shm.height);
    const int str = static_cast<int>(shm.stride);

    QImage img;
    if (shm.format == WL_SHM_FORMAT_ARGB8888) {
        img = QImage(src, w, h, str, QImage::Format_ARGB32).copy();
    } else if (shm.format == WL_SHM_FORMAT_XRGB8888) {
        img = QImage(src, w, h, str, QImage::Format_RGB32).convertToFormat(QImage::Format_ARGB32);
    } else if (shm.format == WL_SHM_FORMAT_ABGR8888) {
        img = QImage(src, w, h, str, QImage::Format_RGBA8888).convertToFormat(QImage::Format_ARGB32);
    } else if (shm.format == WL_SHM_FORMAT_XBGR8888) {
        img = QImage(src, w, h, str, QImage::Format_RGBX8888).convertToFormat(QImage::Format_ARGB32);
    }
    if (!img.isNull() && yInvert)
        img = std::move(img).flipped(Qt::Vertical);
    return img;
}

struct WaylandContext;

struct WaylandOutput {
    WaylandContext *ctx = nullptr;
    uint32_t name = 0;
    wl_output *output = nullptr;
    zxdg_output_v1 *xdgOutput = nullptr;
    QString connector;
    QString description;
    int modeWidth = 0;
    int modeHeight = 0;
    int logicalX = 0;
    int logicalY = 0;
    int logicalW = 0;
    int logicalH = 0;
};

struct WaylandToplevel {
    WaylandContext *ctx = nullptr;
    zwlr_foreign_toplevel_handle_v1 *handle = nullptr;
    QString title;
    QString appId;
    bool activated = false;
    bool minimized = false;
};

struct WaylandContext {
    WaylandCaptureManager *manager = nullptr;
    wl_display *display = nullptr;
    wl_registry *registry = nullptr;
    wl_shm *shm = nullptr;
    zxdg_output_manager_v1 *xdgOutputMgr = nullptr;
    zwlr_screencopy_manager_v1 *screencopyMgr = nullptr;
    uint32_t screencopyVersion = 0;
    zwlr_foreign_toplevel_manager_v1 *toplevelMgr = nullptr;
    hyprland_toplevel_export_manager_v1 *toplevelExportMgr = nullptr;

    QList<WaylandOutput *> outputs;
    QList<WaylandToplevel *> toplevels;
    bool monitorsDirty = false;
    bool windowsDirty = false;
};

struct ActiveCaptureJob {
    WaylandContext *ctx = nullptr;
    QString sourceId;
    bool isWindow = false;
    bool inFlight = false;
    bool yInvert = false;
    bool hasShmFormat = false;
    uint32_t shmFormat = 0;
    uint32_t shmWidth = 0;
    uint32_t shmHeight = 0;
    uint32_t shmStride = 0;
    ShmBuffer shm;
    zwlr_screencopy_frame_v1 *screenFrame = nullptr;
    hyprland_toplevel_export_frame_v1 *windowFrame = nullptr;
    std::function<void(const QString &, const QImage &)> deliver;

    ~ActiveCaptureJob() { cancelFrame(); }

    void cancelFrame() {
        if (screenFrame) {
            zwlr_screencopy_frame_v1_destroy(screenFrame);
            screenFrame = nullptr;
        }
        if (windowFrame) {
            hyprland_toplevel_export_frame_v1_destroy(windowFrame);
            windowFrame = nullptr;
        }
        inFlight = false;
    }
};

// Forward listeners
void attachXdgOutput(WaylandContext *ctx, WaylandOutput *out);

const zxdg_output_v1_listener kXdgOutputListener = {
    [](void *data, zxdg_output_v1 *, int32_t x, int32_t y) {
        auto *out = static_cast<WaylandOutput *>(data);
        out->logicalX = x;
        out->logicalY = y;
    },
    [](void *data, zxdg_output_v1 *, int32_t w, int32_t h) {
        auto *out = static_cast<WaylandOutput *>(data);
        out->logicalW = w;
        out->logicalH = h;
    },
    [](void *, zxdg_output_v1 *) {},
    [](void *data, zxdg_output_v1 *, const char *name) {
        auto *out = static_cast<WaylandOutput *>(data);
        if (out->connector.isEmpty())
            out->connector = QString::fromUtf8(name);
    },
    [](void *data, zxdg_output_v1 *, const char *desc) {
        auto *out = static_cast<WaylandOutput *>(data);
        if (out->description.isEmpty())
            out->description = QString::fromUtf8(desc);
    },
};

void attachXdgOutput(WaylandContext *ctx, WaylandOutput *out) {
    if (!ctx->xdgOutputMgr || !out->output || out->xdgOutput)
        return;
    out->xdgOutput = zxdg_output_manager_v1_get_xdg_output(ctx->xdgOutputMgr, out->output);
    zxdg_output_v1_add_listener(out->xdgOutput, &kXdgOutputListener, out);
}

const zwlr_foreign_toplevel_handle_v1_listener kToplevelHandleListener = {
    // title
    [](void *data, zwlr_foreign_toplevel_handle_v1 *, const char *title) {
        auto *item = static_cast<WaylandToplevel *>(data);
        item->title = QString::fromUtf8(title);
    },
    // app_id
    [](void *data, zwlr_foreign_toplevel_handle_v1 *, const char *appId) {
        auto *item = static_cast<WaylandToplevel *>(data);
        item->appId = QString::fromUtf8(appId);
    },
    // output_enter
    [](void *, zwlr_foreign_toplevel_handle_v1 *, wl_output *) {},
    // output_leave
    [](void *, zwlr_foreign_toplevel_handle_v1 *, wl_output *) {},
    // state
    [](void *data, zwlr_foreign_toplevel_handle_v1 *, wl_array *state) {
        auto *item = static_cast<WaylandToplevel *>(data);
        item->activated = false;
        item->minimized = false;
        const auto *states = static_cast<const uint32_t *>(state->data);
        const size_t count = state->size / sizeof(uint32_t);
        for (size_t i = 0; i < count; ++i) {
            if (states[i] == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED)
                item->activated = true;
            else if (states[i] == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MINIMIZED)
                item->minimized = true;
        }
    },
    // done
    [](void *data, zwlr_foreign_toplevel_handle_v1 *) {
        auto *item = static_cast<WaylandToplevel *>(data);
        if (item->ctx)
            item->ctx->windowsDirty = true;
    },
    // closed
    [](void *data, zwlr_foreign_toplevel_handle_v1 *handle) {
        auto *item = static_cast<WaylandToplevel *>(data);
        if (item->ctx) {
            item->ctx->toplevels.removeAll(item);
            item->ctx->windowsDirty = true;
        }
        zwlr_foreign_toplevel_handle_v1_destroy(handle);
        delete item;
    },
    // parent
    [](void *, zwlr_foreign_toplevel_handle_v1 *, zwlr_foreign_toplevel_handle_v1 *) {},
};

const zwlr_foreign_toplevel_manager_v1_listener kToplevelMgrListener = {
    // toplevel
    [](void *data, zwlr_foreign_toplevel_manager_v1 *, zwlr_foreign_toplevel_handle_v1 *handle) {
        auto *ctx = static_cast<WaylandContext *>(data);
        auto *item = new WaylandToplevel();
        item->ctx = ctx;
        item->handle = handle;
        ctx->toplevels.append(item);
        zwlr_foreign_toplevel_handle_v1_add_listener(handle, &kToplevelHandleListener, item);
    },
    // finished
    [](void *, zwlr_foreign_toplevel_manager_v1 *) {},
};

const zwlr_screencopy_frame_v1_listener kScreenFrameListener = {
    // buffer
    [](void *data, zwlr_screencopy_frame_v1 *frame, uint32_t format, uint32_t width, uint32_t height, uint32_t stride) {
        auto *job = static_cast<ActiveCaptureJob *>(data);
        if (isSupportedShmFormat(format) && (!job->hasShmFormat || format == WL_SHM_FORMAT_ARGB8888)) {
            job->hasShmFormat = true;
            job->shmFormat = format;
            job->shmWidth = width;
            job->shmHeight = height;
            job->shmStride = stride;
        }
        if (job->ctx->screencopyVersion < 3 && job->hasShmFormat) {
            if (job->shm.ensure(job->ctx->shm, job->shmFormat, job->shmWidth, job->shmHeight, job->shmStride))
                zwlr_screencopy_frame_v1_copy(frame, job->shm.buffer);
            else
                job->cancelFrame();
        }
    },
    // flags
    [](void *data, zwlr_screencopy_frame_v1 *, uint32_t flags) {
        auto *job = static_cast<ActiveCaptureJob *>(data);
        job->yInvert = (flags & ZWLR_SCREENCOPY_FRAME_V1_FLAGS_Y_INVERT) != 0;
    },
    // ready
    [](void *data, zwlr_screencopy_frame_v1 *, uint32_t, uint32_t, uint32_t) {
        auto *job = static_cast<ActiveCaptureJob *>(data);
        const QImage img = shmToImage(job->shm, job->yInvert);
        job->cancelFrame();
        if (!img.isNull() && job->deliver)
            job->deliver(job->sourceId, img);
    },
    // failed
    [](void *data, zwlr_screencopy_frame_v1 *) {
        auto *job = static_cast<ActiveCaptureJob *>(data);
        job->cancelFrame();
    },
    // damage
    [](void *, zwlr_screencopy_frame_v1 *, uint32_t, uint32_t, uint32_t, uint32_t) {},
    // linux_dmabuf
    [](void *, zwlr_screencopy_frame_v1 *, uint32_t, uint32_t, uint32_t) {},
    // buffer_done
    [](void *data, zwlr_screencopy_frame_v1 *frame) {
        auto *job = static_cast<ActiveCaptureJob *>(data);
        if (job->hasShmFormat && job->shm.ensure(job->ctx->shm, job->shmFormat, job->shmWidth, job->shmHeight, job->shmStride))
            zwlr_screencopy_frame_v1_copy(frame, job->shm.buffer);
        else
            job->cancelFrame();
    },
};

const hyprland_toplevel_export_frame_v1_listener kWindowFrameListener = {
    // buffer
    [](void *data, hyprland_toplevel_export_frame_v1 *, uint32_t format, uint32_t width, uint32_t height, uint32_t stride) {
        auto *job = static_cast<ActiveCaptureJob *>(data);
        if (isSupportedShmFormat(format) && (!job->hasShmFormat || format == WL_SHM_FORMAT_ARGB8888)) {
            job->hasShmFormat = true;
            job->shmFormat = format;
            job->shmWidth = width;
            job->shmHeight = height;
            job->shmStride = stride;
        }
    },
    // damage
    [](void *, hyprland_toplevel_export_frame_v1 *, uint32_t, uint32_t, uint32_t, uint32_t) {},
    // flags
    [](void *data, hyprland_toplevel_export_frame_v1 *, uint32_t flags) {
        auto *job = static_cast<ActiveCaptureJob *>(data);
        job->yInvert = (flags & HYPRLAND_TOPLEVEL_EXPORT_FRAME_V1_FLAGS_Y_INVERT) != 0;
    },
    // ready
    [](void *data, hyprland_toplevel_export_frame_v1 *, uint32_t, uint32_t, uint32_t) {
        auto *job = static_cast<ActiveCaptureJob *>(data);
        const QImage img = shmToImage(job->shm, job->yInvert);
        job->cancelFrame();
        if (!img.isNull() && job->deliver)
            job->deliver(job->sourceId, img);
    },
    // failed
    [](void *data, hyprland_toplevel_export_frame_v1 *) {
        auto *job = static_cast<ActiveCaptureJob *>(data);
        job->cancelFrame();
    },
    // linux_dmabuf
    [](void *, hyprland_toplevel_export_frame_v1 *, uint32_t, uint32_t, uint32_t) {},
    // buffer_done
    [](void *data, hyprland_toplevel_export_frame_v1 *frame) {
        auto *job = static_cast<ActiveCaptureJob *>(data);
        if (job->hasShmFormat && job->shm.ensure(job->ctx->shm, job->shmFormat, job->shmWidth, job->shmHeight, job->shmStride))
            hyprland_toplevel_export_frame_v1_copy(frame, job->shm.buffer, 1);
        else
            job->cancelFrame();
    },
};

const wl_output_listener kOutputListener = {
    [](void *, wl_output *, int32_t, int32_t, int32_t, int32_t, int32_t, const char *, const char *, int32_t) {},
    [](void *data, wl_output *, uint32_t flags, int32_t width, int32_t height, int32_t) {
        if ((flags & WL_OUTPUT_MODE_CURRENT) == 0)
            return;
        auto *out = static_cast<WaylandOutput *>(data);
        out->modeWidth = width;
        out->modeHeight = height;
    },
    [](void *data, wl_output *) {
        auto *out = static_cast<WaylandOutput *>(data);
        if (out->ctx)
            out->ctx->monitorsDirty = true;
    },
    [](void *, wl_output *, int32_t) {},
    [](void *data, wl_output *, const char *name) {
        auto *out = static_cast<WaylandOutput *>(data);
        out->connector = QString::fromUtf8(name);
    },
    [](void *data, wl_output *, const char *desc) {
        auto *out = static_cast<WaylandOutput *>(data);
        out->description = QString::fromUtf8(desc);
    },
};

const wl_registry_listener kRegistryListener = {
    [](void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t version) {
        auto *ctx = static_cast<WaylandContext *>(data);
        if (std::strcmp(interface, wl_shm_interface.name) == 0) {
            ctx->shm = static_cast<wl_shm *>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
        } else if (std::strcmp(interface, wl_output_interface.name) == 0) {
            auto *out = new WaylandOutput();
            out->ctx = ctx;
            out->name = name;
            out->output = static_cast<wl_output *>(
                wl_registry_bind(registry, name, &wl_output_interface, std::min(version, 4u)));
            wl_output_add_listener(out->output, &kOutputListener, out);
            ctx->outputs.append(out);
            attachXdgOutput(ctx, out);
            ctx->monitorsDirty = true;
        } else if (std::strcmp(interface, zxdg_output_manager_v1_interface.name) == 0) {
            ctx->xdgOutputMgr = static_cast<zxdg_output_manager_v1 *>(
                wl_registry_bind(registry, name, &zxdg_output_manager_v1_interface, std::min(version, 3u)));
            for (WaylandOutput *out : ctx->outputs)
                attachXdgOutput(ctx, out);
        } else if (std::strcmp(interface, zwlr_screencopy_manager_v1_interface.name) == 0) {
            ctx->screencopyVersion = std::min(version, 3u);
            ctx->screencopyMgr = static_cast<zwlr_screencopy_manager_v1 *>(
                wl_registry_bind(registry, name, &zwlr_screencopy_manager_v1_interface, ctx->screencopyVersion));
        } else if (std::strcmp(interface, zwlr_foreign_toplevel_manager_v1_interface.name) == 0) {
            ctx->toplevelMgr = static_cast<zwlr_foreign_toplevel_manager_v1 *>(
                wl_registry_bind(registry, name, &zwlr_foreign_toplevel_manager_v1_interface, std::min(version, 3u)));
            zwlr_foreign_toplevel_manager_v1_add_listener(ctx->toplevelMgr, &kToplevelMgrListener, ctx);
        } else if (std::strcmp(interface, hyprland_toplevel_export_manager_v1_interface.name) == 0 && version >= 2) {
            ctx->toplevelExportMgr = static_cast<hyprland_toplevel_export_manager_v1 *>(
                wl_registry_bind(registry, name, &hyprland_toplevel_export_manager_v1_interface, 2));
        }
    },
    [](void *data, wl_registry *, uint32_t name) {
        auto *ctx = static_cast<WaylandContext *>(data);
        for (int i = 0; i < ctx->outputs.size(); ++i) {
            if (ctx->outputs[i]->name == name) {
                WaylandOutput *out = ctx->outputs.takeAt(i);
                if (out->xdgOutput)
                    zxdg_output_v1_destroy(out->xdgOutput);
                if (out->output)
                    wl_output_destroy(out->output);
                delete out;
                ctx->monitorsDirty = true;
                break;
            }
        }
    },
};

WaylandOutput *matchOutput(const WaylandContext &ctx, const QString &deviceId, const QRect &region,
                           const QString &avoid) {
    if (ctx.outputs.isEmpty())
        return nullptr;

    if (!region.isEmpty()) {
        for (WaylandOutput *out : ctx.outputs) {
            const int lw = out->logicalW > 0 ? out->logicalW : out->modeWidth;
            const int lh = out->logicalH > 0 ? out->logicalH : out->modeHeight;
            const QRect outRect(out->logicalX, out->logicalY, lw, lh);
            if (outRect.intersects(region))
                return out;
        }
    }

    if (!deviceId.isEmpty() && deviceId != QLatin1String("auto_monitor")) {
        for (WaylandOutput *out : ctx.outputs) {
            if (out->connector == deviceId)
                return out;
        }
    }
    QStringList connectors;
    for (const WaylandOutput *out : ctx.outputs)
        connectors << out->connector;
    const QString wanted = chooseAutoMonitor(connectors, avoid);
    for (WaylandOutput *out : ctx.outputs) {
        if (out->connector == wanted)
            return out;
    }
    return ctx.outputs.first();
}

WaylandToplevel *matchToplevel(const WaylandContext &ctx, const QString &deviceId) {
    if (ctx.toplevels.isEmpty() || deviceId.isEmpty())
        return nullptr;

    const int sep = deviceId.indexOf(QStringLiteral("::"));
    const QString wantedApp = (sep >= 0) ? deviceId.left(sep) : deviceId;
    const QString wantedTitle = (sep >= 0) ? deviceId.mid(sep + 2) : QString();

    for (WaylandToplevel *t : ctx.toplevels) {
        if (t->appId == QLatin1String("omacast"))
            continue;
        if (t->appId == wantedApp && (wantedTitle.isEmpty() || t->title == wantedTitle))
            return t;
    }
    if (!wantedApp.isEmpty()) {
        for (WaylandToplevel *t : ctx.toplevels) {
            if (t->appId == QLatin1String("omacast"))
                continue;
            if (t->appId == wantedApp)
                return t;
        }
    }
    return nullptr;
}

QVariantList snapshotMonitors(const WaylandContext &ctx) {
    QVariantList list;
    for (const WaylandOutput *out : ctx.outputs) {
        const QString name = out->connector.isEmpty() ? QStringLiteral("Display %1").arg(out->name) : out->connector;
        const int w = out->logicalW > 0 ? out->logicalW : out->modeWidth;
        const int h = out->logicalH > 0 ? out->logicalH : out->modeHeight;
        list.append(QVariantMap{
            {"id", name},
            {"name", QStringLiteral("%1 (%2x%3)").arg(name).arg(w).arg(h)},
            {"x", out->logicalX},
            {"y", out->logicalY},
            {"width", w},
            {"height", h},
        });
    }
    return list;
}

QVariantList snapshotWindows(const WaylandContext &ctx) {
    QVariantList list;
    for (const WaylandToplevel *t : ctx.toplevels) {
        if (t->appId == QLatin1String("omacast"))
            continue;
        if (t->title.isEmpty() && t->appId.isEmpty())
            continue;
        const QString id = QStringLiteral("%1::%2").arg(t->appId, t->title);
        const QString label = t->appId.isEmpty()
                                  ? t->title
                                  : (t->title.isEmpty() ? t->appId : QStringLiteral("%1 — %2").arg(t->appId, t->title));
        list.append(QVariantMap{
            {"id", id},
            {"appId", t->appId},
            {"title", t->title},
            {"name", label},
        });
    }
    return list;
}

void destroyContext(WaylandContext &ctx) {
    for (WaylandToplevel *t : ctx.toplevels) {
        if (t->handle)
            zwlr_foreign_toplevel_handle_v1_destroy(t->handle);
        delete t;
    }
    ctx.toplevels.clear();

    for (WaylandOutput *out : ctx.outputs) {
        if (out->xdgOutput)
            zxdg_output_v1_destroy(out->xdgOutput);
        if (out->output)
            wl_output_destroy(out->output);
        delete out;
    }
    ctx.outputs.clear();

    if (ctx.toplevelExportMgr)
        hyprland_toplevel_export_manager_v1_destroy(ctx.toplevelExportMgr);
    if (ctx.toplevelMgr)
        zwlr_foreign_toplevel_manager_v1_destroy(ctx.toplevelMgr);
    if (ctx.screencopyMgr)
        zwlr_screencopy_manager_v1_destroy(ctx.screencopyMgr);
    if (ctx.xdgOutputMgr)
        zxdg_output_manager_v1_destroy(ctx.xdgOutputMgr);
    if (ctx.shm)
        wl_shm_destroy(ctx.shm);
    if (ctx.registry)
        wl_registry_destroy(ctx.registry);
    if (ctx.display)
        wl_display_disconnect(ctx.display);
}

} // namespace

QString chooseAutoMonitor(const QStringList &connectors, const QString &avoid) {
    for (const QString &c : connectors) {
        if (!c.isEmpty() && c != avoid)
            return c;
    }
    return connectors.isEmpty() ? QString() : connectors.first();
}

WaylandCaptureManager::WaylandCaptureManager(QObject *parent) : QObject(parent) {}

WaylandCaptureManager::~WaylandCaptureManager() {
    stop();
}

void WaylandCaptureManager::start() {
    if (m_running.load())
        return;

    m_wakeFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    m_running = true;
    m_workerThread = QThread::create([this]() { runWorker(); });
    m_workerThread->start();
}

void WaylandCaptureManager::stop() {
    if (!m_running.exchange(false))
        return;

    wakeWorker();
    if (m_workerThread) {
        m_workerThread->wait(3000);
        delete m_workerThread;
        m_workerThread = nullptr;
    }
    if (m_wakeFd >= 0) {
        ::close(m_wakeFd);
        m_wakeFd = -1;
    }
    if (m_fallbackCapture) {
        m_fallbackCapture->stop();
        m_fallbackCapture->deleteLater();
        m_fallbackCapture = nullptr;
    }
    if (m_fallbackSession) {
        m_fallbackSession->deleteLater();
        m_fallbackSession = nullptr;
    }
    if (m_fallbackSink) {
        m_fallbackSink->deleteLater();
        m_fallbackSink = nullptr;
    }
}

void WaylandCaptureManager::wakeWorker() {
    if (m_wakeFd >= 0) {
        const uint64_t one = 1;
        const ssize_t ignored = ::write(m_wakeFd, &one, sizeof(one));
        Q_UNUSED(ignored);
    }
}

void WaylandCaptureManager::setTargets(const QVector<CaptureTargetSpec> &targets) {
    {
        QMutexLocker locker(&m_stateMutex);
        m_targets = targets;
    }
    wakeWorker();
}

void WaylandCaptureManager::setAvoidOutput(const QString &connector) {
    {
        QMutexLocker locker(&m_stateMutex);
        if (m_avoidOutput == connector)
            return;
        m_avoidOutput = connector;
    }
    emit monitorsChanged();
    wakeWorker();
}

QString WaylandCaptureManager::autoMonitorId() const {
    QMutexLocker locker(&m_stateMutex);
    QStringList ids;
    for (const QVariant &m : m_monitors)
        ids << m.toMap().value("id").toString();
    return chooseAutoMonitor(ids, m_avoidOutput);
}

void WaylandCaptureManager::setRecording(bool recording) {
    m_recording.store(recording);
    wakeWorker();
}

void WaylandCaptureManager::setPreviewPaused(bool paused) {
    m_previewPaused.store(paused);
    wakeWorker();
}

QVariantList WaylandCaptureManager::monitors() const {
    QMutexLocker locker(&m_stateMutex);
    return m_monitors;
}

QVariantList WaylandCaptureManager::windows() const {
    QMutexLocker locker(&m_stateMutex);
    return m_windows;
}

void WaylandCaptureManager::probeOnceSync(int timeoutMs) {
    wl_display *display = wl_display_connect(nullptr);
    if (!display)
        return;
    WaylandContext ctx;
    ctx.display = display;
    ctx.registry = wl_display_get_registry(display);
    wl_registry_add_listener(ctx.registry, &kRegistryListener, &ctx);
    wl_display_roundtrip(display);
    wl_display_roundtrip(display);

    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()
           < timeoutMs) {
        if (wl_display_dispatch_pending(display) <= 0)
            break;
    }

    m_nativeAvailable = (ctx.screencopyMgr != nullptr);
    {
        QMutexLocker locker(&m_stateMutex);
        m_monitors = snapshotMonitors(ctx);
        m_windows = snapshotWindows(ctx);
    }
    destroyContext(ctx);
}

void WaylandCaptureManager::setupFallbackScreenCapture() {
    if (m_fallbackCapture)
        return;
    m_fallbackSession = new QMediaCaptureSession(this);
    m_fallbackSink = new QVideoSink(this);
    m_fallbackCapture = new QScreenCapture(this);
    m_fallbackCapture->setScreen(QGuiApplication::primaryScreen());
    connect(m_fallbackSink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &frame) {
        QImage img = frame.toImage();
        if (img.isNull())
            return;
        if (img.format() != QImage::Format_ARGB32)
            img = img.convertToFormat(QImage::Format_ARGB32);

        QVector<CaptureTargetSpec> targets;
        {
            QMutexLocker locker(&m_stateMutex);
            targets = m_targets;
        }
        for (const auto &t : targets) {
            if (t.sourceType == SceneModel::ScreenCapture)
                emit frameCaptured(t.sourceId, img);
        }
    });
    m_fallbackSession->setScreenCapture(m_fallbackCapture);
    m_fallbackSession->setVideoSink(m_fallbackSink);
    m_fallbackCapture->start();
}

void WaylandCaptureManager::pickRegion(int sourceIndex) {
    if (m_regionPicker) {
        m_regionPicker->kill();
        m_regionPicker->deleteLater();
        m_regionPicker = nullptr;
    }

    QString program = QStandardPaths::findExecutable(QStringLiteral("omarchy-capture-region"));
    QStringList args;
    if (!program.isEmpty()) {
        args << QStringLiteral("smart");
    } else {
        program = QStandardPaths::findExecutable(QStringLiteral("slurp"));
        if (program.isEmpty()) {
            emit errorOccurred(tr("Install slurp or omarchy-capture-region to pick a screen region."));
            return;
        }
        args << QStringLiteral("-f") << QStringLiteral("%x,%y %wx%h");
    }

    m_regionPicker = new QProcess(this);
    connect(m_regionPicker, &QProcess::finished, this, [this, sourceIndex](int code, QProcess::ExitStatus status) {
        const QByteArray out = m_regionPicker ? m_regionPicker->readAllStandardOutput().trimmed() : QByteArray();
        if (m_regionPicker) {
            m_regionPicker->deleteLater();
            m_regionPicker = nullptr;
        }
        if (code != 0 || status != QProcess::NormalExit || out.isEmpty())
            return;

        static const QRegularExpression re(QStringLiteral("^(-?[0-9]+),(-?[0-9]+)\\s+([0-9]+)x([0-9]+)$"));
        const auto match = re.match(QString::fromUtf8(out));
        if (!match.hasMatch())
            return;

        const QRect region(match.captured(1).toInt(), match.captured(2).toInt(), match.captured(3).toInt(),
                           match.captured(4).toInt());
        QString monName;
        const QVariantList mons = monitors();
        for (const QVariant &v : mons) {
            const QVariantMap m = v.toMap();
            const QRect mr(m.value("x").toInt(), m.value("y").toInt(), m.value("width").toInt(), m.value("height").toInt());
            if (mr.intersects(region)) {
                monName = m.value("id").toString();
                break;
            }
        }
        emit regionPicked(sourceIndex, monName, region);
    });
    m_regionPicker->start(program, args);
}

void WaylandCaptureManager::runWorker() {
    WaylandContext ctx;
    ctx.manager = this;
    ctx.display = wl_display_connect(nullptr);
    if (!ctx.display) {
        m_nativeAvailable = false;
        QMetaObject::invokeMethod(this, &WaylandCaptureManager::setupFallbackScreenCapture, Qt::QueuedConnection);
        return;
    }

    ctx.registry = wl_display_get_registry(ctx.display);
    wl_registry_add_listener(ctx.registry, &kRegistryListener, &ctx);
    wl_display_roundtrip(ctx.display);
    wl_display_roundtrip(ctx.display);

    const bool hasNative = (ctx.screencopyMgr != nullptr && ctx.shm != nullptr);
    m_nativeAvailable = hasNative;

    auto syncLists = [&]() {
        if (ctx.monitorsDirty) {
            ctx.monitorsDirty = false;
            QVariantList mons = snapshotMonitors(ctx);
            {
                QMutexLocker locker(&m_stateMutex);
                m_monitors = mons;
            }
            QMetaObject::invokeMethod(this, [this]() { emit monitorsChanged(); }, Qt::QueuedConnection);
        }
        if (ctx.windowsDirty) {
            ctx.windowsDirty = false;
            QVariantList wins = snapshotWindows(ctx);
            {
                QMutexLocker locker(&m_stateMutex);
                m_windows = wins;
            }
            QMetaObject::invokeMethod(this, [this]() { emit windowsChanged(); }, Qt::QueuedConnection);
        }
    };
    syncLists();

    if (!hasNative) {
        QMetaObject::invokeMethod(this, &WaylandCaptureManager::setupFallbackScreenCapture, Qt::QueuedConnection);
    }

    QHash<QString, std::shared_ptr<ActiveCaptureJob>> jobs;
    auto lastCapture = std::chrono::steady_clock::now() - std::chrono::milliseconds(100);

    while (m_running.load()) {
        const bool active = hasNative && (m_recording.load() || !m_previewPaused.load());
        const int intervalMs = m_recording.load() ? 16 : 33;

        if (active) {
            const auto now = std::chrono::steady_clock::now();
            const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastCapture).count();
            if (elapsedMs >= intervalMs) {
                lastCapture = now;
                QVector<CaptureTargetSpec> targets;
                QString avoidOutput;
                {
                    QMutexLocker locker(&m_stateMutex);
                    targets = m_targets;
                    avoidOutput = m_avoidOutput;
                }

                QSet<QString> aliveIds;
                for (const CaptureTargetSpec &t : targets) {
                    aliveIds.insert(t.sourceId);
                    auto &job = jobs[t.sourceId];
                    if (!job) {
                        job = std::make_shared<ActiveCaptureJob>();
                        job->ctx = &ctx;
                        job->sourceId = t.sourceId;
                        job->deliver = [this](const QString &id, const QImage &img) {
                            QMetaObject::invokeMethod(
                                this, [this, id, img]() { emit frameCaptured(id, img); }, Qt::QueuedConnection);
                        };
                    }
                    if (job->inFlight)
                        continue;

                    job->hasShmFormat = false;
                    job->yInvert = false;

                    if (t.sourceType == SceneModel::ScreenCapture && ctx.screencopyMgr) {
                        WaylandOutput *out = matchOutput(ctx, t.deviceId, t.regionRect, avoidOutput);
                        if (!out || !out->output)
                            continue;
                        job->isWindow = false;
                        if (!t.regionRect.isEmpty()) {
                            const int rx = t.regionRect.x() - out->logicalX;
                            const int ry = t.regionRect.y() - out->logicalY;
                            job->screenFrame = zwlr_screencopy_manager_v1_capture_output_region(
                                ctx.screencopyMgr, 1, out->output, rx, ry, t.regionRect.width(), t.regionRect.height());
                        } else {
                            job->screenFrame =
                                zwlr_screencopy_manager_v1_capture_output(ctx.screencopyMgr, 1, out->output);
                        }
                        if (job->screenFrame) {
                            job->inFlight = true;
                            zwlr_screencopy_frame_v1_add_listener(job->screenFrame, &kScreenFrameListener, job.get());
                        }
                    } else if (t.sourceType == SceneModel::WindowCapture && ctx.toplevelExportMgr) {
                        WaylandToplevel *win = matchToplevel(ctx, t.deviceId);
                        if (!win || !win->handle)
                            continue;
                        job->isWindow = true;
                        job->windowFrame = hyprland_toplevel_export_manager_v1_capture_toplevel_with_wlr_toplevel_handle(
                            ctx.toplevelExportMgr, 1, win->handle);
                        if (job->windowFrame) {
                            job->inFlight = true;
                            hyprland_toplevel_export_frame_v1_add_listener(job->windowFrame, &kWindowFrameListener,
                                                                           job.get());
                        }
                    }
                }

                for (auto it = jobs.begin(); it != jobs.end();) {
                    if (!aliveIds.contains(it.key()))
                        it = jobs.erase(it);
                    else
                        ++it;
                }
            }
        }

        while (wl_display_prepare_read(ctx.display) != 0)
            wl_display_dispatch_pending(ctx.display);
        wl_display_flush(ctx.display);

        struct pollfd fds[2]{};
        fds[0].fd = wl_display_get_fd(ctx.display);
        fds[0].events = POLLIN;
        fds[1].fd = m_wakeFd;
        fds[1].events = POLLIN;

        const int waitMs = active ? intervalMs : 250;
        const int rc = poll(fds, m_wakeFd >= 0 ? 2 : 1, waitMs);
        if (rc > 0 && (fds[0].revents & POLLIN)) {
            wl_display_read_events(ctx.display);
            wl_display_dispatch_pending(ctx.display);
        } else {
            wl_display_cancel_read(ctx.display);
        }

        if (rc > 0 && m_wakeFd >= 0 && (fds[1].revents & POLLIN)) {
            uint64_t dummy = 0;
            const ssize_t ignored = ::read(m_wakeFd, &dummy, sizeof(dummy));
            Q_UNUSED(ignored);
        }

        syncLists();
        if (wl_display_get_error(ctx.display) != 0)
            break;
    }

    jobs.clear();
    destroyContext(ctx);
}
