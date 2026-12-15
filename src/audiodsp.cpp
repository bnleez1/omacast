#include "audiodsp.h"

#include <rnnoise.h>
#include <speex/speex_preprocess.h>

#include <algorithm>
#include <cmath>

namespace {

constexpr double kPi = 3.14159265358979323846;

double linearToDb(double linear) {
    if (linear <= 1e-6)
        return -60.0;
    return std::clamp(20.0 * std::log10(linear), -60.0, 0.0);
}

double dbToLinear(double db) {
    return std::pow(10.0, db / 20.0);
}

float msCoeff(double ms, double sampleRate) {
    const double samples = std::max(1.0, (ms / 1000.0) * sampleRate);
    return static_cast<float>(1.0 - std::exp(-2.1972245773362196 / samples));
}

} // namespace

AudioFilterChain AudioFilterChain::voicePreset() {
    AudioFilterChain chain;
    chain.hpfEnabled = false;
    chain.hpfFreqHz = 80.0;

    chain.expanderEnabled = false;
    chain.expanderThresholdDb = -38.0;
    chain.expanderRatio = 2.5;
    chain.expanderRangeDb = -16.0;
    chain.expanderAttackMs = 10.0;
    chain.expanderReleaseMs = 140.0;

    chain.gateEnabled = true;
    chain.gateCloseDb = -40.0;
    chain.gateOpenDb = -35.0;
    chain.gateAttackMs = 25.0;
    chain.gateHoldMs = 200.0;
    chain.gateReleaseMs = 150.0;

    chain.suppressEnabled = true;
    chain.suppressMethod = QStringLiteral("speex");
    chain.suppressDb = -30;

    chain.eqEnabled = true;
    chain.eqLowDb = 2.0;
    chain.eqMidDb = 0.0;
    chain.eqHighDb = 0.0;

    chain.deesserEnabled = false;
    chain.deesserFreqHz = 6500.0;
    chain.deesserThresholdDb = -26.0;
    chain.deesserAmountDb = 8.0;

    chain.compEnabled = true;
    chain.compThresholdDb = -18.0;
    chain.compRatio = 4.0;
    chain.compAttackMs = 6.0;
    chain.compReleaseMs = 60.0;
    chain.compOutputGainDb = 7.0;

    chain.exciterEnabled = false;
    chain.exciterWarmth = 25.0;
    chain.exciterAir = 20.0;

    chain.gainEnabled = false;
    chain.gainDb = 0.0;

    chain.limiterEnabled = true;
    chain.limiterThresholdDb = -6.0;
    chain.limiterReleaseMs = 60.0;
    return chain;
}

AudioFilterChain AudioFilterChain::broadcastPreset() {
    AudioFilterChain chain = voicePreset();
    chain.hpfEnabled = true;
    chain.hpfFreqHz = 80.0;

    chain.expanderEnabled = false;
    chain.gateEnabled = false;

    chain.suppressEnabled = false;
    chain.suppressMethod = QStringLiteral("rnnoise");

    chain.eqEnabled = true;
    chain.eqLowDb = 0.0;
    chain.eqMidDb = -0.5;
    chain.eqHighDb = 1.0;

    chain.deesserEnabled = false;
    chain.deesserFreqHz = 6500.0;
    chain.deesserThresholdDb = -24.0;
    chain.deesserAmountDb = 6.0;

    chain.compEnabled = false;
    chain.compOutputGainDb = 0.0;

    chain.exciterEnabled = false;
    chain.exciterWarmth = 18.0;
    chain.exciterAir = 15.0;

    chain.gainEnabled = true;
    chain.gainDb = 3.0;

    chain.limiterEnabled = true;
    chain.limiterThresholdDb = -1.5;
    chain.limiterReleaseMs = 60.0;
    return chain;
}

AudioFilterChain AudioFilterChain::radioVoicePreset() {
    AudioFilterChain chain = voicePreset();
    chain.hpfEnabled = true;
    chain.hpfFreqHz = 80.0;

    chain.expanderEnabled = true;
    chain.expanderThresholdDb = -38.0;
    chain.expanderRatio = 2.5;
    chain.expanderRangeDb = -16.0;
    chain.expanderAttackMs = 10.0;
    chain.expanderReleaseMs = 140.0;

    chain.gateEnabled = false; // Expander handles room noise more naturally than a hard gate

    chain.suppressEnabled = true;
    chain.suppressMethod = QStringLiteral("rnnoise");

    chain.eqEnabled = true;
    chain.eqLowDb = 2.5;
    chain.eqMidDb = -1.5;
    chain.eqHighDb = 2.0;

    chain.deesserEnabled = true;
    chain.deesserFreqHz = 6500.0;
    chain.deesserThresholdDb = -26.0;
    chain.deesserAmountDb = 8.0;

    chain.compEnabled = true;
    chain.compThresholdDb = -18.0;
    chain.compRatio = 3.5;
    chain.compAttackMs = 8.0;
    chain.compReleaseMs = 80.0;
    chain.compOutputGainDb = 5.0;

    chain.exciterEnabled = true;
    chain.exciterWarmth = 30.0;
    chain.exciterAir = 22.0;

    chain.gainEnabled = true;
    chain.gainDb = 2.0;

    chain.limiterEnabled = true;
    chain.limiterThresholdDb = -1.5;
    chain.limiterReleaseMs = 60.0;
    return chain;
}

