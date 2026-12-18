#include "audio/Effects.hpp"
#include <cstdio>
#include "plugins/ClapHost.hpp"
#include "plugins/Vst3Host.hpp"
#include <algorithm>
#include <cmath>

namespace daw::audio {
namespace {

constexpr double kPi = 3.14159265358979323846;

struct Coeffs { double b0, b1, b2, a1, a2; };

Coeffs normalize(double b0, double b1, double b2, double a0, double a1, double a2) {
    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

Coeffs peakingCoeffs(double f, double gainDb, double q, double sr) {
    double A = std::pow(10.0, gainDb / 40.0);
    double w = 2 * kPi * f / sr;
    double alpha = std::sin(w) / (2 * q);
    double cw = std::cos(w);
    return normalize(1 + alpha * A, -2 * cw, 1 - alpha * A, 1 + alpha / A, -2 * cw, 1 - alpha / A);
}
Coeffs highpassCoeffs(double f, double q, double sr) {
    double w = 2 * kPi * f / sr;
    double alpha = std::sin(w) / (2 * q);
    double cw = std::cos(w);
    return normalize((1 + cw) / 2, -(1 + cw), (1 + cw) / 2, 1 + alpha, -2 * cw, 1 - alpha);
}
Coeffs lowpassCoeffs(double f, double q, double sr) {
    double w = 2 * kPi * f / sr;
    double alpha = std::sin(w) / (2 * q);
    double cw = std::cos(w);
    return normalize((1 - cw) / 2, 1 - cw, (1 - cw) / 2, 1 + alpha, -2 * cw, 1 - alpha);
}

BiquadState toState(const Coeffs& c) {
    BiquadState s;
    s.b0 = c.b0; s.b1 = c.b1; s.b2 = c.b2; s.a1 = c.a1; s.a2 = c.a2;
    return s;
}
double paramOr(const daw::core::EffectDef& def, const char* name, double dflt) {
    return def.paramOr(name, dflt);
}

// Automatizacion fxParam de efectos internos: paramId = indice del spec (1-based)
// en effectParamSpecs(kind); el valor llega normalizado 0..1 y se desnormaliza
// al rango del parametro antes de aplicarlo.
template <typename Setter>
bool applyFxParam(const char* kind, uint32_t paramId, double normalized, Setter&& setter) {
    const auto& specs = daw::core::effectParamSpecs(kind);
    if (paramId < 1 || paramId > specs.size()) return false;
    const auto& sp = specs[paramId - 1];
    double real = sp.minValue + normalized * (sp.maxValue - sp.minValue);
    setter(sp.name, real);
    return true;
}
double dbToLin(double db) { return std::pow(10.0, db / 20.0); }

} // namespace

BiquadState makePeaking(double freqHz, double gainDb, double q, double sampleRate) {
    return toState(peakingCoeffs(freqHz, gainDb, q, sampleRate));
}
BiquadState makeHighpass(double freqHz, double q, double sampleRate) {
    return toState(highpassCoeffs(freqHz, q, sampleRate));
}
BiquadState makeLowpass(double freqHz, double q, double sampleRate) {
    return toState(lowpassCoeffs(freqHz, q, sampleRate));
}

// ---------------- EQ ----------------
EqProcessor::EqProcessor(const daw::core::EffectDef& def, int sampleRate, int channels)
    : sampleRate_(sampleRate) {
    for (const auto& sp : daw::core::effectParamSpecs("eq")) params_[sp.name] = paramOr(def, sp.name, sp.defaultValue);
    ch_.assign(static_cast<size_t>(std::max(1, channels)), ChannelBands{});
    recompute();
}

void EqProcessor::recompute() {
    auto P = [&](const char* n, double dflt) {
        auto it = params_.find(n);
        return it == params_.end() ? dflt : it->second;
    };
    double hpF = P("hpFreq", 0);
    double lpF = P("lpFreq", 0);
    for (auto& chb : ch_) {
        chb.hp = makeHighpass(hpF > 0 ? hpF : 1.0, 0.7071, sampleRate_);
        if (hpF <= 0) { chb.hp = BiquadState{}; }
        chb.lp = makeLowpass(lpF > 0 ? lpF : sampleRate_ * 0.49, 0.7071, sampleRate_);
        if (lpF <= 0) { chb.lp = BiquadState{}; }
        for (int b = 0; b < 4; ++b) {
            std::string fs = "f" + std::to_string(b + 1);
            std::string gs = "g" + std::to_string(b + 1);
            std::string qs = "q" + std::to_string(b + 1);
            double f = P(fs.c_str(), 1000);
            double g = P(gs.c_str(), 0);
            double q = P(qs.c_str(), 1.0);
            chb.bands[static_cast<size_t>(b)] = (g == 0.0) ? BiquadState{} : makePeaking(f, g, q, sampleRate_);
        }
    }
}

void EqProcessor::setParamNormalized(uint32_t id, double v) {
    if (applyFxParam("eq", id, v, [&](const char* name, double real) {
            params_[name] = real;
            dirty_ = true;
        })) {
    }
}

void EqProcessor::process(float* data, int frames, int channels) {
    if (dirty_) { recompute(); dirty_ = false; }
    int nch = std::min(channels, static_cast<int>(ch_.size()));
    for (int f = 0; f < frames; ++f) {
        for (int c = 0; c < nch; ++c) {
            auto& chb = ch_[static_cast<size_t>(c)];
            double x = data[static_cast<size_t>(f) * static_cast<size_t>(channels) + static_cast<size_t>(c)];
            x = chb.hp.process(x);
            for (auto& b : chb.bands) x = b.process(x);
            x = chb.lp.process(x);
            data[static_cast<size_t>(f) * static_cast<size_t>(channels) + static_cast<size_t>(c)] = static_cast<float>(x);
        }
    }
}

double EqProcessor::responseDbAt(double freqHz) const {
    if (ch_.empty()) return 0.0;
    const auto& chb = ch_[0];
    double m = chb.hp.magnitudeAt(freqHz, sampleRate_);
    for (const auto& b : chb.bands) m *= b.magnitudeAt(freqHz, sampleRate_);
    m *= chb.lp.magnitudeAt(freqHz, sampleRate_);
    return m > 0 ? 20.0 * std::log10(m) : -120.0;
}

void EqProcessor::reset() {
    auto zero = [](BiquadState& b) { b.x1 = b.x2 = b.y1 = b.y2 = 0; };
    for (auto& c : ch_) {
        zero(c.hp); zero(c.lp);
        for (auto& b : c.bands) zero(b);
    }
}

// ---------------- Compresor ----------------
CompressorProcessor::CompressorProcessor(const daw::core::EffectDef& def, int sampleRate)
    : thresholdDb_(paramOr(def, "thresholdDb", -18)),
      ratio_(paramOr(def, "ratio", 4)),
      kneeDb_(paramOr(def, "kneeDb", 6)),
      makeupLinear_(daw::core::dbToGain(paramOr(def, "makeupDb", 0))),
      sampleRate_(sampleRate) {
    double attackMs = paramOr(def, "attackMs", 10);
    double releaseMs = paramOr(def, "releaseMs", 100);
    attackCoeff_ = std::exp(-1.0 / (std::max(1.0, attackMs * 0.001 * sampleRate)));
    releaseCoeff_ = std::exp(-1.0 / (std::max(1.0, releaseMs * 0.001 * sampleRate)));
    lookaheadSamples_ = static_cast<int64_t>(std::llround(paramOr(def, "lookaheadMs", 0) * 0.001 * sampleRate));
    if (lookaheadSamples_ > 0)
        delayBuf_.assign(static_cast<size_t>(lookaheadSamples_) * 2, 0.0f);
    // Capacidad preparada en init (fuera de RT) para el buffer de sidechain.
    sidechainBuf_.reserve(8192 * 2);
}

void CompressorProcessor::setSidechainBuffer(const float* interleaved, int frames) {
    if (!interleaved || frames <= 0) {
        sidechainActive_ = false;
        sidechainBufSamples_ = 0;
        return;
    }
    const size_t need = static_cast<size_t>(frames) * 2u;
    if (need > sidechainBuf_.capacity()) {
        sidechainActive_ = false;
        sidechainBufSamples_ = 0;
        return;
    }
    if (sidechainBuf_.size() < need) sidechainBuf_.resize(need);
    std::copy(interleaved, interleaved + need, sidechainBuf_.begin());
    sidechainBufSamples_ = need;
    sidechainActive_ = true;
}

void CompressorProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("compressor", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "thresholdDb") thresholdDb_ = real;
        else if (n == "ratio") ratio_ = real;
        else if (n == "kneeDb") kneeDb_ = real;
        else if (n == "makeupDb") makeupLinear_ = daw::core::dbToGain(real);
        else if (n == "attackMs") attackCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
        else if (n == "releaseMs") releaseCoeff_ = std::exp(-1.0 / (std::max(1.0, real * 0.001 * sampleRate_)));
        else if (n == "lookaheadMs") {
            lookaheadSamples_ = static_cast<int64_t>(std::llround(real * 0.001 * sampleRate_));
            if (lookaheadSamples_ > 0) delayBuf_.assign(static_cast<size_t>(lookaheadSamples_) * 2, 0.0f);
            else delayBuf_.clear();
            delayWrite_ = 0;
        }
        // sidechainTrackId: enrutado estatico (init del renderer), no automatizable.
    });
}

