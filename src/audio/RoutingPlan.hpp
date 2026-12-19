#pragma once
// Compilador de RoutingGraph -> plan inmutable dawgraph (Fase 2B.5).
// Reutiliza GraphValidation/GraphCompiler: orden topologico, PDC por arista,
// diagnostico y deteccion de ciclos. El motor de audio consume el plan.
#include "core/Project.hpp"
#include "core/RoutingGraph.hpp"
#include "graph/GraphCompiler.hpp"
#include <memory>
#include <string>
#include <vector>

namespace daw::audio {

struct RoutingPlanResult {
    bool ok = false;
    std::shared_ptr<const daw::graph::CompiledGraph> graph;
    std::vector<daw::core::RoutingValidationIssue> routingErrors;
    std::vector<daw::graph::GraphError> compileErrors;
    std::string message;

    // Indice topologico -> indice de pista en Project (-1 master).
    std::vector<int> nodeTrackIndex;
    int masterNodeIndex = -1;
    int64_t outputLatencySamples = 0;
};

struct HotParamChange {
    int kind = 0; // LiveParamOp::Kind
    int64_t trackId = 0;
    std::string edgeId;
    double value = 0.0;
    // Fase 2B.6: parametro interno de un dispositivo FX Grid.
    int64_t effectId = 0;
    std::string nodeId;
    std::string paramId;
};

// True si `after` solo difiere de `before` en parametros actualizables en
// caliente (ganancia/pan/mute/solo de pista, masterGainDb, gainDb/sendMode de
// conexiones) sin cambiar topologia, clips, efectos, automatizacion ni PDC.
// Devuelve en `out` la lista de cambios a aplicar al renderer activo.
bool diffHotRoutingParams(const daw::core::Project& before, const daw::core::Project& after,
                          std::vector<HotParamChange>& out);

RoutingPlanResult compileRoutingPlan(const daw::core::Project& project, int sampleRate,
                                     int maxBlockFrames = 512);

} // namespace daw::audio