AudioFilterChain AudioFilterChain::podcastPreset() {
    AudioFilterChain chain = voicePreset();
    chain.hpfEnabled = true;
    chain.hpfFreqHz = 75.0;

    chain.expanderEnabled = true;
    chain.expanderThresholdDb = -40.0;
    chain.expanderRatio = 2.0;
    chain.expanderRangeDb = -12.0;
    chain.expanderAttackMs = 12.0;
    chain.expanderReleaseMs = 160.0;

    chain.gateEnabled = false;

    chain.suppressEnabled = true;
    chain.suppressMethod = QStringLiteral("rnnoise");

    chain.eqEnabled = true;
    chain.eqLowDb = 1.5;
    chain.eqMidDb = -1.0;
    chain.eqHighDb = 1.0;

    chain.deesserEnabled = true;
    chain.deesserFreqHz = 6500.0;
    chain.deesserThresholdDb = -25.0;
    chain.deesserAmountDb = 6.0;

    chain.compEnabled = true;
    chain.compThresholdDb = -20.0;
    chain.compRatio = 2.5;
    chain.compAttackMs = 12.0;
    chain.compReleaseMs = 100.0;
    chain.compOutputGainDb = 4.0;

    chain.exciterEnabled = true;
    chain.exciterWarmth = 20.0;
    chain.exciterAir = 12.0;

    chain.gainEnabled = true;
    chain.gainDb = 1.5;

    chain.limiterEnabled = true;
    chain.limiterThresholdDb = -1.5;
    chain.limiterReleaseMs = 60.0;
    return chain;
}

AudioFilterChain AudioFilterChain::noisyRoomPreset() {
    AudioFilterChain chain = voicePreset();
    chain.hpfEnabled = true;
    chain.hpfFreqHz = 100.0;

    chain.expanderEnabled = true;
    chain.expanderThresholdDb = -34.0;
    chain.expanderRatio = 3.5;
    chain.expanderRangeDb = -24.0;
    chain.expanderAttackMs = 8.0;
    chain.expanderReleaseMs = 120.0;

    chain.gateEnabled = true;
    chain.gateCloseDb = -38.0;
    chain.gateOpenDb = -32.0;
    chain.gateAttackMs = 15.0;
    chain.gateHoldMs = 180.0;
    chain.gateReleaseMs = 120.0;

    chain.suppressEnabled = true;
    chain.suppressMethod = QStringLiteral("rnnoise");

    chain.eqEnabled = true;
    chain.eqLowDb = 1.0;
    chain.eqMidDb = -1.0;
    chain.eqHighDb = 1.5;

    chain.deesserEnabled = true;
    chain.deesserFreqHz = 6500.0;
    chain.deesserThresholdDb = -24.0;
    chain.deesserAmountDb = 7.0;

    chain.compEnabled = true;
    chain.compThresholdDb = -18.0;
    chain.compRatio = 3.5;
    chain.compAttackMs = 8.0;
    chain.compReleaseMs = 80.0;
    chain.compOutputGainDb = 5.0;

    chain.exciterEnabled = false;
    chain.exciterWarmth = 15.0;
    chain.exciterAir = 10.0;

    chain.gainEnabled = true;
    chain.gainDb = 2.0;

    chain.limiterEnabled = true;
    chain.limiterThresholdDb = -1.5;
    chain.limiterReleaseMs = 60.0;
    return chain;
}

AudioFilterChain AudioFilterChain::flatPreset() {
    AudioFilterChain chain = voicePreset();
    chain.hpfEnabled = false;
    chain.expanderEnabled = false;
    chain.gateEnabled = false;
    chain.suppressEnabled = false;
    chain.eqEnabled = false;
    chain.eqLowDb = 0.0;
    chain.deesserEnabled = false;
    chain.compEnabled = false;
    chain.compOutputGainDb = 0.0;
    chain.exciterEnabled = false;
    chain.gainEnabled = false;
    chain.gainDb = 0.0;
    chain.limiterEnabled = false;
    return chain;
}

int AudioFilterChain::enabledStageCount() const {
    return (hpfEnabled ? 1 : 0) + (expanderEnabled ? 1 : 0) + (gateEnabled ? 1 : 0) + (suppressEnabled ? 1 : 0)
         + (eqEnabled ? 1 : 0) + (deesserEnabled ? 1 : 0) + (compEnabled ? 1 : 0) + (exciterEnabled ? 1 : 0)
         + (gainEnabled ? 1 : 0) + (limiterEnabled ? 1 : 0);
}

QString AudioFilterChain::presetId(bool filtersEnabled) const {
    if (!filtersEnabled && *this == flatPreset())
        return QStringLiteral("flat");
    if (filtersEnabled) {
        if (*this == broadcastPreset())
            return QStringLiteral("broadcast");
        if (*this == radioVoicePreset())
            return QStringLiteral("radio");
        if (*this == podcastPreset())
            return QStringLiteral("podcast");
        if (*this == noisyRoomPreset())
            return QStringLiteral("noisy");
        if (*this == voicePreset())
            return QStringLiteral("voice");
    }
    return QStringLiteral("custom");
}

QJsonObject AudioFilterChain::toJson() const {
    return {
        {"hpfEnabled", hpfEnabled},
        {"hpfFreqHz", hpfFreqHz},
        {"expanderEnabled", expanderEnabled},
        {"expanderThresholdDb", expanderThresholdDb},
        {"expanderRatio", expanderRatio},
        {"expanderRangeDb", expanderRangeDb},
        {"expanderAttackMs", expanderAttackMs},
        {"expanderReleaseMs", expanderReleaseMs},
        {"gateEnabled", gateEnabled},
        {"gateCloseDb", gateCloseDb},
        {"gateOpenDb", gateOpenDb},
        {"gateAttackMs", gateAttackMs},
        {"gateHoldMs", gateHoldMs},
        {"gateReleaseMs", gateReleaseMs},
        {"suppressEnabled", suppressEnabled},
        {"suppressMethod", suppressMethod},
        {"suppressDb", suppressDb},
        {"eqEnabled", eqEnabled},
        {"eqLowDb", eqLowDb},
        {"eqMidDb", eqMidDb},
        {"eqHighDb", eqHighDb},
        {"deesserEnabled", deesserEnabled},
        {"deesserFreqHz", deesserFreqHz},
        {"deesserThresholdDb", deesserThresholdDb},
        {"deesserAmountDb", deesserAmountDb},
        {"compEnabled", compEnabled},
        {"compThresholdDb", compThresholdDb},
        {"compRatio", compRatio},
        {"compAttackMs", compAttackMs},
        {"compReleaseMs", compReleaseMs},
        {"compOutputGainDb", compOutputGainDb},
        {"exciterEnabled", exciterEnabled},
        {"exciterWarmth", exciterWarmth},
        {"exciterAir", exciterAir},
        {"gainEnabled", gainEnabled},
        {"gainDb", gainDb},
        {"limiterEnabled", limiterEnabled},
        {"limiterThresholdDb", limiterThresholdDb},
        {"limiterReleaseMs", limiterReleaseMs},
    };
}

