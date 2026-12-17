#include "scenemodel.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <sys/stat.h>

// Crop is in source pixels; 8K frames need more than the old 1000 px limit.
constexpr int kMaxCrop = 8000;

namespace {

QString makeUuid() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString typeToString(SourceItem::Type t) {
    switch (t) {
    case SourceItem::Type::ScreenCapture: return QStringLiteral("screen");
    case SourceItem::Type::WindowCapture: return QStringLiteral("window");
    case SourceItem::Type::CameraCapture: return QStringLiteral("camera");
    case SourceItem::Type::MicrophoneAudio: return QStringLiteral("microphone");
    case SourceItem::Type::DesktopAudio: return QStringLiteral("desktop_audio");
    case SourceItem::Type::ImageOverlay: return QStringLiteral("image");
    case SourceItem::Type::MediaClip: return QStringLiteral("media");
    case SourceItem::Type::TextOverlay: return QStringLiteral("text");
    }
    return QStringLiteral("screen");
}

SourceItem::Type stringToType(const QString &s) {
    if (s == QLatin1String("window")) return SourceItem::Type::WindowCapture;
    if (s == QLatin1String("camera")) return SourceItem::Type::CameraCapture;
    if (s == QLatin1String("microphone")) return SourceItem::Type::MicrophoneAudio;
    if (s == QLatin1String("desktop_audio")) return SourceItem::Type::DesktopAudio;
    if (s == QLatin1String("image")) return SourceItem::Type::ImageOverlay;
    if (s == QLatin1String("media")) return SourceItem::Type::MediaClip;
    if (s == QLatin1String("text")) return SourceItem::Type::TextOverlay;
    return SourceItem::Type::ScreenCapture;
}

int normalizeTargetLufs(int lufs) {
    if (lufs == 0)
        return 0;
    if (lufs > 0)
        lufs = -lufs;
    return std::clamp(lufs, -30, -5);
}

} // namespace

bool SourceItem::hasVisual() const {
    return type != Type::MicrophoneAudio && type != Type::DesktopAudio;
}

bool SourceItem::hasAudio() const {
    return type == Type::MicrophoneAudio || type == Type::DesktopAudio || type == Type::MediaClip;
}

QJsonObject SourceItem::toJson() const {
    QJsonObject reg;
    if (!regionRect.isEmpty()) {
        reg = {
            {"x", regionRect.x()},
            {"y", regionRect.y()},
            {"width", regionRect.width()},
            {"height", regionRect.height()},
        };
    }
    QJsonObject obj{
        {"id", id},
        {"type", typeToString(type)},
        {"name", name},
        {"deviceId", deviceId},
        {"filePath", filePath},
        {"visible", visible},
        {"locked", locked},
        {"muted", muted},
        {"volume", volume},
        {"opacity", opacity},
        {"x", x},
        {"y", y},
        {"width", width},
        {"height", height},
        {"cropLeft", cropLeft},
        {"cropTop", cropTop},
        {"cropRight", cropRight},
        {"cropBottom", cropBottom},
        {"maskShape", maskShape},
        {"loopMedia", loopMedia},
        {"text", text},
        {"subtitle", subtitle},
        {"fontSize", fontSize},
        {"textColor", textColor.name(QColor::HexArgb)},
        {"bgColor", bgColor.name(QColor::HexArgb)},
        {"filtersEnabled", filtersEnabled},
        {"filters", filters.toJson()},
    };
    if (!reg.isEmpty())
        obj.insert("regionRect", reg);
    if (workspace > 0)
        obj.insert("workspace", workspace);
    return obj;
}

SourceItem SourceItem::fromJson(const QJsonObject &obj) {
    SourceItem item;
    item.id = obj.value("id").toString();
    if (item.id.isEmpty())
        item.id = makeUuid();
    item.type = stringToType(obj.value("type").toString());
    item.name = obj.value("name").toString(SceneModel::typeLabel(item.type));
    item.deviceId = obj.value("deviceId").toString();
    if (item.deviceId == QLatin1String("auto_mv7"))  // id used before 0.1.0
        item.deviceId = QStringLiteral("auto_mic");
    item.workspace = std::clamp(obj.value("workspace").toInt(0), 0, 999);
    item.filePath = obj.value("filePath").toString();
    item.visible = obj.value("visible").toBool(true);
    item.locked = obj.value("locked").toBool(false);
    item.muted = obj.value("muted").toBool(false);
    item.volume = std::clamp(obj.value("volume").toDouble(1.0), 0.0, 1.5);
    item.opacity = std::clamp(obj.value("opacity").toDouble(1.0), 0.0, 1.0);
    item.x = obj.value("x").toDouble(0.0);
    item.y = obj.value("y").toDouble(0.0);
    item.width = std::clamp(obj.value("width").toDouble(1920.0), 24.0, 7680.0);
    item.height = std::clamp(obj.value("height").toDouble(1080.0), 24.0, 4320.0);
    item.cropLeft = std::max(0, obj.value("cropLeft").toInt(0));
    item.cropTop = std::max(0, obj.value("cropTop").toInt(0));
    item.cropRight = std::max(0, obj.value("cropRight").toInt(0));
    item.cropBottom = std::max(0, obj.value("cropBottom").toInt(0));
    const QString defaultMask = (item.type == Type::CameraCapture) ? QStringLiteral("squircle") : QStringLiteral("none");
    const QString rawMask = obj.contains("maskShape") ? obj.value("maskShape").toString() : defaultMask;
    if (rawMask == QLatin1String("squircle") || rawMask == QLatin1String("bevel")
        || rawMask == QLatin1String("rounded") || rawMask == QLatin1String("circle")
        || rawMask == QLatin1String("hexagon") || rawMask == QLatin1String("none")) {
        item.maskShape = rawMask;
    } else {
        item.maskShape = defaultMask;
    }

    if (obj.contains("regionRect") && obj.value("regionRect").isObject()) {
        const QJsonObject r = obj.value("regionRect").toObject();
        item.regionRect = QRect(r.value("x").toInt(), r.value("y").toInt(), r.value("width").toInt(), r.value("height").toInt());
    }

    item.loopMedia = obj.value("loopMedia").toBool(true);
    item.text = obj.value("text").toString();
    item.subtitle = obj.value("subtitle").toString();
    item.fontSize = std::clamp(obj.value("fontSize").toInt(36), 12, 160);
    if (obj.contains("textColor"))
        item.textColor = QColor(obj.value("textColor").toString(QStringLiteral("#ffffffff")));
    if (obj.contains("bgColor"))
        item.bgColor = QColor(obj.value("bgColor").toString(QStringLiteral("#d2141418")));

    item.filtersEnabled = obj.value("filtersEnabled").toBool(item.type == Type::MicrophoneAudio);
    if (obj.contains("filters") && obj.value("filters").isObject()) {
        item.filters = AudioFilterChain::fromJson(obj.value("filters").toObject());
    } else if (item.type == Type::MicrophoneAudio) {
        item.filters = AudioFilterChain::voicePreset();
    } else {
        item.filters = AudioFilterChain::flatPreset();
    }
    return item;
}