void CompressorProcessor::process(float* data, int frames, int channels) {
    lastGrDb_ = 0.0;
    const double knee = std::max(0.01, kneeDb_);
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double inL = frame[0];
        double inR = channels >= 2 ? frame[1] : frame[0];
        double level;
        if (sidechainActive_ && sidechainBufSamples_ >= (static_cast<size_t>(f) + 1) * 2) {
            level = std::max(std::fabs(static_cast<double>(sidechainBuf_[static_cast<size_t>(f) * 2])),
                             std::fabs(static_cast<double>(sidechainBuf_[static_cast<size_t>(f) * 2 + 1])));
        } else {
            level = std::max(std::fabs(inL), std::fabs(inR));
        }
        double levelDb = level > 1e-9 ? 20.0 * std::log10(level) : -120.0;
        // Ganancia estática con soft-knee (dB).
        double targetGr = 0.0; // reducción como valor ≤ 0
        double over = levelDb - thresholdDb_;
        if (over > knee / 2) {
            targetGr = -(over - knee / 2) * (1.0 - 1.0 / ratio_);
        } else if (over > -knee / 2) {
            double x = over + knee / 2;
            targetGr = -(1.0 - 1.0 / ratio_) * (x * x) / (2.0 * knee);
        }
        double coeff = (targetGr < gainDbState_) ? attackCoeff_ : releaseCoeff_;
        gainDbState_ = coeff * gainDbState_ + (1.0 - coeff) * targetGr;
        double grNow = -gainDbState_; // positivo = dB reducidos
        if (grNow > lastGrDb_) lastGrDb_ = grNow;
        if (grNow > maxGrDb_) maxGrDb_ = grNow;
        double gainLin = daw::core::dbToGain(gainDbState_) * makeupLinear_;

        double outL, outR;
        if (lookaheadSamples_ > 0) {
            size_t n = delayBuf_.size() / 2;
            size_t rd = (delayWrite_ + n - static_cast<size_t>(lookaheadSamples_)) % n;
            outL = delayBuf_[rd * 2];
            outR = delayBuf_[rd * 2 + 1];
            delayBuf_[delayWrite_ * 2] = static_cast<float>(inL);
            delayBuf_[delayWrite_ * 2 + 1] = static_cast<float>(inR);
            delayWrite_ = (delayWrite_ + 1) % n;
        } else {
            outL = inL;
            outR = inR;
        }
        frame[0] = static_cast<float>(outL * gainLin);
        if (channels >= 2) frame[1] = static_cast<float>(outR * gainLin);
    }
}

void CompressorProcessor::reset() {
    gainDbState_ = 0.0;
    lastGrDb_ = 0.0;
    maxGrDb_ = 0.0;
    delayWrite_ = 0;
    std::fill(delayBuf_.begin(), delayBuf_.end(), 0.0f);
    sidechainActive_ = false;
    sidechainBufSamples_ = 0;
}

// ---------------- Delay ----------------
void DelayProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("delay", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "delayMs") {
            delayMs_ = real;
            int newLen = std::max(1, static_cast<int>(std::llround(delayMs_ * 0.001 * sampleRate_)));
            if (newLen != delaySamples_) {
                std::vector<float> nb(static_cast<size_t>(newLen) * 2, 0.0f);
                size_t copyN = std::min(nb.size(), buf_.size());
                std::copy(buf_.begin(), buf_.begin() + static_cast<long>(copyN), nb.begin());
                buf_ = std::move(nb);
                delaySamples_ = newLen;
                write_ %= static_cast<size_t>(delaySamples_);
            }
        } else if (n == "feedback") feedback_ = real;
        else if (n == "mix") mix_ = real;
    });
}

DelayProcessor::DelayProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    double ms = paramOr(def, "delayMs", 250);
    delayMs_ = ms;
    feedback_ = paramOr(def, "feedback", 0.3);
    mix_ = paramOr(def, "mix", 0.3);
    delaySamples_ = std::max(1, static_cast<int>(std::llround(ms * 0.001 * sampleRate)));
    buf_.assign(static_cast<size_t>(delaySamples_) * 2, 0.0f);
}

void DelayProcessor::process(float* data, int frames, int channels) {
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double dryL = frame[0];
        double dryR = channels >= 2 ? frame[1] : frame[0];
        double wetL = buf_[write_ * 2];
        double wetR = buf_[write_ * 2 + 1];
        buf_[write_ * 2] = static_cast<float>(dryL + wetL * feedback_);
        buf_[write_ * 2 + 1] = static_cast<float>(dryR + wetR * feedback_);
        write_ = (write_ + 1) % static_cast<size_t>(delaySamples_);
        frame[0] = static_cast<float>(dryL + wetL * mix_);
        if (channels >= 2) frame[1] = static_cast<float>(dryR + wetR * mix_);
    }
}

void DelayProcessor::reset() {
    write_ = 0;
    std::fill(buf_.begin(), buf_.end(), 0.0f);
}