AudioFilterChain AudioFilterChain::fromJson(const QJsonObject &obj) {
    AudioFilterChain c = voicePreset();
    c.hpfEnabled = obj.value("hpfEnabled").toBool(c.hpfEnabled);
    c.hpfFreqHz = std::clamp(obj.value("hpfFreqHz").toDouble(c.hpfFreqHz), 40.0, 200.0);

    c.expanderEnabled = obj.value("expanderEnabled").toBool(c.expanderEnabled);
    c.expanderThresholdDb = std::clamp(obj.value("expanderThresholdDb").toDouble(c.expanderThresholdDb), -70.0, 0.0);
    c.expanderRatio = std::clamp(obj.value("expanderRatio").toDouble(c.expanderRatio), 1.2, 8.0);
    c.expanderRangeDb = std::clamp(obj.value("expanderRangeDb").toDouble(c.expanderRangeDb), -40.0, 0.0);
    c.expanderAttackMs = std::clamp(obj.value("expanderAttackMs").toDouble(c.expanderAttackMs), 1.0, 200.0);
    c.expanderReleaseMs = std::clamp(obj.value("expanderReleaseMs").toDouble(c.expanderReleaseMs), 20.0, 1000.0);

    c.gateEnabled = obj.value("gateEnabled").toBool(c.gateEnabled);
    c.gateCloseDb = std::clamp(obj.value("gateCloseDb").toDouble(c.gateCloseDb), -96.0, 0.0);
    c.gateOpenDb = std::clamp(obj.value("gateOpenDb").toDouble(c.gateOpenDb), -96.0, 0.0);
    c.gateAttackMs = std::clamp(obj.value("gateAttackMs").toDouble(c.gateAttackMs), 1.0, 500.0);
    c.gateHoldMs = std::clamp(obj.value("gateHoldMs").toDouble(c.gateHoldMs), 0.0, 2000.0);
    c.gateReleaseMs = std::clamp(obj.value("gateReleaseMs").toDouble(c.gateReleaseMs), 5.0, 2000.0);

    c.suppressEnabled = obj.value("suppressEnabled").toBool(c.suppressEnabled);
    const QString method = obj.value("suppressMethod").toString(c.suppressMethod);
    c.suppressMethod = (method == QLatin1String("rnnoise")) ? QStringLiteral("rnnoise") : QStringLiteral("speex");
    c.suppressDb = std::clamp(obj.value("suppressDb").toInt(c.suppressDb), -60, -5);

    c.eqEnabled = obj.value("eqEnabled").toBool(c.eqEnabled);
    c.eqLowDb = std::clamp(obj.value("eqLowDb").toDouble(c.eqLowDb), -20.0, 20.0);
    c.eqMidDb = std::clamp(obj.value("eqMidDb").toDouble(c.eqMidDb), -20.0, 20.0);
    c.eqHighDb = std::clamp(obj.value("eqHighDb").toDouble(c.eqHighDb), -20.0, 20.0);

    c.deesserEnabled = obj.value("deesserEnabled").toBool(c.deesserEnabled);
    c.deesserFreqHz = std::clamp(obj.value("deesserFreqHz").toDouble(c.deesserFreqHz), 4000.0, 10000.0);
    c.deesserThresholdDb = std::clamp(obj.value("deesserThresholdDb").toDouble(c.deesserThresholdDb), -50.0, 0.0);
    c.deesserAmountDb = std::clamp(obj.value("deesserAmountDb").toDouble(c.deesserAmountDb), 0.0, 18.0);

    c.compEnabled = obj.value("compEnabled").toBool(c.compEnabled);
    c.compThresholdDb = std::clamp(obj.value("compThresholdDb").toDouble(c.compThresholdDb), -60.0, 0.0);
    c.compRatio = std::clamp(obj.value("compRatio").toDouble(c.compRatio), 1.0, 32.0);
    c.compAttackMs = std::clamp(obj.value("compAttackMs").toDouble(c.compAttackMs), 1.0, 500.0);
    c.compReleaseMs = std::clamp(obj.value("compReleaseMs").toDouble(c.compReleaseMs), 1.0, 1000.0);
    c.compOutputGainDb = std::clamp(obj.value("compOutputGainDb").toDouble(c.compOutputGainDb), -32.0, 32.0);

    c.exciterEnabled = obj.value("exciterEnabled").toBool(c.exciterEnabled);
    c.exciterWarmth = std::clamp(obj.value("exciterWarmth").toDouble(c.exciterWarmth), 0.0, 100.0);
    c.exciterAir = std::clamp(obj.value("exciterAir").toDouble(c.exciterAir), 0.0, 100.0);

    c.gainEnabled = obj.value("gainEnabled").toBool(c.gainEnabled);
    c.gainDb = std::clamp(obj.value("gainDb").toDouble(c.gainDb), -30.0, 30.0);

    c.limiterEnabled = obj.value("limiterEnabled").toBool(c.limiterEnabled);
    c.limiterThresholdDb = std::clamp(obj.value("limiterThresholdDb").toDouble(c.limiterThresholdDb), -60.0, 0.0);
    c.limiterReleaseMs = std::clamp(obj.value("limiterReleaseMs").toDouble(c.limiterReleaseMs), 1.0, 1000.0);
    return c;
}

