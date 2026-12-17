#include "compositor.h"

#include "audiomixer.h"
#include "devices.h"
#include "waylandcapture.h"

#include <QAudioBuffer>
#include <QAudioBufferOutput>
#include <QCamera>
#include <QCameraDevice>
#include <QCameraFormat>
#include <QFileInfo>
#include <QFont>
#include <QFontMetricsF>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QMediaPlayer>
#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>
#include <QUrl>
#include <QVideoFrame>
#include <QVideoSink>
#include <algorithm>
#include <cmath>

namespace {

QCameraFormat pickBestCameraFormat(const QCameraDevice &dev) {
    const QList<QCameraFormat> formats = dev.videoFormats();
    if (formats.isEmpty())
        return {};

    auto score = [](const QCameraFormat &f) -> double {
        double s = 0.0;
        const auto pf = f.pixelFormat();
        if (pf == QVideoFrameFormat::Format_Jpeg)
            s += 1000.0;
        else if (pf == QVideoFrameFormat::Format_NV12 || pf == QVideoFrameFormat::Format_YUV420P)
            s += 700.0;
        else if (pf == QVideoFrameFormat::Format_YUYV)
            s += 300.0;

        const double fps = f.maxFrameRate();
        if (fps >= 29.0)
            s += 500.0;
        else if (fps >= 24.0)
            s += 250.0;
        else
            s -= 500.0;

        const QSize res = f.resolution();
        if (res.width() == 1280 && res.height() == 720)
            s += 300.0;
        else if (res.width() == 1920 && res.height() == 1080 && pf == QVideoFrameFormat::Format_Jpeg)
            s += 260.0;
        else if (res.width() == 640 && res.height() == 480)
            s += 100.0;
        return s + std::min(fps, 30.0);
    };

    QCameraFormat best = formats.first();
    double bestScore = score(best);
    for (const QCameraFormat &f : formats) {
        const double sc = score(f);
        if (sc > bestScore) {
            bestScore = sc;
            best = f;
        }
    }
    return best;
}

    constexpr double kPi = 3.14159265358979323846;

    QPainterPath buildMaskPath(const QRectF &rect, const QString &maskShape) {
        QPainterPath path;
        if (maskShape == QLatin1String("squircle")) {
            // Superellipse |x/a|^n + |y/b|^n = 1 (n = 4.2) for continuous broadcast curvature.
            const double cx = rect.center().x();
            const double cy = rect.center().y();
            const double rx = rect.width() * 0.5;
            const double ry = rect.height() * 0.5;
            constexpr int kSteps = 96;
            constexpr double kExp = 2.0 / 4.2;
            for (int i = 0; i <= kSteps; ++i) {
                const double t = (2.0 * kPi * i) / kSteps;
                const double ct = std::cos(t);
                const double st = std::sin(t);
                const double x = cx + rx * std::copysign(std::pow(std::abs(ct), kExp), ct);
                const double y = cy + ry * std::copysign(std::pow(std::abs(st), kExp), st);
                if (i == 0)
                    path.moveTo(x, y);
                else
                    path.lineTo(x, y);
            }
            path.closeSubpath();
        } else if (maskShape == QLatin1String("bevel")) {
            const double c = std::min(rect.width(), rect.height()) * 0.14;
            path.moveTo(rect.left() + c, rect.top());
            path.lineTo(rect.right() - c, rect.top());
            path.lineTo(rect.right(), rect.top() + c);
            path.lineTo(rect.right(), rect.bottom() - c);
            path.lineTo(rect.right() - c, rect.bottom());
            path.lineTo(rect.left() + c, rect.bottom());
            path.lineTo(rect.left(), rect.bottom() - c);
            path.lineTo(rect.left(), rect.top() + c);
            path.closeSubpath();
        } else if (maskShape == QLatin1String("rounded")) {
            const double r = std::min(rect.width(), rect.height()) * 0.16;
            path.addRoundedRect(rect, r, r);
        } else if (maskShape == QLatin1String("circle")) {
            const double d = std::min(rect.width(), rect.height());
            const QRectF sq(rect.center().x() - d * 0.5, rect.center().y() - d * 0.5, d, d);
            path.addEllipse(sq);
        } else if (maskShape == QLatin1String("hexagon")) {
            const double cx = rect.center().x();
            const double cy = rect.center().y();
            const double rx = rect.width() * 0.5;
            const double ry = rect.height() * 0.5;
            for (int i = 0; i < 6; ++i) {
                const double a = (kPi / 3.0) * i - (kPi / 6.0);
                const QPointF pt(cx + rx * std::cos(a), cy + ry * std::sin(a));
                if (i == 0)
                    path.moveTo(pt);
                else
                    path.lineTo(pt);
            }
            path.closeSubpath();
        }
        return path;
    }

} // namespace