// ---------------- Wrappers de plugin (Fase 3) ----------------
class Vst3EffectWrapper final : public IEffect {
public:
    bool load(const daw::core::EffectDef& def, int sampleRate, int maxFrames, std::string& error) {
        daw::plugins::PluginInfo info;
        if (!inst_.load(def.pluginPath, def.pluginClassId, sampleRate, maxFrames, def.pluginParams, def.pluginStateBase64, info, error))
            return false;
        maxFrames_ = maxFrames;
        return true;
    }
    void process(float* data, int frames, int channels) override {
        (void)channels;
        std::string err;
        // in==out es seguro: la copia al scratch interno ocurre antes de process().
        if (!inst_.processEffect(data, data, frames, {}, ppq_, err, tempo_, tNum_, tDen_))
            lastError_ = err;
    }
    void reset() override {}
    int64_t latencySamples() const override { return inst_.latencySamples(); }
    std::string kind() const override { return "vst3"; }
    void setParamNormalized(uint32_t id, double v) override { inst_.setParamNormalized(id, v); }
    void setContext(double ppq, double tempo, int num, int den) override {
        ppq_ = ppq; tempo_ = tempo; tNum_ = num; tDen_ = den;
    }
    bool openEditor(void* parent, std::string& e) override { return inst_.openEditor(parent, e); }
    void closeEditor() override { inst_.closeEditor(); }
    bool editorOpen() const override { return inst_.editorOpen(); }
    bool captureState(std::string& out, std::string& e) override { return inst_.getStateBase64(out, e); }
    std::string lastError_;
private:
    daw::plugins::Vst3PluginInstance inst_;
    int maxFrames_ = 8192;
    double ppq_ = 0, tempo_ = 120;
    int tNum_ = 4, tDen_ = 4;
};

class ClapEffectWrapper final : public IEffect {
public:
    bool load(const daw::core::EffectDef& def, int sampleRate, int maxFrames, std::string& error) {
        daw::plugins::PluginInfo info;
        // pluginParams del modelo son normalizados; CLAP los aplica como
        // valores reales en su tabla de rangos (convertidos aquí).
        // Se resuelven tras una precarga de metadatos ligera sin instanciar:
        // la propia instancia los conoce en info(); convertimos en dos pasos
        // cargando primero sin params para leer rangos.
        if (!inst_.load(def.pluginPath, sampleRate, maxFrames, {}, info, error)) return false;
        for (const auto& kv : def.pluginParams) {
            double real = kv.second;
            for (const auto& pp : info.params) {
                if (pp.id == kv.first) real = pp.minValue + kv.second * (pp.maxValue - pp.minValue);
            }
            inst_.setParam(kv.first, real);
        }
        return true;
    }
    void process(float* data, int frames, int channels) override {
        (void)channels;
        std::string err;
        if (!inst_.processEffect(data, data, frames, {}, err)) lastError_ = err;
    }
    void reset() override {}
    int64_t latencySamples() const override { return inst_.info().latencySamples; }
    std::string kind() const override { return "clap"; }
    void setParamNormalized(uint32_t id, double v) override {
        double real = v;
        for (const auto& pp : inst_.info().params)
            if (pp.id == id) real = pp.minValue + v * (pp.maxValue - pp.minValue);
        inst_.setParam(id, real);
    }
    std::string lastError_;
private:
    daw::plugins::ClapPluginInstance inst_;
};

// ---------------- Fase 6: efectos nativos adicionales ----------------
namespace {

struct ModDelayLine {
    std::vector<float> buf;
    size_t write = 0;
    int len = 1;
    void init(int samples) {
        len = std::max(1, samples);
        buf.assign(static_cast<size_t>(len) * 2, 0.0f);
        write = 0;
    }
    double read(double delaySamples, int ch) const {
        double pos = static_cast<double>(write) - delaySamples;
        double w = static_cast<double>(len);
        pos = std::fmod(pos, w);
        if (pos < 0) pos += w;
        int64_t i0 = static_cast<int64_t>(std::floor(pos));
        double frac = pos - static_cast<double>(i0);
        int64_t i1 = (i0 + 1) % len;
        double a = buf[static_cast<size_t>(i0) * 2 + static_cast<size_t>(ch)];
        double b = buf[static_cast<size_t>(i1) * 2 + static_cast<size_t>(ch)];
        return a * (1.0 - frac) + b * frac;
    }
};

double softKneeGr(double levelDb, double thresholdDb, double ratio, double kneeDb) {
    double over = levelDb - thresholdDb;
    double knee = std::max(0.01, kneeDb);
    if (over > knee / 2) return -(over - knee / 2) * (1.0 - 1.0 / std::max(1.0, ratio));
    if (over > -knee / 2) {
        double x = over + knee / 2;
        return -(1.0 - 1.0 / std::max(1.0, ratio)) * (x * x) / (2.0 * knee);
    }
    return 0.0;
}

} // namespace

// ---------------- Limiter ----------------
LimiterProcessor::LimiterProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    thresholdDb_ = paramOr(def, "thresholdDb", -6);
    ceilingDb_ = paramOr(def, "ceilingDb", -0.3);
    double relMs = paramOr(def, "releaseMs", 100);
    releaseCoeff_ = std::exp(-1.0 / std::max(1.0, relMs * 0.001 * sampleRate));
    makeupLinear_ = dbToLin(paramOr(def, "makeupDb", 0));
}
void LimiterProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("limiter", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "thresholdDb") thresholdDb_ = real;
        else if (n == "ceilingDb") ceilingDb_ = real;
        else if (n == "releaseMs") releaseCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
        else if (n == "makeupDb") makeupLinear_ = dbToLin(real);
    });
}
void LimiterProcessor::process(float* data, int frames, int channels) {
    double capLin = dbToLin(std::min(ceilingDb_, 0.0));
    double thrLin = dbToLin(thresholdDb_);
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double inL = frame[0];
        double inR = channels >= 2 ? frame[1] : frame[0];
        double env = std::max(std::fabs(inL), std::fabs(inR));
        double desired = 1.0;
        if (env > capLin) desired = capLin / std::max(1e-9, env);
        else if (env > thrLin && thrLin > 0) desired = std::pow(capLin / std::max(1e-9, env), 0.25);
        if (desired < gainState_) gainState_ = desired; // ataque instantaneo (limitador)
        else gainState_ = releaseCoeff_ * gainState_ + (1.0 - releaseCoeff_) * desired;
        double gg = gainState_ * makeupLinear_;
        frame[0] = static_cast<float>(inL * gg);
        if (channels >= 2) frame[1] = static_cast<float>(inR * gg);
    }
}
void LimiterProcessor::reset() { gainState_ = 1.0; }

