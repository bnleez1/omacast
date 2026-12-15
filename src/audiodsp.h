#pragma once

#include <QJsonObject>
#include <QString>
#include <QVariantMap>
#include <array>
#include <vector>

struct SpeexPreprocessState_;
struct DenoiseState;

// Serializable configuration for the 10-stage per-source broadcast audio filter chain.
struct AudioFilterChain {
    // Stage 0: High-Pass Filter (Subsonic / Rumble Cut)
    bool hpfEnabled = false;
    double hpfFreqHz = 80.0;

    // Stage 1: Downward Expander (natural background reduction between phrases)
    bool expanderEnabled = false;
    double expanderThresholdDb = -38.0;
    double expanderRatio = 2.5;
    double expanderRangeDb = -16.0;
    double expanderAttackMs = 10.0;
    double expanderReleaseMs = 140.0;

    // Stage 2: Noise Gate
    bool gateEnabled = true;
    double gateCloseDb = -40.0;
    double gateOpenDb = -35.0;
    double gateAttackMs = 25.0;
    double gateHoldMs = 200.0;
    double gateReleaseMs = 150.0;

    // Stage 3: Noise Suppression ("speex" or "rnnoise")
    bool suppressEnabled = true;
    QString suppressMethod = QStringLiteral("speex");
    int suppressDb = -30;

    // Stage 4: 3-Band Equalizer
    bool eqEnabled = true;
    double eqLowDb = 2.0;
    double eqMidDb = 0.0;
    double eqHighDb = 0.0;

    // Stage 5: De-Esser (split-band dynamic sibilance control)
    bool deesserEnabled = false;
    double deesserFreqHz = 6500.0;
    double deesserThresholdDb = -26.0;
    double deesserAmountDb = 8.0;

    // Stage 6: Compressor
    bool compEnabled = true;
    double compThresholdDb = -18.0;
    double compRatio = 4.0;
    double compAttackMs = 6.0;
    double compReleaseMs = 60.0;
    double compOutputGainDb = 7.0;

    // Stage 7: Broadcast Exciter (APHEX-style Warmth + Air harmonic enhancer)
    bool exciterEnabled = false;
    double exciterWarmth = 25.0; // 0..100%
    double exciterAir = 20.0;    // 0..100%

    // Stage 8: Gain
    bool gainEnabled = false;
    double gainDb = 0.0;

    // Stage 9: Limiter
    bool limiterEnabled = true;
    double limiterThresholdDb = -6.0;
    double limiterReleaseMs = 60.0;

    static AudioFilterChain voicePreset();
    static AudioFilterChain broadcastPreset();
    static AudioFilterChain radioVoicePreset();
    static AudioFilterChain podcastPreset();
    static AudioFilterChain noisyRoomPreset();
    static AudioFilterChain flatPreset();

    int enabledStageCount() const;
    QString presetId(bool filtersEnabled = true) const;
    QJsonObject toJson() const;
    static AudioFilterChain fromJson(const QJsonObject &obj);
    QVariantMap toVariantMap() const;
    static AudioFilterChain fromVariantMap(const QVariantMap &map, const AudioFilterChain &fallback = voicePreset());

    bool operator==(const AudioFilterChain &other) const;
    bool operator!=(const AudioFilterChain &other) const { return !(*this == other); }
};

struct AudioMeterReading {
    double peakDb = -60.0;
    double rmsDb = -60.0;
    bool gateOpen = true;
};

// Stateful 48 kHz real-time 10-stage broadcast DSP processor
// (HPF -> Expander -> Gate -> Suppression -> 3-Band EQ -> De-Esser -> Compressor -> Exciter -> Gain -> Limiter).
class AudioDspProcessor {
public:
    static constexpr int kSampleRate = 48000;
    static constexpr int kFrameSize = 480; // 10 ms @ 48 kHz (required by SpeexDSP & RNNoise)
    static constexpr int kLookaheadSamples = 72; // 1.5 ms @ 48 kHz

    explicit AudioDspProcessor(int channels = 2);
    ~AudioDspProcessor();

    AudioDspProcessor(const AudioDspProcessor &) = delete;
    AudioDspProcessor &operator=(const AudioDspProcessor &) = delete;

    void setChannels(int channels);
    int channels() const { return m_channels; }

    void setChain(const AudioFilterChain &chain);
    const AudioFilterChain &chain() const { return m_chain; }

    void setBypassed(bool bypassed);
    bool bypassed() const { return m_bypassed; }

    void reset();

    // Feeds interleaved 48 kHz float PCM frames and returns multiples of 480 processed frames.
    std::vector<float> process(const float *interleavedIn, int frameCount, AudioMeterReading *meter = nullptr);

private:
    struct Biquad {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0;
        double a1 = 0.0, a2 = 0.0;
        std::array<double, 2> z1{0.0, 0.0};
        std::array<double, 2> z2{0.0, 0.0};

        void setHighPass(double freq, double sampleRate);
        void setLowPass(double freq, double sampleRate);
        void setBandPass(double freq, double q, double sampleRate);
        void setLowShelf(double freq, double gainDb, double sampleRate);
        void setPeaking(double freq, double q, double gainDb, double sampleRate);
        void setHighShelf(double freq, double gainDb, double sampleRate);
        void resetState();
        float processSample(float x, int ch);
    };

    void ensureSuppressors();
    void destroySuppressors();
    void updateHpfCoefficients();
    void updateEqCoefficients();
    void updateDeesserCoefficients();
    void updateExciterCoefficients();
    void processBlock480(float *block);

    int m_channels = 2;
    AudioFilterChain m_chain;
    bool m_bypassed = false;

    std::vector<float> m_inputFifo;

    // Stage 0: High-Pass Filter state
    Biquad m_hpf;
    double m_hpfFreqHz = 80.0;
    bool m_hpfCoeffsValid = false;

    // Stage 1: Downward Expander state
    float m_expDetector = 0.0f;
    float m_expGainDb = 0.0f;

    // Stage 2: Noise Gate state
    float m_gateDetector = 0.0f;
    float m_gateGain = 1.0f;
    bool m_gateOpen = true;
    int m_gateHoldRemaining = 0;

    // Stage 2: Denoisers (one per channel)
    std::array<SpeexPreprocessState_ *, 2> m_speex{nullptr, nullptr};
    std::array<DenoiseState *, 2> m_rnnoise{nullptr, nullptr};
    int m_activeSuppressDb = -30;
    QString m_activeSuppressMethod;

    // Stage 3: 3-Band EQ
    Biquad m_eqLow;
    Biquad m_eqMid;
    Biquad m_eqHigh;
    double m_eqLowDb = 0.0;
    double m_eqMidDb = 0.0;
    double m_eqHighDb = 0.0;
    bool m_eqCoeffsValid = false;

    // Stage 5: De-Esser state
    Biquad m_deessBand;
    double m_deessFreqHz = 6500.0;
    bool m_deessCoeffsValid = false;
    float m_deessDetector = 0.0f;
    float m_deessGainDb = 0.0f;

    // Stage 6: Compressor state
    float m_compGainDb = 0.0f;

    // Stage 7: Broadcast Exciter state
    Biquad m_excLow;
    Biquad m_excHigh;
    bool m_excCoeffsValid = false;

    // Stage 9: Lookahead Limiter state
    std::array<std::array<float, kLookaheadSamples>, 2> m_limDelay{};
    std::array<float, kLookaheadSamples> m_limNeeded{};
    int m_limWriteIdx = 0;
    float m_limGain = 1.0f;
};
