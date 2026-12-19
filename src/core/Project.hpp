#pragma once
// Project Engine (Fase 1): modelo centralizado, validación e (de)serialización.
// Ver docs/03-project-format.md. Ninguna entidad se crea sin pasar validación.
#include "json/Json.hpp"
#include "core/Error.hpp"
#include "core/RoutingGraphModel.hpp"
#include "core/FxGridModel.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace daw::core {

using Id = int64_t;
inline constexpr Id kInvalidId = 0;
inline constexpr int64_t kPpq = 960;
inline constexpr int kFormatVersion = 8; // v1..v7 se migran al cargar; se escribe v7 si es representable sin perdida
inline constexpr int kLegacyFormatVersion = 7;

enum class TrackKind { Audio, Midi, Bus };
std::string toString(TrackKind k);
std::optional<TrackKind> parseTrackKind(const std::string& s);

struct MidiNote {
    Id id = kInvalidId;
    int pitch = 60;            // 0..127
    int64_t startTick = 0;     // relativo al clip
    int64_t lengthTicks = 1;   // > 0
    int velocity = 100;        // 1..127
    int channel = 0;           // 0..15
    int probability = 100;     // 0..100: % de reproduccion (determinista por id)
};

struct MidiClip {
    Id id = kInvalidId;
    std::string name;
    int64_t startTick = 0;
    int64_t lengthTicks = 3840;
    std::vector<MidiNote> notes;
    int64_t endTick() const { return startTick + lengthTicks; }
};

struct AudioClip {
    Id id = kInvalidId;
    std::string name;
    int64_t startTick = 0;
    int64_t lengthTicks = 1;
    std::string sourcePath;
    int64_t offsetTicks = 0;
    int64_t fadeInTicks = 0;   // rampa de entrada (0 = sin fade)
    int64_t fadeOutTicks = 0;  // rampa de salida
    int64_t endTick() const { return startTick + lengthTicks; }
};

struct InstrumentRef {
    std::string kind = "builtin.synth"; // builtin.synth (Fase 1) | clap:<ruta .clap> (Fase 3)
    std::string preset = "sine";        // sine | saw | square
    std::string pluginStateBase64;      // estado opaco del plugin (Fase 3)
    std::string pluginClassId;          // hex32 (VST3) / id (CLAP)
    std::vector<std::pair<uint32_t, double>> params; // (paramId, valor) fijados por el usuario
};

struct SendRef {
    Id busTrackId = kInvalidId;
    double gainDb = 0.0; // -60..+12 (post-fader)
};

struct AutomationPoint {
    Id id = kInvalidId;
    int64_t tick = 0;
    double value = 0.0;
    std::string curve = "linear"; // linear | smooth
};

struct AutomationLane {
    Id id = kInvalidId;
    Id trackId = kInvalidId;
    std::string target = "gainDb"; // gainDb | pan | fxParam | fxgridParam | fxgridMacro
    Id effectId = kInvalidId;      // fxParam: efecto de la cadena (0 = instrumento)
    std::string key;               // fxgridParam: "nodeId/paramId"; fxgridMacro: macroId
    uint32_t paramId = 0;          // fxParam: id de parámetro del plugin
    std::vector<AutomationPoint> points;
};

struct Region {
    Id id = kInvalidId;
    std::string name;
    int64_t startTick = 0;
    int64_t endTick = 0;
};

struct TrackGroup {
    Id id = kInvalidId;
    std::string name;
    std::string color;
};

// Cadena de efectos internos (Fase 2). Parámetros por nombre, validados
// contra effectParamSpecs(); el audio los ejecuta en audio/Effects.
struct EffectParamSpec {
    const char* name = "";
    double minValue = 0.0;
    double maxValue = 0.0;
    double defaultValue = 0.0;
};
const std::vector<EffectParamSpec>& effectParamSpecs(const std::string& kind);
bool isKnownEffectKind(const std::string& kind);

