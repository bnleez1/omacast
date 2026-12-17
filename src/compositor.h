#pragma once

#include <QColor>
#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QTimer>
#include <memory>

#include "scenemodel.h"

class AudioMixer;
class DeviceManager;
class QAudioBufferOutput;
class QCamera;
class QMediaCaptureSession;
class QMediaPlayer;
class QVideoSink;
class WaylandCaptureManager;

// Composites all visible scene sources into a unified ARGB32 (BGRA) studio frame.
class Compositor : public QObject {
    Q_OBJECT

public:
    explicit Compositor(SceneModel *scene, DeviceManager *devices, WaylandCaptureManager *wayland,
                        AudioMixer *mixer, QObject *parent = nullptr);
    ~Compositor() override;

    void startLive();
    void stopLive();
    void setRecording(bool recording);
    void setPreviewPaused(bool paused);
    void setSyntheticPreview(bool synthetic);
    void setAccentColor(const QColor &accent);
    void restartMedia(const QString &sourceId);

    QImage renderNow();
    // Pixel size of the source's latest frame (before crop); empty when none has arrived yet.
    QSize sourceFrameSize(const QString &sourceId);
    QImage latestFrame() const { return m_latestFrame; }

    static void drawTextOverlay(QPainter &painter, const QRectF &dest, const SourceItem &src, const QColor &accent);

signals:
    void frameReady(const QImage &frame);
    void captureError(const QString &message);

private slots:
    void syncSources();
    void tick();

private:
    struct CameraSlot {
        QString deviceId;
        QImage latestFrame;
        QElapsedTimer lastFrameAt;
        QElapsedTimer lastRestartAt;
        std::unique_ptr<QMediaCaptureSession> session;
        std::unique_ptr<QCamera> camera;
        std::unique_ptr<QVideoSink> sink;
    };

    struct MediaSlot {
        QString filePath;
        bool playing = true;
        bool loop = true;
        std::unique_ptr<QMediaPlayer> player;
        std::unique_ptr<QVideoSink> sink;
        std::unique_ptr<QAudioBufferOutput> audioOut;
    };

    struct CachedImage {
        QString filePath;
        QDateTime modified;
        QImage image;
    };

    QImage loadOverlayImage(const QString &filePath);
    QImage syntheticScreenImage(int w, int h) const;
    QImage syntheticWebcamImage(int w, int h) const;

    SceneModel *m_scene = nullptr;
    DeviceManager *m_devices = nullptr;
    WaylandCaptureManager *m_wayland = nullptr;
    AudioMixer *m_mixer = nullptr;

    bool m_live = false;
    bool m_recording = false;
    bool m_previewPaused = false;
    bool m_syntheticPreview = false;
    QColor m_accent = QColor(QStringLiteral("#FFD60A"));

    QTimer m_timer;
    QImage m_latestFrame;
    QHash<QString, QImage> m_frames;
    // Keyed by resolved camera device ID so scene switches reuse the active camera without V4L2 contention.
    QHash<QString, std::shared_ptr<CameraSlot>> m_cameras;
    QHash<QString, QString> m_cameraSourceDevice;
    QHash<QString, std::shared_ptr<MediaSlot>> m_media;
    QHash<QString, CachedImage> m_imageCache;
};