Compositor::Compositor(SceneModel *scene, DeviceManager *devices, WaylandCaptureManager *wayland,
                       AudioMixer *mixer, QObject *parent)
    : QObject(parent), m_scene(scene), m_devices(devices), m_wayland(wayland), m_mixer(mixer) {
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(33);
    connect(&m_timer, &QTimer::timeout, this, &Compositor::tick);

    connect(m_scene, &SceneModel::sceneChanged, this, &Compositor::syncSources);
    connect(m_scene, &SceneModel::settingsChanged, this, [this]() {
        const int fps = m_recording ? m_scene->fps() : 30;
        m_timer.setInterval(fps >= 60 ? 16 : 33);
    });
    if (m_devices)
        connect(m_devices, &DeviceManager::devicesChanged, this, &Compositor::syncSources);
    if (m_wayland) {
        connect(m_wayland, &WaylandCaptureManager::frameCaptured, this,
                [this](const QString &sourceId, const QImage &image) { m_frames.insert(sourceId, image); });
    }
}

Compositor::~Compositor() {
    stopLive();
}

void Compositor::startLive() {
    if (m_live)
        return;
    m_live = true;
    syncSources();
    m_timer.start();
}

void Compositor::stopLive() {
    m_live = false;
    m_timer.stop();
    for (auto &cam : m_cameras) {
        if (cam->camera)
            cam->camera->stop();
    }
    m_cameras.clear();
    m_cameraSourceDevice.clear();
    for (auto &m : m_media) {
        if (m->player)
            m->player->stop();
    }
    m_media.clear();
}

void Compositor::setRecording(bool recording) {
    m_recording = recording;
    const int fps = (m_recording && m_scene) ? m_scene->fps() : 30;
    m_timer.setInterval(fps >= 60 ? 16 : 33);
    if (m_wayland)
        m_wayland->setRecording(recording);
    if (m_live && !m_timer.isActive())
        m_timer.start();
}

void Compositor::setPreviewPaused(bool paused) {
    m_previewPaused = paused;
    if (m_wayland)
        m_wayland->setPreviewPaused(paused);
}

void Compositor::setSyntheticPreview(bool synthetic) {
    m_syntheticPreview = synthetic;
    renderNow();
}

void Compositor::setAccentColor(const QColor &accent) {
    if (accent.isValid() && accent != m_accent) {
        m_accent = accent;
        if (!m_live || m_syntheticPreview)
            renderNow();
    }
}

void Compositor::restartMedia(const QString &sourceId) {
    if (auto it = m_media.find(sourceId); it != m_media.end() && it.value()->player) {
        it.value()->player->setPosition(0);
        it.value()->player->play();
    }
}

