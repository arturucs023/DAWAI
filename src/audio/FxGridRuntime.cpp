#include "audio/FxGridRuntime.hpp"
#include "graph/FxNodes.hpp"
#include "graph/GraphRuntime.hpp"
#include "graph/NodeRegistry.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>

namespace daw::audio {
namespace {

bool compilePlan(const daw::core::FxGridInstance& fx, int sampleRate, int maxBlockFrames, bool applyPdc,
                 FxGridPlanResult& out) {
    out = FxGridPlanResult{};
    if (sampleRate < 8000 || sampleRate > 384000) {
        out.message = "sampleRate fuera de rango para FX Grid";
        return false;
    }
    auto vr = daw::core::validateFxGridInstance(nullptr, fx, sampleRate);
    if (!vr.valid) {
        out.fxErrors = vr.errors;
        out.message = vr.errors.empty() ? "FX Grid invalido" : vr.errors.front().code + ": " + vr.errors.front().message;
        return false;
    }
    daw::graph::NodeRegistry registry;
    daw::graph::CompileOptions opt;
    opt.sampleRate = sampleRate;
    opt.maxBlockFrames = std::max(1, std::min(8192, maxBlockFrames > 0 ? maxBlockFrames : 8192));
    opt.maxChannels = 8;
    opt.maxNodes = 1024;
    opt.maxConnections = 4096;
    opt.maxMemoryBytes = 128u * 1024u * 1024u;
    opt.maxLatencySamples = 192000;
    opt.enableFeedback = true;
    opt.applyPdc = applyPdc && fx.graph.processing.pdcEnabled;
    auto cr = daw::graph::compileGraph(fx.graph, registry, opt);
    if (!cr.ok) {
        out.compileErrors = cr.errors;
        out.message = daw::graph::graphErrorsToString(cr.errors);
        return false;
    }
    out.graph = cr.compiled;
    out.ok = out.graph != nullptr;
    out.outputLatencySamples = out.graph ? out.graph->outputLatencySamples : 0;
    return out.ok;
}

} // namespace

FxGridPlanResult compileFxGridPlan(const daw::core::FxGridInstance& fx, int sampleRate, int maxBlockFrames,
                                   bool applyPdc) {
    FxGridPlanResult r;
    compilePlan(fx, sampleRate, maxBlockFrames, applyPdc, r);
    return r;
}

int64_t fxGridLatencySamples(const daw::core::FxGridInstance& fx, int sampleRate) {
    if (fx.bypass) return 0;
    auto r = compileFxGridPlan(fx, sampleRate, 8192, true);
    return r.ok ? r.outputLatencySamples : 0;
}

namespace {

struct AutoTarget {
    int nodeIndex = -1;
    int paramIndex = -1;
    double descMin = 0.0, descMax = 0.0;
    double mapMin = 0.0, mapMax = 1.0;
    bool invert = false;
    double curve = 1.0;
};

class FxGridEffectProcessor final : public IEffect {
public:
    bool prepare(const daw::core::FxGridInstance& fx, int sampleRate, int maxBlockFrames, bool applyPdc,
                 std::string& error) {
        fxId_ = fx.id;
        bypass_ = fx.bypass;
        auto planRes = compileFxGridPlan(fx, sampleRate, maxBlockFrames, applyPdc);
        if (!planRes.ok || !planRes.graph) { error = planRes.message.empty() ? "FX Grid invalido" : planRes.message; return false; }
        plan_ = planRes.graph;
        runtime_ = std::make_unique<daw::graph::GraphRuntime>();
        daw::graph::RuntimePrepareOptions ro;
        ro.enableTiming = false;
        if (!runtime_->prepare(plan_, ro, error)) return false;
        if (plan_->outputLatencySamples > 0) latencySamples_ = plan_->outputLatencySamples;
        outBuf_.assign(static_cast<size_t>(std::max(1, plan_->maxBlockFrames)) * 2u, 0.0f);
        // Mapear macros y automation a indices reales del plan compilado.
        for (const auto& macro : fx.macros) {
            MacroRuntime mr;
            mr.minValue = macro.minValue;
            mr.maxValue = macro.maxValue;
            for (const auto& mp : macro.mappings) {
                const int nodeIdx = runtime_->resolveNodeIndex(mp.nodeId);
                if (nodeIdx < 0) continue;
                const auto& cn = plan_->nodes[static_cast<size_t>(nodeIdx)];
                for (size_t pi = 0; pi < cn.params.size(); ++pi) {
                    if (cn.params[pi].id != mp.paramId) continue;
                    AutoTarget t;
                    t.nodeIndex = nodeIdx;
                    t.paramIndex = static_cast<int>(pi);
                    t.descMin = cn.params[pi].descriptor.minValue;
                    t.descMax = cn.params[pi].descriptor.maxValue;
                    t.mapMin = mp.minValue;
                    t.mapMax = mp.maxValue;
                    t.invert = mp.invert;
                    t.curve = mp.curve;
                    mr.targets.push_back(t);
                    break;
                }
            }
            macros_[macro.id] = std::move(mr);
        }
        for (size_t ni = 0; ni < plan_->nodes.size(); ++ni) {
            const auto& cn = plan_->nodes[ni];
            for (size_t pi = 0; pi < cn.params.size(); ++pi) {
                AutoTarget t;
                t.nodeIndex = static_cast<int>(ni);
                t.paramIndex = static_cast<int>(pi);
                t.descMin = cn.params[pi].descriptor.minValue;
                t.descMax = cn.params[pi].descriptor.maxValue;
                paramTargets_[cn.nodeId + "/" + cn.params[pi].id] = t;
            }
        }
        return true;
    }
    void process(float* interleaved, int frames, int channels) override {
        if (!runtime_ || !plan_ || frames <= 0) return;
        if (bypass_) return;
        if (frames > plan_->maxBlockFrames || static_cast<size_t>(frames) * 2u > outBuf_.size()) return;
        daw::graph::RuntimeBlockContext ctx;
        ctx.frames = frames;
        ctx.startSample = startSample_;
        ctx.inputStereo = interleaved;
        ctx.sidechainStereo = sidechainFrames_ >= frames ? sidechainPtr_ : nullptr;
        ctx.outputStereo = outBuf_.data();
        if (!runtime_->process(ctx)) return;
        const size_t count = static_cast<size_t>(frames) * 2u;
        if (channels >= 2) {
            std::copy(outBuf_.begin(), outBuf_.begin() + static_cast<long>(count), interleaved);
            if (channels > 2) {
                for (int f = 0; f < frames; ++f)
                    for (int c = 2; c < channels; ++c)
                        interleaved[static_cast<size_t>(f) * static_cast<size_t>(channels) + static_cast<size_t>(c)] = 0.0f;
            }
        } else {
            for (int f = 0; f < frames; ++f)
                interleaved[static_cast<size_t>(f)] = 0.5f * (outBuf_[static_cast<size_t>(f) * 2u] + outBuf_[static_cast<size_t>(f) * 2u + 1u]);
        }
    }
    void reset() override { if (runtime_) runtime_->reset(); }
    int64_t latencySamples() const override { return bypass_ ? 0 : latencySamples_; }
    std::string kind() const override { return "fxgrid"; }
    void setSidechainBuffer(const float* interleaved, int frames) override {
        sidechainPtr_ = interleaved;
        sidechainFrames_ = frames;
    }
    void setBlockTiming(int64_t startSampleAbs) override { startSample_ = std::max<int64_t>(0, startSampleAbs); }
    bool stageFxGridParameterByIndex(int nodeIndex, int paramIndex, double realValue) override {
        return runtime_ && runtime_->stageParameterRealByNodeIndex(nodeIndex, paramIndex, realValue);
    }
    const daw::graph::CompiledGraph* fxGridPlan() const override { return plan_.get(); }
    void setFxGridAutomation(const std::string& target, const std::string& key, double normalized) override {
        if (!runtime_) return;
        const double n = std::clamp(std::isfinite(normalized) ? normalized : 0.0, 0.0, 1.0);
        if (target == "fxgridMacro") {
            auto it = macros_.find(key);
            if (it == macros_.end()) return;
            const MacroRuntime& mr = it->second;
            const double macroValue = mr.minValue + n * (mr.maxValue - mr.minValue);
            const double span = mr.maxValue - mr.minValue;
            const double t = span > 1e-12 ? (macroValue - mr.minValue) / span : 0.0;
            for (const auto& tg : mr.targets) {
                const double shaped = tg.curve != 1.0 ? std::pow(std::max(0.0, t), tg.curve) : t;
                double v = tg.invert ? tg.mapMax - shaped * (tg.mapMax - tg.mapMin)
                                     : tg.mapMin + shaped * (tg.mapMax - tg.mapMin);
                v = std::clamp(v, tg.descMin, tg.descMax);
                runtime_->setParameterRealImmediateByNodeIndex(tg.nodeIndex, tg.paramIndex, v);
            }
            return;
        }
        if (target == "fxgridParam") {
            auto it = paramTargets_.find(key);
            if (it == paramTargets_.end()) return;
            const AutoTarget& tg = it->second;
            const double v = tg.descMin + n * (tg.descMax - tg.descMin);
            runtime_->setParameterRealImmediateByNodeIndex(tg.nodeIndex, tg.paramIndex, v);
        }
    }
    double lastGainReductionDb() const override {
        if (!runtime_ || !plan_) return 0.0;
        double maxGr = 0.0;
        for (size_t i = 0; i < plan_->nodes.size(); ++i) {
            const double gr = runtime_->analyzerGainReductionDb(static_cast<int>(i));
            if (gr > maxGr) maxGr = gr;
        }
        return maxGr;
    }
    void appendFxGridLevels(json::Value& levels, int64_t effectId, int64_t trackId, const std::string& scope) const override {
        if (!runtime_ || !plan_) return;
        for (size_t i = 0; i < plan_->nodes.size(); ++i) {
            const auto& cn = plan_->nodes[i];
            const auto m = runtime_->takeAnalyzerMetrics(static_cast<int>(i));
            json::Value o = json::Value::object();
            o.set("instanceId", json::Value::str(fxId_));
            o.set("effectId", json::Value::integer(effectId));
            o.set("trackId", json::Value::integer(trackId));
            o.set("scope", json::Value::str(scope));
            o.set("nodeId", json::Value::str(cn.nodeId));
            o.set("typeId", json::Value::str(cn.typeId));
            o.set("name", json::Value::str(cn.name));
            o.set("available", json::Value::boolean(true));
            o.set("peak", json::Value::number(m.peak));
            o.set("peakL", json::Value::number(m.peakL));
            o.set("peakR", json::Value::number(m.peakR));
            o.set("rms", json::Value::number(m.rms));
            o.set("samples", json::Value::integer(static_cast<int64_t>(m.samples)));
            o.set("clipped", json::Value::boolean(m.clipped));
            o.set("gainReductionDb", json::Value::number(runtime_->analyzerGainReductionDb(static_cast<int>(i))));
            o.set("active", json::Value::boolean(m.peak > 1e-6 || m.rms > 1e-6));
            if (cn.typeId == "fx.oscilloscope") {
                auto wave = runtime_->analyzerWaveform(static_cast<int>(i), 256);
                json::Value arr = json::Value::array();
                for (float s : wave) arr.push(json::Value::number(static_cast<double>(s)));
                o.set("waveform", std::move(arr));
            }
            levels.push(std::move(o));
        }
    }
    bool openEditor(void*, std::string& error) override {
        error = "abrir editor nativo de plugin dentro de FX Grid no esta disponible en 2B.6 (ver PLUGIN_GRID_INTEGRATION.md)";
        return false;
    }
    bool captureState(std::string&, std::string& error) override {
        error = "FX Grid no expone captura de estado DSP interno en 2B.6";
        return false;
    }
    const daw::graph::CompiledGraph* plan() const { return plan_.get(); }
private:
    struct MacroRuntime {
        double minValue = 0.0, maxValue = 1.0;
        std::vector<AutoTarget> targets;
    };
    std::string fxId_;
    bool bypass_ = false;
    int64_t latencySamples_ = 0;
    std::shared_ptr<const daw::graph::CompiledGraph> plan_;
    std::unique_ptr<daw::graph::GraphRuntime> runtime_;
    std::vector<float> outBuf_;
    const float* sidechainPtr_ = nullptr;
    int sidechainFrames_ = 0;
    int64_t startSample_ = 0;
    std::unordered_map<std::string, MacroRuntime> macros_;
    std::map<std::string, AutoTarget> paramTargets_;
};

} // namespace

void ensureFxPluginHostBridge() {
    daw::graph::FxPluginBridgeFactory current = daw::graph::fxPluginBridgeFactory();
    (void)current;
    // Implementado en FxPluginBridge.cpp; el linker incluye ese objeto al
    // referenciar esta funcion desde el runtime FX Grid.
    extern void daw_register_fx_plugin_bridge();
    daw_register_fx_plugin_bridge();
}

std::unique_ptr<IEffect> createFxGridEffectProcessor(const daw::core::FxGridInstance& fx, int sampleRate,
                                                     int maxBlockFrames, std::string& error, bool applyPdc) {
    ensureFxPluginHostBridge();
    auto p = std::make_unique<FxGridEffectProcessor>();
    if (!p->prepare(fx, sampleRate, maxBlockFrames, applyPdc, error)) return nullptr;
    return p;
}

} // namespace daw::audio
