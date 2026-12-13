#pragma once
// Instrumentos nativos de DAWAI (Fase 6): catalogo unico de parametros y
// presets. El motor (Render), la GUI y el dispatcher leen esta misma tabla:
// un parametro nuevo solo se declara aqui (rango/default/preset) y queda
// disponible en API/MCP y en automatizacion fxParam.
#include "core/Project.hpp"
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace daw::audio {

enum NativeKindTag {
    NS_NONE = 0,
    NS_POLY = 1,
    NS_MONO = 2,
    NS_BASS = 3,
    NS_SUB = 4,
    NS_DRUMS = 5,
    NS_SAMPLER = 6,
    NS_PIANO = 7,
};

struct NativeParamDef {
    uint32_t id = 0;
    const char* name = "";
    double minV = 0, maxV = 1, defV = 0;
};
struct NativePresetDef {
    const char* name = "";
    std::vector<std::pair<uint32_t, double>> values; // (paramId, valor real)
};
struct NativeInstrumentDef {
    std::string id;       // p.ej. "dawai.poly-synth" (sampler: kind anade ":<ruta>")
    std::string name;
    std::string category; // Synth | Bass | Drums | Sampler | Piano
    int tag = NS_NONE;
    std::vector<NativeParamDef> params;
    std::vector<NativePresetDef> presets;
};

const std::vector<NativeInstrumentDef>& nativeCatalog();
const NativeInstrumentDef* findNativeInstrument(const std::string& id);
// Parsea InstrumentRef.kind ("dawai.<x>" o "dawai.sampler:<ruta>") -> tag (0 si no es nativo).
int nativeKindTagOf(const std::string& instrumentKind);
// Id de catalogo desde kind (recorta el sufijo ":<ruta>" del sampler).
std::string nativeIdOfKind(const std::string& instrumentKind);

struct NativeSynthParams {
    double osc1Wave = 1, osc2Wave = 1, osc2Mix = 0, osc2DetuneCents = 0, osc2PitchSemi = 0;
    double cutoffHz = 8000, resonance = 0.1;
    double attackMs = 5, decayMs = 80, sustain = 0.7, releaseMs = 50;
    double lfoRateHz = 0.1, lfoToCutoff = 0, lfoToPitch = 0;
    double unison = 1, detuneCents = 0, glideMs = 0, gainDb = 0;
    double drumDecay = 1, drumTune = 1;      // ids 20/21 (drums)
    double samplerRoot = 60, samplerLoop = 0; // ids 30/31 (sampler)
    double pianoBright = 0.65, pianoDecay = 1; // ids 40/41 (piano)
};
bool applyNativeParam(NativeSynthParams& p, uint32_t paramId, double value);
double nativeParamValue(const NativeSynthParams& p, uint32_t paramId);
// Resuelve parametros efectivos: defaults del catalogo <- preset <- params guardados.
NativeSynthParams resolveNativeParams(const daw::core::InstrumentRef& ref, const NativeInstrumentDef& def);
// Sintesis de bateria por pitch GM (36 bombo, 38/39 caja, 42-46 hats, 43/47 toms, 49 crash, 51 ride).
double drumSample(int pitch, double ageSec, double vel01, double decayScale, double tune, uint32_t& rngState);

} // namespace daw::audio
