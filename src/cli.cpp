#include "cli.h"

#include "devices.h"
#include "scenemodel.h"
#include "waylandcapture.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <cstdio>

namespace {

void printOut(const QString &text) {
    std::fprintf(stdout, "%s\n", qUtf8Printable(text));
}

void printErr(const QString &text) {
    std::fprintf(stderr, "%s\n", qUtf8Printable(text));
}

bool ffmpegHasEncoder(const QString &encoderName) {
    QProcess p;
    p.start(QStringLiteral("ffmpeg"), {QStringLiteral("-hide_banner"), QStringLiteral("-encoders")});
    if (!p.waitForFinished(2000))
        return false;
    return p.readAllStandardOutput().contains(encoderName.toUtf8());
}

bool ffmpegHasFilter(const QString &filterName) {
    QProcess p;
    p.start(QStringLiteral("ffmpeg"), {QStringLiteral("-hide_banner"), QStringLiteral("-filters")});
    if (!p.waitForFinished(2000))
        return false;
    return p.readAllStandardOutput().contains(filterName.toUtf8());
}

bool ffmpegHasProtocol(const QString &protoName) {
    QProcess p;
    p.start(QStringLiteral("ffmpeg"), {QStringLiteral("-hide_banner"), QStringLiteral("-protocols")});
    if (!p.waitForFinished(2000))
        return false;
    const QList<QByteArray> lines = p.readAllStandardOutput().split('\n');
    const QByteArray target = protoName.toUtf8();
    for (const QByteArray &line : lines) {
        if (line.trimmed() == target)
            return true;
    }
    return false;
}

int printHelp() {
    printOut(QStringLiteral(
        "Omacast — Native Omarchy Studio Recorder\n\n"
        "Usage:\n"
        "  omacast                       Launch the Omacast Studio window\n"
        "  omacast open                  Launch the Omacast Studio window\n"
        "  omacast status [--json]       Show current studio configuration, loudness target, and sources\n"
        "  omacast devices [--json]      List detected microphones, desktop monitors, cameras, displays, and windows\n"
        "  omacast check [--json]        Verify FFmpeg, encoders, loudnorm filter, PipeWire, Wayland capture, and output directory\n"
        "  omacast preset reset [--json] Reset studio.json to the default 3-source studio (4:1 mic, -14 LUFS)\n"
        "  omacast skill install         Install the omacast agent skill under ~/.config/agents/skills/omacast/\n"
        "  omacast --help | --version    Show help or version"));
    return 0;
}

int installSkill() {
    // The skill's source of truth is skills/omacast/SKILL.md, compiled in as a resource.
    QFile source(QStringLiteral(":/SKILL.md"));
    if (!source.open(QIODevice::ReadOnly)) {
        printErr(QStringLiteral("Built-in skill file is missing"));
        return 1;
    }
    const QByteArray payload = source.readAll();

    const QString destDir = QDir::homePath() + QStringLiteral("/.config/agents/skills/omacast");
    if (!QDir().mkpath(destDir)) {
        printErr(QStringLiteral("Failed to create %1").arg(destDir));
        return 1;
    }
    const QString destPath = destDir + QStringLiteral("/SKILL.md");
    QSaveFile file(destPath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        printErr(QStringLiteral("Failed to write %1: %2").arg(destPath, file.errorString()));
        return 1;
    }
    if (file.write(payload) != payload.size() || !file.commit()) {
        printErr(QStringLiteral("Failed to commit %1").arg(destPath));
        return 1;
    }
    printOut(destPath);
    return 0;
}

} // namespace

bool Cli::shouldHandleArgs(const QStringList &args) {
    if (args.size() <= 1)
        return false;
    const QString cmd = args.at(1);
    if (cmd == QLatin1String("open"))
        return false;
    if (cmd.startsWith(QLatin1String("--")) || cmd.startsWith(QLatin1String("-"))) {
        return cmd == QLatin1String("--help") || cmd == QLatin1String("-h")
            || cmd == QLatin1String("--version") || cmd == QLatin1String("-v");
    }
    return cmd == QLatin1String("status") || cmd == QLatin1String("devices")
        || cmd == QLatin1String("check") || cmd == QLatin1String("preset")
        || cmd == QLatin1String("skill") || cmd == QLatin1String("help");
}