struct EffectDef {
    Id id = kInvalidId;
    std::string kind; // eq | compressor | delay | vst3 | clap
    bool enabled = true;
    // Plugin externo (kind vst3/clap): ruta, clase y parámetros normalizados.
    std::string pluginPath;
    std::string pluginClassId;
    std::string pluginStateBase64; // estado VST3 completo (Fase 4 B5)
    std::vector<std::pair<uint32_t, double>> pluginParams; // (paramId, valor normalizado 0..1)
    // Fase 2B.6: dispositivo FX Grid nativo (kind == "fxgrid") referenciado por
    // id estable en Project::fxGrids.
    std::string fxGridId;
    std::vector<std::pair<std::string, double>> params;
    const double* param(const std::string& name) const {
        for (const auto& kv : params) if (kv.first == name) return &kv.second;
        return nullptr;
    }
    double paramOr(const std::string& name, double dflt) const {
        const double* v = param(name);
        return v ? *v : dflt;
    }
};

struct Track {
    Id id = kInvalidId;
    TrackKind kind = TrackKind::Midi;
    std::string name;
    double gainDb = 0.0;   // -60..+24
    double pan = 0.0;      // -1..1
    bool mute = false;
    bool solo = false;
    std::string color;
    std::optional<InstrumentRef> instrument;
    Id groupId = kInvalidId; // 0 = sin grupo
    bool monitor = false;    // entrada en vivo (Recording, Fase 2)
    std::vector<EffectDef> effects;
    std::vector<SendRef> sends;
    std::vector<MidiClip> midiClips;
    std::vector<AudioClip> audioClips;
};

struct Marker {
    Id id = kInvalidId;
    std::string name;
    int64_t tick = 0;
};

struct Project {
    Id id = 1;
    std::string name = "Untitled";
    Id nextId = 2;
    double tempoBpm = 120.0;                    // 20..300
    int timeSigNumerator = 4;
    int timeSigDenominator = 4;
    int sampleRate = 48000;                     // 8000..384000
    int64_t loopEndTick = 0;                    // 0 = auto (fin del último clip)
    bool pdcEnabled = true;                     // compensación de latencia (Fase 2)
    double masterGainDb = 0.0;                  // ganancia master -60..+12 (v6, ausente = 0)
    std::vector<Track> tracks;
    std::vector<Marker> markers;
    std::vector<AutomationLane> automationLanes;
    std::vector<Region> regions;
    std::vector<TrackGroup> groups;
    // Fase 2B.5: routing explicito autoritativo (persistido en Project v8;
    // derivado deterministamente al cargar v1..v7). Track.sends y el parametro
    // sidechainTrackId son proyecciones en memoria para compatibilidad legacy.
    RoutingGraph routing;
    // Fase 2B.6: FX Grid (grafo interno + macros + bypass) y cadena master.
    std::vector<FxGridInstance> fxGrids;
    std::vector<EffectDef> masterEffects;
    std::string filePath;                       // no serializado; asociación local

    // Valor automatizado (o fallback) en un tick: interpola lineal/suave.
    double automationValueAt(Id trackId, const std::string& target, int64_t tick, double fallback) const;
    double automationLaneValueAt(const AutomationLane& lane, int64_t tick, double fallback) const;

    Id allocId() { return nextId++; }
    Track* findTrack(Id id);
    const Track* findTrack(Id id) const;
    MidiClip* findMidiClip(Track& t, Id clipId);
    AudioClip* findAudioClip(Track& t, Id clipId);
    int64_t projectEndTick() const;
    double ticksToSeconds(int64_t ticks) const;
    int64_t secondsToTicks(double seconds) const;
};

// Devuelve nullopt si la entidad es válida.
std::optional<Error> validate(const MidiNote& n, int64_t clipLengthTicks);
std::optional<Error> validate(const Project& p);

// Serialización exacta del formato v1 (docs/03).
// JSON de API (incluye proyeccion legacy sends/sidechain y routing canonico).
json::Value projectToJson(const Project& p);
// Documento persistente: v7 si el proyecto es completamente representable en
// v7 (sin routing avanzado/metadatos visuales/IDs no canonicos); si no, v8.
json::Value projectDocumentToJson(const Project& p);
// Fuerza una version concreta; v7 falla (nullopt) si habria perdida.
std::optional<json::Value> projectDocumentToJsonVersion(const Project& p, int version, Error* error = nullptr);
// En error devuelve código PARSE_ERROR/UNSUPPORTED y no toca `out`.
std::optional<Error> projectFromDocumentJson(const json::Value& doc, Project& out);

double dbToGain(double db);

} // namespace daw::core