// ---------------- Gate ----------------
GateProcessor::GateProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    thresholdDb_ = paramOr(def, "thresholdDb", -40);
    double attMs = paramOr(def, "attackMs", 1), relMs = paramOr(def, "releaseMs", 200);
    attackCoeff_ = std::exp(-1.0 / std::max(1.0, attMs * 0.001 * sampleRate));
    releaseCoeff_ = std::exp(-1.0 / std::max(1.0, relMs * 0.001 * sampleRate));
    holdSamples_ = std::max(0.0, paramOr(def, "holdMs", 50) * 0.001 * sampleRate);
    closedGain_ = dbToLin(-paramOr(def, "rangeDb", 60));
}
void GateProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("gate", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "thresholdDb") thresholdDb_ = real;
        else if (n == "attackMs") attackCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
        else if (n == "holdMs") holdSamples_ = std::max(0.0, real * 0.001 * sampleRate_);
        else if (n == "releaseMs") releaseCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
        else if (n == "rangeDb") closedGain_ = dbToLin(-real);
    });
}
void GateProcessor::process(float* data, int frames, int channels) {
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double inL = frame[0];
        double inR = channels >= 2 ? frame[1] : frame[0];
        double level = std::max(std::fabs(inL), std::fabs(inR));
        double coeff = (level > env_) ? attackCoeff_ : releaseCoeff_;
        env_ = coeff * env_ + (1.0 - coeff) * level;
        double envDb = env_ > 1e-9 ? 20.0 * std::log10(env_) : -120.0;
        if (envDb > thresholdDb_) holdLeft_ = static_cast<int64_t>(holdSamples_);
        double target = (envDb > thresholdDb_ || holdLeft_ > 0) ? 1.0 : closedGain_;
        if (holdLeft_ > 0) --holdLeft_;
        double gc = (target > gain_) ? attackCoeff_ : releaseCoeff_;
        gain_ = gc * gain_ + (1.0 - gc) * target;
        frame[0] = static_cast<float>(inL * gain_);
        if (channels >= 2) frame[1] = static_cast<float>(inR * gain_);
    }
}
void GateProcessor::reset() { env_ = 0; gain_ = closedGain_; holdLeft_ = 0; }

// ---------------- Chorus / Flanger (delay modulado) ----------------
ChorusProcessor::ChorusProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    rateHz_ = paramOr(def, "rateHz", 0.8);
    depthMs_ = paramOr(def, "depthMs", 7);
    mix_ = paramOr(def, "mix", 0.5);
    feedback_ = paramOr(def, "feedback", 0.3);
    bufLen_ = static_cast<int>(sampleRate * 0.1) + 2;
    buf_.assign(static_cast<size_t>(bufLen_) * 2, 0.0f);
}
void ChorusProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("chorus", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "rateHz") rateHz_ = real;
        else if (n == "depthMs") depthMs_ = real;
        else if (n == "mix") mix_ = real;
        else if (n == "feedback") feedback_ = real;
    });
}
void ChorusProcessor::process(float* data, int frames, int channels) {
    double base = 0.018 * sampleRate_;
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double dryL = frame[0];
        double dryR = channels >= 2 ? frame[1] : frame[0];
        double lfo = std::sin(2.0 * kPi * lfoPhase_);
        lfoPhase_ += rateHz_ / sampleRate_;
        if (lfoPhase_ >= 1.0) lfoPhase_ -= std::floor(lfoPhase_);
        double dly = base + lfo * depthMs_ * 0.001 * sampleRate_;
        double wetL = 0, wetR = 0;
        for (int c = 0; c < 2; ++c) {
            double pos = static_cast<double>(write_) - dly - static_cast<double>(c) * 0.3;
            double wmod = static_cast<double>(bufLen_);
            pos = std::fmod(pos, wmod);
            if (pos < 0) pos += wmod;
            int64_t i0 = static_cast<int64_t>(std::floor(pos));
            double frac = pos - static_cast<double>(i0);
            int64_t i1 = (i0 + 1) % bufLen_;
            double a = buf_[static_cast<size_t>(i0) * 2 + static_cast<size_t>(c)];
            double b = buf_[static_cast<size_t>(i1) * 2 + static_cast<size_t>(c)];
            double wet = a * (1.0 - frac) + b * frac;
            if (c == 0) wetL = wet; else wetR = wet;
        }
        buf_[write_ * 2] = static_cast<float>(dryL + wetL * feedback_);
        buf_[write_ * 2 + 1] = static_cast<float>(dryR + wetR * feedback_);
        write_ = (write_ + 1) % static_cast<size_t>(bufLen_);
        frame[0] = static_cast<float>(dryL * (1.0 - mix_) + wetL * mix_);
        if (channels >= 2) frame[1] = static_cast<float>(dryR * (1.0 - mix_) + wetR * mix_);
    }
}
void ChorusProcessor::reset() {
    std::fill(buf_.begin(), buf_.end(), 0.0f);
    write_ = 0; lfoPhase_ = 0;
}

FlangerProcessor::FlangerProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    rateHz_ = paramOr(def, "rateHz", 0.3);
    depthMs_ = paramOr(def, "depthMs", 2);
    feedback_ = paramOr(def, "feedback", 0.5);
    mix_ = paramOr(def, "mix", 0.5);
    bufLen_ = static_cast<int>(sampleRate * 0.02) + 2;
    buf_.assign(static_cast<size_t>(bufLen_) * 2, 0.0f);
}
void FlangerProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("flanger", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "rateHz") rateHz_ = real;
        else if (n == "depthMs") depthMs_ = real;
        else if (n == "feedback") feedback_ = real;
        else if (n == "mix") mix_ = real;
    });
}
void FlangerProcessor::process(float* data, int frames, int channels) {
    double base = 0.002 * sampleRate_;
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double dryL = frame[0];
        double dryR = channels >= 2 ? frame[1] : frame[0];
        double lfo = std::sin(2.0 * kPi * lfoPhase_);
        lfoPhase_ += rateHz_ / sampleRate_;
        if (lfoPhase_ >= 1.0) lfoPhase_ -= std::floor(lfoPhase_);
        double dly = base + lfo * depthMs_ * 0.001 * sampleRate_;
        double wetL = 0, wetR = 0;
        for (int c = 0; c < 2; ++c) {
            double pos = static_cast<double>(write_) - dly;
            double wmod = static_cast<double>(bufLen_);
            pos = std::fmod(pos, wmod);
            if (pos < 0) pos += wmod;
            int64_t i0 = static_cast<int64_t>(std::floor(pos));
            double frac = pos - static_cast<double>(i0);
            int64_t i1 = (i0 + 1) % bufLen_;
            double a = buf_[static_cast<size_t>(i0) * 2 + static_cast<size_t>(c)];
            double b = buf_[static_cast<size_t>(i1) * 2 + static_cast<size_t>(c)];
            double wet = a * (1.0 - frac) + b * frac;
            if (c == 0) wetL = wet; else wetR = wet;
        }
        buf_[write_ * 2] = static_cast<float>(dryL + wetL * feedback_);
        buf_[write_ * 2 + 1] = static_cast<float>(dryR + wetR * feedback_);
        write_ = (write_ + 1) % static_cast<size_t>(bufLen_);
        frame[0] = static_cast<float>(dryL * (1.0 - mix_) + wetL * mix_);
        if (channels >= 2) frame[1] = static_cast<float>(dryR * (1.0 - mix_) + wetR * mix_);
    }
}
void FlangerProcessor::reset() {
    std::fill(buf_.begin(), buf_.end(), 0.0f);
    write_ = 0; lfoPhase_ = 0;
}