QVariantMap SourceItem::toVariantMap() const {
    return {
        {"id", id},
        {"type", static_cast<int>(type)},
        {"typeLabel", SceneModel::typeLabel(type)},
        {"name", name},
        {"deviceId", deviceId},
        {"workspace", workspace},
        {"filePath", filePath},
        {"visible", visible},
        {"locked", locked},
        {"muted", muted},
        {"volume", volume},
        {"opacity", opacity},
        {"x", x},
        {"y", y},
        {"width", width},
        {"height", height},
        {"cropLeft", cropLeft},
        {"cropTop", cropTop},
        {"cropRight", cropRight},
        {"cropBottom", cropBottom},
        {"maskShape", maskShape},
        {"hasRegion", !regionRect.isEmpty()},
        {"regionText", regionRect.isEmpty() ? QString()
                                            : QStringLiteral("%1x%2+%3+%4")
                                                  .arg(regionRect.width())
                                                  .arg(regionRect.height())
                                                  .arg(regionRect.x())
                                                  .arg(regionRect.y())},
        {"loopMedia", loopMedia},
        {"mediaPlaying", mediaPlaying},
        {"text", text},
        {"subtitle", subtitle},
        {"fontSize", fontSize},
        {"textColor", textColor.name(QColor::HexRgb)},
        {"bgColor", bgColor.name(QColor::HexArgb)},
        {"bgOpacity", bgColor.alphaF()},
        {"filtersEnabled", filtersEnabled},
        {"filterCount", filtersEnabled ? filters.enabledStageCount() : 0},
        {"filterPreset", filters.presetId(filtersEnabled)},
        {"levelDb", levelDb},
        {"peakDb", peakDb},
        {"gateOpen", gateOpen},
        {"hasVisual", hasVisual()},
        {"hasAudio", hasAudio()},
    };
}

QString defaultConfigDir(const QString &configDir) {
    if (!configDir.isEmpty())
        return configDir;
    const QString envDir = qEnvironmentVariable("OMACAST_CONFIG_DIR").trimmed();
    if (!envDir.isEmpty())
        return envDir;
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QStringLiteral("/omacast");
}

QString resolveSaveTarget(const QString &path) {
    const QFileInfo info(path);
    if (info.isSymLink()) {
        QString target = info.symLinkTarget();
        if (QFileInfo(target).isRelative())
            target = QDir(info.absolutePath()).cleanPath(target);
        return target;
    }
    return path;
}

QString compactHomePath(const QString &path) {
    const QString home = QDir::homePath();
    if (home.isEmpty())
        return path;
    if (path == home)
        return QStringLiteral("~");
    if (path.startsWith(home + QLatin1Char('/')))
        return QStringLiteral("~") + path.mid(home.size());
    return path;
}

QString expandHomePath(const QString &path) {
    if (path == QLatin1String("~"))
        return QDir::homePath();
    if (path.startsWith(QLatin1String("~/")))
        return QDir::homePath() + path.mid(1);
    return path;
}

SceneModel::SceneModel(const QString &configDir, QObject *parent)
    : QAbstractListModel(parent),
      m_configDir(defaultConfigDir(configDir)),
      m_configPath(m_configDir + QStringLiteral("/studio.json")),
      m_outputDir(defaultOutputDir()) {
    if (!load())
        resetToDefaults();
}

QString SceneModel::defaultOutputDir() const {
    const QString movies = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    if (!movies.isEmpty())
        return movies;
    return QDir::homePath() + QStringLiteral("/Videos");
}

QString SceneModel::typeLabel(SourceItem::Type type) {
    switch (type) {
    case SourceItem::Type::ScreenCapture: return tr("Screen Capture");
    case SourceItem::Type::WindowCapture: return tr("Window Capture");
    case SourceItem::Type::CameraCapture: return tr("Webcam");
    case SourceItem::Type::MicrophoneAudio: return tr("Microphone");
    case SourceItem::Type::DesktopAudio: return tr("Desktop Audio");
    case SourceItem::Type::ImageOverlay: return tr("Image Overlay");
    case SourceItem::Type::MediaClip: return tr("Media Clip");
    case SourceItem::Type::TextOverlay: return tr("Text / Lower Third");
    }
    return tr("Source");
}

int SceneModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_sources.size();
}

QVariant SceneModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_sources.size())
        return {};
    const SourceItem &s = m_sources.at(index.row());
    switch (role) {
    case IdRole: return s.id;
    case TypeRole: return static_cast<int>(s.type);
    case TypeLabelRole: return typeLabel(s.type);
    case NameRole: return s.name;
    case DeviceIdRole: return s.deviceId;
    case WorkspaceRole: return s.workspace;
    case FilePathRole: return s.filePath;
    case VisibleRole: return s.visible;
    case LockedRole: return s.locked;
    case MutedRole: return s.muted;
    case VolumeRole: return s.volume;
    case OpacityRole: return s.opacity;
    case XRole: return s.x;
    case YRole: return s.y;
    case WidthRole: return s.width;
    case HeightRole: return s.height;
    case CropLeftRole: return s.cropLeft;
    case CropTopRole: return s.cropTop;
    case CropRightRole: return s.cropRight;
    case CropBottomRole: return s.cropBottom;
    case MaskShapeRole: return s.maskShape;
    case RegionRectRole: return s.regionRect;
    case LoopMediaRole: return s.loopMedia;
    case MediaPlayingRole: return s.mediaPlaying;
    case TextRole: return s.text;
    case SubtitleRole: return s.subtitle;
    case FontSizeRole: return s.fontSize;
    case TextColorRole: return s.textColor;
    case BgColorRole: return s.bgColor;
    case FiltersEnabledRole: return s.filtersEnabled;
    case FilterCountRole: return s.filtersEnabled ? s.filters.enabledStageCount() : 0;
    case LevelDbRole: return s.levelDb;
    case PeakDbRole: return s.peakDb;
    case GateOpenRole: return s.gateOpen;
    case HasVisualRole: return s.hasVisual();
    case HasAudioRole: return s.hasAudio();
    }
    return {};
}

