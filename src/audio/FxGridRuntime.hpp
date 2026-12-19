#pragma once
// Plan compilado y dispositivo runtime de FX Grid (Fase 2B.6). Reutiliza
// dawgraph (NodeRegistry/GraphValidation/GraphCompiler/GraphRuntime) y dawdsp.
#include "audio/Effects.hpp"
#include "core/FxGridModel.hpp"
#include "graph/GraphCompiler.hpp"
#include "graph/GraphValidation.hpp"
#include <memory>
#include <string>
#include <vector>

namespace daw::audio {

struct FxGridPlanResult {
    bool ok = false;
    std::shared_ptr<const daw::graph::CompiledGraph> graph;
    std::vector<daw::core::FxGridValidationIssue> fxErrors;
    std::vector<daw::graph::GraphError> compileErrors;
    std::string message;
    int64_t outputLatencySamples = 0;
};

FxGridPlanResult compileFxGridPlan(const daw::core::FxGridInstance& fx, int sampleRate, int maxBlockFrames = 8192,
                                   bool applyPdc = true);
int64_t fxGridLatencySamples(const daw::core::FxGridInstance& fx, int sampleRate);

// Fabrica IEffect para EffectChain/BlockRenderer. El procesador posee su
// propio GraphRuntime (estado DSP independiente por instancia).
std::unique_ptr<IEffect> createFxGridEffectProcessor(const daw::core::FxGridInstance& fx, int sampleRate,
                                                     int maxBlockFrames, std::string& error, bool applyPdc);

// Registro del puente de plugins (Fase 2B.6).
void ensureFxPluginHostBridge();

} // namespace daw::audio