// ---------------- Phaser ----------------
PhaserProcessor::PhaserProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    rateHz_ = paramOr(def, "rateHz", 0.3);
    depth_ = paramOr(def, "depth", 0.7);
    stages_ = std::max(2, std::min(12, static_cast<int>(std::lround(paramOr(def, "stages", 4)))));
    feedback_ = paramOr(def, "feedback", 0.3);
    mix_ = paramOr(def, "mix", 0.5);
    stagesState_.assign(static_cast<size_t>(stages_), {});
}
void PhaserProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("phaser", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "rateHz") rateHz_ = real;
        else if (n == "depth") depth_ = real;
        else if (n == "stages") {
            stages_ = std::max(2, std::min(12, static_cast<int>(std::lround(real))));
            stagesState_.assign(static_cast<size_t>(stages_), {});
        }
        else if (n == "feedback") feedback_ = real;
        else if (n == "mix") mix_ = real;
    });
}
void PhaserProcessor::process(float* data, int frames, int channels) {
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double dryL = frame[0];
        double dryR = channels >= 2 ? frame[1] : frame[0];
        double lfo = 0.5 + 0.5 * std::sin(2.0 * kPi * lfoPhase_);
        lfoPhase_ += rateHz_ / sampleRate_;
        if (lfoPhase_ >= 1.0) lfoPhase_ -= std::floor(lfoPhase_);
        double fc = 200.0 + depth_ * 1800.0 * lfo;
        double tanv = std::tan(kPi * fc / sampleRate_);
        double a = (1.0 - tanv) / (1.0 + tanv);
        double wetL = dryL, wetR = dryR;
        for (int c = 0; c < 2; ++c) {
            double x = (c == 0 ? dryL : dryR) + fbPrev_[c] * feedback_;
            double y = x;
            for (int s = 0; s < stages_; ++s) {
                auto& st = stagesState_[static_cast<size_t>(s)][static_cast<size_t>(c)];
                double out = -a * y + st.x1 + a * st.y1;
                st.x1 = y;
                st.y1 = out;
                y = out;
            }
            fbPrev_[c] = y;
            if (c == 0) wetL = y; else wetR = y;
        }
        frame[0] = static_cast<float>(dryL * (1.0 - mix_) + wetL * mix_);
        if (channels >= 2) frame[1] = static_cast<float>(dryR * (1.0 - mix_) + wetR * mix_);
    }
}
void PhaserProcessor::reset() {
    for (auto& arr : stagesState_) for (auto& st : arr) st = StageState{};
    fbPrev_[0] = fbPrev_[1] = 0;
    lfoPhase_ = 0;
}

// ---------------- Reverb (Freeverb) ----------------
ReverbProcessor::ReverbProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    size_ = paramOr(def, "size", 0.6);
    damping_ = paramOr(def, "damping", 0.5);
    wet_ = paramOr(def, "wet", 0.35);
    width_ = paramOr(def, "width", 1.0);
    predelaySamples_ = static_cast<int64_t>(std::llround(paramOr(def, "predelayMs", 0) * 0.001 * sampleRate));
    if (predelaySamples_ > 0) predelayBuf_.assign(static_cast<size_t>(predelaySamples_) * 2, 0.0f);
    static const int kCombBase[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
    double scale = static_cast<double>(sampleRate) / 44100.0 * (0.7 + 0.6 * size_);
    for (int c = 0; c < 2; ++c) {
        for (int i = 0; i < 8; ++i) {
            auto& comb = combs_[static_cast<size_t>(c)][static_cast<size_t>(i)];
            comb.len = std::max(8, static_cast<int>(std::lround(kCombBase[i] * scale)) + (c == 1 ? 23 : 0));
            comb.buf.assign(static_cast<size_t>(comb.len), 0.0f);
            comb.idx = 0;
            comb.filter = 0;
        }
    }
}
void ReverbProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("reverb", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "damping") damping_ = real;
        else if (n == "wet") wet_ = real;
        else if (n == "width") width_ = real;
        // size/predelayMs: cambian tamanos de buffer; se aplican al reiniciar la cadena.
    });
}
void ReverbProcessor::process(float* data, int frames, int channels) {
    static const int kApLen[4] = {556, 441, 341, 225};
    double apScale = static_cast<double>(sampleRate_) / 44100.0;
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double dryL = frame[0];
        double dryR = channels >= 2 ? frame[1] : frame[0];
        double inL = dryL, inR = dryR;
        if (predelaySamples_ > 0) {
            size_t w = predelayWrite_;
            double outL = predelayBuf_[w * 2];
            double outR = predelayBuf_[w * 2 + 1];
            predelayBuf_[w * 2] = static_cast<float>(dryL);
            predelayBuf_[w * 2 + 1] = static_cast<float>(dryR);
            predelayWrite_ = (predelayWrite_ + 1) % static_cast<size_t>(predelaySamples_);
            inL = outL; inR = outR;
        }
        double wetCh[2] = {0, 0};
        const double ins[2] = {inL, inR};
        for (int c = 0; c < 2; ++c) {
            double sum = 0;
            for (auto& comb : combs_[static_cast<size_t>(c)]) {
                double out = comb.buf[comb.idx];
                comb.filter = out * (1.0 - damping_) + comb.filter * damping_;
                comb.buf[comb.idx] = static_cast<float>(ins[c] + comb.filter * 0.84);
                comb.idx = (comb.idx + 1) % static_cast<size_t>(comb.len);
                sum += out;
            }
            sum /= 8.0;
            for (int a = 0; a < 4; ++a) {
                auto& abuf = allpassBufs_[static_cast<size_t>(c)][static_cast<size_t>(a)];
                size_t& aidx = allpassIdx_[static_cast<size_t>(c)][static_cast<size_t>(a)];
                if (abuf.empty()) {
                    int alen = std::max(8, static_cast<int>(std::lround(kApLen[a] * apScale)));
                    abuf.assign(static_cast<size_t>(alen), 0.0f);
                }
                double delayed = abuf[aidx];
                double nv = sum + delayed * 0.5;
                abuf[aidx] = static_cast<float>(nv);
                aidx = (aidx + 1) % abuf.size();
                sum = delayed - sum * 0.5;
            }
            wetCh[c] = sum;
        }
        double wl = wetCh[0], wr = wetCh[1];
        double mid = (wl + wr) * 0.5, side = (wl - wr) * 0.5 * width_;
        wl = mid + side;
        wr = mid - side;
        frame[0] = static_cast<float>(dryL * (1.0 - wet_) + wl * wet_);
        if (channels >= 2) frame[1] = static_cast<float>(dryR * (1.0 - wet_) + wr * wet_);
    }
}
void ReverbProcessor::reset() {
    for (auto& per : combs_) for (auto& comb : per) { std::fill(comb.buf.begin(), comb.buf.end(), 0.0f); comb.idx = 0; comb.filter = 0; }
    allpassBufs_ = {};
    predelayWrite_ = 0;
    std::fill(predelayBuf_.begin(), predelayBuf_.end(), 0.0f);
}