QHash<int, QByteArray> SceneModel::roleNames() const {
    return {
        {IdRole, "sourceId"},
        {TypeRole, "sourceType"},
        {TypeLabelRole, "typeLabel"},
        {NameRole, "name"},
        {DeviceIdRole, "deviceId"},
        {WorkspaceRole, "workspace"},
        {FilePathRole, "filePath"},
        {VisibleRole, "sourceVisible"},
        {LockedRole, "locked"},
        {MutedRole, "muted"},
        {VolumeRole, "volume"},
        {OpacityRole, "opacity"},
        {XRole, "sourceX"},
        {YRole, "sourceY"},
        {WidthRole, "sourceWidth"},
        {HeightRole, "sourceHeight"},
        {CropLeftRole, "cropLeft"},
        {CropTopRole, "cropTop"},
        {CropRightRole, "cropRight"},
        {CropBottomRole, "cropBottom"},
        {MaskShapeRole, "maskShape"},
        {RegionRectRole, "regionRect"},
        {LoopMediaRole, "loopMedia"},
        {MediaPlayingRole, "mediaPlaying"},
        {TextRole, "text"},
        {SubtitleRole, "subtitle"},
        {FontSizeRole, "fontSize"},
        {TextColorRole, "textColor"},
        {BgColorRole, "bgColor"},
        {FiltersEnabledRole, "filtersEnabled"},
        {FilterCountRole, "filterCount"},
        {LevelDbRole, "levelDb"},
        {PeakDbRole, "peakDb"},
        {GateOpenRole, "gateOpen"},
        {HasVisualRole, "hasVisual"},
        {HasAudioRole, "hasAudio"},
    };
}

void SceneModel::setSelectedIndex(int index) {
    if (index < -1 || index >= m_sources.size() || index == m_selectedIndex)
        return;
    m_selectedIndex = index;
    emit selectedIndexChanged();
    emit selectedSourceChanged();
    if (const SourceItem *s = sourceAt(m_selectedIndex); s && s->hasAudio())
        selectAudioSource(s->id);
}

QVariantMap SceneModel::selectedSource() const {
    if (const SourceItem *s = sourceAt(m_selectedIndex))
        return s->toVariantMap();
    return {};
}

QVariantMap SceneModel::selectedFilters() const {
    const int idx = indexById(m_selectedAudioId);
    if (idx < 0) {
        QVariantMap fallback = AudioFilterChain::voicePreset().toVariantMap();
        fallback.insert(QStringLiteral("preset"), QStringLiteral("voice"));
        return fallback;
    }
    const SourceItem &s = m_sources.at(idx);
    QVariantMap m = s.filters.toVariantMap();
    m.insert(QStringLiteral("sourceId"), s.id);
    m.insert(QStringLiteral("sourceName"), s.name);
    m.insert(QStringLiteral("filtersEnabled"), s.filtersEnabled);
    m.insert(QStringLiteral("preset"), s.filters.presetId(s.filtersEnabled));
    return m;
}

QString SceneModel::selectedAudioSourceId() const {
    return m_selectedAudioId;
}

double SceneModel::selectedAudioLevelDb() const {
    if (const SourceItem *s = sourceById(m_selectedAudioId))
        return s->levelDb;
    return -60.0;
}

double SceneModel::selectedAudioPeakDb() const {
    if (const SourceItem *s = sourceById(m_selectedAudioId))
        return s->peakDb;
    return -60.0;
}

bool SceneModel::selectedAudioGateOpen() const {
    if (const SourceItem *s = sourceById(m_selectedAudioId))
        return s->gateOpen;
    return true;
}

void SceneModel::setOutputDir(const QString &dir) {
    if (dir.isEmpty() || dir == m_outputDir)
        return;
    m_outputDir = dir;
    save();
    emit settingsChanged();
}

void SceneModel::setResolution(int width, int height) {
    const int w = std::clamp(width, 640, 3840);
    const int h = std::clamp(height, 360, 2160);
    if (w == m_canvasWidth && h == m_canvasHeight)
        return;
    m_canvasWidth = w;
    m_canvasHeight = h;
    save();
    emit settingsChanged();
    emit sceneChanged();
}

void SceneModel::setFps(int fps) {
    const int normalized = (fps <= 30) ? 30 : 60;
    if (normalized == m_fps)
        return;
    m_fps = normalized;
    save();
    emit settingsChanged();
}

void SceneModel::setEncoder(const QString &encoder) {
    const QString norm = (encoder == QLatin1String("vaapi") || encoder == QLatin1String("x264"))
                             ? encoder
                             : QStringLiteral("auto");
    if (norm == m_encoder)
        return;
    m_encoder = norm;
    save();
    emit settingsChanged();
}

void SceneModel::setTargetLufs(int lufs) {
    const int normalized = normalizeTargetLufs(lufs);
    if (normalized == m_targetLufs)
        return;
    m_targetLufs = normalized;
    save();
    emit settingsChanged();
}

void SceneModel::setStreamService(const QString &service) {
    const QString norm = (service == QLatin1String("custom"))
                             ? QStringLiteral("custom")
                             : QStringLiteral("substack");
    bool changed = (norm != m_streamService);
    m_streamService = norm;
    if (norm == QLatin1String("substack") && m_streamServerUrl.trimmed().isEmpty()) {
        m_streamServerUrl = substackMuxUrl();
        changed = true;
    }
    if (!changed)
        return;
    save();
    emit settingsChanged();
}

void SceneModel::setStreamServerUrl(const QString &url) {
    const QString trimmed = url.trimmed();
    if (trimmed == m_streamServerUrl)
        return;
    m_streamServerUrl = trimmed;
    save();
    emit settingsChanged();
}

void SceneModel::setStreamKey(const QString &key) {
    const QString trimmed = key.trimmed();
    if (trimmed == m_streamKey)
        return;
    m_streamKey = trimmed;
    save();
    emit settingsChanged();
}

void SceneModel::setStreamBitrateKbps(int kbps) {
    const int clamped = std::clamp(kbps, 1500, 8000);
    if (clamped == m_streamBitrateKbps)
        return;
    m_streamBitrateKbps = clamped;
    save();
    emit settingsChanged();
}