int Cli::run(const QStringList &args, const QString &configDir) {
    const QString cmd = args.value(1);
    const bool json = args.contains(QStringLiteral("--json"));

    if (cmd == QLatin1String("--help") || cmd == QLatin1String("-h") || cmd == QLatin1String("help"))
        return printHelp();
    if (cmd == QLatin1String("--version") || cmd == QLatin1String("-v")) {
        printOut(QStringLiteral("%1 %2").arg(QCoreApplication::applicationName(), QCoreApplication::applicationVersion()));
        return 0;
    }

    if (cmd == QLatin1String("status")) {
        SceneModel scene(configDir);
        QJsonArray sourcesJson;
        for (const SourceItem &s : scene.sources())
            sourcesJson.append(s.toJson());
        const QJsonObject streamJson{
            {"service", scene.streamService()},
            {"serverUrl", scene.streamServerUrl()},
            {"bitrateKbps", scene.streamBitrateKbps()},
            {"recordBackup", scene.streamRecordBackup()},
            {"hasKey", !scene.streamKey().isEmpty()},
        };
        const QJsonObject root{
            {"configPath", scene.configPath()},
            {"outputDir", scene.outputDir()},
            {"canvasWidth", scene.canvasWidth()},
            {"canvasHeight", scene.canvasHeight()},
            {"fps", scene.fps()},
            {"encoder", scene.encoder()},
            {"targetLufs", scene.targetLufs()},
            {"stream", streamJson},
            {"sources", sourcesJson},
        };
        if (json) {
            printOut(QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented)));
        } else {
            printOut(QStringLiteral("Config: %1").arg(scene.configPath()));
            const QString lufsLabel = scene.targetLufs() < 0
                                        ? QStringLiteral("%1 LUFS").arg(scene.targetLufs())
                                        : QStringLiteral("off");
            printOut(QStringLiteral("Output: %1 (%2x%3 @ %4 FPS, encoder=%5, loudness=%6)")
                         .arg(scene.outputDir())
                         .arg(scene.canvasWidth())
                         .arg(scene.canvasHeight())
                         .arg(scene.fps())
                         .arg(scene.encoder(), lufsLabel));
            printOut(QStringLiteral("Stream: %1 (%2, %3 kbps, key=%4, backup=%5)")
                         .arg(scene.streamService(), scene.streamServerUrl())
                         .arg(scene.streamBitrateKbps())
                         .arg(scene.streamKey().isEmpty() ? QStringLiteral("missing") : QStringLiteral("configured"),
                              scene.streamRecordBackup() ? QStringLiteral("yes") : QStringLiteral("no")));
            printOut(QStringLiteral("Sources (%1):").arg(scene.count()));
            for (const SourceItem &s : scene.sources()) {
                printOut(QStringLiteral("  - %1 [%2] visible=%3 filters=%4")
                             .arg(s.name, SceneModel::typeLabel(s.type),
                                  s.visible ? QStringLiteral("yes") : QStringLiteral("no"),
                                  s.filtersEnabled ? QString::number(s.filters.enabledStageCount()) : QStringLiteral("0")));
            }
        }
        return 0;
    }

    if (cmd == QLatin1String("devices")) {
        DeviceManager devices;
        devices.refreshOnceSync();
        WaylandCaptureManager wayland;
        wayland.probeOnceSync();

        if (json) {
            const QJsonObject root{
                {"audioInputs", QJsonArray::fromVariantList(devices.audioInputs())},
                {"desktopOutputs", QJsonArray::fromVariantList(devices.desktopOutputs())},
                {"cameras", QJsonArray::fromVariantList(devices.cameras())},
                {"monitors", QJsonArray::fromVariantList(wayland.monitors())},
                {"windows", QJsonArray::fromVariantList(wayland.windows())},
            };
            printOut(QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented)));
        } else {
            printOut(QStringLiteral("Audio inputs: %1").arg(devices.audioInputs().size()));
            for (const QVariant &v : devices.audioInputs())
                printOut(QStringLiteral("  - %1 (%2)").arg(v.toMap().value("name").toString(), v.toMap().value("id").toString()));
            printOut(QStringLiteral("Desktop monitors: %1").arg(devices.desktopOutputs().size()));
            for (const QVariant &v : devices.desktopOutputs())
                printOut(QStringLiteral("  - %1 (%2)").arg(v.toMap().value("name").toString(), v.toMap().value("id").toString()));
            printOut(QStringLiteral("Cameras: %1").arg(devices.cameras().size()));
            for (const QVariant &v : devices.cameras())
                printOut(QStringLiteral("  - %1").arg(v.toMap().value("name").toString()));
            printOut(QStringLiteral("Wayland displays: %1").arg(wayland.monitors().size()));
            for (const QVariant &v : wayland.monitors())
                printOut(QStringLiteral("  - %1").arg(v.toMap().value("name").toString()));
            printOut(QStringLiteral("Windows: %1").arg(wayland.windows().size()));
        }
        return 0;
    }

    if (cmd == QLatin1String("check")) {
        SceneModel scene(configDir);
        const bool hasFfmpeg = !QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty();
        const bool hasX264 = hasFfmpeg && ffmpegHasEncoder(QStringLiteral("libx264"));
        const bool hasVaapi = hasFfmpeg && ffmpegHasEncoder(QStringLiteral("h264_vaapi"))
                           && QFileInfo::exists(QStringLiteral("/dev/dri/renderD128"));
        const bool hasAac = hasFfmpeg && ffmpegHasEncoder(QStringLiteral("aac"));
        const bool hasLoudnorm = hasFfmpeg && ffmpegHasFilter(QStringLiteral("loudnorm"));
        const bool hasRtmp = hasFfmpeg && ffmpegHasProtocol(QStringLiteral("rtmp"));
        const bool hasRtmps = hasFfmpeg && ffmpegHasProtocol(QStringLiteral("rtmps"));
        const bool outputWritable = QDir().mkpath(scene.outputDir()) && QFileInfo(scene.outputDir()).isWritable();

        DeviceManager devices;
        devices.refreshOnceSync();
        WaylandCaptureManager wayland;
        wayland.probeOnceSync();

        const bool ok = hasFfmpeg && (hasX264 || hasVaapi) && hasAac && hasLoudnorm && outputWritable;
        const QJsonObject root{
            {"ok", ok},
            {"ffmpeg", hasFfmpeg},
            {"x264", hasX264},
            {"vaapi", hasVaapi},
            {"aac", hasAac},
            {"loudnorm", hasLoudnorm},
            {"rtmp", hasRtmp},
            {"rtmps", hasRtmps},
            {"outputDir", scene.outputDir()},
            {"outputWritable", outputWritable},
            {"waylandNativeCapture", wayland.nativeWaylandAvailable()},
            {"audioInputsCount", devices.audioInputs().size()},
            {"camerasCount", devices.cameras().size()},
        };

        if (json) {
            printOut(QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented)));
        } else {
            printOut(QStringLiteral("FFmpeg: %1 (vaapi=%2, x264=%3, aac=%4, loudnorm=%5, rtmps=%6)")
                         .arg(hasFfmpeg ? QStringLiteral("ok") : QStringLiteral("MISSING"),
                              hasVaapi ? QStringLiteral("yes") : QStringLiteral("no"),
                              hasX264 ? QStringLiteral("yes") : QStringLiteral("no"),
                              hasAac ? QStringLiteral("yes") : QStringLiteral("no"),
                              hasLoudnorm ? QStringLiteral("yes") : QStringLiteral("no"),
                              hasRtmps ? QStringLiteral("yes") : QStringLiteral("no")));
            printOut(QStringLiteral("Output directory (%1): %2")
                         .arg(scene.outputDir(), outputWritable ? QStringLiteral("writable") : QStringLiteral("NOT WRITABLE")));
            printOut(QStringLiteral("Wayland screencopy: %1")
                         .arg(wayland.nativeWaylandAvailable() ? QStringLiteral("yes") : QStringLiteral("fallback")));
        }
        if (!ok) {
            printErr(QStringLiteral("omacast check failed: missing required recording dependency or unwritable output folder."));
            return 1;
        }
        return 0;
    }

    if (cmd == QLatin1String("preset")) {
        const QString sub = args.value(2);
        if (sub == QLatin1String("reset") || sub == QLatin1String("mv7")) {
            SceneModel scene(configDir);
            scene.resetToDefaults();
            if (json) {
                printOut(QString::fromUtf8(QJsonDocument(QJsonObject{{"reset", true}, {"count", scene.count()}}).toJson()));
            } else {
                printOut(QStringLiteral("Reset studio defaults at %1").arg(scene.configPath()));
            }
            return 0;
        }
        printErr(QStringLiteral("Unknown preset subcommand '%1'. Expected 'reset'.").arg(sub));
        return 1;
    }

    if (cmd == QLatin1String("skill")) {
        if (args.value(2) == QLatin1String("install"))
            return installSkill();
        printErr(QStringLiteral("Unknown skill subcommand. Expected 'install'."));
        return 1;
    }

    printErr(QStringLiteral("Unknown command '%1'. Run 'omacast --help'.").arg(cmd));
    return 1;
}
