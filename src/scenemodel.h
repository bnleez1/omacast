#pragma once

#include <QAbstractListModel>
#include <QColor>
#include <QRect>
#include <QSortFilterProxyModel>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include "audiodsp.h"

struct SourceItem {
    enum class Type {
        ScreenCapture = 0,
        WindowCapture,
        CameraCapture,
        MicrophoneAudio,
        DesktopAudio,
        ImageOverlay,
        MediaClip,
        TextOverlay
    };

    QString id;
    Type type = Type::ScreenCapture;
    QString name;
    QString deviceId;
    int workspace = 0;
    QString filePath;

    bool visible = true;
    bool locked = false;
    bool muted = false;
    double volume = 1.0;
    double opacity = 1.0;

    // Coordinates in 1920x1080 logical reference canvas space.
    double x = 0.0;
    double y = 0.0;
    double width = 1920.0;
    double height = 1080.0;

    int cropLeft = 0;
    int cropTop = 0;
    int cropRight = 0;
    int cropBottom = 0;
    QString maskShape = QStringLiteral("none");

    QRect regionRect;
    bool loopMedia = true;
    bool mediaPlaying = true;

    QString text;
    QString subtitle;
    int fontSize = 36;
    QColor textColor = QColor(QStringLiteral("#ffffff"));
    QColor bgColor = QColor(20, 20, 24, 210);

    bool filtersEnabled = false;
    AudioFilterChain filters = AudioFilterChain::flatPreset();

    // Transient runtime meters (not persisted).
    double levelDb = -60.0;
    double peakDb = -60.0;
    bool gateOpen = true;

    bool hasVisual() const;
    bool hasAudio() const;
    QJsonObject toJson() const;
    static SourceItem fromJson(const QJsonObject &obj);
    QVariantMap toVariantMap() const;
};

struct SceneEntry {
    QString id;
    QString name;
    QVector<SourceItem> sources;
};

class SceneModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(QVariantList scenes READ scenesList NOTIFY scenesChanged)
    Q_PROPERTY(int sceneCount READ sceneCount NOTIFY scenesChanged)
    Q_PROPERTY(int activeSceneIndex READ activeSceneIndex WRITE setActiveSceneIndex NOTIFY activeSceneChanged)
    Q_PROPERTY(QString activeSceneName READ activeSceneName NOTIFY activeSceneChanged)
    Q_PROPERTY(int selectedIndex READ selectedIndex WRITE setSelectedIndex NOTIFY selectedIndexChanged)
    Q_PROPERTY(QVariantMap selectedSource READ selectedSource NOTIFY selectedSourceChanged)
    Q_PROPERTY(QVariantMap selectedFilters READ selectedFilters NOTIFY selectedFiltersChanged)
    Q_PROPERTY(QString selectedAudioSourceId READ selectedAudioSourceId NOTIFY selectedAudioSourceChanged)
    Q_PROPERTY(double selectedAudioLevelDb READ selectedAudioLevelDb NOTIFY selectedAudioMeterChanged)
    Q_PROPERTY(double selectedAudioPeakDb READ selectedAudioPeakDb NOTIFY selectedAudioMeterChanged)
    Q_PROPERTY(bool selectedAudioGateOpen READ selectedAudioGateOpen NOTIFY selectedAudioMeterChanged)
    Q_PROPERTY(QString outputDir READ outputDir WRITE setOutputDir NOTIFY settingsChanged)
    Q_PROPERTY(int canvasWidth READ canvasWidth NOTIFY settingsChanged)
    Q_PROPERTY(int canvasHeight READ canvasHeight NOTIFY settingsChanged)
    Q_PROPERTY(int fps READ fps WRITE setFps NOTIFY settingsChanged)
    Q_PROPERTY(QString encoder READ encoder WRITE setEncoder NOTIFY settingsChanged)
    Q_PROPERTY(int targetLufs READ targetLufs WRITE setTargetLufs NOTIFY settingsChanged)
    Q_PROPERTY(QString streamService READ streamService WRITE setStreamService NOTIFY settingsChanged)
    Q_PROPERTY(QString streamServerUrl READ streamServerUrl WRITE setStreamServerUrl NOTIFY settingsChanged)
    Q_PROPERTY(QString streamKey READ streamKey WRITE setStreamKey NOTIFY settingsChanged)
    Q_PROPERTY(int streamBitrateKbps READ streamBitrateKbps WRITE setStreamBitrateKbps NOTIFY settingsChanged)
    Q_PROPERTY(bool streamRecordBackup READ streamRecordBackup WRITE setStreamRecordBackup NOTIFY settingsChanged)

