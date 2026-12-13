#include "audio/NativeInstruments.hpp"
#include <cmath>

namespace daw::audio {
namespace {

std::vector<NativeParamDef> synthParams() {
    return {
        {1, "osc1Wave", 0, 3, 1},       {2, "osc2Wave", 0, 3, 1},
        {3, "osc2Mix", 0, 1, 0},        {4, "osc2DetuneCents", -100, 100, 0},
        {5, "osc2PitchSemi", -24, 24, 0}, {6, "cutoffHz", 20, 18000, 8000},
        {7, "resonance", 0, 1, 0.1},    {8, "attackMs", 0, 2000, 5},
        {9, "decayMs", 0, 4000, 80},    {10, "sustain", 0, 1, 0.7},
        {11, "releaseMs", 0, 8000, 50}, {12, "lfoRateHz", 0.01, 20, 0.1},
        {13, "lfoToCutoff", 0, 1, 0},   {14, "lfoToPitch", 0, 1, 0},
        {15, "unison", 1, 4, 1},        {16, "detuneCents", 0, 50, 0},
        {17, "glideMs", 0, 1000, 0},    {18, "gainDb", -24, 12, 0},
    };
}

} // namespace

const std::vector<NativeInstrumentDef>& nativeCatalog() {
    static const std::vector<NativeInstrumentDef> catalog = {
        {"builtin.synth", "Synth interno (clasico)", "Synth", NS_NONE, {},
         {{"sine", {}}, {"saw", {}}, {"square", {}}}},
        {"dawai.poly-synth", "Poly Synth", "Synth", NS_POLY, synthParams(),
         {{"Init Saw", {{1, 1}, {6, 8000}, {7, 0.1}, {8, 5}, {9, 80}, {10, 0.7}, {11, 50}}},
          {"Warm Pad", {{1, 1}, {2, 3}, {3, 0.4}, {4, 8}, {6, 1200}, {7, 0.15}, {8, 400}, {9, 800}, {10, 0.75}, {11, 1500}, {12, 0.15}, {13, 0.25}, {15, 2}, {16, 12}}},
          {"Pluck", {{1, 2}, {6, 2800}, {7, 0.2}, {8, 2}, {9, 300}, {10, 0}, {11, 120}}},
          {"Sine Keys", {{1, 0}, {6, 18000}, {8, 3}, {9, 400}, {10, 0.5}, {11, 300}}}}},
        {"dawai.mono-synth", "Mono Synth", "Synth", NS_MONO, synthParams(),
         {{"Lead", {{1, 1}, {6, 4000}, {8, 3}, {9, 100}, {10, 0.8}, {11, 80}, {17, 60}}},
          {"Square Lead", {{1, 2}, {6, 2500}, {8, 3}, {9, 120}, {10, 0.7}, {11, 90}, {17, 40}}}}},
        {"dawai.bass-synth", "Bass Synth", "Bass", NS_BASS, synthParams(),
         {{"Sub Saw", {{1, 1}, {2, 0}, {3, 0.5}, {5, -12}, {6, 700}, {7, 0.4}, {8, 2}, {9, 150}, {10, 0.6}, {11, 80}}},
          {"Growl", {{1, 1}, {2, 0}, {3, 0.4}, {5, -12}, {6, 900}, {7, 0.75}, {8, 2}, {9, 200}, {10, 0.6}, {11, 90}, {12, 6}, {13, 0.8}}}}},
        {"dawai.sub-bass", "Sub Bass", "Bass", NS_SUB, synthParams(),
         {{"Sub Sine", {{1, 0}, {6, 18000}, {8, 3}, {9, 100}, {10, 1.0}, {11, 60}}},
          {"Sub Warm", {{1, 0}, {2, 0}, {3, 0.35}, {4, 5}, {6, 3000}, {8, 4}, {9, 150}, {10, 0.9}, {11, 80}}}}},
        {"dawai.drum-machine", "Drum Machine", "Drums", NS_DRUMS,
         {{18, "gainDb", -24, 12, 0}, {20, "decayScale", 0.25, 4, 1}, {21, "tune", 0.5, 2, 1}},
         {{"Studio Kit", {{18, 0}, {20, 1}, {21, 1}}},
          {"LoFi Kit", {{18, -2}, {20, 1.8}, {21, 0.8}}}}},
        {"dawai.sampler", "Sampler", "Sampler", NS_SAMPLER,
         {{18, "gainDb", -24, 12, 0}, {30, "rootNote", 0, 127, 60}, {31, "loop", 0, 1, 0},
          {6, "cutoffHz", 20, 18000, 18000}, {7, "resonance", 0, 1, 0.05},
          {8, "attackMs", 0, 2000, 2}, {11, "releaseMs", 0, 8000, 60}},
         {{"Shot", {{31, 0}}}, {"Loop", {{31, 1}, {8, 5}, {11, 200}}}}},
        {"dawai.piano", "Piano", "Piano", NS_PIANO,
         {{18, "gainDb", -24, 12, 0}, {40, "brightness", 0, 1, 0.65}, {41, "decayScale", 0.3, 3, 1}, {6, "cutoffHz", 20, 18000, 18000}},
         {{"Grand", {{40, 0.7}, {41, 1}}}, {"Mellow", {{40, 0.3}, {41, 1.5}}}}},
    };
    return catalog;
}

const NativeInstrumentDef* findNativeInstrument(const std::string& id) {
    for (const auto& def : nativeCatalog())
        if (def.id == id) return &def;
    return nullptr;
}

std::string nativeIdOfKind(const std::string& instrumentKind) {
    size_t colon = instrumentKind.find(':');
    if (instrumentKind.rfind("dawai.sampler:", 0) == 0) return "dawai.sampler";
    return colon == std::string::npos ? instrumentKind : instrumentKind.substr(0, colon);
}

int nativeKindTagOf(const std::string& instrumentKind) {
    if (instrumentKind.rfind("dawai.", 0) != 0) return NS_NONE;
    const NativeInstrumentDef* def = findNativeInstrument(nativeIdOfKind(instrumentKind));
    return def ? def->tag : NS_NONE;
}

bool applyNativeParam(NativeSynthParams& p, uint32_t id, double v) {
    switch (id) {
        case 1: p.osc1Wave = v; return true;
        case 2: p.osc2Wave = v; return true;
        case 3: p.osc2Mix = v; return true;
        case 4: p.osc2DetuneCents = v; return true;
        case 5: p.osc2PitchSemi = v; return true;
        case 6: p.cutoffHz = v; return true;
        case 7: p.resonance = v; return true;
        case 8: p.attackMs = v; return true;
        case 9: p.decayMs = v; return true;
        case 10: p.sustain = v; return true;
        case 11: p.releaseMs = v; return true;
        case 12: p.lfoRateHz = v; return true;
        case 13: p.lfoToCutoff = v; return true;
        case 14: p.lfoToPitch = v; return true;
        case 15: p.unison = v; return true;
        case 16: p.detuneCents = v; return true;
        case 17: p.glideMs = v; return true;
        case 18: p.gainDb = v; return true;
        case 20: p.drumDecay = v; return true;
        case 21: p.drumTune = v; return true;
        case 30: p.samplerRoot = v; return true;
        case 31: p.samplerLoop = v; return true;
        case 40: p.pianoBright = v; return true;
        case 41: p.pianoDecay = v; return true;
        default: return false;
    }
}

double nativeParamValue(const NativeSynthParams& p, uint32_t id) {
    switch (id) {
        case 1: return p.osc1Wave;
        case 2: return p.osc2Wave;
        case 3: return p.osc2Mix;
        case 4: return p.osc2DetuneCents;
        case 5: return p.osc2PitchSemi;
        case 6: return p.cutoffHz;
        case 7: return p.resonance;
        case 8: return p.attackMs;
        case 9: return p.decayMs;
        case 10: return p.sustain;
        case 11: return p.releaseMs;
        case 12: return p.lfoRateHz;
        case 13: return p.lfoToCutoff;
        case 14: return p.lfoToPitch;
        case 15: return p.unison;
        case 16: return p.detuneCents;
        case 17: return p.glideMs;
        case 18: return p.gainDb;
        case 20: return p.drumDecay;
        case 21: return p.drumTune;
        case 30: return p.samplerRoot;
        case 31: return p.samplerLoop;
        case 40: return p.pianoBright;
        case 41: return p.pianoDecay;
        default: return 0.0;
    }
}

NativeSynthParams resolveNativeParams(const daw::core::InstrumentRef& ref, const NativeInstrumentDef& def) {
    NativeSynthParams p;
    for (const auto& pd : def.params) applyNativeParam(p, pd.id, pd.defV);
    for (const auto& preset : def.presets) {
        if (preset.name == ref.preset) {
            for (const auto& kv : preset.values) applyNativeParam(p, kv.first, kv.second);
            break;
        }
    }
    for (const auto& kv : ref.params) applyNativeParam(p, kv.first, kv.second);
    return p;
}

double drumSample(int pitch, double ageSec, double vel01, double decayScale, double tune, uint32_t& rngState) {
    auto noise = [&rngState]() {
        rngState ^= rngState << 13;
        rngState ^= rngState >> 17;
        rngState ^= rngState << 5;
        return static_cast<double>(rngState & 0xFFFFu) / 32768.0 - 1.0;
    };
    double t = ageSec;
    double s = 0.0;
    switch (pitch) {
        case 36: case 35: { // bombo: seno con barrido de pitch descendente (fase = integral analitica)
            double cycles = tune * (45.0 * t + 105.0 * (decayScale / 30.0) * (1.0 - std::exp(-t * 30.0 / decayScale)));
            s = std::sin(2.0 * 3.14159265358979323846 * cycles) * std::exp(-t * 4.5 / decayScale);
            break;
        }
        case 38: case 39: case 40: { // caja: ruido BP-ish + cuerpo
            double n = noise();
            double body = std::sin(2.0 * 3.14159265358979323846 * 185.0 * tune * t);
            s = (0.75 * n * std::exp(-t * 14.0 / decayScale) + 0.45 * body * std::exp(-t * 22.0 / decayScale));
            break;
        }
        case 49: { // crash
            double n = noise();
            s = n * std::exp(-t * 2.2 / decayScale);
            break;
        }
        case 51: case 59: { // ride
            double n = noise();
            s = n * 0.5 * std::exp(-t * 3.0 / decayScale) + 0.3 * std::sin(2.0 * 3.14159265358979323846 * 6200.0 * t) * std::exp(-t * 5.0 / decayScale);
            break;
        }
        case 43: case 45: case 47: case 48: { // toms (fase integrada)
            double f0 = pitch <= 43 ? 95.0 : (pitch == 45 ? 120.0 : (pitch == 47 ? 150.0 : 175.0));
            double cycles = f0 * tune * (t + 0.35 * (decayScale / 25.0) * (1.0 - std::exp(-t * 25.0 / decayScale)));
            s = std::sin(2.0 * 3.14159265358979323846 * cycles) * std::exp(-t * 5.5 / decayScale);
            break;
        }
        default: { // hats (42/44/46) y resto: ruido agudo corto/largo
            double n = noise();
            double dec = pitch == 46 ? 2.8 : 22.0;
            s = n * std::exp(-t * dec / decayScale);
            break;
        }
    }
    return s * vel01;
}

} // namespace daw::audio
