#pragma once
// Procesadores de efectos internos (Fase 2): EQ biquad, compresor
// feedforward con lookahead (latencia real) y delay. Todos operan sobre
// bloques interleaved en el motor de audio; ninguno simula nada.
#include "core/Project.hpp"
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace daw::audio {

struct BiquadState {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    double process(double x) {
        double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        return y;
    }
    double magnitudeAt(double freqHz, double sampleRate) const {
        double w = 2.0 * 3.14159265358979323846 * freqHz / sampleRate;
        double cw = std::cos(w), sw = std::sin(w);
        double re1 = b0 + b1 * cw + b2 * (2 * cw * cw - 1);
        double im1 = -(b1 * sw + b2 * 2 * sw * cw);
        double re2 = 1 + a1 * cw + a2 * (2 * cw * cw - 1);
        double im2 = -(a1 * sw + a2 * 2 * sw * cw);
        double num = re1 * re1 + im1 * im1;
        double den = re2 * re2 + im2 * im2;
        return den > 0 ? std::sqrt(num / den) : 0.0;
    }
};

// Coeficientes RBJ (Audio EQ Cookbook), normalizados.
BiquadState makePeaking(double freqHz, double gainDb, double q, double sampleRate);
BiquadState makeHighpass(double freqHz, double q, double sampleRate);
BiquadState makeLowpass(double freqHz, double q, double sampleRate);

class IEffect {
public:
    virtual ~IEffect() = default;
    virtual void process(float* interleaved, int frames, int channels) = 0;
    virtual void reset() {}
    virtual int64_t latencySamples() const { return 0; }
    virtual std::string kind() const = 0;
    // Plugins externos (Fase 3): valor normalizado 0..1, aplicado en el
    // siguiente bloque por los wrappers. Sin efecto en procesadores internos.
    virtual void setParamNormalized(uint32_t /*paramId*/, double /*value*/) {}
    // Senal de referencia para sidechain (compresor): buffer estereo del bloque anterior.
    virtual void setSidechainBuffer(const float* /*interleaved*/, int /*frames*/) {}
    // Contexto de transporte para wrappers de plugin (ppq en negras).
    virtual void setContext(double /*ppqQuarters*/, double /*tempoBpm*/, int /*num*/, int /*den*/) {}
    // Editor nativo (solo wrappers de plugin).
    virtual bool captureState(std::string& /*outBase64*/, std::string& error) {
        error = "este procesador no captura estado";
        return false;
    }
    virtual bool openEditor(void* /*parentHwnd*/, std::string& error) {
        error = "este procesador no tiene editor";
        return false;
    }
    virtual void closeEditor() {}
    virtual bool editorOpen() const { return false; }
};

// ---- Fase 6: efectos nativos adicionales (declaraciones; impl. en Effects.cpp) ----
class LimiterProcessor final : public IEffect {
public:
    LimiterProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "limiter"; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    double thresholdDb_ = -6, ceilingDb_ = -0.3, gainLinear_ = 1, makeupLinear_ = 1, gainState_ = 1;
    double releaseCoeff_ = 0.999;
    int sampleRate_ = 48000;
};

class GateProcessor final : public IEffect {
public:
    GateProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "gate"; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    double thresholdDb_ = -40, attackCoeff_ = 0.9, releaseCoeff_ = 0.999, holdSamples_ = 0, closedGain_ = 0.001;
    double env_ = 0, gain_ = 0;
    int64_t holdLeft_ = 0;
    int sampleRate_ = 48000;
};

class ChorusProcessor final : public IEffect {
public:
    ChorusProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "chorus"; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    double rateHz_ = 0.8, depthMs_ = 7, mix_ = 0.5, feedback_ = 0.3;
    std::vector<float> buf_;
    size_t write_ = 0;
    double lfoPhase_ = 0;
    int bufLen_ = 1;
    int sampleRate_ = 48000;
};

class FlangerProcessor final : public IEffect {
public:
    FlangerProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "flanger"; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    double rateHz_ = 0.3, depthMs_ = 2, feedback_ = 0.5, mix_ = 0.5;
    std::vector<float> buf_;
    size_t write_ = 0;
    double lfoPhase_ = 0;
    int bufLen_ = 1;
    int sampleRate_ = 48000;
};

class PhaserProcessor final : public IEffect {
public:
    PhaserProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "phaser"; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    struct StageState { double x1 = 0, y1 = 0; };
    double rateHz_ = 0.3, depth_ = 0.7, feedback_ = 0.3, mix_ = 0.5;
    int stages_ = 4;
    std::vector<std::array<StageState, 2>> stagesState_;
    double fbPrev_[2] = {0, 0};
    double lfoPhase_ = 0;
    int sampleRate_ = 48000;
};

class ReverbProcessor final : public IEffect {
public:
    ReverbProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "reverb"; }
    int64_t latencySamples() const override { return predelaySamples_; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    struct Comb { std::vector<float> buf; size_t idx = 0; double filter = 0; int len = 0; };
    double size_ = 0.6, damping_ = 0.5, wet_ = 0.35, width_ = 1.0;
    int64_t predelaySamples_ = 0;
    std::vector<float> predelayBuf_;
    size_t predelayWrite_ = 0;
    std::array<std::array<Comb, 8>, 2> combs_;
    std::array<std::array<std::vector<float>, 4>, 2> allpassBufs_;
    std::array<std::array<size_t, 4>, 2> allpassIdx_{{}};
    int sampleRate_ = 48000;
};

class SaturationProcessor final : public IEffect {
public:
    SaturationProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "saturation"; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    double driveDb_ = 6, mode_ = 0, mix_ = 1, outputLinear_ = 1;
    int sampleRate_ = 48000;
};

class DistortionProcessor final : public IEffect {
public:
    DistortionProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "distortion"; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    double driveDb_ = 12, toneHz_ = 6000, toneCoeff_ = 0.5, mix_ = 1, outputLinear_ = 1;
    double lpState_[2] = {0, 0};
    int sampleRate_ = 48000;
};

class ClipperProcessor final : public IEffect {
public:
    ClipperProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "clipper"; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    double thresholdDb_ = -6, ceilingDb_ = -0.3, kneeDb_ = 6;
    int sampleRate_ = 48000;
};

class StereoImagerProcessor final : public IEffect {
public:
    StereoImagerProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "stereo-imager"; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    double width_ = 1;
    int sampleRate_ = 48000;
};

class TransientShaperProcessor final : public IEffect {
public:
    TransientShaperProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "transient-shaper"; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    double attackAmt_ = 0, sustainAmt_ = 0;
    double fastEnv_ = 0, slowEnv_ = 0, gainState_ = 1;
    int sampleRate_ = 48000;
};

class MultibandCompressorProcessor final : public IEffect {
public:
    MultibandCompressorProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "multiband-compressor"; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    double f1_ = 200, f2_ = 4000, thresholdDb_ = -18, ratio_ = 3, kneeDb_ = 6;
    double attackCoeff_ = 0.99, releaseCoeff_ = 0.999;
    double bandGainDb_[3] = {0, 0, 0}, makeupLinear_ = 1;
    double lpA_[2] = {0, 0}, lpB_[2] = {0, 0};
    double grState_[3] = {0, 0, 0};
    int sampleRate_ = 48000;
};

class DynamicEqProcessor final : public IEffect {
public:
    DynamicEqProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "dynamic-eq"; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    double freqHz_ = 3000, maxGainDb_ = 6, q_ = 1, thresholdDb_ = -30, rangeDb_ = 12;
    std::array<BiquadState, 2> bands_{};
    double envDb_ = -60;
    int sampleRate_ = 48000;
};

class DeEsserProcessor final : public IEffect {
public:
    DeEsserProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "de-esser"; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    double freqHz_ = 6000, thresholdDb_ = -24, ratio_ = 4, kneeDb_ = 6;
    double attackCoeff_ = 0.99, releaseCoeff_ = 0.999, gainDbState_ = 0;
    double hpState_[2] = {0, 0};
    int sampleRate_ = 48000;
};

class TapeProcessor final : public IEffect {
public:
    TapeProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "tape"; }
    int64_t latencySamples() const override { return baseDelay_; }
    void setParamNormalized(uint32_t id, double v) override;
private:
    double wowDepthMs_ = 1.5, flutterDepthMs_ = 0.3, driveDb_ = 4, toneHz_ = 12000, mix_ = 1;
    int baseDelay_ = 240;
    std::vector<float> buf_;
    size_t write_ = 0;
    double lfoPhase_ = 0, lpState_[2] = {0, 0};
    int sampleRate_ = 48000;
};