void SceneModel::setStreamRecordBackup(bool enabled) {
    if (enabled == m_streamRecordBackup)
        return;
    m_streamRecordBackup = enabled;
    save();
    emit settingsChanged();
}

int SceneModel::indexById(const QString &id) const {
    for (int i = 0; i < m_sources.size(); ++i)
        if (m_sources.at(i).id == id)
            return i;
    return -1;
}

const SourceItem *SceneModel::sourceAt(int index) const {
    if (index < 0 || index >= m_sources.size())
        return nullptr;
    return &m_sources.at(index);
}

const SourceItem *SceneModel::sourceById(const QString &id) const {
    return sourceAt(indexById(id));
}

void SceneModel::resetToDefaults() {
    beginResetModel();
    m_sources.clear();

    SourceItem mic;
    mic.id = makeUuid();
    mic.type = SourceItem::Type::MicrophoneAudio;
    mic.name = tr("Microphone");
    mic.deviceId = QStringLiteral("auto_mic");
    mic.visible = true;
    mic.muted = false;
    mic.volume = 1.0;
    mic.filtersEnabled = true;
    mic.filters = AudioFilterChain::voicePreset();
    m_sources.append(mic);

    SourceItem webcam;
    webcam.id = makeUuid();
    webcam.type = SourceItem::Type::CameraCapture;
    webcam.name = tr("Webcam");
    webcam.deviceId = QStringLiteral("auto_camera");
    webcam.visible = true;
    webcam.locked = false;
    webcam.width = 440.0;
    webcam.height = 310.0;
    webcam.x = 1920.0 - webcam.width;
    webcam.y = 1080.0 - webcam.height;
    webcam.cropLeft = 25;
    webcam.cropTop = 42;
    webcam.cropRight = 53;
    webcam.cropBottom = 0;
    webcam.maskShape = QStringLiteral("squircle");
    m_sources.append(webcam);

    SourceItem screen;
    screen.id = makeUuid();
    screen.type = SourceItem::Type::ScreenCapture;
    screen.name = tr("Screen Capture");
    screen.deviceId = QStringLiteral("auto_monitor");
    screen.visible = true;
    screen.locked = true;
    screen.x = 0.0;
    screen.y = 0.0;
    screen.width = 1920.0;
    screen.height = 1080.0;
    m_sources.append(screen);

    m_scenes.clear();
    m_scenes.append(SceneEntry{makeUuid(), tr("Scene %1").arg(1), m_sources});
    m_activeSceneIndex = 0;

    m_selectedIndex = 0;
    m_selectedAudioId = mic.id;
    const bool lufsChanged = (m_targetLufs != -14);
    m_targetLufs = -14;
    endResetModel();

    save();
    if (lufsChanged)
        emit settingsChanged();
    emit scenesChanged();
    emit activeSceneChanged();
    emit countChanged();
    emit selectedIndexChanged();
    emit selectedSourceChanged();
    emit selectedAudioSourceChanged();
    emit selectedFiltersChanged();
    emit selectedAudioMeterChanged();
    emit sceneChanged();
}

QVariantList SceneModel::scenesList() const {
    syncActiveSceneToStorage();
    QVariantList list;
    for (int i = 0; i < m_scenes.size(); ++i) {
        const SceneEntry &sc = m_scenes.at(i);
        list.push_back(QVariantMap{
            {QStringLiteral("id"), sc.id},
            {QStringLiteral("name"), sc.name},
            {QStringLiteral("sourceCount"), sc.sources.size()},
        });
    }
    return list;
}

QString SceneModel::activeSceneName() const {
    if (m_activeSceneIndex >= 0 && m_activeSceneIndex < m_scenes.size())
        return m_scenes.at(m_activeSceneIndex).name;
    return tr("Scene %1").arg(1);
}

QString SceneModel::nextSceneName() const {
    for (int n = m_scenes.size() + 1; n < m_scenes.size() + 1000; ++n) {
        const QString candidate = tr("Scene %1").arg(n);
        bool exists = false;
        for (const SceneEntry &sc : m_scenes) {
            if (sc.name == candidate) {
                exists = true;
                break;
            }
        }
        if (!exists)
            return candidate;
    }
    return tr("Scene %1").arg(m_scenes.size() + 1);
}

void SceneModel::syncActiveSceneToStorage() const {
    if (m_scenes.isEmpty()) {
        m_scenes.append(SceneEntry{makeUuid(), tr("Scene %1").arg(1), m_sources});
        return;
    }
    const int idx = std::clamp(m_activeSceneIndex, 0, int(m_scenes.size()) - 1);
    m_scenes[idx].sources = m_sources;
}

void SceneModel::setActiveSceneIndex(int index) {
    if (index < 0 || index >= m_scenes.size() || index == m_activeSceneIndex)
        return;
    syncActiveSceneToStorage();

    beginResetModel();
    m_activeSceneIndex = index;
    m_sources = m_scenes.at(m_activeSceneIndex).sources;
    m_selectedIndex = m_sources.isEmpty() ? -1 : 0;
    m_selectedAudioId.clear();
    endResetModel();

    ensureAudioSelection();
    save();
    emit activeSceneChanged();
    emit scenesChanged();
    emit countChanged();
    emit selectedIndexChanged();
    emit selectedSourceChanged();
    emit selectedFiltersChanged();
    emit selectedAudioMeterChanged();
    emit sceneChanged();
}

int SceneModel::addScene(const QString &name, bool duplicateCurrent) {
    syncActiveSceneToStorage();
    SceneEntry entry;
    entry.id = makeUuid();
    entry.name = name.trimmed().isEmpty() ? nextSceneName() : name.trimmed();
    if (duplicateCurrent) {
        entry.sources = m_sources;
        for (SourceItem &s : entry.sources)
            s.id = makeUuid();
    }
    m_scenes.append(entry);
    const int newIndex = m_scenes.size() - 1;
    setActiveSceneIndex(newIndex);
    return newIndex;
}

