#pragma once
// Biblioteca DSP compartida (Fase 2B.6): algoritmos reales de los 18
// procesadores internos, filtros RBJ y utilidades de efectos. Sin dependencia
// de Project/EffectDef, sin Qt y sin asignaciones en process().
//
// Los parametros se configuran FUERA de RT con configure()/setParam(). Los
// parametros estructurales (lookahead de compresor, tamano de reverb, stages
// de phaser) se fijan en prepare()/configure(); el resto son hot params.
#include "dsp/DspPrimitives.hpp"
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace daw::dsp {

struct BiquadState {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    double process(double x) {
        double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        return y;
    }
    double magnitudeAt(double freqHz, double sampleRate) const;
};

enum class FilterMode { Lowpass, Highpass, Bandpass, Notch, LowShelf, HighShelf, Peak };

BiquadState makePeaking(double freqHz, double gainDb, double q, double sampleRate);
BiquadState makeHighpass(double freqHz, double q, double sampleRate);
BiquadState makeLowpass(double freqHz, double q, double sampleRate);
BiquadState makeBandpass(double freqHz, double q, double sampleRate);
BiquadState makeNotch(double freqHz, double q, double sampleRate);
BiquadState makeLowShelf(double freqHz, double gainDb, double q, double sampleRate);
BiquadState makeHighShelf(double freqHz, double gainDb, double q, double sampleRate);
BiquadState makeFilter(FilterMode mode, double freqHz, double gainDb, double q, double sampleRate);

// Procesador comun: estado mutable, sin dependencias del proyecto.
class EffectProcessor {
public:
    virtual ~EffectProcessor() = default;
    virtual const char* kind() const = 0;
    virtual void prepare(int sampleRate, int channels, int maxBlockFrames) = 0;
    // Configuracion inicial/estructural; puede asignar memoria. No llamar en RT.
    virtual void configure(const std::map<std::string, double>& params) = 0;
    // Cambio de parametro en caliente (sin asignaciones ni bloqueos en los
    // procesadores nativos). Los parametros estructurales se ignoran aqui.
    virtual void setParam(const std::string& name, double value) = 0;
    virtual void reset() = 0;
    // Procesa in-place. `channels` es 1 o 2; los buffers deben estar preparados.
    virtual void process(float* interleaved, int frames, int channels) = 0;
    virtual int64_t latencySamples() const { return 0; }
    virtual void setSidechainBuffer(const float* /*interleaved*/, int /*frames*/) {}
    virtual double lastGainReductionDb() const { return 0.0; }
    virtual double maxGainReductionDb() const { return 0.0; }
    virtual double responseDbAt(double /*freqHz*/) const { return 0.0; }
};

// 18 procesadores internos migrados (mismos algoritmos que el camino legacy).
std::unique_ptr<EffectProcessor> createEffectProcessor(const std::string& kind, int sampleRate, int channels,
                                                       const std::map<std::string, double>& params = {});
bool isDspEffectKind(const std::string& kind);
std::vector<std::string> dspEffectKinds();

// Filtro RBJ configurable con parametros hot (cutoff, resonance, gainDb).
class FilterDsp final : public EffectProcessor {
public:
    explicit FilterDsp(FilterMode mode) : mode_(mode) {}
    const char* kind() const override { return "filter"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override;
    void configure(const std::map<std::string, double>& params) override;
    void setParam(const std::string& name, double value) override;
    // Setters directos para la ruta RT (evitan construir std::string temporales).
    void setCutoffHz(double value) { cutoffHz_ = value; dirty_ = true; }
    void setQ(double value) { resonance_ = value; dirty_ = true; }
    void setGainDb(double value) { gainDb_ = value; dirty_ = true; }
    void reset() override;
    void process(float* interleaved, int frames, int channels) override;
    double responseDbAt(double freqHz) const override;
    double cutoff() const { return cutoffHz_; }
private:
    void recompute();
    FilterMode mode_ = FilterMode::Lowpass;
    double cutoffHz_ = 1000.0;
    double resonance_ = 0.70710678;
    double gainDb_ = 0.0;
    int sampleRate_ = 48000;
    std::array<BiquadState, 2> bands_{};
    bool dirty_ = true;
};

// Delay estereo con tiempos independientes L/R, feedback y cross-feedback.
class StereoDelayDsp final : public EffectProcessor {
public:
    const char* kind() const override { return "stereo-delay"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override;
    void configure(const std::map<std::string, double>& params) override;
    void setParam(const std::string& name, double value) override;
    void reset() override;
    void process(float* interleaved, int frames, int channels) override;
private:
    int sampleRate_ = 48000;
    int maxDelay_ = 1;
    std::vector<float> buf_; // 2 canales de maxDelay_
    size_t write_ = 0;
    double delayLeftMs_ = 250.0, delayRightMs_ = 375.0;
    double feedback_ = 0.3, crossFeedback_ = 0.0, mix_ = 0.3;
};

// Expansor descendente simple con umbral, ratio, ataque, release y rango.
class ExpanderDsp final : public EffectProcessor {
public:
    const char* kind() const override { return "expander"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override;
    void configure(const std::map<std::string, double>& params) override;
    void setParam(const std::string& name, double value) override;
    void reset() override;
    void process(float* interleaved, int frames, int channels) override;
    double lastGainReductionDb() const override { return lastGr_; }
private:
    double thresholdDb_ = -40.0, ratio_ = 2.0, rangeDb_ = 40.0;
    double attackCoeff_ = 0.99, releaseCoeff_ = 0.999;
    double envDb_ = -120.0, gainDb_ = 0.0, lastGr_ = 0.0;
    int sampleRate_ = 48000;
};

std::unique_ptr<EffectProcessor> createFreeFilter(FilterMode mode, int sampleRate, int channels,
                                                   const std::map<std::string, double>& params = {});

} // namespace daw::dsp