// ---------------- Saturacion / Distorsion / Clipper ----------------
SaturationProcessor::SaturationProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    driveDb_ = paramOr(def, "driveDb", 6);
    mode_ = paramOr(def, "mode", 0);
    mix_ = paramOr(def, "mix", 1);
    outputLinear_ = dbToLin(paramOr(def, "outputDb", 0));
}
void SaturationProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("saturation", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "driveDb") driveDb_ = real;
        else if (n == "mode") mode_ = real;
        else if (n == "mix") mix_ = real;
        else if (n == "outputDb") outputLinear_ = dbToLin(real);
    });
}
void SaturationProcessor::process(float* data, int frames, int channels) {
    double drive = dbToLin(driveDb_);
    int mode = static_cast<int>(std::lround(mode_));
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        for (int c = 0; c < std::min(channels, 2); ++c) {
            double x = frame[static_cast<size_t>(c)] * drive;
            double y;
            if (mode == 1) y = std::max(-0.9, std::min(0.9, x));
            else if (mode == 2) y = x >= 0 ? std::tanh(x) : 0.6 * std::tanh(x * 1.6);
            else y = std::tanh(x) * 0.85;
            double dry = frame[static_cast<size_t>(c)];
            frame[static_cast<size_t>(c)] = static_cast<float>((dry * (1.0 - mix_) + y * mix_) * outputLinear_);
        }
    }
}
void SaturationProcessor::reset() {}

DistortionProcessor::DistortionProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    driveDb_ = paramOr(def, "driveDb", 12);
    toneHz_ = paramOr(def, "toneHz", 6000);
    toneCoeff_ = 1.0 - std::exp(-2.0 * kPi * toneHz_ / sampleRate);
    mix_ = paramOr(def, "mix", 1);
    outputLinear_ = dbToLin(paramOr(def, "outputDb", 0));
}
void DistortionProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("distortion", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "driveDb") driveDb_ = real;
        else if (n == "toneHz") { toneHz_ = real; toneCoeff_ = 1.0 - std::exp(-2.0 * kPi * toneHz_ / sampleRate_); }
        else if (n == "mix") mix_ = real;
        else if (n == "outputDb") outputLinear_ = dbToLin(real);
    });
}
void DistortionProcessor::process(float* data, int frames, int channels) {
    double drive = dbToLin(driveDb_);
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        for (int c = 0; c < std::min(channels, 2); ++c) {
            double dry = frame[static_cast<size_t>(c)];
            double x = std::tanh(dry * drive) * 0.9;
            lpState_[c] += toneCoeff_ * (x - lpState_[c]);
            double y = lpState_[c] * (1.0 + (1.0 - toneCoeff_) * 0.5);
            frame[static_cast<size_t>(c)] = static_cast<float>((dry * (1.0 - mix_) + y * mix_) * outputLinear_);
        }
    }
}
void DistortionProcessor::reset() { lpState_[0] = lpState_[1] = 0; }

ClipperProcessor::ClipperProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    thresholdDb_ = paramOr(def, "thresholdDb", -6);
    ceilingDb_ = paramOr(def, "ceilingDb", -0.3);
    kneeDb_ = paramOr(def, "kneeDb", 6);
}
void ClipperProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("clipper", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "thresholdDb") thresholdDb_ = real;
        else if (n == "ceilingDb") ceilingDb_ = real;
        else if (n == "kneeDb") kneeDb_ = real;
    });
}
void ClipperProcessor::process(float* data, int frames, int channels) {
    double thr = dbToLin(thresholdDb_);
    double ceil = dbToLin(ceilingDb_);
    double knee = std::max(0.05, kneeDb_ / 24.0);
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        for (int c = 0; c < std::min(channels, 2); ++c) {
            double x = frame[static_cast<size_t>(c)];
            double ax = std::fabs(x);
            double y;
            if (ax <= thr) y = x;
            else {
                double over = (ax - thr) / std::max(1e-6, (ceil - thr) * (0.4 + knee));
                y = (thr + (ceil - thr) * std::tanh(over)) * (x < 0 ? -1.0 : 1.0);
            }
            frame[static_cast<size_t>(c)] = static_cast<float>(y);
        }
    }
}
void ClipperProcessor::reset() {}

// ---------------- Stereo Imager / Transient Shaper ----------------
StereoImagerProcessor::StereoImagerProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    width_ = paramOr(def, "width", 1);
}
void StereoImagerProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("stereo-imager", id, v, [&](const char*, double real) { width_ = real; });
}
void StereoImagerProcessor::process(float* data, int frames, int channels) {
    if (channels < 2) return;
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * 2;
        double mid = (static_cast<double>(frame[0]) + frame[1]) * 0.5;
        double side = (static_cast<double>(frame[0]) - frame[1]) * 0.5 * width_;
        frame[0] = static_cast<float>(mid + side);
        frame[1] = static_cast<float>(mid - side);
    }
}
void StereoImagerProcessor::reset() {}

TransientShaperProcessor::TransientShaperProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    attackAmt_ = paramOr(def, "attack", 0);
    sustainAmt_ = paramOr(def, "sustain", 0);
}
void TransientShaperProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("transient-shaper", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "attack") attackAmt_ = real;
        else if (n == "sustain") sustainAmt_ = real;
    });
}
void TransientShaperProcessor::process(float* data, int frames, int channels) {
    double fastC = std::exp(-1.0 / std::max(1.0, 0.001 * sampleRate_));
    double slowC = std::exp(-1.0 / std::max(1.0, 0.1 * sampleRate_));
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double level = std::fabs(static_cast<double>(frame[0]));
        if (channels >= 2) level = std::max(level, std::fabs(static_cast<double>(frame[1])));
        fastEnv_ = std::max(level, fastEnv_ * fastC);
        slowEnv_ = slowC * slowEnv_ + (1.0 - slowC) * level;
        double ratio = slowEnv_ > 1e-6 ? fastEnv_ / slowEnv_ : 1.0;
        double target = 1.0 + (attackAmt_ / 100.0) * (ratio - 1.0) + (sustainAmt_ / 100.0) * (slowEnv_ - fastEnv_);
        target = std::max(0.2, std::min(5.0, target));
        gainState_ += (target - gainState_) * 0.05;
        frame[0] = static_cast<float>(frame[0] * gainState_);
        if (channels >= 2) frame[1] = static_cast<float>(frame[1] * gainState_);
    }
}
void TransientShaperProcessor::reset() { fastEnv_ = slowEnv_ = 0; gainState_ = 1; }

