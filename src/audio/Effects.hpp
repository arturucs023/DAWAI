#pragma once
// Procesadores de efectos internos (Fase 2B.6): los 18 algoritmos legacy se
// migraron a dawdsp (src/dsp/EffectsDsp.*). Este header conserva la fachada
// EffectChain/IEffect usada por el renderer y los hosts VST3/CLAP existentes.
#include "core/Project.hpp"
#include "dsp/EffectsDsp.hpp"
#include "graph/GraphCompiler.hpp"
#include "json/Json.hpp"
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace daw::audio {

using BiquadState = daw::dsp::BiquadState;

// Coeficientes RBJ (delegados a dawdsp para una unica implementacion).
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
    // Valor normalizado 0..1 (automatizacion legacy por indice de parametro).
    virtual void setParamNormalized(uint32_t /*paramId*/, double /*value*/) {}
    // Sidechain del bloque actual (compresor/FX Grid).
    virtual void setSidechainBuffer(const float* /*interleaved*/, int /*frames*/) {}
    // Contexto de transporte para wrappers de plugin y FX Grid.
    virtual void setContext(double /*ppqQuarters*/, double /*tempoBpm*/, int /*num*/, int /*den*/) {}
    // Contexto de bloque (posicion absoluta en muestras) para FX Grid.
    virtual void setBlockTiming(int64_t /*startSampleAbs*/) {}
    // Automatizacion de lanes fxgridMacro/fxgridParam (valor normalizado 0..1).
    virtual void setFxGridAutomation(const std::string& /*target*/, const std::string& /*key*/,
                                     double /*normalized*/) {}
    // Parametro hot por indices del plan compilado (cola SPSC del GraphRuntime).
    virtual bool stageFxGridParameterByIndex(int /*nodeIndex*/, int /*paramIndex*/, double /*realValue*/) {
        return false;
    }
    virtual const daw::graph::CompiledGraph* fxGridPlan() const { return nullptr; }
    virtual double lastGainReductionDb() const { return 0.0; }
    virtual double responseDbAt(double /*freqHz*/) const { return 0.0; }
    // Telemetria real de nodos internos FX Grid (llamada en hilo control).
    virtual void appendFxGridLevels(json::Value& /*levels*/, int64_t /*effectId*/, int64_t /*trackId*/,
                                    const std::string& /*scope*/) const {}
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

// Fachada legacy de EQ usada por effects.response (misma implementacion dawdsp).
class EqProcessor final : public IEffect {
public:
    EqProcessor(const daw::core::EffectDef& def, int sampleRate, int channels);
    ~EqProcessor() override;
    void process(float* interleaved, int frames, int channels) override;
    void reset() override;
    std::string kind() const override { return "eq"; }
    double responseDbAt(double freqHz) const override;
    void setParamNormalized(uint32_t id, double v) override;
private:
    std::unique_ptr<daw::dsp::EffectProcessor> proc_;
};

struct ChainEntry {
    daw::core::Id id = 0;
    std::string kind;
    bool enabled = true;
    std::unique_ptr<IEffect> proc;
};

class EffectChain {
public:
    // `project` es necesario para resolver dispositivos kind=="fxgrid".
    bool init(const std::vector<daw::core::EffectDef>& defs, int sampleRate, int channels,
              std::string& error, const daw::core::Project* project = nullptr);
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

// Fabrica de dispositivos FX Grid (implementada en audio/FxGridRuntime.cpp).
std::unique_ptr<IEffect> createFxGridEffectProcessor(const daw::core::FxGridInstance& fx, int sampleRate,
                                                     int maxBlockFrames, std::string& error, bool applyPdc = true);

} // namespace daw::audio