bool SceneModel::removeScene(int index) {
    if (m_scenes.size() <= 1 || index < 0 || index >= m_scenes.size())
        return false;
    syncActiveSceneToStorage();
    m_scenes.removeAt(index);

    const int nextIndex = (index < m_activeSceneIndex)
                              ? (m_activeSceneIndex - 1)
                              : std::min(m_activeSceneIndex, int(m_scenes.size()) - 1);

    beginResetModel();
    m_activeSceneIndex = nextIndex;
    m_sources = m_scenes.at(m_activeSceneIndex).sources;
    m_selectedIndex = m_sources.isEmpty() ? -1 : 0;
    m_selectedAudioId.clear();
    endResetModel();

    ensureAudioSelection();
    save();
    emit activeSceneChanged();
    emit scenesChanged();
    emit countChanged();
    emit selectedIndexChanged();
    emit selectedSourceChanged();
    emit selectedFiltersChanged();
    emit selectedAudioMeterChanged();
    emit sceneChanged();
    return true;
}

void SceneModel::renameScene(int index, const QString &name) {
    if (index < 0 || index >= m_scenes.size())
        return;
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty() || trimmed == m_scenes.at(index).name)
        return;
    m_scenes[index].name = trimmed;
    save();
    emit scenesChanged();
    if (index == m_activeSceneIndex)
        emit activeSceneChanged();
}

QString SceneModel::addSource(int typeInt, const QString &name, const QString &deviceId, const QString &filePath,
                              double centerX, double centerY) {
    const auto type = static_cast<SourceItem::Type>(typeInt);
    SourceItem item;
    item.id = makeUuid();
    item.type = type;
    item.name = name.trimmed().isEmpty() ? typeLabel(type) : name.trimmed();
    item.deviceId = deviceId;
    item.filePath = filePath;
    item.visible = true;

    const bool hasPoint = (centerX >= 0.0 && centerY >= 0.0);
    auto placeAt = [&](double w, double h) {
        item.width = w;
        item.height = h;
        const double cx = hasPoint ? centerX : 960.0;
        const double cy = hasPoint ? centerY : 540.0;
        item.x = std::clamp(cx - w / 2.0, 0.0, 1920.0 - w);
        item.y = std::clamp(cy - h / 2.0, 0.0, 1080.0 - h);
    };

    switch (type) {
    case SourceItem::Type::ScreenCapture:
        if (item.deviceId.isEmpty())
            item.deviceId = QStringLiteral("auto_monitor");
        item.x = 0.0;
        item.y = 0.0;
        item.width = 1920.0;
        item.height = 1080.0;
        break;
    case SourceItem::Type::WindowCapture:
        placeAt(1280.0, 720.0);
        break;
    case SourceItem::Type::CameraCapture:
        if (item.deviceId.isEmpty())
            item.deviceId = QStringLiteral("auto_camera");
        item.maskShape = QStringLiteral("squircle");
        placeAt(480.0, 360.0);
        if (!hasPoint) {
            item.x = 1920.0 - item.width;
            item.y = 1080.0 - item.height;
        }
        break;
    case SourceItem::Type::MicrophoneAudio:
        if (item.deviceId.isEmpty())
            item.deviceId = QStringLiteral("auto_mic");
        item.filtersEnabled = true;
        item.filters = AudioFilterChain::voicePreset();
        break;
    case SourceItem::Type::DesktopAudio:
        if (item.deviceId.isEmpty())
            item.deviceId = QStringLiteral("default_desktop");
        item.filtersEnabled = false;
        item.filters = AudioFilterChain::flatPreset();
        break;
    case SourceItem::Type::ImageOverlay:
        placeAt(640.0, 360.0);
        if (item.name == typeLabel(type) && !filePath.isEmpty())
            item.name = QFileInfo(filePath).completeBaseName();
        break;
    case SourceItem::Type::MediaClip:
        placeAt(960.0, 540.0);
        item.loopMedia = true;
        item.mediaPlaying = true;
        if (item.name == typeLabel(type) && !filePath.isEmpty())
            item.name = QFileInfo(filePath).completeBaseName();
        break;
    case SourceItem::Type::TextOverlay:
        item.text = tr("Key Takeaway");
        item.subtitle = tr("Omacast Studio");
        item.fontSize = 38;
        item.width = 680.0;
        item.height = 130.0;
        item.x = hasPoint ? std::clamp(centerX - item.width / 2.0, 0.0, 1920.0 - item.width) : 80.0;
        item.y = hasPoint ? std::clamp(centerY - item.height / 2.0, 0.0, 1080.0 - item.height) : 870.0;
        break;
    }

    beginInsertRows(QModelIndex(), 0, 0);
    m_sources.prepend(item);
    endInsertRows();

    m_selectedIndex = 0;
    if (item.hasAudio())
        selectAudioSource(item.id);
    save();
    emit countChanged();
    emit selectedIndexChanged();
    emit selectedSourceChanged();
    emit sceneChanged();
    return item.id;
}

bool SceneModel::removeSource(int index) {
    if (index < 0 || index >= m_sources.size())
        return false;
    const QString removedId = m_sources.at(index).id;
    beginRemoveRows(QModelIndex(), index, index);
    m_sources.removeAt(index);
    endRemoveRows();

    ensureValidSelection();
    if (removedId == m_selectedAudioId)
        ensureAudioSelection();

    save();
    emit countChanged();
    emit selectedSourceChanged();
    emit sceneChanged();
    return true;
}

bool SceneModel::moveSourceUp(int index) {
    if (index <= 0 || index >= m_sources.size())
        return false;
    beginMoveRows(QModelIndex(), index, index, QModelIndex(), index - 1);
    m_sources.swapItemsAt(index, index - 1);
    endMoveRows();
    if (m_selectedIndex == index)
        m_selectedIndex = index - 1;
    else if (m_selectedIndex == index - 1)
        m_selectedIndex = index;
    save();
    emit selectedIndexChanged();
    emit selectedSourceChanged();
    emit sceneChanged();
    return true;
}

bool SceneModel::moveSourceDown(int index) {
    if (index < 0 || index >= m_sources.size() - 1)
        return false;
    beginMoveRows(QModelIndex(), index, index, QModelIndex(), index + 2);
    m_sources.swapItemsAt(index, index + 1);
    endMoveRows();
    if (m_selectedIndex == index)
        m_selectedIndex = index + 1;
    else if (m_selectedIndex == index + 1)
        m_selectedIndex = index;
    save();
    emit selectedIndexChanged();
    emit selectedSourceChanged();
    emit sceneChanged();
    return true;
}