void Compositor::syncSources() {
    if (!m_scene)
        return;

    if (!m_live) {
        if (m_syntheticPreview)
            renderNow();
        return;
    }

    QVector<CaptureTargetSpec> waylandTargets;
    QHash<QString, QCameraDevice> wantedCameraDevices;
    QHash<QString, QString> cameraSourceDevice;
    QSet<QString> wantedMedia;

    const QList<QCameraDevice> availableCameras = QMediaDevices::videoInputs();

    for (const SourceItem &s : m_scene->sources()) {
        if (!s.visible)
            continue;

        if (s.type == SourceItem::Type::ScreenCapture || s.type == SourceItem::Type::WindowCapture) {
            waylandTargets.append({s.id, static_cast<int>(s.type), s.deviceId, s.regionRect});
        } else if (s.type == SourceItem::Type::CameraCapture) {
            const QString resolvedCam = m_devices ? m_devices->resolveCameraId(s.deviceId) : QString();
            QCameraDevice chosen;
            for (const QCameraDevice &dev : availableCameras) {
                if (QString::fromUtf8(dev.id()) == resolvedCam) {
                    chosen = dev;
                    break;
                }
            }
            if (chosen.isNull() && !availableCameras.isEmpty())
                chosen = QMediaDevices::defaultVideoInput();

            if (!chosen.isNull()) {
                const QString camKey = QString::fromUtf8(chosen.id());
                cameraSourceDevice.insert(s.id, camKey);
                wantedCameraDevices.insert(camKey, chosen);
            }
        } else if (s.type == SourceItem::Type::MediaClip && !s.filePath.isEmpty()) {
            wantedMedia.insert(s.id);
            auto &slot = m_media[s.id];
            const bool needRecreate = !slot || slot->filePath != s.filePath;
            if (needRecreate) {
                if (slot && slot->player)
                    slot->player->stop();
                slot = std::make_shared<MediaSlot>();
                slot->filePath = s.filePath;
                slot->player = std::make_unique<QMediaPlayer>();
                slot->sink = std::make_unique<QVideoSink>();
                slot->audioOut = std::make_unique<QAudioBufferOutput>();
                slot->player->setVideoSink(slot->sink.get());
                slot->player->setAudioBufferOutput(slot->audioOut.get());
                slot->player->setSource(QUrl::fromLocalFile(s.filePath));

                const QString sid = s.id;
                connect(slot->sink.get(), &QVideoSink::videoFrameChanged, this,
                        [this, sid](const QVideoFrame &frame) {
                            QImage img = frame.toImage();
                            if (!img.isNull()) {
                                if (img.format() != QImage::Format_ARGB32)
                                    img = img.convertToFormat(QImage::Format_ARGB32);
                                m_frames.insert(sid, img);
                            }
                        });
                connect(slot->audioOut.get(), &QAudioBufferOutput::audioBufferReceived, this,
                        [this, sid](const QAudioBuffer &buf) {
                            if (m_mixer)
                                m_mixer->pushMediaAudio(sid, buf);
                        });
            }
            if (slot && slot->player) {
                slot->player->setLoops(s.loopMedia ? QMediaPlayer::Infinite : QMediaPlayer::Once);
                if (s.mediaPlaying && slot->player->playbackState() != QMediaPlayer::PlayingState)
                    slot->player->play();
                else if (!s.mediaPlaying && slot->player->playbackState() == QMediaPlayer::PlayingState)
                    slot->player->pause();
            }
        }
    }

    // Release cameras no longer needed (or in an error state) before opening any new camera devices.
    for (auto it = m_cameras.begin(); it != m_cameras.end();) {
        const bool keep = wantedCameraDevices.contains(it.key()) && it.value()->camera &&
                          it.value()->camera->error() == QCamera::NoError;
        if (!keep) {
            if (it.value()->camera)
                it.value()->camera->stop();
            it = m_cameras.erase(it);
        } else {
            ++it;
        }
    }

    for (auto it = wantedCameraDevices.cbegin(); it != wantedCameraDevices.cend(); ++it) {
        const QString &camKey = it.key();
        if (m_cameras.contains(camKey))
            continue;
        const QCameraDevice &chosen = it.value();
        auto slot = std::make_shared<CameraSlot>();
        slot->deviceId = camKey;
        slot->session = std::make_unique<QMediaCaptureSession>();
        slot->sink = std::make_unique<QVideoSink>();
        slot->camera = std::make_unique<QCamera>(chosen);
        const QCameraFormat fmt = pickBestCameraFormat(chosen);
        if (!fmt.isNull())
            slot->camera->setCameraFormat(fmt);
        slot->session->setCamera(slot->camera.get());
        slot->session->setVideoSink(slot->sink.get());
        connect(slot->sink.get(), &QVideoSink::videoFrameChanged, this,
                [this, camKey](const QVideoFrame &frame) {
                    auto camIt = m_cameras.find(camKey);
                    if (camIt == m_cameras.end())
                        return;
                    auto &cam = camIt.value();
                    const qint64 minIntervalMs = (m_recording && m_scene && m_scene->fps() >= 60) ? 14 : 25;
                    if (cam->lastFrameAt.isValid() && !cam->latestFrame.isNull() &&
                        cam->lastFrameAt.elapsed() < minIntervalMs) {
                        return;
                    }
                    QImage img = frame.toImage();
                    if (!img.isNull()) {
                        if (img.format() != QImage::Format_ARGB32)
                            img = img.convertToFormat(QImage::Format_ARGB32);
                        cam->latestFrame = img;
                        cam->lastFrameAt.restart();
                    }
                });
        connect(slot->camera.get(), &QCamera::errorOccurred, this,
                [this](QCamera::Error, const QString &err) { emit captureError(err); });
        slot->lastFrameAt.start();
        m_cameras.insert(camKey, slot);
        slot->camera->start();
    }
    m_cameraSourceDevice = std::move(cameraSourceDevice);

    for (auto it = m_media.begin(); it != m_media.end();) {
        if (!wantedMedia.contains(it.key())) {
            if (it.value()->player)
                it.value()->player->stop();
            m_frames.remove(it.key());
            it = m_media.erase(it);
        } else {
            ++it;
        }
    }

    if (m_wayland)
        m_wayland->setTargets(waylandTargets);
}