// ---------------- Multiband Compressor ----------------
MultibandCompressorProcessor::MultibandCompressorProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    f1_ = paramOr(def, "freq1Hz", 200);
    f2_ = paramOr(def, "freq2Hz", 4000);
    thresholdDb_ = paramOr(def, "thresholdDb", -18);
    ratio_ = paramOr(def, "ratio", 3);
    double attMs = paramOr(def, "attackMs", 10), relMs = paramOr(def, "releaseMs", 120);
    attackCoeff_ = std::exp(-1.0 / std::max(1.0, attMs * 0.001 * sampleRate));
    releaseCoeff_ = std::exp(-1.0 / std::max(1.0, relMs * 0.001 * sampleRate));
    bandGainDb_[0] = paramOr(def, "gainLowDb", 0);
    bandGainDb_[1] = paramOr(def, "gainMidDb", 0);
    bandGainDb_[2] = paramOr(def, "gainHighDb", 0);
    makeupLinear_ = dbToLin(paramOr(def, "makeupDb", 0));
}
void MultibandCompressorProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("multiband-compressor", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "freq1Hz") f1_ = real;
        else if (n == "freq2Hz") f2_ = real;
        else if (n == "thresholdDb") thresholdDb_ = real;
        else if (n == "ratio") ratio_ = real;
        else if (n == "attackMs") attackCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
        else if (n == "releaseMs") releaseCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
        else if (n == "gainLowDb") bandGainDb_[0] = real;
        else if (n == "gainMidDb") bandGainDb_[1] = real;
        else if (n == "gainHighDb") bandGainDb_[2] = real;
        else if (n == "makeupDb") makeupLinear_ = dbToLin(real);
    });
}
void MultibandCompressorProcessor::process(float* data, int frames, int channels) {
    double c1 = 1.0 - std::exp(-2.0 * kPi * f1_ / sampleRate_);
    double c2 = 1.0 - std::exp(-2.0 * kPi * f2_ / sampleRate_);
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double bands[2][3];
        for (int c = 0; c < 2; ++c) {
            double x = frame[static_cast<size_t>(c)];
            lpA_[c] += c1 * (x - lpA_[c]);
            double low = lpA_[c];
            double rest = x - low;
            lpB_[c] += c2 * (rest - lpB_[c]);
            double mid = lpB_[c];
            double high = rest - mid;
            bands[c][0] = low; bands[c][1] = mid; bands[c][2] = high;
        }
        double outBands[2][3];
        for (int b = 0; b < 3; ++b) {
            double level = std::max(std::fabs(bands[0][b]), std::fabs(bands[1][b]));
            double levelDb = level > 1e-9 ? 20.0 * std::log10(level) : -120.0;
            double target = softKneeGr(levelDb, thresholdDb_, ratio_, kneeDb_);
            double coeff = (target < grState_[b]) ? attackCoeff_ : releaseCoeff_;
            grState_[b] = coeff * grState_[b] + (1.0 - coeff) * target;
            double g = dbToLin(grState_[b] + bandGainDb_[b]) * makeupLinear_;
            outBands[0][b] = bands[0][b] * g;
            outBands[1][b] = bands[1][b] * g;
        }
        frame[0] = static_cast<float>(outBands[0][0] + outBands[0][1] + outBands[0][2]);
        if (channels >= 2) frame[1] = static_cast<float>(outBands[1][0] + outBands[1][1] + outBands[1][2]);
    }
}
void MultibandCompressorProcessor::reset() {
    lpA_[0] = lpA_[1] = lpB_[0] = lpB_[1] = 0;
    grState_[0] = grState_[1] = grState_[2] = 0;
}

// ---------------- Dynamic EQ / De-Esser ----------------
DynamicEqProcessor::DynamicEqProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    freqHz_ = paramOr(def, "freqHz", 3000);
    maxGainDb_ = paramOr(def, "maxGainDb", 6);
    q_ = paramOr(def, "q", 1);
    thresholdDb_ = paramOr(def, "thresholdDb", -30);
    rangeDb_ = paramOr(def, "rangeDb", 12);
    for (auto& b : bands_) b = makePeaking(freqHz_, 0.0, q_, sampleRate);
}
void DynamicEqProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("dynamic-eq", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "freqHz") freqHz_ = real;
        else if (n == "maxGainDb") maxGainDb_ = real;
        else if (n == "q") q_ = real;
        else if (n == "thresholdDb") thresholdDb_ = real;
        else if (n == "rangeDb") rangeDb_ = real;
    });
}
void DynamicEqProcessor::process(float* data, int frames, int channels) {
    const int chunk = 64;
    for (int start = 0; start < frames; start += chunk) {
        int n = std::min(chunk, frames - start);
        double acc = 0;
        BiquadState det = bands_[0];
        for (int f = start; f < start + n; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            double x = (frame[0] + (channels >= 2 ? frame[1] : frame[0])) * 0.5;
            double filtered = det.process(x);
            acc += filtered * filtered;
        }
        double rms = std::sqrt(acc / std::max(1, n));
        double envDb = rms > 1e-9 ? 20.0 * std::log10(rms) : -120.0;
        double amt = std::max(0.0, std::min(1.0, (envDb - thresholdDb_) / std::max(1.0, rangeDb_)));
        double dynGain = maxGainDb_ * amt;
        envDb_ = envDb;
        for (auto& b : bands_) b = makePeaking(freqHz_, dynGain, q_, sampleRate_);
        for (int f = start; f < start + n; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            for (int c = 0; c < std::min(channels, 2); ++c) {
                double x = frame[static_cast<size_t>(c)];
                frame[static_cast<size_t>(c)] = static_cast<float>(bands_[static_cast<size_t>(c)].process(x));
            }
        }
    }
}
void DynamicEqProcessor::reset() {
    for (auto& b : bands_) { b.x1 = b.x2 = b.y1 = b.y2 = 0; }
    envDb_ = -60;
}

DeEsserProcessor::DeEsserProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    freqHz_ = paramOr(def, "freqHz", 6000);
    thresholdDb_ = paramOr(def, "thresholdDb", -24);
    ratio_ = paramOr(def, "ratio", 4);
    double attMs = paramOr(def, "attackMs", 1), relMs = paramOr(def, "releaseMs", 100);
    attackCoeff_ = std::exp(-1.0 / std::max(1.0, attMs * 0.001 * sampleRate));
    releaseCoeff_ = std::exp(-1.0 / std::max(1.0, relMs * 0.001 * sampleRate));
}
void DeEsserProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("de-esser", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "freqHz") freqHz_ = real;
        else if (n == "thresholdDb") thresholdDb_ = real;
        else if (n == "ratio") ratio_ = real;
        else if (n == "attackMs") attackCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
        else if (n == "releaseMs") releaseCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
    });
}
void DeEsserProcessor::process(float* data, int frames, int channels) {
    double hpCoeff = 1.0 - std::exp(-2.0 * kPi * freqHz_ / sampleRate_);
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double level = 0;
        for (int c = 0; c < std::min(channels, 2); ++c) {
            hpState_[c] += hpCoeff * (static_cast<double>(frame[static_cast<size_t>(c)]) - hpState_[c]);
            double hp = static_cast<double>(frame[static_cast<size_t>(c)]) - hpState_[c];
            level = std::max(level, std::fabs(hp));
        }
        double levelDb = level > 1e-9 ? 20.0 * std::log10(level) : -120.0;
        double target = softKneeGr(levelDb, thresholdDb_, ratio_, 6.0);
        double coeff = (target < gainDbState_) ? attackCoeff_ : releaseCoeff_;
        gainDbState_ = coeff * gainDbState_ + (1.0 - coeff) * target;
        double g = dbToLin(gainDbState_);
        frame[0] = static_cast<float>(frame[0] * g);
        if (channels >= 2) frame[1] = static_cast<float>(frame[1] * g);
    }
}
void DeEsserProcessor::reset() { hpState_[0] = hpState_[1] = 0; gainDbState_ = 0; }