QVariantMap AudioFilterChain::toVariantMap() const {
    return toJson().toVariantMap();
}

AudioFilterChain AudioFilterChain::fromVariantMap(const QVariantMap &map, const AudioFilterChain &fallback) {
    QJsonObject merged = fallback.toJson();
    for (auto it = map.begin(); it != map.end(); ++it)
        merged.insert(it.key(), QJsonValue::fromVariant(it.value()));
    return fromJson(merged);
}

bool AudioFilterChain::operator==(const AudioFilterChain &other) const {
    return hpfEnabled == other.hpfEnabled
        && qFuzzyCompare(hpfFreqHz + 1.0, other.hpfFreqHz + 1.0)
        && expanderEnabled == other.expanderEnabled
        && qFuzzyCompare(expanderThresholdDb + 100.0, other.expanderThresholdDb + 100.0)
        && qFuzzyCompare(expanderRatio + 1.0, other.expanderRatio + 1.0)
        && qFuzzyCompare(expanderRangeDb + 100.0, other.expanderRangeDb + 100.0)
        && qFuzzyCompare(expanderAttackMs + 1.0, other.expanderAttackMs + 1.0)
        && qFuzzyCompare(expanderReleaseMs + 1.0, other.expanderReleaseMs + 1.0)
        && gateEnabled == other.gateEnabled
        && qFuzzyCompare(gateCloseDb + 100.0, other.gateCloseDb + 100.0)
        && qFuzzyCompare(gateOpenDb + 100.0, other.gateOpenDb + 100.0)
        && qFuzzyCompare(gateAttackMs + 1.0, other.gateAttackMs + 1.0)
        && qFuzzyCompare(gateHoldMs + 1.0, other.gateHoldMs + 1.0)
        && qFuzzyCompare(gateReleaseMs + 1.0, other.gateReleaseMs + 1.0)
        && suppressEnabled == other.suppressEnabled
        && suppressMethod == other.suppressMethod
        && suppressDb == other.suppressDb
        && eqEnabled == other.eqEnabled
        && qFuzzyCompare(eqLowDb + 100.0, other.eqLowDb + 100.0)
        && qFuzzyCompare(eqMidDb + 100.0, other.eqMidDb + 100.0)
        && qFuzzyCompare(eqHighDb + 100.0, other.eqHighDb + 100.0)
        && deesserEnabled == other.deesserEnabled
        && qFuzzyCompare(deesserFreqHz + 1.0, other.deesserFreqHz + 1.0)
        && qFuzzyCompare(deesserThresholdDb + 100.0, other.deesserThresholdDb + 100.0)
        && qFuzzyCompare(deesserAmountDb + 1.0, other.deesserAmountDb + 1.0)
        && compEnabled == other.compEnabled
        && qFuzzyCompare(compThresholdDb + 100.0, other.compThresholdDb + 100.0)
        && qFuzzyCompare(compRatio + 1.0, other.compRatio + 1.0)
        && qFuzzyCompare(compAttackMs + 1.0, other.compAttackMs + 1.0)
        && qFuzzyCompare(compReleaseMs + 1.0, other.compReleaseMs + 1.0)
        && qFuzzyCompare(compOutputGainDb + 100.0, other.compOutputGainDb + 100.0)
        && exciterEnabled == other.exciterEnabled
        && qFuzzyCompare(exciterWarmth + 1.0, other.exciterWarmth + 1.0)
        && qFuzzyCompare(exciterAir + 1.0, other.exciterAir + 1.0)
        && gainEnabled == other.gainEnabled
        && qFuzzyCompare(gainDb + 100.0, other.gainDb + 100.0)
        && limiterEnabled == other.limiterEnabled
        && qFuzzyCompare(limiterThresholdDb + 100.0, other.limiterThresholdDb + 100.0)
        && qFuzzyCompare(limiterReleaseMs + 1.0, other.limiterReleaseMs + 1.0);
}

void AudioDspProcessor::Biquad::setHighPass(double freq, double sampleRate) {
    const double w0 = 2.0 * kPi * freq / sampleRate;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double alpha = sw / std::sqrt(2.0); // 2nd-order Butterworth (Q = 1/sqrt(2))

    const double a0 = 1.0 + alpha;
    b0 = ((1.0 + cw) / 2.0) / a0;
    b1 = (-(1.0 + cw)) / a0;
    b2 = ((1.0 + cw) / 2.0) / a0;
    a1 = (-2.0 * cw) / a0;
    a2 = (1.0 - alpha) / a0;
}

void AudioDspProcessor::Biquad::setLowPass(double freq, double sampleRate) {
    const double w0 = 2.0 * kPi * freq / sampleRate;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double alpha = sw / std::sqrt(2.0);

    const double a0 = 1.0 + alpha;
    b0 = ((1.0 - cw) / 2.0) / a0;
    b1 = (1.0 - cw) / a0;
    b2 = ((1.0 - cw) / 2.0) / a0;
    a1 = (-2.0 * cw) / a0;
    a2 = (1.0 - alpha) / a0;
}

void AudioDspProcessor::Biquad::setBandPass(double freq, double q, double sampleRate) {
    const double w0 = 2.0 * kPi * freq / sampleRate;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double alpha = sw / (2.0 * q);

    const double a0 = 1.0 + alpha;
    b0 = alpha / a0;
    b1 = 0.0;
    b2 = -alpha / a0;
    a1 = (-2.0 * cw) / a0;
    a2 = (1.0 - alpha) / a0;
}