QSize Compositor::sourceFrameSize(const QString &sourceId) {
    const SourceItem *src = m_scene ? m_scene->sourceById(sourceId) : nullptr;
    if (!src)
        return {};
    if (src->type == SourceItem::Type::ImageOverlay)
        return loadOverlayImage(src->filePath).size();
    if (src->type == SourceItem::Type::CameraCapture) {
        const auto slot = m_cameras.value(m_cameraSourceDevice.value(sourceId));
        return slot ? slot->latestFrame.size() : QSize();
    }
    return m_frames.value(sourceId).size();
}

QImage Compositor::loadOverlayImage(const QString &filePath) {
    if (filePath.isEmpty())
        return {};
    const QFileInfo fi(filePath);
    if (!fi.exists())
        return {};

    const auto it = m_imageCache.constFind(filePath);
    if (it != m_imageCache.constEnd() && it->modified == fi.lastModified())
        return it->image;

    QImage img;
    if (fi.suffix().compare(QLatin1String("svg"), Qt::CaseInsensitive) == 0) {
        QSvgRenderer svg(filePath);
        if (svg.isValid()) {
            QSize sz = svg.defaultSize();
            if (sz.isEmpty())
                sz = QSize(640, 360);
            if (sz.width() < 256)
                sz.scale(640, 360, Qt::KeepAspectRatio);
            img = QImage(sz, QImage::Format_ARGB32);
            img.fill(Qt::transparent);
            QPainter p(&img);
            svg.render(&p);
        }
    } else {
        img = QImage(filePath);
        if (!img.isNull() && img.format() != QImage::Format_ARGB32)
            img = img.convertToFormat(QImage::Format_ARGB32);
    }

    if (!img.isNull())
        m_imageCache.insert(filePath, {filePath, fi.lastModified(), img});
    return img;
}

void Compositor::drawTextOverlay(QPainter &painter, const QRectF &dest, const SourceItem &src, const QColor &accent) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    const qreal scale = dest.height() / 130.0;
    const qreal rad = std::clamp(8.0 * scale, 0.0, 18.0);

    QPainterPath box;
    box.addRoundedRect(dest, rad, rad);
    painter.fillPath(box, src.bgColor);

    const qreal barW = std::max(5.0, 7.0 * scale);
    QPainterPath bar;
    bar.addRoundedRect(QRectF(dest.left() + 8.0 * scale, dest.top() + 12.0 * scale, barW, dest.height() - 24.0 * scale),
                       barW / 2.0, barW / 2.0);
    painter.fillPath(bar, accent);

    const qreal textLeft = dest.left() + 26.0 * scale;
    const qreal textWidth = std::max(20.0, dest.width() - 40.0 * scale);

    QFont titleFont;
    titleFont.setPixelSize(std::max(12, qRound(src.fontSize * (dest.width() / 680.0))));
    titleFont.setBold(true);
    painter.setFont(titleFont);
    painter.setPen(src.textColor);

    const bool hasSub = !src.subtitle.trimmed().isEmpty();
    const QRectF titleRect(textLeft, dest.top() + (hasSub ? dest.height() * 0.14 : dest.height() * 0.22),
                           textWidth, hasSub ? dest.height() * 0.44 : dest.height() * 0.56);
    painter.drawText(titleRect, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, src.text);

    if (hasSub) {
        QFont subFont;
        subFont.setPixelSize(std::max(10, qRound(titleFont.pixelSize() * 0.58)));
        painter.setFont(subFont);
        QColor subColor = src.textColor;
        subColor.setAlphaF(0.78);
        painter.setPen(subColor);
        const QRectF subRect(textLeft, dest.top() + dest.height() * 0.56, textWidth, dest.height() * 0.30);
        painter.drawText(subRect, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, src.subtitle);
    }
    painter.restore();
}

