#pragma once
// Plugin Delay Compensation (Fase 2): cálculo de latencias por ruta.
// Puro y testeable: no procesa audio, solo decide retardos. El renderer
// los aplica con líneas de retardo por ruta (directa, send y bus).
#include "core/Project.hpp"
#include <cstdint>
#include <vector>

namespace daw::audio {

struct PdcTrackInfo {
    daw::core::Id trackId = 0;
    int trackIdx = -1;
    bool isBus = false;
    int64_t chainLatencySamples = 0;
    int64_t directDelaySamples = 0; // retardo a aplicar a la salida directa
};

struct PdcBusInfo {
    daw::core::Id trackId = 0;
    int trackIdx = -1;
    int busOrdinal = -1;
    int64_t inputMaxLatencySamples = 0; // máx. latencia de fuentes que envían
    int64_t chainLatencySamples = 0;
    int64_t outputDelaySamples = 0;
};

struct PdcInfo {
    bool enabled = false;
    int64_t globalMaxLatencySamples = 0;
    std::vector<PdcTrackInfo> tracks;
    std::vector<PdcBusInfo> buses;
    // Retardo por (trackIdx -> busOrdinal): -1 si no hay send.
    std::vector<std::vector<int64_t>> sendDelays;
};

PdcInfo computePdc(const daw::core::Project& project, int sampleRate, int64_t onlyTrackId = -1);

// Latencia de una cadena definida en el modelo. `project` permite resolver
// dispositivos FX Grid (kind="fxgrid"); sin el, los fxgrid aportan 0.
int64_t chainLatencySamples(const std::vector<daw::core::EffectDef>& defs, int sampleRate,
                            const daw::core::Project* project = nullptr);
// Latencia total de una pista (instrumento + cadena de efectos), usada por el
// compilador de routing (RoutingPlan/dawgraph) y por pdc.get.
int64_t trackLatencySamples(const daw::core::Track& track, int sampleRate,
                            const daw::core::Project* project = nullptr);

} // namespace daw::audio