void AudioDspProcessor::Biquad::setLowShelf(double freq, double gainDb, double sampleRate) {
    const double a = std::pow(10.0, gainDb / 40.0);
    const double w0 = 2.0 * kPi * freq / sampleRate;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double sqa = std::sqrt(a);
    const double alpha = (sw / 2.0) * std::sqrt(2.0);

    const double a0 = (a + 1.0) + (a - 1.0) * cw + 2.0 * sqa * alpha;
    b0 = (a * ((a + 1.0) - (a - 1.0) * cw + 2.0 * sqa * alpha)) / a0;
    b1 = (2.0 * a * ((a - 1.0) - (a + 1.0) * cw)) / a0;
    b2 = (a * ((a + 1.0) - (a - 1.0) * cw - 2.0 * sqa * alpha)) / a0;
    a1 = (-2.0 * ((a - 1.0) + (a + 1.0) * cw)) / a0;
    a2 = ((a + 1.0) + (a - 1.0) * cw - 2.0 * sqa * alpha) / a0;
}

void AudioDspProcessor::Biquad::setPeaking(double freq, double q, double gainDb, double sampleRate) {
    const double a = std::pow(10.0, gainDb / 40.0);
    const double w0 = 2.0 * kPi * freq / sampleRate;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double alpha = sw / (2.0 * q);

    const double a0 = 1.0 + alpha / a;
    b0 = (1.0 + alpha * a) / a0;
    b1 = (-2.0 * cw) / a0;
    b2 = (1.0 - alpha * a) / a0;
    a1 = (-2.0 * cw) / a0;
    a2 = (1.0 - alpha / a) / a0;
}

void AudioDspProcessor::Biquad::setHighShelf(double freq, double gainDb, double sampleRate) {
    const double a = std::pow(10.0, gainDb / 40.0);
    const double w0 = 2.0 * kPi * freq / sampleRate;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double sqa = std::sqrt(a);
    const double alpha = (sw / 2.0) * std::sqrt(2.0);

    const double a0 = (a + 1.0) - (a - 1.0) * cw + 2.0 * sqa * alpha;
    b0 = (a * ((a + 1.0) + (a - 1.0) * cw + 2.0 * sqa * alpha)) / a0;
    b1 = (-2.0 * a * ((a - 1.0) + (a + 1.0) * cw)) / a0;
    b2 = (a * ((a + 1.0) + (a - 1.0) * cw - 2.0 * sqa * alpha)) / a0;
    a1 = (2.0 * ((a - 1.0) - (a + 1.0) * cw)) / a0;
    a2 = ((a + 1.0) - (a - 1.0) * cw - 2.0 * sqa * alpha) / a0;
}

void AudioDspProcessor::Biquad::resetState() {
    z1.fill(0.0);
    z2.fill(0.0);
}

float AudioDspProcessor::Biquad::processSample(float x, int ch) {
    const double y = b0 * x + z1[ch];
    z1[ch] = b1 * x - a1 * y + z2[ch];
    z2[ch] = b2 * x - a2 * y;
    return static_cast<float>(y);
}

AudioDspProcessor::AudioDspProcessor(int channels)
    : m_channels(std::clamp(channels, 1, 2)), m_chain(AudioFilterChain::voicePreset()) {
    reset();
}

AudioDspProcessor::~AudioDspProcessor() {
    destroySuppressors();
}

void AudioDspProcessor::setChannels(int channels) {
    const int clamped = std::clamp(channels, 1, 2);
    if (clamped == m_channels)
        return;
    m_channels = clamped;
    destroySuppressors();
    reset();
}

void AudioDspProcessor::setChain(const AudioFilterChain &chain) {
    m_chain = chain;
}

void AudioDspProcessor::setBypassed(bool bypassed) {
    m_bypassed = bypassed;
}

void AudioDspProcessor::reset() {
    m_inputFifo.clear();
    m_hpf.resetState();
    m_hpfCoeffsValid = false;
    m_expDetector = 0.0f;
    m_expGainDb = 0.0f;
    m_gateDetector = 0.0f;
    m_gateGain = 0.0f;
    m_gateOpen = false;
    m_gateHoldRemaining = 0;
    m_eqLow.resetState();
    m_eqMid.resetState();
    m_eqHigh.resetState();
    m_eqCoeffsValid = false;
    m_deessBand.resetState();
    m_deessCoeffsValid = false;
    m_deessDetector = 0.0f;
    m_deessGainDb = 0.0f;
    m_compGainDb = 0.0f;
    m_excLow.resetState();
    m_excHigh.resetState();
    m_excCoeffsValid = false;
    for (auto &ch : m_limDelay)
        ch.fill(0.0f);
    m_limNeeded.fill(1.0f);
    m_limWriteIdx = 0;
    m_limGain = 1.0f;
}

void AudioDspProcessor::destroySuppressors() {
    for (int ch = 0; ch < 2; ++ch) {
        if (m_speex[ch]) {
            speex_preprocess_state_destroy(m_speex[ch]);
            m_speex[ch] = nullptr;
        }
        if (m_rnnoise[ch]) {
            rnnoise_destroy(m_rnnoise[ch]);
            m_rnnoise[ch] = nullptr;
        }
    }
    m_activeSuppressMethod.clear();
}

void AudioDspProcessor::ensureSuppressors() {
    if (!m_chain.suppressEnabled || m_bypassed)
        return;

    const bool wantRnnoise = m_chain.suppressMethod == QLatin1String("rnnoise");
    if (wantRnnoise) {
        for (int ch = 0; ch < m_channels; ++ch) {
            if (!m_rnnoise[ch])
                m_rnnoise[ch] = rnnoise_create(nullptr);
        }
        m_activeSuppressMethod = QStringLiteral("rnnoise");
        return;
    }

    const bool recreate = (m_activeSuppressMethod != QLatin1String("speex"));
    for (int ch = 0; ch < m_channels; ++ch) {
        if (recreate && m_speex[ch]) {
            speex_preprocess_state_destroy(m_speex[ch]);
            m_speex[ch] = nullptr;
        }
        if (!m_speex[ch]) {
            m_speex[ch] = speex_preprocess_state_init(kFrameSize, kSampleRate);
            spx_int32_t denoise = 1;
            speex_preprocess_ctl(m_speex[ch], SPEEX_PREPROCESS_SET_DENOISE, &denoise);
            spx_int32_t suppress = m_chain.suppressDb;
            speex_preprocess_ctl(m_speex[ch], SPEEX_PREPROCESS_SET_NOISE_SUPPRESS, &suppress);
            m_activeSuppressDb = m_chain.suppressDb;
        } else if (m_activeSuppressDb != m_chain.suppressDb) {
            spx_int32_t suppress = m_chain.suppressDb;
            speex_preprocess_ctl(m_speex[ch], SPEEX_PREPROCESS_SET_NOISE_SUPPRESS, &suppress);
        }
    }
    m_activeSuppressDb = m_chain.suppressDb;
    m_activeSuppressMethod = QStringLiteral("speex");
}

