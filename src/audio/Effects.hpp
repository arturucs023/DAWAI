#pragma once
// Procesadores de efectos internos (Fase 2): EQ biquad, compresor
// feedforward con lookahead (latencia real) y delay. Todos operan sobre
// bloques interleaved en el motor de audio; ninguno simula nada.
#include "core/Project.hpp"
#include <array>
#include <cmath>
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

class EqProcessor final : public IEffect {
public:
    EqProcessor(const daw::core::EffectDef& def, int sampleRate, int channels);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "eq"; }
    double responseDbAt(double freqHz) const;
private:
    struct ChannelBands {
        BiquadState hp, lp;
        std::array<BiquadState, 4> bands;
    };
    std::vector<ChannelBands> ch_;
    double sampleRate_ = 48000;
};

class CompressorProcessor final : public IEffect {
public:
    CompressorProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "compressor"; }
    int64_t latencySamples() const override { return lookaheadSamples_; }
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
    int sampleRate_ = 48000;
};

class DelayProcessor final : public IEffect {
public:
    DelayProcessor(const daw::core::EffectDef& def, int sampleRate);
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "delay"; }
    // La vía seca no se retrasa: el retardo es el tiempo del eco (diseño).
    int64_t latencySamples() const override { return 0; }
private:
    std::vector<float> buf_; // 2 canales interleaved circular
    size_t write_ = 0;
    int delaySamples_ = 1;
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