void SceneModel::setSourceProperty(int index, const QString &key, const QVariant &value) {
    if (index < 0 || index >= m_sources.size())
        return;
    SourceItem &s = m_sources[index];
    QList<int> roles;
    bool audioChanged = false;

    if (key == QLatin1String("name")) {
        s.name = value.toString().trimmed();
        if (s.name.isEmpty())
            s.name = typeLabel(s.type);
        roles << NameRole;
    } else if (key == QLatin1String("deviceId")) {
        s.deviceId = value.toString();
        roles << DeviceIdRole;
        audioChanged = s.hasAudio();
    } else if (key == QLatin1String("workspace")) {
        s.workspace = std::clamp(value.toInt(), 0, 999);
        roles << WorkspaceRole;
    } else if (key == QLatin1String("filePath")) {
        s.filePath = value.toString();
        roles << FilePathRole;
    } else if (key == QLatin1String("visible")) {
        s.visible = value.toBool();
        roles << VisibleRole;
    } else if (key == QLatin1String("locked")) {
        s.locked = value.toBool();
        roles << LockedRole;
    } else if (key == QLatin1String("muted")) {
        s.muted = value.toBool();
        roles << MutedRole;
        audioChanged = s.hasAudio();
    } else if (key == QLatin1String("volume")) {
        s.volume = std::clamp(value.toDouble(), 0.0, 1.5);
        roles << VolumeRole;
        audioChanged = s.hasAudio();
    } else if (key == QLatin1String("opacity")) {
        s.opacity = std::clamp(value.toDouble(), 0.0, 1.0);
        roles << OpacityRole;
    } else if (key == QLatin1String("cropLeft")) {
        s.cropLeft = std::clamp(value.toInt(), 0, kMaxCrop);
        roles << CropLeftRole;
    } else if (key == QLatin1String("cropTop")) {
        s.cropTop = std::clamp(value.toInt(), 0, kMaxCrop);
        roles << CropTopRole;
    } else if (key == QLatin1String("cropRight")) {
        s.cropRight = std::clamp(value.toInt(), 0, kMaxCrop);
        roles << CropRightRole;
    } else if (key == QLatin1String("cropBottom")) {
        s.cropBottom = std::clamp(value.toInt(), 0, kMaxCrop);
        roles << CropBottomRole;
    } else if (key == QLatin1String("maskShape")) {
        const QString v = value.toString();
        if (v == QLatin1String("squircle") || v == QLatin1String("bevel") || v == QLatin1String("rounded")
            || v == QLatin1String("circle") || v == QLatin1String("hexagon") || v == QLatin1String("none")) {
            s.maskShape = v;
            roles << MaskShapeRole;
        }
    } else if (key == QLatin1String("loopMedia")) {
        s.loopMedia = value.toBool();
        roles << LoopMediaRole;
    } else if (key == QLatin1String("mediaPlaying")) {
        s.mediaPlaying = value.toBool();
        roles << MediaPlayingRole;
    } else if (key == QLatin1String("text")) {
        s.text = value.toString();
        roles << TextRole;
    } else if (key == QLatin1String("subtitle")) {
        s.subtitle = value.toString();
        roles << SubtitleRole;
    } else if (key == QLatin1String("fontSize")) {
        s.fontSize = std::clamp(value.toInt(), 12, 160);
        roles << FontSizeRole;
    } else if (key == QLatin1String("textColor")) {
        const QColor c(value.toString());
        if (c.isValid())
            s.textColor = c;
        roles << TextColorRole;
    } else if (key == QLatin1String("bgOpacity")) {
        s.bgColor.setAlphaF(std::clamp(value.toDouble(), 0.0, 1.0));
        roles << BgColorRole;
    } else if (key == QLatin1String("filtersEnabled")) {
        s.filtersEnabled = value.toBool();
        roles << FiltersEnabledRole << FilterCountRole;
        audioChanged = s.hasAudio();
    } else {
        return;
    }

    emitRowChanged(index, roles);
    if (index == m_selectedIndex)
        emit selectedSourceChanged();
    if (s.id == m_selectedAudioId)
        emit selectedFiltersChanged();
    if (audioChanged)
        emit audioConfigChanged(s.id);
    if (key != QLatin1String("mediaPlaying"))
        save();
    emit sceneChanged();
}

void SceneModel::setSourceGeometry(int index, double x, double y, double width, double height) {
    if (index < 0 || index >= m_sources.size())
        return;
    SourceItem &s = m_sources[index];
    s.x = std::clamp(x, -1920.0, 1920.0);
    s.y = std::clamp(y, -1080.0, 1080.0);
    s.width = std::clamp(width, 40.0, 3840.0);
    s.height = std::clamp(height, 40.0, 2160.0);
    emitRowChanged(index, {XRole, YRole, WidthRole, HeightRole});
    if (index == m_selectedIndex)
        emit selectedSourceChanged();
    save();
    emit sceneChanged();
}

void SceneModel::setSourceCropGeometry(int index, double x, double y, double width, double height, int cropLeft,
                                       int cropTop, int cropRight, int cropBottom) {
    if (index < 0 || index >= m_sources.size())
        return;
    SourceItem &s = m_sources[index];
    s.cropLeft = std::clamp(cropLeft, 0, kMaxCrop);
    s.cropTop = std::clamp(cropTop, 0, kMaxCrop);
    s.cropRight = std::clamp(cropRight, 0, kMaxCrop);
    s.cropBottom = std::clamp(cropBottom, 0, kMaxCrop);
    emitRowChanged(index, {CropLeftRole, CropTopRole, CropRightRole, CropBottomRole});
    setSourceGeometry(index, x, y, width, height); // emits, saves once
}

void SceneModel::fitSourceToCanvas(int index) {
    setSourceGeometry(index, 0.0, 0.0, 1920.0, 1080.0);
}

void SceneModel::placeCornerPip(int index, const QString &corner) {
    if (index < 0 || index >= m_sources.size())
        return;
    const SourceItem &s = m_sources.at(index);
    const double w = s.width;
    const double h = s.height;
    double nx = 1920.0 - w;
    double ny = 1080.0 - h;
    if (corner == QLatin1String("bottom-left")) {
        nx = 0.0;
        ny = 1080.0 - h;
    } else if (corner == QLatin1String("top-right")) {
        nx = 1920.0 - w;
        ny = 0.0;
    } else if (corner == QLatin1String("top-left")) {
        nx = 0.0;
        ny = 0.0;
    }
    setSourceGeometry(index, nx, ny, w, h);
}