// ---------------- Tape ----------------
TapeProcessor::TapeProcessor(const daw::core::EffectDef& def, int sampleRate)
    : sampleRate_(sampleRate) {
    wowDepthMs_ = paramOr(def, "wowDepthMs", 1.5);
    flutterDepthMs_ = paramOr(def, "flutterDepthMs", 0.3);
    driveDb_ = paramOr(def, "driveDb", 4);
    toneHz_ = paramOr(def, "toneHz", 12000);
    mix_ = paramOr(def, "mix", 1);
    baseDelay_ = static_cast<int>(std::llround(0.005 * sampleRate));
    buf_.assign(static_cast<size_t>(baseDelay_ + static_cast<int>(sampleRate * 0.01) + 4) * 2, 0.0f);
}
void TapeProcessor::setParamNormalized(uint32_t id, double v) {
    applyFxParam("tape", id, v, [&](const char* name, double real) {
        std::string n = name;
        if (n == "wowDepthMs") wowDepthMs_ = real;
        else if (n == "flutterDepthMs") flutterDepthMs_ = real;
        else if (n == "driveDb") driveDb_ = real;
        else if (n == "toneHz") toneHz_ = real;
        else if (n == "mix") mix_ = real;
    });
}
void TapeProcessor::process(float* data, int frames, int channels) {
    double drive = dbToLin(driveDb_);
    double toneCoeff = 1.0 - std::exp(-2.0 * kPi * toneHz_ / sampleRate_);
    int blen = static_cast<int>(buf_.size() / 2);
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double wow = std::sin(2.0 * kPi * 0.5 * lfoPhase_);
        double flutter = std::sin(2.0 * kPi * 6.0 * lfoPhase_);
        lfoPhase_ += 1.0 / sampleRate_;
        if (lfoPhase_ >= 1.0) lfoPhase_ -= std::floor(lfoPhase_);
        double dly = baseDelay_ + (wow * wowDepthMs_ + flutter * flutterDepthMs_) * 0.001 * sampleRate_;
        for (int c = 0; c < std::min(channels, 2); ++c) {
            double dry = frame[static_cast<size_t>(c)];
            double sat = std::tanh(dry * drive) * 0.85;
            double pos = static_cast<double>(write_) - dly;
            pos = std::fmod(pos, static_cast<double>(blen));
            if (pos < 0) pos += blen;
            int64_t i0 = static_cast<int64_t>(std::floor(pos));
            double frac = pos - static_cast<double>(i0);
            int64_t i1 = (i0 + 1) % blen;
            double wet = buf_[static_cast<size_t>(i0) * 2 + static_cast<size_t>(c)] * (1.0 - frac) +
                         buf_[static_cast<size_t>(i1) * 2 + static_cast<size_t>(c)] * frac;
            buf_[write_ * 2 + static_cast<size_t>(c)] = static_cast<float>(sat);
            lpState_[c] += toneCoeff * (wet - lpState_[c]);
            frame[static_cast<size_t>(c)] = static_cast<float>(dry * (1.0 - mix_) + lpState_[c] * mix_);
        }
        write_ = (write_ + 1) % static_cast<size_t>(blen);
    }
}
void TapeProcessor::reset() {
    std::fill(buf_.begin(), buf_.end(), 0.0f);
    write_ = 0; lfoPhase_ = 0; lpState_[0] = lpState_[1] = 0;
}


// ---------------- Cadena ----------------
bool EffectChain::init(const std::vector<daw::core::EffectDef>& defs, int sampleRate, int channels, std::string& error) {
    entries_.clear();
    maxGrDb_ = 0.0;
    for (const auto& d : defs) {
        ChainEntry e;
        e.id = d.id;
        e.kind = d.kind;
        e.enabled = d.enabled;
        if (d.kind == "eq") e.proc = std::make_unique<EqProcessor>(d, sampleRate, channels);
        else if (d.kind == "compressor") e.proc = std::make_unique<CompressorProcessor>(d, sampleRate);
        else if (d.kind == "delay") e.proc = std::make_unique<DelayProcessor>(d, sampleRate);
        else if (d.kind == "limiter") e.proc = std::make_unique<LimiterProcessor>(d, sampleRate);
        else if (d.kind == "gate") e.proc = std::make_unique<GateProcessor>(d, sampleRate);
        else if (d.kind == "chorus") e.proc = std::make_unique<ChorusProcessor>(d, sampleRate);
        else if (d.kind == "flanger") e.proc = std::make_unique<FlangerProcessor>(d, sampleRate);
        else if (d.kind == "phaser") e.proc = std::make_unique<PhaserProcessor>(d, sampleRate);
        else if (d.kind == "reverb") e.proc = std::make_unique<ReverbProcessor>(d, sampleRate);
        else if (d.kind == "saturation") e.proc = std::make_unique<SaturationProcessor>(d, sampleRate);
        else if (d.kind == "distortion") e.proc = std::make_unique<DistortionProcessor>(d, sampleRate);
        else if (d.kind == "clipper") e.proc = std::make_unique<ClipperProcessor>(d, sampleRate);
        else if (d.kind == "stereo-imager") e.proc = std::make_unique<StereoImagerProcessor>(d, sampleRate);
        else if (d.kind == "transient-shaper") e.proc = std::make_unique<TransientShaperProcessor>(d, sampleRate);
        else if (d.kind == "multiband-compressor") e.proc = std::make_unique<MultibandCompressorProcessor>(d, sampleRate);
        else if (d.kind == "dynamic-eq") e.proc = std::make_unique<DynamicEqProcessor>(d, sampleRate);
        else if (d.kind == "de-esser") e.proc = std::make_unique<DeEsserProcessor>(d, sampleRate);
        else if (d.kind == "tape") e.proc = std::make_unique<TapeProcessor>(d, sampleRate);
        else if (d.kind == "vst3") {
            auto w = std::make_unique<Vst3EffectWrapper>();
            std::string lerr;
            if (!w->load(d, sampleRate, 8192, lerr)) { error = "plugin VST3 no cargó (" + d.pluginPath + "): " + lerr; return false; }
            e.proc = std::move(w);
        } else if (d.kind == "clap") {
            auto w = std::make_unique<ClapEffectWrapper>();
            std::string lerr;
            if (!w->load(d, sampleRate, 8192, lerr)) { error = "plugin CLAP no cargó (" + d.pluginPath + "): " + lerr; return false; }
            e.proc = std::move(w);
        }
        else { error = "kind de efecto no soportado: " + d.kind; return false; }
        entries_.push_back(std::move(e));
    }
    return true;
}

void EffectChain::process(float* data, int frames, int channels) {
    for (auto& e : entries_) {
        if (!e.enabled || !e.proc) continue;
        e.proc->process(data, frames, channels);
        if (e.kind == "compressor") {
            auto* cp = dynamic_cast<CompressorProcessor*>(e.proc.get());
            if (cp) maxGrDb_ = std::max(maxGrDb_, cp->maxGainReductionDb());
        }
    }
}

void EffectChain::reset() {
    maxGrDb_ = 0.0;
    for (auto& e : entries_)
        if (e.proc) e.proc->reset();
}

int64_t EffectChain::latencySamples() const {
    int64_t total = 0;
    for (const auto& e : entries_)
        if (e.enabled && e.proc) total += e.proc->latencySamples();
    return total;
}

const EqProcessor* EffectChain::eqAt(size_t index) const {
    if (index >= entries_.size() || entries_[index].kind != "eq") return nullptr;
    return dynamic_cast<const EqProcessor*>(entries_[index].proc.get());
}

} // namespace daw::audio
