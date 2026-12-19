#include "audio/Effects.hpp"
#include "plugins/ClapHost.hpp"
#include "plugins/Vst3Host.hpp"
#include "dsp/EffectsDsp.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace daw::audio {
namespace {
double dbToLin(double db) { return std::pow(10.0, db / 20.0); }

std::map<std::string, double> paramsFor(const daw::core::EffectDef& def) {
    std::map<std::string, double> p;
    for (const auto& s : daw::core::effectParamSpecs(def.kind)) p[s.name] = s.defaultValue;
    for (const auto& kv : def.params) p[kv.first] = kv.second;
    return p;
}
} // namespace

BiquadState makePeaking(double freqHz, double gainDb, double q, double sampleRate) {
    return daw::dsp::makePeaking(freqHz, gainDb, q, sampleRate);
}
BiquadState makeHighpass(double freqHz, double q, double sampleRate) {
    return daw::dsp::makeHighpass(freqHz, q, sampleRate);
}
BiquadState makeLowpass(double freqHz, double q, double sampleRate) {
    return daw::dsp::makeLowpass(freqHz, q, sampleRate);
}

namespace {

// Adaptador delgado sobre dawdsp: misma implementacion que los nodos fx.*.
class DspNativeEffect final : public IEffect {
public:
    DspNativeEffect(const daw::core::EffectDef& def, int sampleRate, int channels)
        : kind_(def.kind) {
        proc_ = daw::dsp::createEffectProcessor(def.kind, sampleRate, channels, paramsFor(def));
    }
    void process(float* data, int frames, int channels) override {
        if (proc_) proc_->process(data, frames, channels);
    }
    void reset() override { if (proc_) proc_->reset(); }
    int64_t latencySamples() const override { return proc_ ? proc_->latencySamples() : 0; }
    std::string kind() const override { return kind_; }
    void setParamNormalized(uint32_t paramId, double v) override {
        if (!proc_) return;
        const auto& specs = daw::core::effectParamSpecs(kind_);
        if (paramId < 1 || paramId > specs.size()) return;
        const auto& sp = specs[paramId - 1];
        proc_->setParam(sp.name, sp.minValue + v * (sp.maxValue - sp.minValue));
    }
    void setSidechainBuffer(const float* data, int frames) override {
        if (proc_) proc_->setSidechainBuffer(data, frames);
    }
    double lastGainReductionDb() const override { return proc_ ? proc_->lastGainReductionDb() : 0.0; }
    double responseDbAt(double freqHz) const override { return proc_ ? proc_->responseDbAt(freqHz) : 0.0; }
    bool openEditor(void*, std::string& error) override {
        error = "efecto interno nativo sin editor";
        return false;
    }
private:
    std::string kind_;
    std::unique_ptr<daw::dsp::EffectProcessor> proc_;
};

class Vst3EffectWrapper final : public IEffect {
public:
    bool load(const daw::core::EffectDef& def, int sampleRate, int maxFrames, std::string& error) {
        daw::plugins::PluginInfo info;
        if (!inst_.load(def.pluginPath, def.pluginClassId, sampleRate, maxFrames, def.pluginParams,
                        def.pluginStateBase64, info, error))
            return false;
        maxFrames_ = maxFrames;
        return true;
    }
    void process(float* data, int frames, int channels) override {
        (void)channels;
        std::string err;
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
        if (!inst_.load(def.pluginPath, sampleRate, maxFrames, {}, info, error)) return false;
        for (const auto& kv : def.pluginParams) {
            double real = kv.second;
            for (const auto& pp : info.params)
                if (pp.id == kv.first) real = pp.minValue + kv.second * (pp.maxValue - pp.minValue);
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

} // namespace

EqProcessor::EqProcessor(const daw::core::EffectDef& def, int sampleRate, int channels) {
    proc_ = daw::dsp::createEffectProcessor("eq", sampleRate, channels, paramsFor(def));
}
EqProcessor::~EqProcessor() = default;
void EqProcessor::process(float* interleaved, int frames, int channels) {
    if (proc_) proc_->process(interleaved, frames, channels);
}
void EqProcessor::reset() { if (proc_) proc_->reset(); }
double EqProcessor::responseDbAt(double freqHz) const { return proc_ ? proc_->responseDbAt(freqHz) : 0.0; }
void EqProcessor::setParamNormalized(uint32_t paramId, double v) {
    if (!proc_) return;
    const auto& specs = daw::core::effectParamSpecs("eq");
    if (paramId < 1 || paramId > specs.size()) return;
    const auto& sp = specs[paramId - 1];
    proc_->setParam(sp.name, sp.minValue + v * (sp.maxValue - sp.minValue));
}

bool EffectChain::init(const std::vector<daw::core::EffectDef>& defs, int sampleRate, int channels,
                       std::string& error, const daw::core::Project* project) {
    entries_.clear();
    maxGrDb_ = 0.0;
    for (const auto& d : defs) {
        ChainEntry e;
        e.id = d.id;
        e.kind = d.kind;
        e.enabled = d.enabled;
        if (d.kind == "fxgrid") {
            const daw::core::FxGridInstance* fx = project ? daw::core::findFxGrid(*project, d.fxGridId) : nullptr;
            if (!fx) {
                error = "dispositivo FX Grid inexistente o sin proyecto: " + d.fxGridId;
                return false;
            }
            std::string ferr;
            e.proc = createFxGridEffectProcessor(*fx, sampleRate, 8192, ferr, project ? project->pdcEnabled : true);
            if (!e.proc) { error = "FX Grid invalido (" + fx->name + "): " + ferr; return false; }
        } else if (d.kind == "vst3" || d.kind == "clap") {
            if (d.kind == "vst3") {
                auto w = std::make_unique<Vst3EffectWrapper>();
                std::string lerr;
                if (!w->load(d, sampleRate, 8192, lerr)) { error = "plugin VST3 no cargo (" + d.pluginPath + "): " + lerr; return false; }
                e.proc = std::move(w);
            } else {
                auto w = std::make_unique<ClapEffectWrapper>();
                std::string lerr;
                if (!w->load(d, sampleRate, 8192, lerr)) { error = "plugin CLAP no cargo (" + d.pluginPath + "): " + lerr; return false; }
                e.proc = std::move(w);
            }
        } else if (daw::dsp::isDspEffectKind(d.kind)) {
            auto w = std::make_unique<DspNativeEffect>(d, sampleRate, channels);
            if (!w) { error = "no se pudo crear procesador DSP " + d.kind; return false; }
            e.proc = std::move(w);
        } else {
            error = "kind de efecto no soportado: " + d.kind;
            return false;
        }
        entries_.push_back(std::move(e));
    }
    return true;
}

void EffectChain::process(float* data, int frames, int channels) {
    for (auto& e : entries_) {
        if (!e.enabled || !e.proc) continue;
        e.proc->process(data, frames, channels);
        const double gr = e.proc->lastGainReductionDb();
        if (gr > maxGrDb_) maxGrDb_ = gr;
    }
}
void EffectChain::reset() {
    maxGrDb_ = 0.0;
    for (auto& e : entries_) if (e.proc) e.proc->reset();
}
int64_t EffectChain::latencySamples() const {
    int64_t total = 0;
    for (const auto& e : entries_) if (e.enabled && e.proc) total += e.proc->latencySamples();
    return total;
}
const EqProcessor* EffectChain::eqAt(size_t index) const {
    if (index >= entries_.size() || entries_[index].kind != "eq") return nullptr;
    return dynamic_cast<const EqProcessor*>(entries_[index].proc.get());
}

} // namespace daw::audio