QImage Compositor::syntheticScreenImage(int w, int h) const {
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(QColor(QStringLiteral("#13151d")));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Subtle desk presentation / code lecture slide mockup (completely generic).
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(QStringLiteral("#1a1d28")));
    p.drawRoundedRect(QRectF(w * 0.04, h * 0.06, w * 0.52, h * 0.88), 14, 14);
    p.drawRoundedRect(QRectF(w * 0.58, h * 0.06, w * 0.38, h * 0.88), 14, 14);

    // Window dots + title bar on left slide
    p.setBrush(QColor(QStringLiteral("#262b3a")));
    p.drawRoundedRect(QRectF(w * 0.06, h * 0.10, w * 0.22, h * 0.04), 6, 6);
    p.setBrush(m_accent);
    p.drawRoundedRect(QRectF(w * 0.06, h * 0.19, w * 0.44, h * 0.06), 6, 6);

    for (int i = 0; i < 6; ++i) {
        p.setBrush(i % 2 == 0 ? QColor(QStringLiteral("#31374a")) : QColor(QStringLiteral("#252a38")));
        const qreal lineW = w * (0.28 + 0.14 * ((i * 3) % 3) / 2.0);
        p.drawRoundedRect(QRectF(w * 0.06, h * (0.31 + i * 0.085), lineW, h * 0.032), 5, 5);
    }

    // Right pane lecture bullets
    p.setBrush(QColor(QStringLiteral("#2c3245")));
    p.drawRoundedRect(QRectF(w * 0.61, h * 0.12, w * 0.26, h * 0.045), 6, 6);
    p.drawRoundedRect(QRectF(w * 0.61, h * 0.22, w * 0.32, h * 0.22), 10, 10);
    p.drawRoundedRect(QRectF(w * 0.61, h * 0.48, w * 0.30, h * 0.03), 5, 5);
    p.drawRoundedRect(QRectF(w * 0.61, h * 0.54, w * 0.24, h * 0.03), 5, 5);
    return img;
}

QImage Compositor::syntheticWebcamImage(int w, int h) const {
    QImage img(w, h, QImage::Format_ARGB32);
    QLinearGradient bg(0, 0, 0, h);
    bg.setColorAt(0.0, QColor(QStringLiteral("#242938")));
    bg.setColorAt(1.0, QColor(QStringLiteral("#161923")));
    QPainter p(&img);
    p.fillRect(0, 0, w, h, bg);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Subtle studio shelf backdrop + presenter silhouette
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(QStringLiteral("#2e3447")));
    p.drawRoundedRect(QRectF(w * 0.08, h * 0.14, w * 0.22, h * 0.62), 6, 6);
    p.drawRoundedRect(QRectF(w * 0.72, h * 0.18, w * 0.20, h * 0.58), 6, 6);

    p.setBrush(QColor(QStringLiteral("#4a536e")));
    p.drawEllipse(QPointF(w * 0.50, h * 0.38), w * 0.13, w * 0.13);
    QPainterPath torso;
    torso.addRoundedRect(QRectF(w * 0.28, h * 0.56, w * 0.44, h * 0.48), w * 0.16, w * 0.16);
    p.fillPath(torso, m_accent.darker(135));
    return img;
}