void AudioDspProcessor::updateHpfCoefficients() {
    if (!m_hpfCoeffsValid || !qFuzzyCompare(m_hpfFreqHz + 1.0, m_chain.hpfFreqHz + 1.0)) {
        m_hpf.setHighPass(m_chain.hpfFreqHz, kSampleRate);
        m_hpfFreqHz = m_chain.hpfFreqHz;
        m_hpfCoeffsValid = true;
    }
}

void AudioDspProcessor::updateEqCoefficients() {
    if (!m_eqCoeffsValid || !qFuzzyCompare(m_eqLowDb + 100.0, m_chain.eqLowDb + 100.0)) {
        m_eqLow.setLowShelf(100.0, m_chain.eqLowDb, kSampleRate);
        m_eqLowDb = m_chain.eqLowDb;
    }
    if (!m_eqCoeffsValid || !qFuzzyCompare(m_eqMidDb + 100.0, m_chain.eqMidDb + 100.0)) {
        m_eqMid.setPeaking(1000.0, 1.0, m_chain.eqMidDb, kSampleRate);
        m_eqMidDb = m_chain.eqMidDb;
    }
    if (!m_eqCoeffsValid || !qFuzzyCompare(m_eqHighDb + 100.0, m_chain.eqHighDb + 100.0)) {
        m_eqHigh.setHighShelf(5000.0, m_chain.eqHighDb, kSampleRate);
        m_eqHighDb = m_chain.eqHighDb;
    }
    m_eqCoeffsValid = true;
}

void AudioDspProcessor::updateDeesserCoefficients() {
    if (!m_deessCoeffsValid || !qFuzzyCompare(m_deessFreqHz + 1.0, m_chain.deesserFreqHz + 1.0)) {
        m_deessBand.setBandPass(m_chain.deesserFreqHz, 2.0, kSampleRate);
        m_deessFreqHz = m_chain.deesserFreqHz;
        m_deessCoeffsValid = true;
    }
}

void AudioDspProcessor::updateExciterCoefficients() {
    if (!m_excCoeffsValid) {
        m_excLow.setLowPass(140.0, kSampleRate);
        m_excHigh.setHighPass(3500.0, kSampleRate);
        m_excCoeffsValid = true;
    }
}

