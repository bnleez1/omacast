#include <QDir>
#include <QFile>
#include <QImage>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPainter>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>
#include <vector>

#include "audiodsp.h"
#include "backend.h"
#include "cli.h"
#include "recorder.h"
#include "scenemodel.h"
#include "theme.h"
#include "translator.h"
#include "waylandcapture.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

std::vector<float> makeStereoSine(double freqHz, double amplitude, int frames) {
    std::vector<float> out(static_cast<size_t>(frames) * 2, 0.0f);
    for (int i = 0; i < frames; ++i) {
        const float s = static_cast<float>(amplitude * std::sin(2.0 * 3.14159265358979323846 * freqHz * i / 48000.0));
        out[static_cast<size_t>(i) * 2] = s;
        out[static_cast<size_t>(i) * 2 + 1] = s;
    }
    return out;
}

double measureRms(const std::vector<float> &samples, size_t startFrame = 0) {
    const size_t startIdx = startFrame * 2;
    if (startIdx >= samples.size())
        return 0.0;
    double sumSq = 0.0;
    const size_t count = samples.size() - startIdx;
    for (size_t i = startIdx; i < samples.size(); ++i)
        sumSq += static_cast<double>(samples[i]) * static_cast<double>(samples[i]);
    return std::sqrt(sumSq / static_cast<double>(count));
}

} // namespace

class OmacastTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void dspVoicePresetAndStages() {
        const AudioFilterChain voice = AudioFilterChain::voicePreset();
        QCOMPARE(voice.enabledStageCount(), 5);
        QCOMPARE(voice.gateCloseDb, -40.0);
        QCOMPARE(voice.gateOpenDb, -35.0);
        QCOMPARE(voice.gateAttackMs, 25.0);
        QCOMPARE(voice.gateHoldMs, 200.0);
        QCOMPARE(voice.gateReleaseMs, 150.0);
        QCOMPARE(voice.suppressMethod, QString("speex"));
        QCOMPARE(voice.eqLowDb, 2.0);
        QCOMPARE(voice.compRatio, 4.0);
        QCOMPARE(voice.compOutputGainDb, 7.0);
        QCOMPARE(voice.limiterThresholdDb, -6.0);

        // 1. Noise Gate gates -50 dBFS noise and passes -18 dBFS speech-level tone.
        AudioDspProcessor gateDsp(2);
        AudioFilterChain gateOnly = AudioFilterChain::flatPreset();
        gateOnly.gateEnabled = true;
        gateOnly.gateCloseDb = -40.0;
        gateOnly.gateOpenDb = -35.0;
        gateDsp.setChain(gateOnly);

        const auto quiet = makeStereoSine(440.0, 0.003, 4800); // ~ -50 dBFS
        const auto quietOut = gateDsp.process(quiet.data(), 4800);
        QVERIFY(measureRms(quietOut) < 0.0005);

        const auto speech = makeStereoSine(440.0, 0.125, 9600); // ~ -18 dBFS
        const auto speechOut = gateDsp.process(speech.data(), 9600);
        QVERIFY(measureRms(speechOut, 4800) > 0.06);

        // 2. 3-Band EQ +2 dB low shelf boosts 80 Hz relative to 4 kHz.
        AudioDspProcessor eqDsp(2);
        AudioFilterChain eqOnly = AudioFilterChain::flatPreset();
        eqOnly.eqEnabled = true;
        eqOnly.eqLowDb = 2.0;
        eqDsp.setChain(eqOnly);

        const auto lowIn = makeStereoSine(80.0, 0.25, 4800);
        const auto lowOut = eqDsp.process(lowIn.data(), 4800);
        const double lowGainRatio = measureRms(lowOut, 1440) / measureRms(lowIn, 1440);

        eqDsp.reset();
        const auto highIn = makeStereoSine(4000.0, 0.25, 4800);
        const auto highOut = eqDsp.process(highIn.data(), 4800);
        const double highGainRatio = measureRms(highOut, 1440) / measureRms(highIn, 1440);
        QVERIFY(lowGainRatio > highGainRatio * 1.15);

        // 3. Full voice-preset chain with Speex + RNNoise + Limiter strictly clamps 0 dBFS below -6 dBFS (~0.5012).
        AudioDspProcessor fullDsp(2);
        fullDsp.setChain(voice);
        const auto hot = makeStereoSine(300.0, 1.0, 9600);
        AudioMeterReading meter;
        const auto hotOut = fullDsp.process(hot.data(), 9600, &meter);
        float maxSample = 0.0f;
        for (float s : hotOut)
            maxSample = std::max(maxSample, std::abs(s));
        QVERIFY(maxSample <= 0.505f);
        QVERIFY(meter.peakDb <= -5.8);