void SceneModel::toggleVisible(int index) {
    if (const SourceItem *s = sourceAt(index))
        setSourceProperty(index, QStringLiteral("visible"), !s->visible);
}

void SceneModel::toggleLocked(int index) {
    if (const SourceItem *s = sourceAt(index))
        setSourceProperty(index, QStringLiteral("locked"), !s->locked);
}

void SceneModel::toggleMuted(int index) {
    if (const SourceItem *s = sourceAt(index))
        setSourceProperty(index, QStringLiteral("muted"), !s->muted);
}

void SceneModel::setVolume(int index, double volume) {
    setSourceProperty(index, QStringLiteral("volume"), volume);
}

void SceneModel::setRegionRect(int index, int x, int y, int width, int height) {
    if (index < 0 || index >= m_sources.size())
        return;
    m_sources[index].regionRect = QRect(x, y, std::max(0, width), std::max(0, height));
    emitRowChanged(index, {RegionRectRole});
    if (index == m_selectedIndex)
        emit selectedSourceChanged();
    save();
    emit sceneChanged();
}

void SceneModel::clearRegionRect(int index) {
    setRegionRect(index, 0, 0, 0, 0);
}

QVariantList SceneModel::otherVisualRects(int excludeIndex) const {
    QVariantList rects;
    for (int i = 0; i < m_sources.size(); ++i) {
        if (i == excludeIndex)
            continue;
        const SourceItem &s = m_sources.at(i);
        if (!s.visible || !s.hasVisual())
            continue;
        rects.push_back(QVariantMap{
            {QStringLiteral("x"), s.x},
            {QStringLiteral("y"), s.y},
            {QStringLiteral("w"), s.width},
            {QStringLiteral("h"), s.height},
        });
    }
    return rects;
}

void SceneModel::selectAudioSource(const QString &id) {
    if (id.isEmpty() || id == m_selectedAudioId)
        return;
    const int idx = indexById(id);
    if (idx < 0 || !m_sources.at(idx).hasAudio())
        return;
    m_selectedAudioId = id;
    emit selectedAudioSourceChanged();
    emit selectedFiltersChanged();
    emit selectedAudioMeterChanged();
}

void SceneModel::setAudioFiltersEnabled(const QString &id, bool enabled) {
    const int idx = indexById(id.isEmpty() ? m_selectedAudioId : id);
    if (idx < 0)
        return;
    setSourceProperty(idx, QStringLiteral("filtersEnabled"), enabled);
}

void SceneModel::setAudioFilterParam(const QString &id, const QString &key, const QVariant &value) {
    const int idx = indexById(id.isEmpty() ? m_selectedAudioId : id);
    if (idx < 0)
        return;
    SourceItem &s = m_sources[idx];
    QVariantMap map = s.filters.toVariantMap();
    map.insert(key, value);
    s.filters = AudioFilterChain::fromVariantMap(map, s.filters);
    emitRowChanged(idx, {FilterCountRole});
    if (idx == m_selectedIndex)
        emit selectedSourceChanged();
    if (s.id == m_selectedAudioId)
        emit selectedFiltersChanged();
    emit audioConfigChanged(s.id);
    save();
}

void SceneModel::resetAudioFiltersToVoicePreset(const QString &id) {
    applyAudioFilterPreset(id, QStringLiteral("voice"));
}

void SceneModel::applyAudioFilterPreset(const QString &id, const QString &preset) {
    const int idx = indexById(id.isEmpty() ? m_selectedAudioId : id);
    if (idx < 0)
        return;
    SourceItem &s = m_sources[idx];
    if (preset == QLatin1String("broadcast")) {
        s.filtersEnabled = true;
        s.filters = AudioFilterChain::broadcastPreset();
    } else if (preset == QLatin1String("radio")) {
        s.filtersEnabled = true;
        s.filters = AudioFilterChain::radioVoicePreset();
    } else if (preset == QLatin1String("podcast")) {
        s.filtersEnabled = true;
        s.filters = AudioFilterChain::podcastPreset();
    } else if (preset == QLatin1String("noisy")) {
        s.filtersEnabled = true;
        s.filters = AudioFilterChain::noisyRoomPreset();
    } else if (preset == QLatin1String("flat")) {
        s.filtersEnabled = false;
        s.filters = AudioFilterChain::flatPreset();
    } else {
        s.filtersEnabled = true;
        s.filters = AudioFilterChain::voicePreset();
    }
    emitRowChanged(idx, {FiltersEnabledRole, FilterCountRole});
    if (idx == m_selectedIndex)
        emit selectedSourceChanged();
    if (s.id == m_selectedAudioId)
        emit selectedFiltersChanged();
    emit audioConfigChanged(s.id);
    save();
}

void SceneModel::updateAudioMeters(const QString &id, double levelDb, double peakDb, bool gateOpen) {
    const int idx = indexById(id);
    if (idx < 0)
        return;
    SourceItem &s = m_sources[idx];
    s.levelDb = levelDb;
    s.peakDb = peakDb;
    s.gateOpen = gateOpen;
    emitRowChanged(idx, {LevelDbRole, PeakDbRole, GateOpenRole});
    if (s.id == m_selectedAudioId)
        emit selectedAudioMeterChanged();
}

int SceneModel::hitTestVisual(double canvasX, double canvasY) const {
    for (int i = 0; i < m_sources.size(); ++i) {
        const SourceItem &s = m_sources.at(i);
        if (!s.hasVisual() || !s.visible)
            continue;
        if (canvasX >= s.x && canvasX <= s.x + s.width && canvasY >= s.y && canvasY <= s.y + s.height)
            return i;
    }
    return -1;
}

bool SceneModel::selectAtCanvasPoint(double canvasX, double canvasY) {
    const int idx = hitTestVisual(canvasX, canvasY);
    if (idx < 0)
        return false;
    setSelectedIndex(idx);
    return true;
}

