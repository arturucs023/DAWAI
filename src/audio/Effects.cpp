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
    double hpF = paramOr(def, "hpFreq", 0);
    double lpF = paramOr(def, "lpFreq", 0);
    ch_.assign(static_cast<size_t>(std::max(1, channels)), ChannelBands{});
    for (auto& chb : ch_) {
        chb.hp = makeHighpass(hpF > 0 ? hpF : 1.0, 0.7071, sampleRate);
        if (hpF <= 0) { chb.hp = BiquadState{}; }
        chb.lp = makeLowpass(lpF > 0 ? lpF : sampleRate * 0.49, 0.7071, sampleRate);
        if (lpF <= 0) { chb.lp = BiquadState{}; }
        for (int b = 0; b < 4; ++b) {
            std::string fs = "f" + std::to_string(b + 1);
            std::string gs = "g" + std::to_string(b + 1);
            std::string qs = "q" + std::to_string(b + 1);
            double f = paramOr(def, fs.c_str(), 1000);
            double g = paramOr(def, gs.c_str(), 0);
            double q = paramOr(def, qs.c_str(), 1.0);
            chb.bands[static_cast<size_t>(b)] = (g == 0.0) ? BiquadState{} : makePeaking(f, g, q, sampleRate);
        }
    }
}

void EqProcessor::process(float* data, int frames, int channels) {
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
}

void CompressorProcessor::process(float* data, int frames, int channels) {
    lastGrDb_ = 0.0;
    const double knee = std::max(0.01, kneeDb_);
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double inL = frame[0];
        double inR = channels >= 2 ? frame[1] : frame[0];
        double level = std::max(std::fabs(inL), std::fabs(inR));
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
}

// ---------------- Delay ----------------
DelayProcessor::DelayProcessor(const daw::core::EffectDef& def, int sampleRate) {
    double ms = paramOr(def, "delayMs", 250);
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