void AudioDspProcessor::processBlock480(float *block) {
    if (m_bypassed)
        return;

    // 0. High-Pass Filter (Subsonic / Rumble Cut)
    if (m_chain.hpfEnabled) {
        updateHpfCoefficients();
        for (int i = 0; i < kFrameSize; ++i) {
            for (int ch = 0; ch < m_channels; ++ch)
                block[i * m_channels + ch] = m_hpf.processSample(block[i * m_channels + ch], ch);
        }
    }

    // 1. Downward Expander (gentle, natural background reduction between phrases)
    if (m_chain.expanderEnabled) {
        const float detDecay = static_cast<float>(std::exp(-1.0 / (0.015 * kSampleRate)));
        const float attackCoeff = msCoeff(m_chain.expanderAttackMs, kSampleRate);
        const float releaseCoeff = msCoeff(m_chain.expanderReleaseMs, kSampleRate);
        const float thresholdDb = static_cast<float>(m_chain.expanderThresholdDb);
        const float slope = static_cast<float>(std::max(1.0, m_chain.expanderRatio) - 1.0);
        const float rangeDb = static_cast<float>(std::min(0.0, m_chain.expanderRangeDb));

        for (int i = 0; i < kFrameSize; ++i) {
            float peak = 0.0f;
            for (int ch = 0; ch < m_channels; ++ch)
                peak = std::max(peak, std::abs(block[i * m_channels + ch]));
            m_expDetector = std::max(peak, m_expDetector * detDecay);
            const float inDb = static_cast<float>(linearToDb(m_expDetector));
            float targetGainDb = 0.0f;
            if (inDb < thresholdDb)
                targetGainDb = std::max(rangeDb, -(thresholdDb - inDb) * slope);
            const float coeff = (targetGainDb > m_expGainDb) ? attackCoeff : releaseCoeff;
            m_expGainDb += (targetGainDb - m_expGainDb) * coeff;
            const float gainLin = static_cast<float>(dbToLinear(m_expGainDb));
            for (int ch = 0; ch < m_channels; ++ch)
                block[i * m_channels + ch] *= gainLin;
        }
    }

    // 2. Noise Gate
    if (m_chain.gateEnabled) {
        const float detDecay = static_cast<float>(std::exp(-1.0 / (0.015 * kSampleRate)));
        const float attackCoeff = msCoeff(m_chain.gateAttackMs, kSampleRate);
        const float releaseCoeff = msCoeff(m_chain.gateReleaseMs, kSampleRate);
        const int holdSamples = static_cast<int>(std::round((m_chain.gateHoldMs / 1000.0) * kSampleRate));
        const double openThr = std::min(m_chain.gateOpenDb, 0.0);
        const double closeThr = std::min(m_chain.gateCloseDb, openThr);

        for (int i = 0; i < kFrameSize; ++i) {
            float peak = 0.0f;
            for (int ch = 0; ch < m_channels; ++ch)
                peak = std::max(peak, std::abs(block[i * m_channels + ch]));

            m_gateDetector = std::max(peak, m_gateDetector * detDecay);
            const double detDb = linearToDb(m_gateDetector);

            if (m_gateOpen) {
                if (detDb >= closeThr)
                    m_gateHoldRemaining = holdSamples;
                else if (m_gateHoldRemaining > 0)
                    --m_gateHoldRemaining;
                else
                    m_gateOpen = false;
            } else if (detDb >= openThr) {
                m_gateOpen = true;
                m_gateHoldRemaining = holdSamples;
            }

            const float target = m_gateOpen ? 1.0f : 0.0f;
            const float coeff = (target > m_gateGain) ? attackCoeff : releaseCoeff;
            m_gateGain += (target - m_gateGain) * coeff;
            if (m_gateGain < 1e-6f && target == 0.0f)
                m_gateGain = 0.0f;

            for (int ch = 0; ch < m_channels; ++ch)
                block[i * m_channels + ch] *= m_gateGain;
        }
    } else {
        m_gateOpen = true;
        m_gateGain = 1.0f;
    }

    // 2. Noise Suppression (SpeexDSP or RNNoise)
    if (m_chain.suppressEnabled) {
        ensureSuppressors();
        if (m_chain.suppressMethod == QLatin1String("rnnoise")) {
            std::array<float, kFrameSize> tmp{};
            for (int ch = 0; ch < m_channels; ++ch) {
                if (!m_rnnoise[ch])
                    continue;
                for (int i = 0; i < kFrameSize; ++i)
                    tmp[i] = block[i * m_channels + ch] * 32768.0f;
                rnnoise_process_frame(m_rnnoise[ch], tmp.data(), tmp.data());
                for (int i = 0; i < kFrameSize; ++i)
                    block[i * m_channels + ch] = tmp[i] / 32768.0f;
            }
        } else {
            std::array<spx_int16_t, kFrameSize> tmp{};
            for (int ch = 0; ch < m_channels; ++ch) {
                if (!m_speex[ch])
                    continue;
                for (int i = 0; i < kFrameSize; ++i) {
                    const float scaled = std::clamp(block[i * m_channels + ch] * 32767.0f, -32768.0f, 32767.0f);
                    tmp[i] = static_cast<spx_int16_t>(std::lrintf(scaled));
                }
                speex_preprocess_run(m_speex[ch], tmp.data());
                for (int i = 0; i < kFrameSize; ++i)
                    block[i * m_channels + ch] = static_cast<float>(tmp[i]) / 32768.0f;
            }
        }
    }

    // 3. 3-Band Equalizer
    if (m_chain.eqEnabled) {
        updateEqCoefficients();
        for (int i = 0; i < kFrameSize; ++i) {
            for (int ch = 0; ch < m_channels; ++ch) {
                float s = block[i * m_channels + ch];
                s = m_eqLow.processSample(s, ch);
                s = m_eqMid.processSample(s, ch);
                s = m_eqHigh.processSample(s, ch);
                block[i * m_channels + ch] = s;
            }
        }
    }

    // 5. Split-Band Dynamic De-Esser (tames harsh sibilance around 4-10 kHz)
    if (m_chain.deesserEnabled && m_chain.deesserAmountDb > 0.0) {
        updateDeesserCoefficients();
        const float detDecay = static_cast<float>(std::exp(-1.0 / (0.005 * kSampleRate)));
        const float attackCoeff = msCoeff(2.0, kSampleRate);
        const float releaseCoeff = msCoeff(45.0, kSampleRate);
        const float thresholdDb = static_cast<float>(m_chain.deesserThresholdDb);
        const float maxRedDb = static_cast<float>(m_chain.deesserAmountDb);

        for (int i = 0; i < kFrameSize; ++i) {
            float sib[2]{0.0f, 0.0f};
            float sibPeak = 0.0f;
            for (int ch = 0; ch < m_channels; ++ch) {
                sib[ch] = m_deessBand.processSample(block[i * m_channels + ch], ch);
                sibPeak = std::max(sibPeak, std::abs(sib[ch]));
            }
            m_deessDetector = std::max(sibPeak, m_deessDetector * detDecay);
            const float sibDb = static_cast<float>(linearToDb(m_deessDetector));
            const float overDb = std::max(0.0f, sibDb - thresholdDb);
            const float targetGainDb = -std::min(maxRedDb, overDb * 0.75f);
            const float coeff = (targetGainDb < m_deessGainDb) ? attackCoeff : releaseCoeff;
            m_deessGainDb += (targetGainDb - m_deessGainDb) * coeff;

            const float deltaLin = static_cast<float>(dbToLinear(m_deessGainDb)) - 1.0f;
            for (int ch = 0; ch < m_channels; ++ch)
                block[i * m_channels + ch] += sib[ch] * deltaLin;
        }
    }

    // 6. Compressor
    if (m_chain.compEnabled) {
        const float attackCoeff = msCoeff(m_chain.compAttackMs, kSampleRate);
        const float releaseCoeff = msCoeff(m_chain.compReleaseMs, kSampleRate);
        const float ratioSlope = 1.0f - 1.0f / static_cast<float>(std::max(1.0, m_chain.compRatio));
        const float thresholdDb = static_cast<float>(m_chain.compThresholdDb);
        const float makeupDb = static_cast<float>(m_chain.compOutputGainDb);

        for (int i = 0; i < kFrameSize; ++i) {
            float peak = 0.0f;
            for (int ch = 0; ch < m_channels; ++ch)
                peak = std::max(peak, std::abs(block[i * m_channels + ch]));
            const float inDb = static_cast<float>(linearToDb(peak));
            const float overDb = std::max(0.0f, inDb - thresholdDb);
            const float targetGainDb = -overDb * ratioSlope;
            const float coeff = (targetGainDb < m_compGainDb) ? attackCoeff : releaseCoeff;
            m_compGainDb += (targetGainDb - m_compGainDb) * coeff;

            const float gainLin = static_cast<float>(dbToLinear(m_compGainDb + makeupDb));
            for (int ch = 0; ch < m_channels; ++ch)
                block[i * m_channels + ch] *= gainLin;
        }
    }

    // 7. Broadcast Exciter (APHEX-style Warmth / Big Bottom + Aural Exciter Air)
    if (m_chain.exciterEnabled && (m_chain.exciterWarmth > 0.0 || m_chain.exciterAir > 0.0)) {
        updateExciterCoefficients();
        const float warmthMix = static_cast<float>((m_chain.exciterWarmth / 100.0) * 0.35);
        const float airMix = static_cast<float>((m_chain.exciterAir / 100.0) * 0.22);
        for (int i = 0; i < kFrameSize; ++i) {
            for (int ch = 0; ch < m_channels; ++ch) {
                const float x = block[i * m_channels + ch];
                const float lo = m_excLow.processSample(x, ch);
                const float hi = m_excHigh.processSample(x, ch);
                // Asymmetric soft saturation generates musical 2nd + 3rd order broadcast harmonics.
                const float loSat = std::tanh(2.2f * lo + 0.12f * lo * lo) - lo;
                const float hiSat = std::tanh(2.5f * hi + 0.10f * hi * hi) - hi;
                block[i * m_channels + ch] = x + warmthMix * (lo + loSat) + airMix * (hi + hiSat);
            }
        }
    }

    // 8. Gain (standalone make-up / broadcast level stage before limiter)
    if (m_chain.gainEnabled && !qFuzzyIsNull(m_chain.gainDb)) {
        const float gainLin = static_cast<float>(dbToLinear(m_chain.gainDb));
        const int total = kFrameSize * m_channels;
        for (int i = 0; i < total; ++i)
            block[i] *= gainLin;
    }

    // 6. Lookahead Brickwall Limiter
    if (m_chain.limiterEnabled) {
        const float ceiling = static_cast<float>(dbToLinear(m_chain.limiterThresholdDb));
        const float releaseCoeff = msCoeff(m_chain.limiterReleaseMs, kSampleRate);
        const float lookaheadStep = 1.0f / static_cast<float>(kLookaheadSamples);

        for (int i = 0; i < kFrameSize; ++i) {
            float inPeak = 0.0f;
            float delayed[2]{0.0f, 0.0f};
            for (int ch = 0; ch < m_channels; ++ch) {
                const float inSample = block[i * m_channels + ch];
                inPeak = std::max(inPeak, std::abs(inSample));
                delayed[ch] = m_limDelay[ch][m_limWriteIdx];
                m_limDelay[ch][m_limWriteIdx] = inSample;
            }

            m_limNeeded[m_limWriteIdx] = (inPeak > ceiling && inPeak > 1e-7f) ? (ceiling / inPeak) : 1.0f;
            m_limWriteIdx = (m_limWriteIdx + 1) % kLookaheadSamples;

            float windowMin = 1.0f;
            for (int k = 0; k < kLookaheadSamples; ++k)
                windowMin = std::min(windowMin, m_limNeeded[k]);

            if (windowMin < m_limGain) {
                const float delta = m_limGain - windowMin;
                m_limGain = std::max(windowMin, m_limGain - std::max(delta * lookaheadStep * 2.0f, 1e-5f));
            } else {
                m_limGain += (windowMin - m_limGain) * releaseCoeff;
            }

            float delPeak = 0.0f;
            for (int ch = 0; ch < m_channels; ++ch)
                delPeak = std::max(delPeak, std::abs(delayed[ch]));

            float appliedGain = m_limGain;
            if (delPeak * appliedGain > ceiling && delPeak > 1e-7f)
                appliedGain = ceiling / delPeak;

            for (int ch = 0; ch < m_channels; ++ch)
                block[i * m_channels + ch] = std::clamp(delayed[ch] * appliedGain, -ceiling, ceiling);
        }
    }
}