public:
    enum SourceType {
        ScreenCapture = static_cast<int>(SourceItem::Type::ScreenCapture),
        WindowCapture = static_cast<int>(SourceItem::Type::WindowCapture),
        CameraCapture = static_cast<int>(SourceItem::Type::CameraCapture),
        MicrophoneAudio = static_cast<int>(SourceItem::Type::MicrophoneAudio),
        DesktopAudio = static_cast<int>(SourceItem::Type::DesktopAudio),
        ImageOverlay = static_cast<int>(SourceItem::Type::ImageOverlay),
        MediaClip = static_cast<int>(SourceItem::Type::MediaClip),
        TextOverlay = static_cast<int>(SourceItem::Type::TextOverlay)
    };
    Q_ENUM(SourceType)

    enum Roles {
        IdRole = Qt::UserRole + 1,
        TypeRole,
        TypeLabelRole,
        NameRole,
        DeviceIdRole,
        WorkspaceRole,
        FilePathRole,
        VisibleRole,
        LockedRole,
        MutedRole,
        VolumeRole,
        OpacityRole,
        XRole,
        YRole,
        WidthRole,
        HeightRole,
        CropLeftRole,
        CropTopRole,
        CropRightRole,
        CropBottomRole,
        MaskShapeRole,
        RegionRectRole,
        LoopMediaRole,
        MediaPlayingRole,
        TextRole,
        SubtitleRole,
        FontSizeRole,
        TextColorRole,
        BgColorRole,
        FiltersEnabledRole,
        FilterCountRole,
        LevelDbRole,
        PeakDbRole,
        GateOpenRole,
        HasVisualRole,
        HasAudioRole
    };

    explicit SceneModel(const QString &configDir = {}, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return m_sources.size(); }
    QVariantList scenesList() const;
    int sceneCount() const { return m_scenes.size(); }
    int activeSceneIndex() const { return m_activeSceneIndex; }
    QString activeSceneName() const;
    Q_INVOKABLE void setActiveSceneIndex(int index);
    Q_INVOKABLE int addScene(const QString &name = {}, bool duplicateCurrent = false);
    Q_INVOKABLE bool removeScene(int index);
    Q_INVOKABLE void renameScene(int index, const QString &name);

    int selectedIndex() const { return m_selectedIndex; }
    void setSelectedIndex(int index);

    QVariantMap selectedSource() const;
    QVariantMap selectedFilters() const;
    QString selectedAudioSourceId() const;
    double selectedAudioLevelDb() const;
    double selectedAudioPeakDb() const;
    bool selectedAudioGateOpen() const;

    QString configPath() const { return m_configPath; }
    QString outputDir() const { return m_outputDir; }
    Q_INVOKABLE void setOutputDir(const QString &dir);
    int canvasWidth() const { return m_canvasWidth; }
    int canvasHeight() const { return m_canvasHeight; }
    Q_INVOKABLE void setResolution(int width, int height);
    int fps() const { return m_fps; }
    Q_INVOKABLE void setFps(int fps);
    QString encoder() const { return m_encoder; }
    Q_INVOKABLE void setEncoder(const QString &encoder);
    int targetLufs() const { return m_targetLufs; }
    Q_INVOKABLE void setTargetLufs(int lufs);
    QString streamService() const { return m_streamService; }
    Q_INVOKABLE void setStreamService(const QString &service);
    QString streamServerUrl() const { return m_streamServerUrl; }
    Q_INVOKABLE void setStreamServerUrl(const QString &url);
    QString streamKey() const { return m_streamKey; }
    Q_INVOKABLE void setStreamKey(const QString &key);
    int streamBitrateKbps() const { return m_streamBitrateKbps; }
    Q_INVOKABLE void setStreamBitrateKbps(int kbps);
    bool streamRecordBackup() const { return m_streamRecordBackup; }
    Q_INVOKABLE void setStreamRecordBackup(bool enabled);

    static QString substackMuxUrl() { return QStringLiteral("rtmps://global-live.mux.com:443/app"); }

    const QVector<SourceItem> &sources() const { return m_sources; }
    int indexById(const QString &id) const;
    const SourceItem *sourceAt(int index) const;
    const SourceItem *sourceById(const QString &id) const;

    Q_INVOKABLE void resetToDefaults();
    Q_INVOKABLE QString addSource(int type, const QString &name = {}, const QString &deviceId = {},
                                  const QString &filePath = {}, double centerX = -1.0, double centerY = -1.0);
    Q_INVOKABLE bool removeSource(int index);
    Q_INVOKABLE bool moveSourceUp(int index);
    Q_INVOKABLE bool moveSourceDown(int index);
    Q_INVOKABLE void setSourceProperty(int index, const QString &key, const QVariant &value);
    Q_INVOKABLE void setSourceGeometry(int index, double x, double y, double width, double height);
    // Sets position, size and crop together (Alt + drag cropping), saving once.
    Q_INVOKABLE void setSourceCropGeometry(int index, double x, double y, double width, double height, int cropLeft,
                                           int cropTop, int cropRight, int cropBottom);
    Q_INVOKABLE void fitSourceToCanvas(int index);
    Q_INVOKABLE void placeCornerPip(int index, const QString &corner);
    Q_INVOKABLE void toggleVisible(int index);
    Q_INVOKABLE void toggleLocked(int index);
    Q_INVOKABLE void toggleMuted(int index);
    Q_INVOKABLE void setVolume(int index, double volume);
    Q_INVOKABLE void setRegionRect(int index, int x, int y, int width, int height);
    Q_INVOKABLE void clearRegionRect(int index);
    Q_INVOKABLE bool selectAtCanvasPoint(double canvasX, double canvasY);
    Q_INVOKABLE QVariantList otherVisualRects(int excludeIndex) const;

    // Filter controls target either a specified audio source id or the current audio source.
    Q_INVOKABLE void selectAudioSource(const QString &id);
    Q_INVOKABLE void setAudioFiltersEnabled(const QString &id, bool enabled);
    Q_INVOKABLE void setAudioFilterParam(const QString &id, const QString &key, const QVariant &value);
    Q_INVOKABLE void resetAudioFiltersToVoicePreset(const QString &id);
    Q_INVOKABLE void applyAudioFilterPreset(const QString &id, const QString &preset);

    void updateAudioMeters(const QString &id, double levelDb, double peakDb, bool gateOpen);
    int hitTestVisual(double canvasX, double canvasY) const;
    bool load();
    Q_INVOKABLE bool save() const;

    static QString typeLabel(SourceItem::Type type);