class EqProcessor final : public IEffect {
public:
    EqProcessor(const daw::core::EffectDef& def, int sampleRate, int channels);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "eq"; }
    double responseDbAt(double freqHz) const;
    void setParamNormalized(uint32_t id, double v) override;
private:
    struct ChannelBands {
        BiquadState hp, lp;
        std::array<BiquadState, 4> bands;
    };
    void recompute();
    std::vector<ChannelBands> ch_;
    std::map<std::string, double> params_;
    bool dirty_ = true;
    double sampleRate_ = 48000;
};

class CompressorProcessor final : public IEffect {
public:
    CompressorProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "compressor"; }
    int64_t latencySamples() const override { return lookaheadSamples_; }
    void setSidechainBuffer(const float* interleaved, int frames) override;
    void setParamNormalized(uint32_t id, double v) override;
    double lastGainReductionDb() const { return lastGrDb_; }
    double maxGainReductionDb() const { return maxGrDb_; }
private:
    double thresholdDb_, ratio_, kneeDb_, makeupLinear_;
    double attackCoeff_, releaseCoeff_;
    double gainDbState_ = 0.0; // ≤ 0 (reducción aplicada, sin makeup)
    double lastGrDb_ = 0.0;
    double maxGrDb_ = 0.0;
    int64_t lookaheadSamples_ = 0;
    std::vector<float> delayBuf_; // interleaved-delay (2ch)
    size_t delayWrite_ = 0;
    std::vector<float> sidechainBuf_;
    size_t sidechainBufSamples_ = 0; // muestras estereo validas del bloque actual
    bool sidechainActive_ = false;
    int sampleRate_ = 48000;
};

class DelayProcessor final : public IEffect {
public:
    DelayProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "delay"; }
    void setParamNormalized(uint32_t id, double v) override;
    // La vía seca no se retrasa: el retardo es el tiempo del eco (diseño).
    int64_t latencySamples() const override { return 0; }
private:
    std::vector<float> buf_; // 2 canales interleaved circular
    size_t write_ = 0;
    int delaySamples_ = 1;
    double delayMs_ = 250;
    int sampleRate_ = 48000;
    double feedback_ = 0.3;
    double mix_ = 0.3;
};

struct ChainEntry {
    daw::core::Id id = 0;
    std::string kind;
    bool enabled = true;
    std::unique_ptr<IEffect> proc;
};

class EffectChain {
public:
    bool init(const std::vector<daw::core::EffectDef>& defs, int sampleRate, int channels, std::string& error);
    void process(float* interleaved, int frames, int channels);
    void reset();
    int64_t latencySamples() const;
    double maxGainReductionDb() const { return maxGrDb_; }
    const std::vector<ChainEntry>& entries() const { return entries_; }
    const EqProcessor* eqAt(size_t index) const;
private:
    std::vector<ChainEntry> entries_;
    double maxGrDb_ = 0.0;
};

} // namespace daw::audio