        // RNNoise branch executes cleanly too.
        AudioFilterChain rnChain = voice;
        rnChain.suppressMethod = QStringLiteral("rnnoise");
        fullDsp.setChain(rnChain);
        const auto rnOut = fullDsp.process(speech.data(), 4800);
        QCOMPARE(rnOut.size(), size_t(4800) * 2);
    }

    void dspBroadcastAndRadioPresetsWithHpfAndGain() {
        const AudioFilterChain bc = AudioFilterChain::broadcastPreset();
        QCOMPARE(bc.enabledStageCount(), 4); // HPF, EQ, Gain, Limiter (RNNoise & Gate & Comp on standby)
        QCOMPARE(bc.hpfEnabled, true);
        QCOMPARE(bc.hpfFreqHz, 80.0);
        QCOMPARE(bc.gateEnabled, false);
        QCOMPARE(bc.suppressEnabled, false);
        QCOMPARE(bc.suppressMethod, QString("rnnoise"));
        QCOMPARE(bc.eqEnabled, true);
        QCOMPARE(bc.eqLowDb, 0.0);
        QCOMPARE(bc.eqMidDb, -0.5);
        QCOMPARE(bc.eqHighDb, 1.0);
        QCOMPARE(bc.compEnabled, false);
        QCOMPARE(bc.gainEnabled, true);
        QCOMPARE(bc.gainDb, 3.0);
        QCOMPARE(bc.limiterEnabled, true);
        QCOMPARE(bc.limiterThresholdDb, -1.5);
        QCOMPARE(bc.limiterReleaseMs, 60.0);

        const AudioFilterChain radio = AudioFilterChain::radioVoicePreset();
        QCOMPARE(radio.enabledStageCount(), 9); // HPF, Expander, RNNoise, EQ, De-Esser, Comp, Exciter, Gain, Limiter
        QVERIFY(radio.expanderEnabled && radio.deesserEnabled && radio.exciterEnabled && !radio.gateEnabled);
        QCOMPARE(radio.suppressMethod, QString("rnnoise"));
        QCOMPARE(radio.limiterThresholdDb, -1.5);

        const AudioFilterChain podcast = AudioFilterChain::podcastPreset();
        QCOMPARE(podcast.enabledStageCount(), 9);
        const AudioFilterChain noisy = AudioFilterChain::noisyRoomPreset();
        QCOMPARE(noisy.enabledStageCount(), 9);
        QVERIFY(noisy.gateEnabled && noisy.expanderEnabled && noisy.deesserEnabled);

        // JSON round-trip preserves all 10-stage broadcast fields.
        QCOMPARE(AudioFilterChain::fromJson(bc.toJson()), bc);
        QCOMPARE(AudioFilterChain::fromJson(radio.toJson()), radio);
        QCOMPARE(AudioFilterChain::fromJson(podcast.toJson()), podcast);
        QCOMPARE(AudioFilterChain::fromJson(noisy.toJson()), noisy);

        // Downward Expander gently attenuates -48 dBFS room noise without hard-muting it, while passing -18 dBFS speech.
        AudioDspProcessor expDsp(2);
        AudioFilterChain expOnly = AudioFilterChain::flatPreset();
        expOnly.expanderEnabled = true;
        expOnly.expanderThresholdDb = -35.0;
        expOnly.expanderRatio = 2.5;
        expOnly.expanderRangeDb = -16.0;
        expDsp.setChain(expOnly);
        const auto roomNoise = makeStereoSine(300.0, 0.004, 9600); // ~ -48 dBFS
        const auto expNoiseOut = expDsp.process(roomNoise.data(), 9600);
        const double expNoiseRatio = measureRms(expNoiseOut, 4800) / measureRms(roomNoise, 4800);
        QVERIFY2(expNoiseRatio < 0.5 && expNoiseRatio > 0.1,
                 qPrintable(QString("Expected gentle expansion (0.1..0.5), got %1").arg(expNoiseRatio)));

        expDsp.reset();
        const auto expSpeech = makeStereoSine(300.0, 0.125, 4800); // ~ -18 dBFS
        const auto expSpeechOut = expDsp.process(expSpeech.data(), 4800);
        const double expSpeechRatio = measureRms(expSpeechOut, 1440) / measureRms(expSpeech, 1440);
        QVERIFY2(expSpeechRatio > 0.95, qPrintable(QString("Expected speech unattenuated >0.95, got %1").arg(expSpeechRatio)));

        // Split-Band De-Esser attenuates harsh 6.5 kHz sibilance while leaving 400 Hz vocal body untouched.
        AudioDspProcessor deessDsp(2);
        AudioFilterChain deessOnly = AudioFilterChain::flatPreset();
        deessOnly.deesserEnabled = true;
        deessOnly.deesserFreqHz = 6500.0;
        deessOnly.deesserThresholdDb = -30.0;
        deessOnly.deesserAmountDb = 10.0;
        deessDsp.setChain(deessOnly);
        const auto sibIn = makeStereoSine(6500.0, 0.4, 4800);
        const auto sibOut = deessDsp.process(sibIn.data(), 4800);
        const double sibRatio = measureRms(sibOut, 1440) / measureRms(sibIn, 1440);
        QVERIFY2(sibRatio < 0.7, qPrintable(QString("Expected 6.5 kHz sibilance attenuated <0.7, got %1").arg(sibRatio)));

        deessDsp.reset();
        const auto bodyIn = makeStereoSine(400.0, 0.4, 4800);
        const auto bodyOut = deessDsp.process(bodyIn.data(), 4800);
        const double bodyRatio = measureRms(bodyOut, 1440) / measureRms(bodyIn, 1440);
        QVERIFY2(bodyRatio > 0.98, qPrintable(QString("Expected 400 Hz body untouched >0.98, got %1").arg(bodyRatio)));

        // Broadcast Exciter adds audible harmonic richness to low/high bands cleanly without blowing up.
        AudioDspProcessor excDsp(2);
        AudioFilterChain excOnly = AudioFilterChain::flatPreset();
        excOnly.exciterEnabled = true;
        excOnly.exciterWarmth = 40.0;
        excOnly.exciterAir = 30.0;
        excDsp.setChain(excOnly);
        const auto bassIn = makeStereoSine(100.0, 0.25, 4800);
        const auto bassOut = excDsp.process(bassIn.data(), 4800);
        QVERIFY(measureRms(bassOut, 1440) > measureRms(bassIn, 1440));

        // High-Pass Filter (80 Hz) strongly attenuates 25 Hz rumble while passing 1 kHz voice.
        AudioDspProcessor hpfDsp(2);
        AudioFilterChain hpfOnly = AudioFilterChain::flatPreset();
        hpfOnly.hpfEnabled = true;
        hpfOnly.hpfFreqHz = 80.0;
        hpfDsp.setChain(hpfOnly);

        const auto rumbleIn = makeStereoSine(25.0, 0.5, 9600);
        const auto rumbleOut = hpfDsp.process(rumbleIn.data(), 9600);
        const double rumbleRatio = measureRms(rumbleOut, 4800) / measureRms(rumbleIn, 4800);
        QVERIFY2(rumbleRatio < 0.2, qPrintable(QString("Expected 25 Hz rumble attenuated <0.2, got %1").arg(rumbleRatio)));

        hpfDsp.reset();
        const auto voiceIn = makeStereoSine(1000.0, 0.5, 4800);
        const auto voiceOut = hpfDsp.process(voiceIn.data(), 4800);
        const double voiceRatio = measureRms(voiceOut, 1440) / measureRms(voiceIn, 1440);
        QVERIFY2(voiceRatio > 0.95, qPrintable(QString("Expected 1 kHz voice ratio >0.95, got %1").arg(voiceRatio)));

        // Standalone Gain (+6.0 dB) approximately doubles RMS (~1.995x).
        AudioDspProcessor gainDsp(2);
        AudioFilterChain gainOnly = AudioFilterChain::flatPreset();
        gainOnly.gainEnabled = true;
        gainOnly.gainDb = 6.0;
        gainDsp.setChain(gainOnly);
        const auto quietIn = makeStereoSine(440.0, 0.1, 4800);
        const auto gainedOut = gainDsp.process(quietIn.data(), 4800);
        const double gainRatio = measureRms(gainedOut, 480) / measureRms(quietIn, 480);
        QVERIFY2(std::abs(gainRatio - 1.995) < 0.05, qPrintable(QString("Expected ~2.0x gain, got %1").arg(gainRatio)));

        // Broadcast preset clamps 0 dBFS peaks strictly below -1.5 dBFS (~0.8414).
        AudioDspProcessor bcDsp(2);
        bcDsp.setChain(bc);
        const auto hot = makeStereoSine(400.0, 1.0, 9600);
        AudioMeterReading meter;
        const auto hotOut = bcDsp.process(hot.data(), 9600, &meter);
        float maxSample = 0.0f;
        for (float s : hotOut)
            maxSample = std::max(maxSample, std::abs(s));
        QVERIFY2(maxSample <= 0.845f, qPrintable(QString("Expected <=0.845, got %1").arg(maxSample)));
        QVERIFY(meter.peakDb <= -1.4);
    }

    void multiSceneAddDuplicateSwitchRenameRemoveAndPersist() {
        QTemporaryDir dir;
        {
            SceneModel scene(dir.path());
            QCOMPARE(scene.sceneCount(), 1);
            QCOMPARE(scene.activeSceneIndex(), 0);
            QCOMPARE(scene.count(), 3);
            QVERIFY(!scene.removeScene(0)); // cannot remove last scene

            // Apply Broadcast Radio preset to Scene 1's mic.
            scene.applyAudioFilterPreset(QString(), QStringLiteral("broadcast"));
            QCOMPARE(scene.sourceAt(0)->filters, AudioFilterChain::broadcastPreset());
            QCOMPARE(scene.selectedFilters().value("preset").toString(), QString("broadcast"));

            // Tweaking a slider switches preset detection to "custom", then switching to "radio" persists.
            scene.setAudioFilterParam(QString(), QStringLiteral("gainDb"), 4.5);
            QCOMPARE(scene.selectedFilters().value("preset").toString(), QString("custom"));
            scene.applyAudioFilterPreset(QString(), QStringLiteral("broadcast"));
            QCOMPARE(scene.selectedFilters().value("preset").toString(), QString("broadcast"));

            // Add a blank Scene 2 and add a Text Overlay to it.
            const int s2 = scene.addScene(QString(), false);
            QCOMPARE(s2, 1);
            QCOMPARE(scene.sceneCount(), 2);
            QCOMPARE(scene.activeSceneIndex(), 1);
            QCOMPARE(scene.count(), 0);
            scene.addSource(SceneModel::TextOverlay, QStringLiteral("BRB Banner"));
            QCOMPARE(scene.count(), 1);

            // Switch back to Scene 1 and duplicate it as "Full Cam".
            scene.setActiveSceneIndex(0);
            QCOMPARE(scene.count(), 3);
            const QString origMicId = scene.sourceAt(0)->id;
            const int s3 = scene.addScene(QStringLiteral("Full Cam"), true);
            QCOMPARE(s3, 2);
            QCOMPARE(scene.sceneCount(), 3);
            QCOMPARE(scene.count(), 3);
            QVERIFY(scene.sourceAt(0)->id != origMicId);
            QCOMPARE(scene.sourceAt(0)->filters, AudioFilterChain::broadcastPreset());

            // Rename Scene 2.
            scene.renameScene(1, QStringLiteral("Intermission"));
            QCOMPARE(scene.scenesList().at(1).toMap().value("name").toString(), QString("Intermission"));
        }

        // Reload from disk and verify all 3 scenes, active index, names, and broadcast preset persisted.
        {
            SceneModel reloaded(dir.path());
            QCOMPARE(reloaded.sceneCount(), 3);
            QCOMPARE(reloaded.activeSceneIndex(), 2);
            QCOMPARE(reloaded.activeSceneName(), QString("Full Cam"));
            QCOMPARE(reloaded.sourceAt(0)->filters, AudioFilterChain::broadcastPreset());
            QCOMPARE(reloaded.selectedFilters().value("preset").toString(), QString("broadcast"));

            reloaded.setActiveSceneIndex(1);
            QCOMPARE(reloaded.activeSceneName(), QString("Intermission"));
            QCOMPARE(reloaded.count(), 1);
            QCOMPARE(reloaded.sourceAt(0)->name, QString("BRB Banner"));

            // Remove the middle scene and check remaining scenes.
            QVERIFY(reloaded.removeScene(1));
            QCOMPARE(reloaded.sceneCount(), 2);
            QCOMPARE(reloaded.activeSceneName(), QString("Full Cam"));
        }

        // Legacy v1 studio.json (sources-only) still loads into a single scene cleanly.
        QTemporaryDir legacyDir;
        QVERIFY(write(legacyDir.filePath("studio.json"),
                      R"({"version":1,"sources":[{"id":"m1","type":"microphone","name":"Mic"}]})"));
        SceneModel legacy(legacyDir.path());
        QCOMPARE(legacy.sceneCount(), 1);
        QCOMPARE(legacy.count(), 1);
        QCOMPARE(legacy.sourceAt(0)->name, QString("Mic"));
    }

    void configSavePreservesSymlinkAndCompactsHomePath() {
        QTemporaryDir repoDir;
        QTemporaryDir cfgDir;
        const QString repoFile = repoDir.filePath("studio.json");
        const QString linkFile = cfgDir.filePath("studio.json");
        QVERIFY(write(repoFile, R"({"version":2,"outputDir":"~/Videos","activeSceneIndex":0,"scenes":[{"id":"s1","name":"Scene 1","sources":[{"id":"m1","type":"microphone","name":"Mic"}]}]})"));
        QVERIFY(QFile::link(repoFile, linkFile));

        {
            SceneModel scene(cfgDir.path());
            QCOMPARE(scene.outputDir(), QDir::homePath() + QStringLiteral("/Videos"));
            scene.renameScene(0, QStringLiteral("Office Desk"));
        }

        // Symlink must remain intact and edits must have been written through to repoFile.
        QVERIFY(QFileInfo(linkFile).isSymLink());
        QCOMPARE(QFileInfo(linkFile).symLinkTarget(), repoFile);
        const QJsonObject saved = readCatalog(repoFile);
        QCOMPARE(saved.value("outputDir").toString(), QString("~/Videos"));
        QCOMPARE(saved.value("scenes").toArray().first().toObject().value("name").toString(), QString("Office Desk"));
    }

    void agentSkillIsBuiltIn() {
        QFile skill(QStringLiteral(":/SKILL.md"));
        QVERIFY(skill.open(QIODevice::ReadOnly));
        const QByteArray text = skill.readAll();
        QVERIFY(text.startsWith("---\nname: omacast\n"));
        QVERIFY(text.contains("omacast check --json"));
    }

    void canvasResizeKeepsAspectAndAltCrops() {
        QJSEngine js;
        QJSValue mod = js.importModule(":/canvasedit.mjs");
        QVERIFY2(!mod.isError(), qPrintable(mod.toString()));
        QJSValue drag = mod.property("drag");
        const auto run = [&](const QString &state, int mode, double dx, double dy, const QString &opts) {
            QJSValue r = drag.call({js.evaluate("(" + state + ")"), mode, dx, dy, js.evaluate("(" + opts + ")")});
            if (r.isError())
                qWarning() << r.toString();
            return r;
        };
        const auto near = [](const QJSValue &r, const char *key, double want) {
            return std::abs(r.property(key).toNumber() - want) < 0.01;
        };

        // A 1280x720 frame in a 640x360 box, no crop.
        const QString cam = "{x:100,y:100,w:640,h:360,frameW:1280,frameH:720}";

        // Bottom-right corner dragged mostly sideways: height follows to keep 16:9.
        QJSValue r = run(cam, 4, 160, 10, "{}");
        QVERIFY(near(r, "w", 800) && near(r, "h", 450) && near(r, "x", 100) && near(r, "y", 100));

        // Top-left corner: the bottom-right corner stays put.
        r = run(cam, 1, -160, 0, "{}");
        QVERIFY(near(r, "w", 800) && near(r, "h", 450) && near(r, "x", -60) && near(r, "y", 10));

        // Right edge: height follows and the box stays vertically centred.
        r = run(cam, 8, 160, 0, "{}");
        QVERIFY(near(r, "w", 800) && near(r, "h", 450) && near(r, "y", 55));

        // Shift: free resize, old behaviour.
        r = run(cam, 4, 160, 10, "{free:true}");
        QVERIFY(near(r, "w", 800) && near(r, "h", 370));

        // A distorted box snaps back to the source's shape on the first corner drag.
        r = run("{x:0,y:0,w:400,h:400,frameW:1280,frameH:720}", 4, 0, 0, "{}");
        QVERIFY(near(r, "w", 711.11) && near(r, "h", 400));

        // Aspect uses the cropped frame: 1280-280 = 1000 wide, 720-220 = 500 tall -> 2:1.
        r = run("{x:0,y:0,w:400,h:200,frameW:1280,frameH:720,cropLeft:280,cropTop:220}", 4, 100, 0, "{}");
        QVERIFY(near(r, "w", 500) && near(r, "h", 250));

        // Alt on the left edge: 2 px per canvas unit, so 50 units trims 100 px and the box
        // shrinks from the left while the picture stays where it was.
        r = run(cam, 7, 50, 0, "{crop:true}");
        QCOMPARE(r.property("cropLeft").toInt(), 100);
        QVERIFY(near(r, "x", 150) && near(r, "w", 590) && near(r, "h", 360));

        // Alt on the bottom-right corner trims right and bottom.
        r = run(cam, 4, -100, -60, "{crop:true}");
        QCOMPARE(r.property("cropRight").toInt(), 200);
        QCOMPARE(r.property("cropBottom").toInt(), 120);
        QVERIFY(near(r, "w", 540) && near(r, "h", 300) && near(r, "x", 100));

        // Dragging back out uncrops, but never below zero.
        r = run("{x:150,y:100,w:590,h:360,frameW:1280,frameH:720,cropLeft:100}", 7, -500, 0, "{crop:true}");
        QCOMPARE(r.property("cropLeft").toInt(), 0);
        QVERIFY(near(r, "x", 100) && near(r, "w", 640));

        // Without a frame yet there is nothing to crop against.
        r = run("{x:0,y:0,w:200,h:100}", 7, 50, 0, "{crop:true}");
        QVERIFY(near(r, "x", 0) && near(r, "w", 200));
    }

    void canvasSnapToSidesCornersCenterAndSources() {
        QJSEngine js;
        QJSValue mod = js.importModule(":/canvasedit.mjs");
        QVERIFY2(!mod.isError(), qPrintable(mod.toString()));
        QJSValue drag = mod.property("drag");
        const auto run = [&](const QString &state, int mode, double dx, double dy, const QString &opts) {
            QJSValue r = drag.call({js.evaluate("(" + state + ")"), mode, dx, dy, js.evaluate("(" + opts + ")")});
            if (r.isError())
                qWarning() << r.toString();
            return r;
        };
        const auto near = [](const QJSValue &r, const char *key, double want) {
            return std::abs(r.property(key).toNumber() - want) < 0.01;
        };

        const QString pip = "{x:200,y:200,w:400,h:225,frameW:1280,frameH:720}";

        // Dragging near top-left corner snaps flush to (0, 0) on both axes.
        QJSValue r = run(pip, 0, -188, -190, "{snap:true,snapDist:20}");
        QVERIFY(near(r, "x", 0) && near(r, "y", 0));
        QVERIFY(near(r, "snapX", 0) && near(r, "snapY", 0));

        // Dragging near bottom-right corner snaps right edge to 1920 and bottom edge to 1080.
        r = run(pip, 0, 1310, 645, "{snap:true,snapDist:20}");
        QVERIFY(near(r, "x", 1520) && near(r, "y", 855));
        QVERIFY(near(r, "snapX", 1920) && near(r, "snapY", 1080));

        // Dragging near top-right and bottom-left corners snaps flush too.
        r = run(pip, 0, 1330, -192, "{snap:true,snapDist:20}");
        QVERIFY(near(r, "x", 1520) && near(r, "y", 0));
        r = run(pip, 0, -192, 665, "{snap:true,snapDist:20}");
        QVERIFY(near(r, "x", 0) && near(r, "y", 855));

        // Dragging near canvas center snaps source center to (960, 540).
        // Target x = 960 - 200 = 760 (dx = 560), target y = 540 - 112.5 = 427.5 (dy = 227.5).
        r = run(pip, 0, 552, 236, "{snap:true,snapDist:20}");
        QVERIFY(near(r, "x", 760) && near(r, "y", 427.5));
        QVERIFY(near(r, "snapX", 960) && near(r, "snapY", 540));

        // Outside the snap threshold, position is untouched and no guides are shown.
        r = run(pip, 0, -150, -150, "{snap:true,snapDist:20}");
        QVERIFY(near(r, "x", 50) && near(r, "y", 50));
        QVERIFY(r.property("snapX").isNull() && r.property("snapY").isNull());

        // With snap disabled (Ctrl held), dragging near an edge does not snap.
        r = run(pip, 0, -195, -195, "{snap:false,snapDist:20}");
        QVERIFY(near(r, "x", 5) && near(r, "y", 5));
        QVERIFY(r.property("snapX").isNull() && r.property("snapY").isNull());

        // Snapping against another visible source's right and top edges.
        r = run(pip, 0, 108, -92, "{snap:true,snapDist:20,others:[{x:100,y:100,w:200,h:150}]}");
        QVERIFY(near(r, "x", 300) && near(r, "y", 100));
        QVERIFY(near(r, "snapX", 300) && near(r, "snapY", 100));

        // Free resize snaps dragged edges flush to canvas right/bottom.
        r = run("{x:1400,y:800,w:500,h:260,frameW:1280,frameH:720}", 4, 10, 12, "{free:true,snap:true,snapDist:20}");
        QVERIFY(near(r, "w", 520) && near(r, "h", 280));
        QVERIFY(near(r, "snapX", 1920) && near(r, "snapY", 1080));

        // Aspect-locked right-edge resize snaps right edge to 1920 and keeps 16:9.
        r = run("{x:1280,y:360,w:600,h:337.5,frameW:1280,frameH:720}", 8, 30, 0, "{snap:true,snapDist:20}");
        QVERIFY(near(r, "x", 1280) && near(r, "w", 640) && near(r, "h", 360));
        QVERIFY(near(r, "snapX", 1920));

        // Aspect-locked corner resize into the bottom-right corner snaps flush and lights both guides.
        r = run("{x:1280,y:720,w:600,h:337.5,frameW:1280,frameH:720}", 4, 32, 18, "{snap:true,snapDist:20}");
        QVERIFY(near(r, "w", 640) && near(r, "h", 360));
        QVERIFY(near(r, "snapX", 1920) && near(r, "snapY", 1080));

        // SceneModel::otherVisualRects excludes self, hidden layers, and audio-only sources.
        QTemporaryDir dir;
        SceneModel scene(dir.path());
        // Defaults: 0 = Microphone (audio), 1 = Webcam (visual), 2 = Screen Capture (visual).
        const QVariantList rects = scene.otherVisualRects(1);
        QCOMPARE(rects.size(), 1);
        QCOMPARE(rects.first().toMap().value("w").toDouble(), 1920.0);
        scene.toggleVisible(2);
        QVERIFY(scene.otherVisualRects(1).isEmpty());
    }

    void autoMonitorSkipsOmacastsOwnMonitor() {
        const QStringList two{"HDMI-A-1", "HDMI-A-2"};
        QCOMPARE(chooseAutoMonitor(two, "HDMI-A-1"), QString("HDMI-A-2"));
        QCOMPARE(chooseAutoMonitor(two, "HDMI-A-2"), QString("HDMI-A-1"));
        QCOMPARE(chooseAutoMonitor(two, QString()), QString("HDMI-A-1"));
        // With one monitor there is nothing else to pick, so Auto keeps it.
        QCOMPARE(chooseAutoMonitor({"eDP-1"}, "eDP-1"), QString("eDP-1"));
        QCOMPARE(chooseAutoMonitor({}, "eDP-1"), QString());
    }

    void legacyMicrophoneIdIsMigrated() {
        QJsonObject obj{{"type", "microphone"}, {"deviceId", "auto_mv7"}};
        const SourceItem old = SourceItem::fromJson(obj);
        QCOMPARE(old.deviceId, QString("auto_mic"));
        obj.insert("deviceId", "alsa_input.some-usb-mic");
        QCOMPARE(SourceItem::fromJson(obj).deviceId, QString("alsa_input.some-usb-mic"));
    }

    void sceneDefaultsAddTypesAndPersistence() {
        QTemporaryDir dir;
        SceneModel scene(dir.path());
        QCOMPARE(scene.count(), 3);
        QCOMPARE(scene.targetLufs(), -14);
        QCOMPARE(scene.sourceAt(0)->type, SourceItem::Type::MicrophoneAudio);
        QVERIFY(scene.sourceAt(0)->filtersEnabled);
        QCOMPARE(scene.sourceAt(0)->filters.enabledStageCount(), 5);
        QCOMPARE(scene.sourceAt(0)->filters.compRatio, 4.0);
        QCOMPARE(scene.sourceAt(1)->type, SourceItem::Type::CameraCapture);
        QCOMPARE(scene.sourceAt(1)->x, 1480.0);
        QCOMPARE(scene.sourceAt(1)->y, 770.0);
        QCOMPARE(scene.sourceAt(1)->maskShape, QStringLiteral("squircle"));
        // Flush corner snap buttons (TL/TR/BL/BR) align flush to canvas edges like OBS Studio.
        scene.placeCornerPip(1, QStringLiteral("top-left"));
        QCOMPARE(scene.sourceAt(1)->x, 0.0);
        QCOMPARE(scene.sourceAt(1)->y, 0.0);
        scene.placeCornerPip(1, QStringLiteral("top-right"));
        QCOMPARE(scene.sourceAt(1)->x, 1480.0);
        QCOMPARE(scene.sourceAt(1)->y, 0.0);
        scene.placeCornerPip(1, QStringLiteral("bottom-left"));
        QCOMPARE(scene.sourceAt(1)->x, 0.0);
        QCOMPARE(scene.sourceAt(1)->y, 770.0);
        scene.placeCornerPip(1, QStringLiteral("bottom-right"));
        QCOMPARE(scene.sourceAt(1)->x, 1480.0);
        QCOMPARE(scene.sourceAt(1)->y, 770.0);
        QCOMPARE(scene.sourceAt(2)->type, SourceItem::Type::ScreenCapture);
        QCOMPARE(scene.sourceAt(2)->maskShape, QStringLiteral("none"));
        QVERIFY(scene.sourceAt(2)->locked);

        // Add all 6 extra source types.
        scene.addSource(SceneModel::DesktopAudio, QStringLiteral("Browser Audio"), QStringLiteral("default_desktop"));
        scene.addSource(SceneModel::WindowCapture, QStringLiteral("Slides Window"), QStringLiteral("zen::Deck"));
        scene.addSource(SceneModel::ScreenCapture, QStringLiteral("Second Screen"), QStringLiteral("HDMI-A-2"));
        scene.addSource(SceneModel::ImageOverlay, QStringLiteral("Logo"), {}, QStringLiteral("/tmp/logo.png"), 400, 300);
        scene.addSource(SceneModel::MediaClip, QStringLiteral("Intro"), {}, QStringLiteral("/tmp/intro.mp4"));
        scene.addSource(SceneModel::TextOverlay, QStringLiteral("Banner"));
        QCOMPARE(scene.count(), 9);

        // Reorder and mutate geometry, filters, & loudness target, then reload from disk.
        QVERIFY(scene.moveSourceDown(0));
        scene.setSourceGeometry(0, 120.0, 240.0, 500.0, 200.0);
        scene.setAudioFilterParam(scene.sourceAt(scene.count() - 3)->id, QStringLiteral("eqLowDb"), 4.5);
        scene.setTargetLufs(14);
        QCOMPARE(scene.targetLufs(), -14);
        scene.setTargetLufs(-16);

        SceneModel reloaded(dir.path());
        QCOMPARE(reloaded.count(), 9);
        QCOMPARE(reloaded.targetLufs(), -16);
        QCOMPARE(reloaded.sourceAt(0)->x, 120.0);
        QCOMPARE(reloaded.sourceAt(0)->y, 240.0);

        reloaded.resetToDefaults();
        QCOMPARE(reloaded.targetLufs(), -14);
        QCOMPARE(reloaded.sourceAt(0)->filters.compRatio, 4.0);
    }

    void loudnormFilterParserHandlesSpeechAndSilence() {
        const QByteArray speechStderr = R"(
[Parsed_loudnorm_0 @ 0x555555555555]
{
    "input_i" : "-24.50",
    "input_tp" : "-12.10",
    "input_lra" : "4.20",
    "input_thresh" : "-35.00",
    "output_i" : "-14.00",
    "output_tp" : "-1.60",
    "output_lra" : "4.20",
    "output_thresh" : "-24.50",
    "normalization_type" : "linear",
    "target_offset" : "0.00"
}
)";
        QCOMPARE(Recorder::buildLoudnormFilter(speechStderr, -14),
                 QStringLiteral("loudnorm=I=-14:TP=-1.0:LRA=11:measured_I=-24.50:measured_TP=-12.10:measured_LRA=4.20:measured_thresh=-35.00:offset=0.00:linear=true"));
        QCOMPARE(Recorder::buildLoudnormFilter(speechStderr, 14),
                 QStringLiteral("loudnorm=I=-14:TP=-1.0:LRA=11:measured_I=-24.50:measured_TP=-12.10:measured_LRA=4.20:measured_thresh=-35.00:offset=0.00:linear=true"));
        QVERIFY(Recorder::buildLoudnormFilter(speechStderr, 0).isEmpty());

        const QByteArray silenceStderr = R"(
{
    "input_i" : "-inf",
    "input_tp" : "-inf",
    "input_lra" : "0.00",
    "input_thresh" : "-70.00",
    "target_offset" : "inf"
}
)";
        QVERIFY(Recorder::buildLoudnormFilter(silenceStderr, -14).isEmpty());

        const QByteArray subGateStderr = R"(
{
    "input_i" : "-72.00",
    "input_tp" : "-60.00",
    "input_lra" : "0.00",
    "input_thresh" : "-82.00",
    "target_offset" : "0.00"
}
)";
        QVERIFY(Recorder::buildLoudnormFilter(subGateStderr, -14).isEmpty());
        QVERIFY(Recorder::buildLoudnormFilter("not json", -14).isEmpty());
    }

    void streamSettingsPersistAndRestrictPermissions() {
        QTemporaryDir dir;
        {
            SceneModel model(dir.path());
            QCOMPARE(model.streamService(), QStringLiteral("substack"));
            QCOMPARE(model.streamServerUrl(), SceneModel::substackMuxUrl());
            QCOMPARE(model.streamBitrateKbps(), 4500);
            QCOMPARE(model.streamRecordBackup(), true);

            model.setStreamService(QStringLiteral("custom"));
            model.setStreamServerUrl(QStringLiteral("rtmps://global-live.mux.com:443/app/"));
            model.setStreamKey(QStringLiteral("mux_secret_key_12345"));
            model.setStreamBitrateKbps(6000);
            model.setStreamRecordBackup(false);
        }

        const QString cfgPath = dir.path() + QStringLiteral("/studio.json");
        QVERIFY(QFileInfo::exists(cfgPath));
        const QFile::Permissions perms = QFileInfo(cfgPath).permissions();
        QVERIFY(!(perms & QFileDevice::ReadGroup));
        QVERIFY(!(perms & QFileDevice::ReadOther));

        SceneModel reloaded(dir.path());
        QCOMPARE(reloaded.streamService(), QStringLiteral("custom"));
        QCOMPARE(reloaded.streamServerUrl(), QStringLiteral("rtmps://global-live.mux.com:443/app/"));
        QCOMPARE(reloaded.streamKey(), QStringLiteral("mux_secret_key_12345"));
        QCOMPARE(reloaded.streamBitrateKbps(), 6000);
        QCOMPARE(reloaded.streamRecordBackup(), false);
    }

    void rtmpTargetValidationAndSecretRedaction() {
        QCOMPARE(Recorder::buildRtmpTarget(QStringLiteral("rtmps://global-live.mux.com:443/app/"),
                                           QStringLiteral("/abc-123")),
                 QStringLiteral("rtmps://global-live.mux.com:443/app/abc-123"));
        QCOMPARE(Recorder::buildRtmpTarget(QStringLiteral("rtmp://global-live.mux.com:5222/app"),
                                           QStringLiteral("mykey")),
                 QStringLiteral("rtmp://global-live.mux.com:5222/app/mykey"));
        QVERIFY(Recorder::buildRtmpTarget(QStringLiteral("https://example.com/app"), QStringLiteral("key")).isEmpty());
        QVERIFY(Recorder::buildRtmpTarget(QStringLiteral("rtmps://global-live.mux.com:443/app"), QString()).isEmpty());
        QVERIFY(Recorder::buildRtmpTarget(QStringLiteral("rtmps://global-live.mux.com:443/app"),
                                          QStringLiteral("bad key")).isEmpty());

        const QString err = QStringLiteral("Connection failed to rtmps://global-live.mux.com:443/app/super_secret_99");
        const QString redacted = Recorder::redactSecret(err, QStringLiteral("super_secret_99"));
        QVERIFY(!redacted.contains(QStringLiteral("super_secret_99")));
        QVERIFY(redacted.contains(QStringLiteral("[REDACTED]")));
    }

    void rtmpFfmpegArgsBuildCorrectly() {
        const QString target = QStringLiteral("rtmps://global-live.mux.com:443/app/livekey");
        const QStringList x264Stream = Recorder::buildFfmpegArgs(
            QStringLiteral("/tmp/v.pipe"), QStringLiteral("/tmp/a.pipe"), 1920, 1080, 30, false,
            Recorder::StreamOnly, QString(), target, 4500);
        QVERIFY(x264Stream.contains(QStringLiteral("libx264")));
        QVERIFY(x264Stream.contains(QStringLiteral("zerolatency")));
        QVERIFY(x264Stream.contains(QStringLiteral("4500k")));
        QVERIFY(x264Stream.contains(QStringLiteral("9000k")));
        const int gIdx = x264Stream.indexOf(QStringLiteral("-g"));
        QVERIFY(gIdx > 0 && x264Stream.value(gIdx + 1) == QStringLiteral("60"));
        QVERIFY(x264Stream.contains(QStringLiteral("160k")));
        QVERIFY(x264Stream.contains(QStringLiteral("flv")));
        QCOMPARE(x264Stream.last(), target);

        const QStringList vaapiTee = Recorder::buildFfmpegArgs(
            QStringLiteral("/tmp/v.pipe"), QStringLiteral("/tmp/a.pipe"), 1920, 1080, 60, true,
            Recorder::StreamAndRecord, QStringLiteral("/tmp/backup.part.mp4"), target, 6000);
        QVERIFY(vaapiTee.contains(QStringLiteral("h264_vaapi")));
        QVERIFY(vaapiTee.contains(QStringLiteral("CBR")));
        const int gIdx60 = vaapiTee.indexOf(QStringLiteral("-g"));
        QVERIFY(gIdx60 > 0 && vaapiTee.value(gIdx60 + 1) == QStringLiteral("120"));
        QVERIFY(vaapiTee.contains(QStringLiteral("+global_header")));
        QVERIFY(vaapiTee.contains(QStringLiteral("tee")));
        QVERIFY(vaapiTee.last().contains(QStringLiteral("[f=flv:onfail=ignore]")));
        QVERIFY(vaapiTee.last().contains(QStringLiteral("/tmp/backup.part.mp4")));
    }

    void recorderRecordsPausesResumesAndVerifiesWithFfprobe() {
        if (QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty()
            || QStandardPaths::findExecutable(QStringLiteral("ffprobe")).isEmpty()) {
            QFAIL("ffmpeg and ffprobe are required for Recorder integration tests");
        }

        QTemporaryDir dir;
        Recorder rec;
        QSignalSpy savedSpy(&rec, &Recorder::recordingSaved);
        QSignalSpy failedSpy(&rec, &Recorder::recordingFailed);

        QVERIFY(rec.start(dir.path(), 640, 360, 30, QStringLiteral("x264")));
        QCOMPARE(rec.state(), Recorder::Recording);
        QCOMPARE(rec.targetLufs(), -14);

        const auto tone = makeStereoSine(440.0, 0.05, 48000 / 30);
        for (int i = 0; i < 22; ++i) {
            QImage frame(640, 360, QImage::Format_ARGB32);
            frame.fill(QColor(20 + i * 3, 40, 90));
            QPainter p(&frame);
            p.setPen(Qt::white);
            p.drawText(30, 40, QStringLiteral("Frame %1").arg(i));
            rec.pushFrameAndAudio(frame, tone);
        }

        rec.pause();
        QCOMPARE(rec.state(), Recorder::Paused);
        rec.resume();
        QCOMPARE(rec.state(), Recorder::Recording);

        for (int i = 22; i < 45; ++i) {
            QImage frame(640, 360, QImage::Format_ARGB32);
            frame.fill(QColor(90, 40 + i * 2, 20));
            rec.pushFrameAndAudio(frame, tone);
        }

        rec.stop();
        QTRY_COMPARE_WITH_TIMEOUT(rec.state(), Recorder::Idle, 15000);
        QVERIFY2(failedSpy.isEmpty(), qPrintable(rec.errorMessage()));
        QCOMPARE(savedSpy.count(), 1);

        const QString mp4Path = rec.lastRecordingPath();
        QVERIFY(QFileInfo::exists(mp4Path));
        QVERIFY(QFileInfo(mp4Path).size() > 2000);

        QProcess probe;
        probe.start(QStringLiteral("ffprobe"),
                    {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-show_streams"),
                     QStringLiteral("-of"), QStringLiteral("json"), mp4Path});
        QVERIFY(probe.waitForFinished(5000));
        QCOMPARE(probe.exitCode(), 0);

        const QJsonArray streams = QJsonDocument::fromJson(probe.readAllStandardOutput()).object().value("streams").toArray();
        bool hasVideo = false;
        bool hasAudio = false;
        for (const QJsonValue &v : streams) {
            const QJsonObject st = v.toObject();
            if (st.value("codec_type").toString() == QLatin1String("video")) {
                QCOMPARE(st.value("codec_name").toString(), QStringLiteral("h264"));
                QCOMPARE(st.value("width").toInt(), 640);
                QCOMPARE(st.value("height").toInt(), 360);
                hasVideo = true;
            } else if (st.value("codec_type").toString() == QLatin1String("audio")) {
                QCOMPARE(st.value("codec_name").toString(), QStringLiteral("aac"));
                QCOMPARE(st.value("sample_rate").toString(), QStringLiteral("48000"));
                hasAudio = true;
            }
        }
        QVERIFY(hasVideo);
        QVERIFY(hasAudio);

        auto measureIntegratedLufs = [](const QString &path, bool *okOut) -> double {
            *okOut = false;
            QProcess p;
            p.start(QStringLiteral("ffmpeg"),
                    {QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("info"),
                     QStringLiteral("-nostats"), QStringLiteral("-i"), path, QStringLiteral("-vn"),
                     QStringLiteral("-af"), QStringLiteral("loudnorm=I=-14:TP=-1.0:LRA=11:print_format=json"),
                     QStringLiteral("-f"), QStringLiteral("null"), QStringLiteral("-")});
            if (!p.waitForFinished(10000) || p.exitCode() != 0)
                return 0.0;
            const QByteArray err = p.readAllStandardError();
            const qsizetype keyPos = err.lastIndexOf("\"input_i\"");
            const qsizetype openPos = err.lastIndexOf('{', keyPos);
            const qsizetype closePos = err.indexOf('}', keyPos);
            if (keyPos < 0 || openPos < 0 || closePos <= openPos)
                return 0.0;
            const QJsonObject obj = QJsonDocument::fromJson(err.mid(openPos, closePos - openPos + 1)).object();
            bool parsed = false;
            const double val = obj.value("input_i").toString().toDouble(&parsed);
            *okOut = parsed && std::isfinite(val);
            return val;
        };

        bool lufsOk = false;
        const double normalizedLufs = measureIntegratedLufs(mp4Path, &lufsOk);
        QVERIFY(lufsOk);
        QVERIFY2(std::abs(normalizedLufs - (-14.0)) <= 0.5,
                 qPrintable(QStringLiteral("Expected -14.0 LUFS +/- 0.5, got %1").arg(normalizedLufs)));

        // Verify targetLufs=0 leaves raw mix un-normalized.
        QTest::qWait(1100);
        QVERIFY(rec.start(dir.path(), 640, 360, 30, QStringLiteral("x264"), 0));
        QCOMPARE(rec.targetLufs(), 0);
        for (int i = 0; i < 45; ++i) {
            QImage frame(640, 360, QImage::Format_ARGB32);
            frame.fill(QColor(30, 30, 30));
            rec.pushFrameAndAudio(frame, tone);
        }
        rec.stop();
        QTRY_COMPARE_WITH_TIMEOUT(rec.state(), Recorder::Idle, 15000);
        QVERIFY2(failedSpy.isEmpty(), qPrintable(rec.errorMessage()));
        QCOMPARE(savedSpy.count(), 2);

        bool rawOk = false;
        const double rawLufs = measureIntegratedLufs(rec.lastRecordingPath(), &rawOk);
        QVERIFY(rawOk);
        QVERIFY2(rawLufs < -20.0, qPrintable(QStringLiteral("Expected raw un-normalized audio < -20 LUFS, got %1").arg(rawLufs)));
    }

    void cliReportsStatusAndResetsPreset() {
        QTemporaryDir dir;
        QCOMPARE(Cli::run({QStringLiteral("omacast"), QStringLiteral("--help")}, dir.path()), 0);
        QCOMPARE(Cli::run({QStringLiteral("omacast"), QStringLiteral("status"), QStringLiteral("--json")}, dir.path()), 0);
        QCOMPARE(Cli::run({QStringLiteral("omacast"), QStringLiteral("preset"), QStringLiteral("reset"),
                           QStringLiteral("--json")}, dir.path()),
                 0);
        QVERIFY(QFileInfo::exists(dir.path() + QStringLiteral("/studio.json")));
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.path());
        backend.setSyntheticLookMode(true);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.addImageProvider(QStringLiteral("preview"), backend.createImageProvider());
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *recordButton = item(window->contentItem(), "recordButton");
        QVERIFY(recordButton);
        QCOMPARE(recordButton->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                 theme.accentForeground());

        auto *streamButton = item(window->contentItem(), "streamButton");
        QVERIFY(streamButton);
        QVERIFY(streamButton->property("enabled").toBool());

        auto *settingsDlg = window->findChild<QObject *>("settingsDialog");
        QVERIFY(settingsDlg);

        // Clicking Go Live without a stream key opens Studio Settings directly.
        QMetaObject::invokeMethod(streamButton, "clicked");
        QTRY_VERIFY(settingsDlg->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!settingsDlg->property("visible").toBool());

        auto *loudnessBadge = item(window->contentItem(), "loudnessBadge");
        QVERIFY(loudnessBadge);
        QCOMPARE(loudnessBadge->property("text").toString(), QStringLiteral("-14 LUFS"));

        // Ctrl+, opens Studio Settings (showing Audio Loudness and Live Stream), Escape closes it.
        QTest::keyClick(window, Qt::Key_Comma, Qt::ControlModifier);
        QTRY_VERIFY(settingsDlg->property("opened").toBool());
        auto *loudnessCombo = settingsDlg->findChild<QObject *>("loudnessCombo");
        QVERIFY(loudnessCombo);
        QCOMPARE(loudnessCombo->property("currentIndex").toInt(), 0);
        QVERIFY(settingsDlg->findChild<QObject *>("streamServiceCombo"));
        QVERIFY(settingsDlg->findChild<QObject *>("streamServerField"));
        QVERIFY(settingsDlg->findChild<QObject *>("streamKeyField"));
        QVERIFY(settingsDlg->findChild<QObject *>("streamBitrateCombo"));
        QVERIFY(settingsDlg->findChild<QObject *>("streamBackupCheck"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!settingsDlg->property("visible").toBool());

        // F opens the 5-stage Audio Filters drawer, Escape closes it.
        QTest::keyClick(window, Qt::Key_F);
        QTRY_VERIFY(window->property("filtersOpen").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!window->property("filtersOpen").toBool());

        // A opens Add Source dialog, Escape closes it.
        auto *addDlg = window->findChild<QObject *>("addSourceDialog");
        QVERIFY(addDlg);
        QTest::keyClick(window, Qt::Key_A);
        QTRY_VERIFY(addDlg->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!addDlg->property("visible").toBool());

        // M toggles mute on the selected Microphone source.
        QCOMPARE(backend.scene()->sourceAt(0)->muted, false);
        QTest::keyClick(window, Qt::Key_M);
        QTRY_COMPARE(backend.scene()->sourceAt(0)->muted, true);
        QTest::keyClick(window, Qt::Key_M);
        QTRY_COMPARE(backend.scene()->sourceAt(0)->muted, false);

        // ? opens Help shortcuts popup, Escape closes it.
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void screenWorkspacePersists() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        {
            SceneModel model(dir.path());
            int screenIdx = -1;
            for (int i = 0; i < model.count(); ++i) {
                if (model.sourceAt(i)->type == SourceItem::Type::ScreenCapture) {
                    screenIdx = i;
                    break;
                }
            }
            QVERIFY(screenIdx >= 0);
            QCOMPARE(model.sourceAt(screenIdx)->workspace, 0);
            model.setSourceProperty(screenIdx, QStringLiteral("deviceId"), QStringLiteral("HDMI-A-2"));
            model.setSourceProperty(screenIdx, QStringLiteral("workspace"), 17);
            QCOMPARE(model.sourceAt(screenIdx)->workspace, 17);
            model.setSelectedIndex(screenIdx);
            QCOMPARE(model.selectedSource().value(QStringLiteral("workspace")).toInt(), 17);
        }
        {
            SceneModel reloaded(dir.path());
            int screenIdx = -1;
            for (int i = 0; i < reloaded.count(); ++i) {
                if (reloaded.sourceAt(i)->type == SourceItem::Type::ScreenCapture) {
                    screenIdx = i;
                    break;
                }
            }
            QVERIFY(screenIdx >= 0);
            QCOMPARE(reloaded.sourceAt(screenIdx)->deviceId, QStringLiteral("HDMI-A-2"));
            QCOMPARE(reloaded.sourceAt(screenIdx)->workspace, 17);
        }
    }
};

QTEST_MAIN(OmacastTests)
#include "omacast_tests.moc"