signals:
    void countChanged();
    void scenesChanged();
    void activeSceneChanged();
    void selectedIndexChanged();
    void selectedSourceChanged();
    void selectedFiltersChanged();
    void selectedAudioSourceChanged();
    void selectedAudioMeterChanged();
    void settingsChanged();
    void sceneChanged();
    void audioConfigChanged(const QString &id);
    void saveFailed(const QString &message);

private:
    void ensureValidSelection();
    void ensureAudioSelection();
    void syncActiveSceneToStorage() const;
    QString nextSceneName() const;
    QString defaultOutputDir() const;
    void emitRowChanged(int index, const QList<int> &roles = {});

    QString m_configDir;
    QString m_configPath;
    mutable QVector<SceneEntry> m_scenes;
    int m_activeSceneIndex = 0;
    QVector<SourceItem> m_sources;
    int m_selectedIndex = -1;
    QString m_selectedAudioId;

    QString m_outputDir;
    int m_canvasWidth = 1920;
    int m_canvasHeight = 1080;
    int m_fps = 60;
    QString m_encoder = QStringLiteral("auto");
    int m_targetLufs = -14;
    QString m_streamService = QStringLiteral("substack");
    QString m_streamServerUrl = QStringLiteral("rtmps://global-live.mux.com:443/app");
    QString m_streamKey;
    int m_streamBitrateKbps = 4500;
    bool m_streamRecordBackup = true;
};

class AudioSourcesProxyModel : public QSortFilterProxyModel {
    Q_OBJECT
public:
    explicit AudioSourcesProxyModel(QObject *parent = nullptr);

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;
};