bool SceneModel::load() {
    QFile file(m_configPath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
        return false;
    const QJsonObject root = doc.object();

    QVector<SceneEntry> loadedScenes;
    const QJsonArray scenesArr = root.value("scenes").toArray();
    if (!scenesArr.isEmpty()) {
        for (int i = 0; i < scenesArr.size(); ++i) {
            if (!scenesArr.at(i).isObject())
                continue;
            const QJsonObject scObj = scenesArr.at(i).toObject();
            SceneEntry entry;
            entry.id = scObj.value("id").toString();
            if (entry.id.isEmpty())
                entry.id = makeUuid();
            entry.name = scObj.value("name").toString().trimmed();
            if (entry.name.isEmpty())
                entry.name = tr("Scene %1").arg(loadedScenes.size() + 1);
            const QJsonArray srcArr = scObj.value("sources").toArray();
            for (const QJsonValue &v : srcArr)
                if (v.isObject())
                    entry.sources.append(SourceItem::fromJson(v.toObject()));
            loadedScenes.append(entry);
        }
    } else {
        const QJsonArray arr = root.value("sources").toArray();
        if (arr.isEmpty())
            return false;
        SceneEntry entry;
        entry.id = makeUuid();
        entry.name = tr("Scene %1").arg(1);
        for (const QJsonValue &v : arr)
            if (v.isObject())
                entry.sources.append(SourceItem::fromJson(v.toObject()));
        loadedScenes.append(entry);
    }

    if (loadedScenes.isEmpty())
        return false;

    beginResetModel();
    m_scenes = std::move(loadedScenes);
    m_activeSceneIndex = std::clamp(root.value("activeSceneIndex").toInt(0), 0, int(m_scenes.size()) - 1);
    m_sources = m_scenes.at(m_activeSceneIndex).sources;

    const QString outDir = expandHomePath(root.value("outputDir").toString());
    if (!outDir.isEmpty())
        m_outputDir = outDir;
    m_canvasWidth = std::clamp(root.value("canvasWidth").toInt(1920), 640, 3840);
    m_canvasHeight = std::clamp(root.value("canvasHeight").toInt(1080), 360, 2160);
    m_fps = root.value("fps").toInt(60) <= 30 ? 30 : 60;
    const QString enc = root.value("encoder").toString(QStringLiteral("auto"));
    m_encoder = (enc == QLatin1String("vaapi") || enc == QLatin1String("x264")) ? enc : QStringLiteral("auto");
    m_targetLufs = normalizeTargetLufs(root.value("targetLufs").toInt(-14));

    if (root.contains("stream") && root.value("stream").isObject()) {
        const QJsonObject st = root.value("stream").toObject();
        const QString svc = st.value("service").toString(QStringLiteral("substack"));
        m_streamService = (svc == QLatin1String("custom")) ? QStringLiteral("custom") : QStringLiteral("substack");
        const QString url = st.value("serverUrl").toString().trimmed();
        m_streamServerUrl = url.isEmpty() && m_streamService == QLatin1String("substack") ? substackMuxUrl() : url;
        m_streamKey = st.value("streamKey").toString().trimmed();
        m_streamBitrateKbps = std::clamp(st.value("bitrateKbps").toInt(4500), 1500, 8000);
        m_streamRecordBackup = st.value("recordBackup").toBool(true);
    } else {
        m_streamService = QStringLiteral("substack");
        m_streamServerUrl = substackMuxUrl();
        m_streamKey.clear();
        m_streamBitrateKbps = 4500;
        m_streamRecordBackup = true;
    }

    m_selectedIndex = m_sources.isEmpty() ? -1 : 0;
    m_selectedAudioId.clear();
    endResetModel();

    ensureAudioSelection();
    emit scenesChanged();
    emit activeSceneChanged();
    emit countChanged();
    emit selectedIndexChanged();
    emit selectedSourceChanged();
    emit settingsChanged();
    emit sceneChanged();
    return true;
}

bool SceneModel::save() const {
    syncActiveSceneToStorage();
    const QString targetPath = resolveSaveTarget(m_configPath);
    QDir().mkpath(QFileInfo(targetPath).absolutePath());
    QJsonArray arr;
    for (const SourceItem &s : m_sources)
        arr.append(s.toJson());
    QJsonArray scenesArr;
    for (const SceneEntry &sc : m_scenes) {
        QJsonArray scSources;
        for (const SourceItem &s : sc.sources)
            scSources.append(s.toJson());
        scenesArr.append(QJsonObject{
            {"id", sc.id},
            {"name", sc.name},
            {"sources", scSources},
        });
    }
    const QJsonObject streamObj{
        {"service", m_streamService},
        {"serverUrl", m_streamServerUrl},
        {"streamKey", m_streamKey},
        {"bitrateKbps", m_streamBitrateKbps},
        {"recordBackup", m_streamRecordBackup},
    };
    const QJsonObject root{
        {"version", 2},
        {"outputDir", compactHomePath(m_outputDir)},
        {"canvasWidth", m_canvasWidth},
        {"canvasHeight", m_canvasHeight},
        {"fps", m_fps},
        {"encoder", m_encoder},
        {"targetLufs", m_targetLufs},
        {"stream", streamObj},
        {"activeSceneIndex", m_activeSceneIndex},
        {"scenes", scenesArr},
        {"sources", arr},
    };
    QSaveFile file(targetPath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit const_cast<SceneModel *>(this)->saveFailed(file.errorString());
        return false;
    }
    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size() || !file.commit()) {
        emit const_cast<SceneModel *>(this)->saveFailed(file.errorString());
        return false;
    }
    if (!m_streamKey.isEmpty())
        ::chmod(targetPath.toUtf8().constData(), 0600);
    return true;
}

void SceneModel::ensureValidSelection() {
    if (m_sources.isEmpty()) {
        m_selectedIndex = -1;
        emit selectedIndexChanged();
        return;
    }
    if (m_selectedIndex < 0 || m_selectedIndex >= m_sources.size()) {
        m_selectedIndex = std::clamp(m_selectedIndex, 0, int(m_sources.size()) - 1);
        emit selectedIndexChanged();
    }
}

void SceneModel::ensureAudioSelection() {
    QString nextId;
    for (const SourceItem &s : m_sources) {
        if (s.hasAudio()) {
            nextId = s.id;
            break;
        }
    }
    if (nextId != m_selectedAudioId) {
        m_selectedAudioId = nextId;
        emit selectedAudioSourceChanged();
        emit selectedFiltersChanged();
        emit selectedAudioMeterChanged();
    }
}

void SceneModel::emitRowChanged(int index, const QList<int> &roles) {
    const QModelIndex idx = createIndex(index, 0);
    emit dataChanged(idx, idx, roles);
}

AudioSourcesProxyModel::AudioSourcesProxyModel(QObject *parent) : QSortFilterProxyModel(parent) {}

bool AudioSourcesProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const {
    if (!sourceModel())
        return false;
    const QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
    return sourceModel()->data(idx, SceneModel::HasAudioRole).toBool();
}