std::vector<float> AudioDspProcessor::process(const float *interleavedIn, int frameCount, AudioMeterReading *meter) {
    std::vector<float> output;
    if (!interleavedIn || frameCount <= 0)
        return output;

    const size_t totalSamples = static_cast<size_t>(frameCount) * static_cast<size_t>(m_channels);
    m_inputFifo.insert(m_inputFifo.end(), interleavedIn, interleavedIn + totalSamples);

    const size_t blockSamples = static_cast<size_t>(kFrameSize) * static_cast<size_t>(m_channels);
    const size_t blocksReady = m_inputFifo.size() / blockSamples;
    if (blocksReady == 0)
        return output;

    output.resize(blocksReady * blockSamples);
    double maxPeak = 0.0;
    double sumSq = 0.0;
    size_t sampleCounter = 0;

    for (size_t b = 0; b < blocksReady; ++b) {
        float *dst = output.data() + b * blockSamples;
        std::copy_n(m_inputFifo.data() + b * blockSamples, blockSamples, dst);
        processBlock480(dst);

        if (meter) {
            for (size_t s = 0; s < blockSamples; ++s) {
                const double v = static_cast<double>(dst[s]);
                maxPeak = std::max(maxPeak, std::abs(v));
                sumSq += v * v;
            }
            sampleCounter += blockSamples;
        }
    }

    m_inputFifo.erase(m_inputFifo.begin(), m_inputFifo.begin() + static_cast<ptrdiff_t>(blocksReady * blockSamples));

    if (meter && sampleCounter > 0) {
        meter->peakDb = linearToDb(maxPeak);
        meter->rmsDb = linearToDb(std::sqrt(sumSq / static_cast<double>(sampleCounter)));
        meter->gateOpen = m_gateOpen;
    }

    return output;
}