QImage Compositor::renderNow() {
    if (!m_scene)
        return {};

    const int cw = m_scene->canvasWidth();
    const int ch = m_scene->canvasHeight();
    const qreal sx = static_cast<qreal>(cw) / 1920.0;
    const qreal sy = static_cast<qreal>(ch) / 1080.0;

    QImage canvas(cw, ch, QImage::Format_ARGB32);
    canvas.fill(QColor(QStringLiteral("#0b0c10")));

    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QVector<SourceItem> &sources = m_scene->sources();
    for (int i = sources.size() - 1; i >= 0; --i) {
        const SourceItem &src = sources.at(i);
        if (!src.visible || !src.hasVisual())
            continue;

        const QRectF dest(src.x * sx, src.y * sy, src.width * sx, src.height * sy);
        if (dest.width() <= 0.0 || dest.height() <= 0.0)
            continue;

        painter.save();
        painter.setOpacity(std::clamp(src.opacity, 0.0, 1.0));

        if (src.type == SourceItem::Type::TextOverlay) {
            drawTextOverlay(painter, dest, src, m_accent);
            painter.restore();
            continue;
        }

        QImage frame;
        if (src.type == SourceItem::Type::ImageOverlay) {
            frame = loadOverlayImage(src.filePath);
        } else {
            if (src.type == SourceItem::Type::CameraCapture) {
                const auto slot = m_cameras.value(m_cameraSourceDevice.value(src.id));
                if (slot)
                    frame = slot->latestFrame;
            } else {
                frame = m_frames.value(src.id);
            }
            if (frame.isNull() && m_syntheticPreview) {
                if (src.type == SourceItem::Type::ScreenCapture || src.type == SourceItem::Type::WindowCapture)
                    frame = syntheticScreenImage(std::max(320, qRound(dest.width())), std::max(180, qRound(dest.height())));
                else if (src.type == SourceItem::Type::CameraCapture)
                    frame = syntheticWebcamImage(std::max(160, qRound(dest.width())), std::max(120, qRound(dest.height())));
            }
        }

        const QPainterPath maskPath = buildMaskPath(dest, src.maskShape);
        const bool hasMask = !maskPath.isEmpty();
        if (hasMask)
            painter.setClipPath(maskPath);

        if (!frame.isNull()) {
            const int cl = std::min(src.cropLeft, std::max(0, frame.width() - 4));
            const int ct = std::min(src.cropTop, std::max(0, frame.height() - 4));
            const int cr = std::min(src.cropRight, std::max(0, frame.width() - cl - 2));
            const int cb = std::min(src.cropBottom, std::max(0, frame.height() - ct - 2));
            const QRect srcRect(cl, ct, std::max(2, frame.width() - cl - cr), std::max(2, frame.height() - ct - cb));
            painter.drawImage(dest, frame, srcRect);
        } else {
            painter.fillRect(dest, QColor(24, 26, 34, 210));
            painter.setPen(QColor(180, 185, 200));
            painter.drawText(dest, Qt::AlignCenter, src.name);
        }

        if (hasMask) {
            painter.setClipping(false);
            QColor rim = m_accent;
            rim.setAlpha(200);
            painter.setPen(QPen(rim, std::max(1.5, 2.5 * sx), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.setBrush(Qt::NoBrush);
            painter.drawPath(maskPath);
        }
        painter.restore();
    }

    m_latestFrame = canvas;
    emit frameReady(m_latestFrame);
    return m_latestFrame;
}

void Compositor::tick() {
    if (m_live) {
        // Watchdog: restart any camera whose V4L2 stream silently stalled (>4s without a frame).
        for (auto it = m_cameras.begin(); it != m_cameras.end(); ++it) {
            auto &cam = it.value();
            if (!cam || !cam->camera || !cam->lastFrameAt.isValid())
                continue;
            if (cam->lastFrameAt.elapsed() > 4000 &&
                (!cam->lastRestartAt.isValid() || cam->lastRestartAt.elapsed() > 6000)) {
                cam->lastRestartAt.restart();
                cam->lastFrameAt.restart();
                cam->camera->stop();
                cam->camera->start();
            }
        }
    }
    if (!m_recording && m_previewPaused)
        return;
    renderNow();
}
