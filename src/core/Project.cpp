#include "Project.hpp"
#include "core/RoutingGraph.hpp"
#include <algorithm>
#include <cmath>

namespace daw::core {

std::string toString(TrackKind k) {
    switch (k) {
        case TrackKind::Audio: return "audio";
        case TrackKind::Midi: return "midi";
        case TrackKind::Bus: return "bus";
    }
    return "midi";
}

std::optional<TrackKind> parseTrackKind(const std::string& s) {
    if (s == "audio") return TrackKind::Audio;
    if (s == "midi") return TrackKind::Midi;
    if (s == "bus") return TrackKind::Bus;
    return std::nullopt;
}

Track* Project::findTrack(Id id) {
    for (auto& t : tracks) if (t.id == id) return &t;
    return nullptr;
}
const Track* Project::findTrack(Id id) const {
    for (const auto& t : tracks) if (t.id == id) return &t;
    return nullptr;
}
MidiClip* Project::findMidiClip(Track& t, Id clipId) {
    for (auto& c : t.midiClips) if (c.id == clipId) return &c;
    return nullptr;
}
AudioClip* Project::findAudioClip(Track& t, Id clipId) {
    for (auto& c : t.audioClips) if (c.id == clipId) return &c;
    return nullptr;
}

int64_t Project::projectEndTick() const {
    if (loopEndTick > 0) return loopEndTick;
    int64_t end = 0;
    for (const auto& t : tracks) {
        for (const auto& c : t.midiClips) end = std::max(end, c.endTick());
        for (const auto& c : t.audioClips) end = std::max(end, c.endTick());
    }
    return end;
}

double Project::ticksToSeconds(int64_t ticks) const {
    // PPQ 960: negras = ticks/960; segundos por negra = 60/BPM.
    return (static_cast<double>(ticks) / static_cast<double>(kPpq)) * (60.0 / tempoBpm);
}
int64_t Project::secondsToTicks(double seconds) const {
    double ticks = (seconds * tempoBpm / 60.0) * static_cast<double>(kPpq);
    return static_cast<int64_t>(std::llround(ticks));
}

double dbToGain(double db) { return std::pow(10.0, db / 20.0); }

const std::vector<EffectParamSpec>& effectParamSpecs(const std::string& kind) {
    static const std::vector<EffectParamSpec> kEq = {
        {"hpFreq", 0, 1000, 0}, {"lpFreq", 0, 20000, 0},
        {"f1", 20, 20000, 100}, {"g1", -15, 15, 0}, {"q1", 0.1, 10, 1.0},
        {"f2", 20, 20000, 1000}, {"g2", -15, 15, 0}, {"q2", 0.1, 10, 1.0},
        {"f3", 20, 20000, 4000}, {"g3", -15, 15, 0}, {"q3", 0.1, 10, 1.0},
        {"f4", 20, 20000, 12000}, {"g4", -15, 15, 0}, {"q4", 0.1, 10, 1.0},
    };
    static const std::vector<EffectParamSpec> kCompressor = {
        {"thresholdDb", -60, 0, -18}, {"ratio", 1, 20, 4}, {"attackMs", 0.01, 100, 10},
        {"releaseMs", 10, 1000, 100}, {"kneeDb", 0, 40, 6}, {"makeupDb", 0, 24, 0},
        {"lookaheadMs", 0, 50, 0}, {"sidechainTrackId", 0, 100000000, 0},
    };
    static const std::vector<EffectParamSpec> kDelay = {
        {"delayMs", 0.1, 2000, 250}, {"feedback", 0, 0.9, 0.3}, {"mix", 0, 1, 0.3},
    };
    static const std::vector<EffectParamSpec> kLimiter = {
        {"thresholdDb", -60, 0, -6}, {"ceilingDb", -12, 0, -0.3}, {"releaseMs", 1, 1000, 100}, {"makeupDb", -24, 24, 0},
    };
    static const std::vector<EffectParamSpec> kGate = {
        {"thresholdDb", -80, 0, -40}, {"attackMs", 0.1, 200, 1}, {"holdMs", 0, 1000, 50},
        {"releaseMs", 1, 2000, 200}, {"rangeDb", 0, 80, 60},
    };
    static const std::vector<EffectParamSpec> kChorus = {
        {"rateHz", 0.01, 10, 0.8}, {"depthMs", 0, 25, 7}, {"mix", 0, 1, 0.5}, {"feedback", 0, 0.7, 0.3},
    };
    static const std::vector<EffectParamSpec> kFlanger = {
        {"rateHz", 0.01, 5, 0.3}, {"depthMs", 0, 10, 2}, {"feedback", 0, 0.9, 0.5}, {"mix", 0, 1, 0.5},
    };
    static const std::vector<EffectParamSpec> kPhaser = {
        {"rateHz", 0.01, 5, 0.3}, {"depth", 0, 1, 0.7}, {"stages", 2, 12, 4}, {"feedback", 0, 0.8, 0.3}, {"mix", 0, 1, 0.5},
    };
    static const std::vector<EffectParamSpec> kReverb = {
        {"size", 0, 1, 0.6}, {"damping", 0, 1, 0.5}, {"predelayMs", 0, 200, 0}, {"wet", 0, 1, 0.35}, {"width", 0, 1, 1},
    };
    static const std::vector<EffectParamSpec> kSaturation = {
        {"driveDb", 0, 36, 6}, {"mode", 0, 2, 0}, {"mix", 0, 1, 1}, {"outputDb", -24, 24, 0},
    };
    static const std::vector<EffectParamSpec> kDistortion = {
        {"driveDb", 0, 48, 12}, {"toneHz", 100, 18000, 6000}, {"mix", 0, 1, 1}, {"outputDb", -24, 24, 0},
    };
    static const std::vector<EffectParamSpec> kClipper = {
        {"thresholdDb", -24, 0, -6}, {"ceilingDb", -12, 0, -0.3}, {"kneeDb", 0, 24, 6},
    };
    static const std::vector<EffectParamSpec> kImager = {
        {"width", -1, 2, 1},
    };
    static const std::vector<EffectParamSpec> kTransient = {
        {"attack", -50, 50, 0}, {"sustain", -50, 50, 0},
    };
    static const std::vector<EffectParamSpec> kMultiband = {
        {"freq1Hz", 20, 5000, 200}, {"freq2Hz", 500, 15000, 4000}, {"thresholdDb", -60, 0, -18},
        {"ratio", 1, 20, 3}, {"attackMs", 0.01, 100, 10}, {"releaseMs", 10, 1000, 120},
        {"gainLowDb", -24, 24, 0}, {"gainMidDb", -24, 24, 0}, {"gainHighDb", -24, 24, 0}, {"makeupDb", 0, 24, 0},
    };
    static const std::vector<EffectParamSpec> kDynamicEq = {
        {"freqHz", 20, 18000, 3000}, {"maxGainDb", -15, 15, 6}, {"q", 0.1, 10, 1},
        {"thresholdDb", -60, 0, -30}, {"rangeDb", 1, 40, 12},
    };
    static const std::vector<EffectParamSpec> kDeEsser = {
        {"freqHz", 1000, 12000, 6000}, {"thresholdDb", -60, 0, -24}, {"ratio", 1, 20, 4},
        {"attackMs", 0.01, 50, 1}, {"releaseMs", 10, 1000, 100},
    };
    static const std::vector<EffectParamSpec> kTape = {
        {"wowDepthMs", 0, 5, 1.5}, {"flutterDepthMs", 0, 1, 0.3}, {"driveDb", 0, 24, 4},
        {"toneHz", 1000, 18000, 12000}, {"mix", 0, 1, 1},
    };
    static const std::vector<EffectParamSpec> kEmpty;
    if (kind == "eq") return kEq;
    if (kind == "compressor") return kCompressor;
    if (kind == "delay") return kDelay;
    if (kind == "limiter") return kLimiter;
    if (kind == "gate") return kGate;
    if (kind == "chorus") return kChorus;
    if (kind == "flanger") return kFlanger;
    if (kind == "phaser") return kPhaser;
    if (kind == "reverb") return kReverb;
    if (kind == "saturation") return kSaturation;
    if (kind == "distortion") return kDistortion;
    if (kind == "clipper") return kClipper;
    if (kind == "stereo-imager") return kImager;
    if (kind == "transient-shaper") return kTransient;
    if (kind == "multiband-compressor") return kMultiband;
    if (kind == "dynamic-eq") return kDynamicEq;
    if (kind == "de-esser") return kDeEsser;
    if (kind == "tape") return kTape;
    return kEmpty;
}

bool isKnownEffectKind(const std::string& kind) {
    return kind == "fxgrid" || kind == "eq" || kind == "compressor" || kind == "delay" || kind == "vst3" || kind == "clap" ||
           kind == "limiter" || kind == "gate" || kind == "chorus" || kind == "flanger" || kind == "phaser" ||
           kind == "reverb" || kind == "saturation" || kind == "distortion" || kind == "clipper" ||
           kind == "stereo-imager" || kind == "transient-shaper" || kind == "multiband-compressor" ||
           kind == "dynamic-eq" || kind == "de-esser" || kind == "tape";
}

namespace {
std::optional<Error> validateEffect(const EffectDef& e) {
    if (!isKnownEffectKind(e.kind))
        return validationError("VALIDATION_OUT_OF_RANGE", "kind de efecto no soportado: " + e.kind, "kind");
    if (e.kind == "fxgrid") {
        if (!daw::graph::isValidIdentifier(e.fxGridId))
            return validationError("VALIDATION_MISSING_FIELD", "efecto fxgrid requiere fxGridId valido", "fxGridId");
        if (!e.params.empty())
            return validationError("VALIDATION_UNKNOWN_FIELD", "efecto fxgrid no usa params (use fxgrid.set_parameter)", "params");
        return std::nullopt;
    }
    if (!e.fxGridId.empty())
        return validationError("VALIDATION_UNKNOWN_FIELD", "fxGridId solo aplica a kind=fxgrid", "fxGridId");
    if (e.kind == "vst3" || e.kind == "clap") {
        if (e.pluginPath.empty())
            return validationError("VALIDATION_MISSING_FIELD", "efecto plugin sin pluginPath", "pluginPath");
        for (size_t i = 0; i < e.pluginParams.size(); ++i) {
            if (!(e.pluginParams[i].second >= 0.0 && e.pluginParams[i].second <= 1.0))
                return validationError("VALIDATION_OUT_OF_RANGE", "pluginParam normalizado fuera de 0..1", "pluginParams");
            for (size_t j = 0; j < i; ++j)
                if (e.pluginParams[j].first == e.pluginParams[i].first)
                    return validationError("CONFLICT", "pluginParam duplicado", "pluginParams");
        }
        return std::nullopt;
    }
    const auto& specs = effectParamSpecs(e.kind);
    for (size_t i = 0; i < e.params.size(); ++i) {
        const auto& kv = e.params[i];
        const EffectParamSpec* spec = nullptr;
        for (const auto& s : specs) if (kv.first == s.name) spec = &s;
        if (!spec)
            return validationError("VALIDATION_UNKNOWN_FIELD", "parámetro no admitido para " + e.kind + ": " + kv.first, kv.first);
        if (!(kv.second >= spec->minValue && kv.second <= spec->maxValue))
            return validationError("VALIDATION_OUT_OF_RANGE", "parámetro fuera de rango: " + kv.first, kv.first);
        for (size_t j = 0; j < i; ++j)
            if (e.params[j].first == kv.first)
                return validationError("CONFLICT", "parámetro duplicado: " + kv.first, kv.first);
    }
    return std::nullopt;
}
} // namespace

double Project::automationLaneValueAt(const AutomationLane& lane, int64_t tick, double fallback) const {
    if (lane.points.empty()) return fallback;
    const auto& pts = lane.points; // ordenados por tick (invariante de validación)
    if (tick <= pts.front().tick) return pts.front().value;
    if (tick >= pts.back().tick) return pts.back().value;
    for (size_t i = 1; i < pts.size(); ++i) {
        if (tick <= pts[i].tick) {
            const auto& a = pts[i - 1];
            const auto& b = pts[i];
            double span = static_cast<double>(std::max<int64_t>(1, b.tick - a.tick));
            double t = static_cast<double>(tick - a.tick) / span;
            if (a.curve == "step") return a.value; // escalonada: mantener hasta el siguiente punto
            if (b.curve == "smooth" || a.curve == "smooth") t = t * t * (3.0 - 2.0 * t); // smoothstep
            return a.value + (b.value - a.value) * t;
        }
    }
    return pts.back().value;
}

double Project::automationValueAt(Id trackId, const std::string& target, int64_t tick, double fallback) const {
    for (const auto& l : automationLanes) {
        if (l.trackId == trackId && l.target == target) return automationLaneValueAt(l, tick, fallback);
    }
    return fallback;
}

std::optional<Error> validate(const MidiNote& n, int64_t clipLengthTicks) {
    if (n.pitch < 0 || n.pitch > 127) return validationError("VALIDATION_OUT_OF_RANGE", "pitch fuera de 0..127", "pitch");
    if (n.velocity < 1 || n.velocity > 127) return validationError("VALIDATION_OUT_OF_RANGE", "velocity fuera de 1..127", "velocity");
    if (n.channel < 0 || n.channel > 15) return validationError("VALIDATION_OUT_OF_RANGE", "channel fuera de 0..15", "channel");
    if (n.probability < 0 || n.probability > 100) return validationError("VALIDATION_OUT_OF_RANGE", "probability fuera de 0..100", "probability");
    if (n.startTick < 0) return validationError("VALIDATION_OUT_OF_RANGE", "startTick negativo", "startTick");
    if (n.lengthTicks <= 0) return validationError("VALIDATION_OUT_OF_RANGE", "lengthTicks debe ser > 0", "lengthTicks");
    if (n.startTick + n.lengthTicks > clipLengthTicks)
        return validationError("CONFLICT", "la nota excede la longitud del clip", "lengthTicks");
    return std::nullopt;
}

std::optional<Error> validate(const Project& p) {
    if (!(p.tempoBpm >= 20.0 && p.tempoBpm <= 300.0))
        return validationError("VALIDATION_OUT_OF_RANGE", "tempoBpm fuera de 20..300", "tempoBpm");
    if (!(p.masterGainDb >= -60.0 && p.masterGainDb <= 12.0))
        return validationError("VALIDATION_OUT_OF_RANGE", "masterGainDb fuera de -60..12", "masterGainDb");
    if (p.timeSigNumerator < 1 || p.timeSigNumerator > 32 || p.timeSigDenominator < 1 || p.timeSigDenominator > 32)
        return validationError("VALIDATION_OUT_OF_RANGE", "signatura fuera de rango", "timeSignature");
    if (p.sampleRate < 8000 || p.sampleRate > 384000)
        return validationError("VALIDATION_OUT_OF_RANGE", "sampleRate fuera de 8000..384000", "sampleRate");
    if (p.name.empty() || p.name.size() > 256)
        return validationError("VALIDATION_OUT_OF_RANGE", "nombre de proyecto inválido", "name");
    for (const auto& t : p.tracks) {
        if (t.name.empty() || t.name.size() > 128)
            return validationError("VALIDATION_OUT_OF_RANGE", "nombre de pista inválido", "name");
        if (!(t.gainDb >= -60.0 && t.gainDb <= 24.0))
            return validationError("VALIDATION_OUT_OF_RANGE", "gainDb fuera de -60..24", "gainDb");
        if (!(t.pan >= -1.0 && t.pan <= 1.0))
            return validationError("VALIDATION_OUT_OF_RANGE", "pan fuera de -1..1", "pan");
        for (const auto& c : t.midiClips) {
            if (c.lengthTicks <= 0 || c.startTick < 0)
                return validationError("VALIDATION_OUT_OF_RANGE", "clip MIDI inválido", "lengthTicks");
            for (const auto& n : c.notes)
                if (auto e = validate(n, c.lengthTicks)) return e;
        }
        for (const auto& c : t.audioClips) {
            if (c.lengthTicks <= 0 || c.startTick < 0 || c.offsetTicks < 0 || c.sourcePath.empty())
                return validationError("VALIDATION_OUT_OF_RANGE", "clip de audio inválido", "sourcePath");
            if (c.fadeInTicks < 0 || c.fadeOutTicks < 0 || c.fadeInTicks + c.fadeOutTicks > c.lengthTicks)
                return validationError("VALIDATION_OUT_OF_RANGE", "fades de audio inválidos", "fadeInTicks");
        }
        for (const auto& s : t.sends) {
            if (!(s.gainDb >= -60.0 && s.gainDb <= 12.0))
                return validationError("VALIDATION_OUT_OF_RANGE", "ganancia de send fuera de -60..12", "gainDb");
            const Track* bus = p.findTrack(s.busTrackId);
            if (!bus || bus->kind != TrackKind::Bus)
                return validationError("CONFLICT", "send hacia un bus inexistente o que no es bus", "busTrackId");
        }
        for (const auto& e : t.effects)
            if (auto ve = validateEffect(e)) return ve;
        if (t.groupId != kInvalidId) {
            bool exists = false;
            for (const auto& g : p.groups) if (g.id == t.groupId) exists = true;
            if (!exists) return validationError("CONFLICT", "grupo de pista inexistente", "groupId");
        }
    }
    for (const auto& lane : p.automationLanes) {
        if (lane.target == "masterGainDb" || ((lane.target == "fxgridParam" || lane.target == "fxgridMacro") && lane.trackId == kInvalidId)) {
            if (lane.trackId != kInvalidId)
                return validationError("CONFLICT", "la lane master debe tener trackId 0", "trackId");
        } else if (!p.findTrack(lane.trackId))
            return validationError("CONFLICT", "automatización hacia pista inexistente", "trackId");
        if (lane.target != "gainDb" && lane.target != "pan" && lane.target != "fxParam" &&
            lane.target != "masterGainDb" && lane.target != "sendDb" &&
            lane.target != "fxgridParam" && lane.target != "fxgridMacro")
            return validationError("VALIDATION_OUT_OF_RANGE", "target de automatización no soportado: " + lane.target, "target");
        if (lane.target == "sendDb") {
            const Track* bus = p.findTrack(lane.effectId);
            if (!bus || bus->kind != TrackKind::Bus)
                return validationError("CONFLICT", "sendDb debe referenciar un bus (effectId)", "effectId");
        }
        if (lane.target == "fxParam" && lane.effectId != kInvalidId) {
            const Track* lt = p.findTrack(lane.trackId);
            bool exists = false;
            if (lt) for (const auto& e : lt->effects) if (e.id == lane.effectId) exists = true;
            if (!exists)
                return validationError("CONFLICT", "fxParam referencia un efecto inexistente en la pista", "effectId");
        }
        if (lane.target == "fxgridParam" || lane.target == "fxgridMacro") {
            bool exists = false;
            if (lane.effectId != kInvalidId) {
                if (lane.trackId == kInvalidId) {
                    for (const auto& e : p.masterEffects)
                        if (e.id == lane.effectId && e.kind == "fxgrid") exists = true;
                } else if (const Track* lt = p.findTrack(lane.trackId)) {
                    for (const auto& e : lt->effects)
                        if (e.id == lane.effectId && e.kind == "fxgrid") exists = true;
                }
            }
            if (!exists)
                return validationError("CONFLICT", lane.target + " referencia un dispositivo FX Grid inexistente", "effectId");
            if (lane.key.empty() || lane.key.size() > 160)
                return validationError("VALIDATION_OUT_OF_RANGE", lane.target + " requiere key (nodeId/paramId o macroId)", "key");
        }
        int64_t prevTick = -1;
        for (const auto& pt : lane.points) {
            if (pt.tick < 0) return validationError("VALIDATION_OUT_OF_RANGE", "tick de automatización negativo", "tick");
            if (pt.tick < prevTick)
                return validationError("CONFLICT", "puntos de automatización desordenados", "tick");
            prevTick = pt.tick;
            if (pt.curve != "linear" && pt.curve != "smooth" && pt.curve != "step")
                return validationError("VALIDATION_OUT_OF_RANGE", "curva no soportada: " + pt.curve, "curve");
            if (lane.target == "gainDb" && !(pt.value >= -60.0 && pt.value <= 24.0))
                return validationError("VALIDATION_OUT_OF_RANGE", "valor de automatización fuera de -60..24", "value");
            if ((lane.target == "masterGainDb" || lane.target == "sendDb") && !(pt.value >= -60.0 && pt.value <= 12.0))
                return validationError("VALIDATION_OUT_OF_RANGE", "valor de automatización fuera de -60..12", "value");
            if (lane.target == "pan" && !(pt.value >= -1.0 && pt.value <= 1.0))
                return validationError("VALIDATION_OUT_OF_RANGE", "valor de automatización fuera de -1..1", "value");
            if ((lane.target == "fxParam" || lane.target == "fxgridParam" || lane.target == "fxgridMacro") &&
                !(pt.value >= 0.0 && pt.value <= 1.0))
                return validationError("VALIDATION_OUT_OF_RANGE", "valor de automatizacion normalizado fuera de 0..1", "value");
        }
    }
    for (const auto& r : p.regions) {
        if (r.endTick <= r.startTick || r.startTick < 0)
            return validationError("VALIDATION_OUT_OF_RANGE", "región inválida", "endTick");
    }
    // Fase 2B.5: referencias de sidechain legacy/derivadas.
    for (const auto& t : p.tracks) {
        for (const auto& e : t.effects) {
            for (const auto& kv : e.params) {
                if (kv.first != "sidechainTrackId") continue;
                if (!std::isfinite(kv.second) || kv.second < 0)
                    return validationError("VALIDATION_OUT_OF_RANGE", "sidechainTrackId invalido", "sidechainTrackId");
                const Id sid = static_cast<Id>(std::llround(kv.second));
                if (sid != kInvalidId && !p.findTrack(sid))
                    return validationError("CONFLICT", "sidechainTrackId referencia una pista inexistente", "sidechainTrackId");
            }
        }
    }
    if (!p.routing.nodes.empty()) {
        RoutingValidationResult rv = validateRoutingGraph(p);
        if (!rv.valid) {
            const auto& e = rv.errors.front();
            Error out;
            out.code = e.code;
            out.message = e.message;
            out.field = e.field;
            return out;
        }
    }
    {
        FxGridValidationResult fv = validateFxGrids(p);
        if (!fv.valid) {
            const auto& e = fv.errors.front();
            Error out;
            out.code = e.code;
            out.message = e.message;
            out.field = e.field;
            if (e.details.isObject() && !e.details.asObject().empty()) out.details = e.details;
            return out;
        }
    }
    for (const auto& e : p.masterEffects)
        if (auto ve = validateEffect(e)) return ve;
    return std::nullopt;
}

namespace {
using json::Value;
Value trackToJson(const Track& t, bool includeLegacyRouting) {
    Value j = Value::object();
    j.set("id", Value::integer(t.id));
    j.set("kind", Value::str(toString(t.kind)));
    j.set("name", Value::str(t.name));
    j.set("gainDb", Value::number(t.gainDb));
    j.set("pan", Value::number(t.pan));
    j.set("mute", Value::boolean(t.mute));
    j.set("solo", Value::boolean(t.solo));
    j.set("color", Value::str(t.color));
    if (t.instrument) {
        Value ins = Value::object();
        ins.set("kind", Value::str(t.instrument->kind));
        ins.set("preset", Value::str(t.instrument->preset));
        if (!t.instrument->pluginStateBase64.empty())
            ins.set("pluginStateBase64", Value::str(t.instrument->pluginStateBase64));
        if (!t.instrument->pluginClassId.empty())
            ins.set("pluginClassId", Value::str(t.instrument->pluginClassId));
        if (!t.instrument->params.empty()) {
            Value ps = Value::array();
            for (const auto& kv : t.instrument->params) {
                Value pj3 = Value::object();
                pj3.set("id", Value::integer(kv.first));
                pj3.set("value", Value::number(kv.second));
                ps.push(std::move(pj3));
            }
            ins.set("params", std::move(ps));
        }
        j.set("instrument", std::move(ins));
    } else {
        j.set("instrument", Value::null());
    }
    j.set("groupId", Value::integer(t.groupId));
    j.set("monitor", Value::boolean(t.monitor));
    {
        Value effs = Value::array();
        for (const auto& e : t.effects) {
            Value ej = Value::object();
            ej.set("id", Value::integer(e.id));
            ej.set("kind", Value::str(e.kind));
            ej.set("enabled", Value::boolean(e.enabled));
            if (!e.fxGridId.empty()) ej.set("fxGridId", Value::str(e.fxGridId));
            if (!e.pluginPath.empty()) ej.set("pluginPath", Value::str(e.pluginPath));
            if (!e.pluginStateBase64.empty()) ej.set("pluginStateBase64", Value::str(e.pluginStateBase64));
            if (!e.pluginClassId.empty()) ej.set("pluginClassId", Value::str(e.pluginClassId));
            if (!e.pluginParams.empty()) {
                Value pps = Value::array();
                for (const auto& kv : e.pluginParams) {
                    Value pj3 = Value::object();
                    pj3.set("id", Value::integer(kv.first));
                    pj3.set("value", Value::number(kv.second));
                    pps.push(std::move(pj3));
                }
                ej.set("pluginParams", std::move(pps));
            }
            Value ps = Value::object();
            for (const auto& kv : e.params) {
                if (!includeLegacyRouting && kv.first == "sidechainTrackId") continue;
                ps.set(kv.first, Value::number(kv.second));
            }
            ej.set("params", std::move(ps));
            effs.push(std::move(ej));
        }
        j.set("effects", std::move(effs));
    }
    if (includeLegacyRouting) {
        Value sends = Value::array();
        for (const auto& s : t.sends) {
            Value sj = Value::object();
            sj.set("busTrackId", Value::integer(s.busTrackId));
            sj.set("gainDb", Value::number(s.gainDb));
            sends.push(std::move(sj));
        }
        j.set("sends", std::move(sends));
    }
    Value mcs = Value::array();
    for (const auto& c : t.midiClips) {
        Value cj = Value::object();
        cj.set("id", Value::integer(c.id));
        cj.set("name", Value::str(c.name));
        cj.set("startTick", Value::integer(c.startTick));
        cj.set("lengthTicks", Value::integer(c.lengthTicks));
        Value notes = Value::array();
        for (const auto& n : c.notes) {
            Value nj = Value::object();
            nj.set("id", Value::integer(n.id));
            nj.set("pitch", Value::integer(n.pitch));
            nj.set("startTick", Value::integer(n.startTick));
            nj.set("lengthTicks", Value::integer(n.lengthTicks));
            nj.set("velocity", Value::integer(n.velocity));
            nj.set("channel", Value::integer(n.channel));
            nj.set("probability", Value::integer(n.probability));
            notes.push(std::move(nj));
        }
        cj.set("notes", std::move(notes));
        mcs.push(std::move(cj));
    }
    j.set("midiClips", std::move(mcs));
    Value acs = Value::array();
    for (const auto& c : t.audioClips) {
        Value cj = Value::object();
        cj.set("id", Value::integer(c.id));
        cj.set("name", Value::str(c.name));
        cj.set("startTick", Value::integer(c.startTick));
        cj.set("lengthTicks", Value::integer(c.lengthTicks));
        cj.set("sourcePath", Value::str(c.sourcePath));
        cj.set("offsetTicks", Value::integer(c.offsetTicks));
        cj.set("fadeInTicks", Value::integer(c.fadeInTicks));
        cj.set("fadeOutTicks", Value::integer(c.fadeOutTicks));
        acs.push(std::move(cj));
    }
    j.set("audioClips", std::move(acs));
    return j;
}

bool checkKeys(const Value& obj, const std::vector<std::string>& allowed, Error& err, const std::string& where) {
    for (const auto& kv : obj.asObject()) {
        if (std::find(allowed.begin(), allowed.end(), kv.first) == allowed.end()) {
            err = validationError("PARSE_ERROR", "campo desconocido '" + kv.first + "' en " + where, kv.first);
            return false;
        }
    }
    return true;
}

bool reqInt(const Value& obj, const char* key, int64_t& out, Error& err) {
    const Value* v = obj.find(key);
    if (!v) { err = validationError("VALIDATION_MISSING_FIELD", std::string("falta campo: ") + key, key); return false; }
    if (v->type() != Value::Type::Int) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba entero: ") + key, key); return false; }
    out = v->asInt();
    return true;
}
bool optInt(const Value& obj, const char* key, int64_t& out, Error& err) {
    const Value* v = obj.find(key);
    if (!v) return true;
    if (v->type() != Value::Type::Int) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba entero: ") + key, key); return false; }
    out = v->asInt();
    return true;
}
bool reqStr(const Value& obj, const char* key, std::string& out, Error& err) {
    const Value* v = obj.find(key);
    if (!v) { err = validationError("VALIDATION_MISSING_FIELD", std::string("falta campo: ") + key, key); return false; }
    if (!v->isString()) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba texto: ") + key, key); return false; }
    out = v->asString();
    return true;
}
bool optStr(const Value& obj, const char* key, std::string& out, Error& err) {
    const Value* v = obj.find(key);
    if (!v) return true;
    if (!v->isString()) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba texto: ") + key, key); return false; }
    out = v->asString();
    return true;
}
bool reqNum(const Value& obj, const char* key, double& out, Error& err) {
    const Value* v = obj.find(key);
    if (!v) { err = validationError("VALIDATION_MISSING_FIELD", std::string("falta campo: ") + key, key); return false; }
    if (!v->isNumber()) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba número: ") + key, key); return false; }
    out = v->asDouble();
    return true;
}
bool optNum(const Value& obj, const char* key, double& out, Error& err) {
    const Value* v = obj.find(key);
    if (!v) return true;
    if (!v->isNumber()) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba número: ") + key, key); return false; }
    out = v->asDouble();
    return true;
}
bool optBool(const Value& obj, const char* key, bool& out, Error& err) {
    const Value* v = obj.find(key);
    if (!v) return true;
    if (!v->isBool()) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba booleano: ") + key, key); return false; }
    out = v->asBool();
    return true;
}

bool parseTrack(const Value& tj, Project& p, Track& out, Error& err) {
    if (!tj.isObject()) { err = validationError("PARSE_ERROR", "track no es objeto"); return false; }
    if (!checkKeys(tj, {"id","kind","name","gainDb","pan","mute","solo","color","instrument","groupId","monitor","effects","sends","midiClips","audioClips"}, err, "track")) return false; // instrument keys checked below
    int64_t id = 0; std::string kindStr, name, color;
    if (!reqInt(tj, "id", id, err) || !reqStr(tj, "kind", kindStr, err) || !reqStr(tj, "name", name, err)) return false;
    auto kind = parseTrackKind(kindStr);
    if (!kind) { err = validationError("PARSE_ERROR", "kind de pista desconocido: " + kindStr, "kind"); return false; }
    out.id = id; out.kind = *kind; out.name = name;
    if (!optNum(tj, "gainDb", out.gainDb, err) || !optNum(tj, "pan", out.pan, err)) return false;
    if (!optBool(tj, "mute", out.mute, err) || !optBool(tj, "solo", out.solo, err)) return false;
    if (!optStr(tj, "color", color, err)) return false;
    out.color = color;
    const Value* ins = tj.find("instrument");
    if (ins && !ins->isNull()) {
        if (!ins->isObject()) { err = validationError("PARSE_ERROR", "instrument no es objeto", "instrument"); return false; }
        InstrumentRef ref;
        if (!reqStr(*ins, "kind", ref.kind, err) || !reqStr(*ins, "preset", ref.preset, err)) return false;
        if (!optStr(*ins, "pluginClassId", ref.pluginClassId, err)) return false;
        if (const Value* st = ins->find("pluginStateBase64"); st && st->isString()) ref.pluginStateBase64 = st->asString();
        if (const Value* ps = ins->find("params"); ps && ps->isArray()) {
            for (const auto& pj3 : ps->asArray()) {
                const Value* pid = pj3.find("id");
                const Value* pval = pj3.find("value");
                if (pid && pval && pid->type() == Value::Type::Int && pval->isNumber())
                    ref.params.push_back({static_cast<uint32_t>(pid->asInt()), pval->asDouble()});
            }
        }
        out.instrument = ref;
    }
    {
        int64_t gid = 0;
        if (!optInt(tj, "groupId", gid, err)) return false;
        out.groupId = gid;
        if (!optBool(tj, "monitor", out.monitor, err)) return false;
        if (const Value* effs = tj.find("effects")) {
            if (!effs->isArray()) { err = validationError("PARSE_ERROR", "effects no es array", "effects"); return false; }
            for (const auto& ej : effs->asArray()) {
                if (!checkKeys(ej, {"id","kind","enabled","fxGridId","pluginPath","pluginClassId","pluginStateBase64","pluginParams","params"}, err, "effect")) return false;
                EffectDef e; int64_t eid = 0;
                if (!reqInt(ej, "id", eid, err) || !reqStr(ej, "kind", e.kind, err)) return false;
                e.id = eid;
                if (!optBool(ej, "enabled", e.enabled, err)) return false;
                if (!optStr(ej, "fxGridId", e.fxGridId, err)) return false;
                if (!optStr(ej, "pluginPath", e.pluginPath, err) || !optStr(ej, "pluginClassId", e.pluginClassId, err) ||
                    !optStr(ej, "pluginStateBase64", e.pluginStateBase64, err)) return false;
                if (const Value* pps = ej.find("pluginParams")) {
                    if (!pps->isArray()) { err = validationError("PARSE_ERROR", "pluginParams no es array", "pluginParams"); return false; }
                    for (const auto& pj3 : pps->asArray()) {
                        const Value* pid = pj3.find("id");
                        const Value* pval = pj3.find("value");
                        if (pid && pval && pid->type() == Value::Type::Int && pval->isNumber())
                            e.pluginParams.push_back({static_cast<uint32_t>(pid->asInt()), pval->asDouble()});
                    }
                }
                if (const Value* ps = ej.find("params")) {
                    if (!ps->isObject()) { err = validationError("PARSE_ERROR", "params de efecto no es objeto", "params"); return false; }
                    for (const auto& kv : ps->asObject()) {
                        if (!kv.second.isNumber()) { err = validationError("PARSE_ERROR", "valor de parámetro no numérico", kv.first); return false; }
                        e.params.push_back({kv.first, kv.second.asDouble()});
                    }
                }
                out.effects.push_back(std::move(e));
            }
        }
        const Value* sends = tj.find("sends");
        if (sends) {
            if (!sends->isArray()) { err = validationError("PARSE_ERROR", "sends no es array", "sends"); return false; }
            for (const auto& sj : sends->asArray()) {
                if (!checkKeys(sj, {"busTrackId","gainDb"}, err, "send")) return false;
                SendRef s; int64_t btid = 0; double gdb = 0;
                if (!reqInt(sj, "busTrackId", btid, err) || !reqNum(sj, "gainDb", gdb, err)) return false;
                s.busTrackId = btid; s.gainDb = gdb;
                out.sends.push_back(s);
            }
        }
    }
    const Value* mcs = tj.find("midiClips");
    if (!mcs || !mcs->isArray()) { err = validationError("VALIDATION_MISSING_FIELD", "falta midiClips", "midiClips"); return false; }
    for (const auto& cj : mcs->asArray()) {
        if (!checkKeys(cj, {"id","name","startTick","lengthTicks","notes"}, err, "midiClip")) return false;
        MidiClip c; int64_t cid = 0;
        if (!reqInt(cj, "id", cid, err) || !reqStr(cj, "name", c.name, err) ||
            !reqInt(cj, "startTick", c.startTick, err) || !reqInt(cj, "lengthTicks", c.lengthTicks, err)) return false;
        c.id = cid;
        const Value* notes = cj.find("notes");
        if (!notes || !notes->isArray()) { err = validationError("VALIDATION_MISSING_FIELD", "falta notes", "notes"); return false; }
        for (const auto& nj : notes->asArray()) {
            if (!checkKeys(nj, {"id","pitch","startTick","lengthTicks","velocity","channel","probability"}, err, "note")) return false;
            MidiNote n; int64_t nid = 0, pitch = 0, vel = 100, ch = 0, prob = 100;
            if (!reqInt(nj, "id", nid, err) || !reqInt(nj, "pitch", pitch, err) ||
                !reqInt(nj, "startTick", n.startTick, err) || !reqInt(nj, "lengthTicks", n.lengthTicks, err)) return false;
            if (!optInt(nj, "velocity", vel, err) || !optInt(nj, "channel", ch, err) || !optInt(nj, "probability", prob, err)) return false;
            n.id = nid; n.pitch = static_cast<int>(pitch); n.velocity = static_cast<int>(vel); n.channel = static_cast<int>(ch);
            n.probability = static_cast<int>(prob);
            c.notes.push_back(n);
        }
        out.midiClips.push_back(std::move(c));
    }
    const Value* acs = tj.find("audioClips");
    if (!acs || !acs->isArray()) { err = validationError("VALIDATION_MISSING_FIELD", "falta audioClips", "audioClips"); return false; }
    for (const auto& cj : acs->asArray()) {
        if (!checkKeys(cj, {"id","name","startTick","lengthTicks","sourcePath","offsetTicks","fadeInTicks","fadeOutTicks"}, err, "audioClip")) return false;
        AudioClip c; int64_t cid = 0;
        if (!reqInt(cj, "id", cid, err) || !reqStr(cj, "name", c.name, err) ||
            !reqInt(cj, "startTick", c.startTick, err) || !reqInt(cj, "lengthTicks", c.lengthTicks, err) ||
            !reqStr(cj, "sourcePath", c.sourcePath, err)) return false;
        c.id = cid;
        int64_t off = 0;
        if (!optInt(cj, "offsetTicks", off, err)) return false;
        c.offsetTicks = off;
        if (!optInt(cj, "fadeInTicks", c.fadeInTicks, err)) return false;
        if (!optInt(cj, "fadeOutTicks", c.fadeOutTicks, err)) return false;
        out.audioClips.push_back(std::move(c));
    }
    (void)p;
    return true;
}
} // namespace

namespace {
json::Value projectBodyToJson(const Project& p, bool includeLegacyRouting, bool includeRouting,
                              bool includeFxGrid = false) {
    using namespace json;
    Value j = Value::object();
    j.set("id", Value::integer(p.id));
    j.set("name", Value::str(p.name));
    j.set("nextId", Value::integer(p.nextId));
    j.set("tempoBpm", Value::number(p.tempoBpm));
    Value ts = Value::object();
    ts.set("numerator", Value::integer(p.timeSigNumerator));
    ts.set("denominator", Value::integer(p.timeSigDenominator));
    j.set("timeSignature", std::move(ts));
    j.set("sampleRate", Value::integer(p.sampleRate));
    j.set("ppq", Value::integer(kPpq));
    j.set("loopEndTick", Value::integer(p.loopEndTick));
    j.set("pdcEnabled", Value::boolean(p.pdcEnabled));
    j.set("masterGainDb", Value::number(p.masterGainDb));
    Value tracks = Value::array();
    for (const auto& t : p.tracks) tracks.push(trackToJson(t, includeLegacyRouting));
    j.set("tracks", std::move(tracks));
    Value markers = Value::array();
    for (const auto& m : p.markers) {
        Value mj = Value::object();
        mj.set("id", Value::integer(m.id));
        mj.set("name", Value::str(m.name));
        mj.set("tick", Value::integer(m.tick));
        markers.push(std::move(mj));
    }
    j.set("markers", std::move(markers));
    {
        Value lanes = Value::array();
        for (const auto& l : p.automationLanes) {
            Value lj = Value::object();
            lj.set("id", Value::integer(l.id));
            lj.set("trackId", Value::integer(l.trackId));
            lj.set("target", Value::str(l.target));
            lj.set("effectId", Value::integer(l.effectId));
            lj.set("paramId", Value::integer(l.paramId));
            if (!l.key.empty()) lj.set("key", Value::str(l.key));
            Value pts = Value::array();
            for (const auto& pt : l.points) {
                Value pj2 = Value::object();
                pj2.set("id", Value::integer(pt.id));
                pj2.set("tick", Value::integer(pt.tick));
                pj2.set("value", Value::number(pt.value));
                pj2.set("curve", Value::str(pt.curve));
                pts.push(std::move(pj2));
            }
            lj.set("points", std::move(pts));
            lanes.push(std::move(lj));
        }
        j.set("automationLanes", std::move(lanes));
        Value regions = Value::array();
        for (const auto& r : p.regions) {
            Value rj = Value::object();
            rj.set("id", Value::integer(r.id));
            rj.set("name", Value::str(r.name));
            rj.set("startTick", Value::integer(r.startTick));
            rj.set("endTick", Value::integer(r.endTick));
            regions.push(std::move(rj));
        }
        j.set("regions", std::move(regions));
        Value groups = Value::array();
        for (const auto& g : p.groups) {
            Value gj = Value::object();
            gj.set("id", Value::integer(g.id));
            gj.set("name", Value::str(g.name));
            gj.set("color", Value::str(g.color));
            groups.push(std::move(gj));
        }
        j.set("groups", std::move(groups));
    }
    if (includeRouting) j.set("routing", routingGraphToJson(p.routing));
    if (includeFxGrid) {
        if (!p.fxGrids.empty()) {
            Value fxs = Value::array();
            for (const auto& fx : p.fxGrids) fxs.push(fxGridToJson(fx));
            j.set("fxGrids", std::move(fxs));
        }
        if (!p.masterEffects.empty()) {
            Value me = Value::array();
            for (const auto& e : p.masterEffects) {
                Value ej = Value::object();
                ej.set("id", Value::integer(e.id));
                ej.set("kind", Value::str(e.kind));
                ej.set("enabled", Value::boolean(e.enabled));
                if (!e.fxGridId.empty()) ej.set("fxGridId", Value::str(e.fxGridId));
                if (!e.pluginPath.empty()) ej.set("pluginPath", Value::str(e.pluginPath));
                if (!e.pluginClassId.empty()) ej.set("pluginClassId", Value::str(e.pluginClassId));
                if (!e.pluginStateBase64.empty()) ej.set("pluginStateBase64", Value::str(e.pluginStateBase64));
                if (!e.pluginParams.empty()) {
                    Value pps = Value::array();
                    for (const auto& kv : e.pluginParams) {
                        Value pj3 = Value::object();
                        pj3.set("id", Value::integer(kv.first));
                        pj3.set("value", Value::number(kv.second));
                        pps.push(std::move(pj3));
                    }
                    ej.set("pluginParams", std::move(pps));
                }
                Value ps = Value::object();
                for (const auto& kv : e.params) ps.set(kv.first, Value::number(kv.second));
                ej.set("params", std::move(ps));
                me.push(std::move(ej));
            }
            j.set("masterEffects", std::move(me));
        }
    }
    return j;
}
} // namespace

json::Value projectToJson(const Project& p) {
    // Proyeccion de API: routing canonico + campos legacy derivados (sends,
    // sidechainTrackId) para clientes historicos. El documento v8 no duplica.
    return projectBodyToJson(p, true, true, true);
}

std::optional<json::Value> projectDocumentToJsonVersion(const Project& p, int version, Error* error) {
    using namespace json;
    if (version == kLegacyFormatVersion) {
        std::string why;
        if (!routingIsV7Representable(p, &why)) {
            if (error) *error = validationError("UNSUPPORTED", "proyecto no representable en v7 sin perdida: " + why, "formatVersion");
            return std::nullopt;
        }
        Project copy = p;
        if (!copy.routing.nodes.empty()) syncLegacyProjectionsFromRouting(copy);
        Value doc = Value::object();
        doc.set("formatVersion", Value::integer(kLegacyFormatVersion));
        doc.set("project", projectBodyToJson(copy, true, false));
        return doc;
    }
    if (version == kFormatVersion) {
        Value doc = Value::object();
        doc.set("formatVersion", Value::integer(kFormatVersion));
        doc.set("project", projectBodyToJson(p, false, true, true));
        return doc;
    }
    if (error) *error = validationError("UNSUPPORTED", "formatVersion de escritura no soportada: " + std::to_string(version), "formatVersion");
    return std::nullopt;
}

json::Value projectDocumentToJson(const Project& p) {
    const int target = routingIsV7Representable(p) ? kLegacyFormatVersion : kFormatVersion;
    auto doc = projectDocumentToJsonVersion(p, target, nullptr);
    return doc.value_or(json::Value::object());
}

std::optional<Error> projectFromDocumentJson(const json::Value& doc, Project& out) {
    using namespace json;
    Error err;
    if (!doc.isObject()) return validationError("PARSE_ERROR", "documento de proyecto no es objeto");
    if (!checkKeys(doc, {"formatVersion", "project"}, err, "documento")) return err;
    const Value* ver = doc.find("formatVersion");
    if (!ver || ver->type() != Value::Type::Int) return validationError("PARSE_ERROR", "falta formatVersion entero", "formatVersion");
    if (ver->asInt() < 1 || ver->asInt() > kFormatVersion)
        return validationError("UNSUPPORTED", "formatVersion no soportada: " + std::to_string(ver->asInt()), "formatVersion");
    const int64_t docVer = ver->asInt();
    const Value* pj = doc.find("project");
    if (!pj || !pj->isObject()) return validationError("PARSE_ERROR", "falta project", "project");
    std::vector<std::string> projectKeys = {"id","name","nextId","tempoBpm","timeSignature","sampleRate","ppq","loopEndTick","pdcEnabled","masterGainDb","tracks","markers","automationLanes","regions","groups"};
    if (docVer >= 8) {
        projectKeys.push_back("routing");
        projectKeys.push_back("fxGrids");
        projectKeys.push_back("masterEffects");
    }
    if (!checkKeys(*pj, projectKeys, err, "project")) return err;

    Project tmp;
    int64_t id = 0, nextId = 0, sr = 0, ppq = 0, loop = 0;
    if (!reqInt(*pj, "id", id, err) || !reqInt(*pj, "nextId", nextId, err) ||
        !reqStr(*pj, "name", tmp.name, err) || !reqInt(*pj, "sampleRate", sr, err) ||
        !reqInt(*pj, "ppq", ppq, err)) return err;
    tmp.id = id; tmp.nextId = nextId; tmp.sampleRate = static_cast<int>(sr);
    if (ppq != kPpq) return validationError("UNSUPPORTED", "ppq distinto de 960 no soportado en v1", "ppq");
    if (!reqNum(*pj, "tempoBpm", tmp.tempoBpm, err)) return err;
    if (!optInt(*pj, "loopEndTick", loop, err)) return err;
    tmp.loopEndTick = loop;
    if (!optBool(*pj, "pdcEnabled", tmp.pdcEnabled, err)) return err;
    if (!optNum(*pj, "masterGainDb", tmp.masterGainDb, err)) return err;
    const Value* ts = pj->find("timeSignature");
    if (!ts || !ts->isObject()) return validationError("VALIDATION_MISSING_FIELD", "falta timeSignature", "timeSignature");
    int64_t num = 4, den = 4;
    if (!reqInt(*ts, "numerator", num, err) || !reqInt(*ts, "denominator", den, err)) return err;
    tmp.timeSigNumerator = static_cast<int>(num);
    tmp.timeSigDenominator = static_cast<int>(den);

    const Value* tracks = pj->find("tracks");
    if (!tracks || !tracks->isArray()) return validationError("VALIDATION_MISSING_FIELD", "falta tracks", "tracks");
    for (const auto& tj : tracks->asArray()) {
        Track t;
        if (!parseTrack(tj, tmp, t, err)) return err;
        tmp.tracks.push_back(std::move(t));
    }
    const Value* markers = pj->find("markers");
    if (markers) {
        if (!markers->isArray()) return validationError("PARSE_ERROR", "markers no es array", "markers");
        for (const auto& mj : markers->asArray()) {
            if (!checkKeys(mj, {"id","name","tick"}, err, "marker")) return err;
            Marker m; int64_t mid = 0;
            if (!reqInt(mj, "id", mid, err) || !reqStr(mj, "name", m.name, err) || !reqInt(mj, "tick", m.tick, err)) return err;
            m.id = mid;
            tmp.markers.push_back(std::move(m));
        }
    }
    // Campos v2 (ausentes en documentos v1: se migran a vacío).
    if (const Value* lanes = pj->find("automationLanes")) {
        if (!lanes->isArray()) return validationError("PARSE_ERROR", "automationLanes no es array", "automationLanes");
        for (const auto& lj : lanes->asArray()) {
            if (!checkKeys(lj, {"id","trackId","target","effectId","paramId","key","points"}, err, "automationLane")) return err;
            AutomationLane lane; int64_t lid = 0, ltid = 0, leid = 0, lpid = 0;
            if (!reqInt(lj, "id", lid, err) || !reqInt(lj, "trackId", ltid, err) || !reqStr(lj, "target", lane.target, err)) return err;
            if (!optInt(lj, "effectId", leid, err) || !optInt(lj, "paramId", lpid, err)) return err;
            if (!optStr(lj, "key", lane.key, err)) return err;
            lane.id = lid; lane.trackId = ltid; lane.effectId = leid; lane.paramId = static_cast<uint32_t>(lpid);
            const Value* pts = lj.find("points");
            if (!pts || !pts->isArray()) return validationError("VALIDATION_MISSING_FIELD", "falta points", "points");
            for (const auto& pj2 : pts->asArray()) {
                if (!checkKeys(pj2, {"id","tick","value","curve"}, err, "automationPoint")) return err;
                AutomationPoint pt; int64_t pid = 0, tick = 0;
                if (!reqInt(pj2, "id", pid, err) || !reqInt(pj2, "tick", tick, err) || !reqNum(pj2, "value", pt.value, err)) return err;
                pt.id = pid; pt.tick = tick;
                std::string curve = "linear";
                if (!optStr(pj2, "curve", curve, err)) return err;
                pt.curve = curve;
                lane.points.push_back(pt);
            }
            tmp.automationLanes.push_back(std::move(lane));
        }
    }
    if (const Value* regions = pj->find("regions")) {
        if (!regions->isArray()) return validationError("PARSE_ERROR", "regions no es array", "regions");
        for (const auto& rj : regions->asArray()) {
            if (!checkKeys(rj, {"id","name","startTick","endTick"}, err, "region")) return err;
            Region r; int64_t rid = 0;
            if (!reqInt(rj, "id", rid, err) || !reqStr(rj, "name", r.name, err) ||
                !reqInt(rj, "startTick", r.startTick, err) || !reqInt(rj, "endTick", r.endTick, err)) return err;
            r.id = rid;
            tmp.regions.push_back(std::move(r));
        }
    }
    if (const Value* groups = pj->find("groups")) {
        if (!groups->isArray()) return validationError("PARSE_ERROR", "groups no es array", "groups");
        for (const auto& gj : groups->asArray()) {
            if (!checkKeys(gj, {"id","name","color"}, err, "group")) return err;
            TrackGroup g; int64_t gid = 0;
            if (!reqInt(gj, "id", gid, err) || !reqStr(gj, "name", g.name, err)) return err;
            g.id = gid;
            std::string color;
            if (!optStr(gj, "color", color, err)) return err;
            g.color = color;
            tmp.groups.push_back(std::move(g));
        }
    }
    if (docVer >= 8) {
        if (const Value* fxs = pj->find("fxGrids")) {
            if (!fxs->isArray()) return validationError("PARSE_ERROR", "fxGrids debe ser array", "fxGrids");
            if (fxs->asArray().size() > kMaxFxGrids)
                return validationError("VALIDATION_OUT_OF_RANGE", "demasiadas instancias FX Grid", "fxGrids");
            for (const auto& fj : fxs->asArray()) {
                FxGridInstance fx;
                if (auto e = fxGridFromJson(fj, fx)) return e;
                tmp.fxGrids.push_back(std::move(fx));
            }
        }
        if (const Value* mes = pj->find("masterEffects")) {
            if (!mes->isArray()) return validationError("PARSE_ERROR", "masterEffects debe ser array", "masterEffects");
            for (const auto& ej : mes->asArray()) {
                if (!checkKeys(ej, {"id","kind","enabled","fxGridId","pluginPath","pluginClassId","pluginStateBase64","pluginParams","params"}, err, "masterEffect")) return err;
                EffectDef e; int64_t eid = 0;
                if (!reqInt(ej, "id", eid, err) || !reqStr(ej, "kind", e.kind, err)) return err;
                e.id = eid;
                if (!optBool(ej, "enabled", e.enabled, err)) return err;
                if (!optStr(ej, "fxGridId", e.fxGridId, err)) return err;
                if (!optStr(ej, "pluginPath", e.pluginPath, err) || !optStr(ej, "pluginClassId", e.pluginClassId, err) ||
                    !optStr(ej, "pluginStateBase64", e.pluginStateBase64, err)) return err;
                if (const Value* pps = ej.find("pluginParams")) {
                    if (!pps->isArray()) return validationError("PARSE_ERROR", "pluginParams no es array", "pluginParams");
                    for (const auto& pj3 : pps->asArray()) {
                        const Value* pid = pj3.find("id");
                        const Value* pval = pj3.find("value");
                        if (pid && pval && pid->type() == Value::Type::Int && pval->isNumber())
                            e.pluginParams.push_back({static_cast<uint32_t>(pid->asInt()), pval->asDouble()});
                    }
                }
                if (const Value* ps = ej.find("params")) {
                    if (!ps->isObject()) return validationError("PARSE_ERROR", "params de masterEffect no es objeto", "params");
                    for (const auto& kv : ps->asObject()) {
                        if (!kv.second.isNumber()) return validationError("PARSE_ERROR", "valor de parametro no numerico", kv.first);
                        e.params.push_back({kv.first, kv.second.asDouble()});
                    }
                }
                tmp.masterEffects.push_back(std::move(e));
            }
        }
        // v8: routing es la unica fuente de verdad; no se aceptan duplicados
        // legacy editables en sends/sidechainTrackId.
        for (const auto& t : tmp.tracks) {
            if (!t.sends.empty())
                return validationError("PARSE_ERROR",
                    "documento v8 no debe duplicar routing en tracks[].sends (use routing)", "sends");
            for (const auto& e : t.effects) {
                for (const auto& kv : e.params) {
                    if (kv.first == "sidechainTrackId" && std::fabs(kv.second) > 1e-9)
                        return validationError("PARSE_ERROR",
                            "documento v8 no debe duplicar sidechain en effects.params.sidechainTrackId (use routing)",
                            "sidechainTrackId");
                }
            }
        }
        const Value* rj = pj->find("routing");
        if (!rj) return validationError("VALIDATION_MISSING_FIELD", "falta routing en documento v8", "routing");
        if (auto re = routingGraphFromJson(*rj, tmp, tmp.routing)) return re;
        syncLegacyProjectionsFromRouting(tmp);
        if (auto v = validate(tmp)) return v;
    } else {
        if (auto v = validate(tmp)) return v; // valida sends/sidechain legacy antes de migrar
        buildRoutingGraphFromLegacy(tmp);
        if (auto v = validate(tmp)) return v;
    }
    // nextId debe ser mayor que todo id existente (integridad de referencias).
    Id maxId = tmp.id;
    auto see = [&](Id x) { maxId = std::max(maxId, x); };
    for (const auto& t : tmp.tracks) {
        see(t.id);
        for (const auto& c : t.midiClips) { see(c.id); for (const auto& n : c.notes) see(n.id); }
        for (const auto& c : t.audioClips) see(c.id);
    }
    for (const auto& m : tmp.markers) see(m.id);
    for (const auto& g : tmp.groups) see(g.id);
    for (const auto& r : tmp.regions) see(r.id);
    for (const auto& l : tmp.automationLanes) { see(l.id); for (const auto& pt : l.points) see(pt.id); }
    for (const auto& t : tmp.tracks) for (const auto& e : t.effects) see(e.id);
    for (const auto& e : tmp.masterEffects) see(e.id);
    if (tmp.nextId <= maxId) return validationError("CONFLICT", "nextId no es mayor que los ids existentes", "nextId");
    out = std::move(tmp);
    return std::nullopt;
}

} // namespace daw::core
