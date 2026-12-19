#include "graph/FxNodes.hpp"
#include "graph/NodeRuntimeInternal.hpp"
#include "dsp/DspPrimitives.hpp"
#include "dsp/EffectsDsp.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace daw::graph {
namespace {

using namespace daw::graph::internal;
using json::Value;

FxPluginBridgeFactory g_pluginFactory = nullptr;

constexpr double kPi = 3.14159265358979323846;

PortDescriptor audioPort(const std::string& id, const std::string& name, PortDirection dir,
                         SignalType type = SignalType::AudioStereo, int channels = 2, bool multi = false,
                         const std::string& semantic = {}) {
    PortDescriptor p;
    p.id = id;
    p.name = name;
    p.direction = dir;
    p.type = type;
    p.channels = channels;
    p.unit = "linear_amplitude";
    p.minValue = -1.0;
    p.maxValue = 1.0;
    p.polarity = Polarity::Bipolar;
    p.rate = SignalRate::Audio;
    p.scope = SignalScope::Global;
    p.updateDivisor = 1;
    p.multiConnection = multi;
    p.defaultValue = 0.0;
    p.unconnected = UnconnectedBehavior::Silence;
    p.semantic = semantic;
    return p;
}

PortDescriptor modPort(const std::string& id, const std::string& name, PortDirection dir,
                       double defaultValue = 0.0, bool unipolar = false, UnconnectedBehavior un = UnconnectedBehavior::DefaultValue) {
    PortDescriptor p;
    p.id = id;
    p.name = name;
    p.direction = dir;
    p.type = SignalType::Modulation;
    p.channels = 0;
    p.unit = "normalized";
    p.minValue = unipolar ? 0.0 : -1.0;
    p.maxValue = 1.0;
    p.polarity = unipolar ? Polarity::Unipolar : Polarity::Bipolar;
    p.rate = SignalRate::Control;
    p.scope = SignalScope::Global;
    p.updateDivisor = 1;
    p.multiConnection = false;
    p.defaultValue = defaultValue;
    p.unconnected = un;
    return p;
}

ParamDescriptor fp(const std::string& id, const std::string& name, const std::string& unit, double mn, double mx,
                   double def, bool automatable = true, bool modulable = false, double modDepth = 0.0,
                   double smoothingMs = 0.0, ParamScale scale = ParamScale::Linear, bool requiresRecompile = false,
                   const std::string& description = {}) {
    ParamDescriptor p;
    p.id = id;
    p.name = name;
    p.type = GraphParamType::Float;
    p.unit = unit;
    p.minValue = mn;
    p.maxValue = mx;
    p.defaultValue = def;
    p.step = 0.0;
    p.scale = scale;
    p.automatable = automatable;
    p.modulable = modulable;
    p.modulationDepth = modDepth;
    p.smoothingMs = smoothingMs;
    p.requiresRecompile = requiresRecompile;
    p.description = description;
    return p;
}

ParamDescriptor ip(const std::string& id, const std::string& name, const std::string& unit, int64_t mn, int64_t mx,
                   int64_t def, bool automatable = false, bool requiresRecompile = false,
                   const std::string& description = {}) {
    ParamDescriptor p;
    p.id = id;
    p.name = name;
    p.type = GraphParamType::Integer;
    p.unit = unit;
    p.minValue = static_cast<double>(mn);
    p.maxValue = static_cast<double>(mx);
    p.defaultValue = def;
    p.step = 1.0;
    p.automatable = automatable;
    p.modulable = false;
    p.requiresRecompile = requiresRecompile;
    p.description = description;
    return p;
}

ParamDescriptor bp(const std::string& id, const std::string& name, bool def, const std::string& description = {}) {
    ParamDescriptor p;
    p.id = id;
    p.name = name;
    p.type = GraphParamType::Boolean;
    p.unit = "boolean";
    p.minValue = 0.0;
    p.maxValue = 1.0;
    p.defaultValue = def;
    p.automatable = true;
    p.modulable = false;
    p.requiresRecompile = false;
    p.description = description;
    return p;
}

ParamDescriptor ep(const std::string& id, const std::string& name,
                   std::vector<EnumOption> opts, const std::string& def, bool requiresRecompile = true,
                   const std::string& description = {}) {
    ParamDescriptor p;
    p.id = id;
    p.name = name;
    p.type = GraphParamType::Enum;
    p.unit = "enum";
    p.minValue = 0.0;
    p.maxValue = static_cast<double>(std::max<size_t>(1, opts.size()) - 1);
    p.defaultValue = def;
    p.step = 1.0;
    p.enumValues = std::move(opts);
    p.automatable = false;
    p.modulable = false;
    p.requiresRecompile = requiresRecompile;
    p.description = description;
    return p;
}

NodeDescriptor baseDesc(const std::string& typeId, const std::string& name, const std::string& category,
                        const std::string& description) {
    NodeDescriptor d;
    d.typeId = typeId;
    d.version = 1;
    d.name = name;
    d.category = category;
    d.description = description;
    d.capabilities = {"audio", "realtime", "offline", "fxgrid"};
    d.supportsBypass = false;
    d.bypassBehavior = "not_supported";
    d.runtimeAvailable = true;
    return d;
}

bool near(double a, double b) { return std::fabs(a - b) <= 1e-12; }

void sanitizeCopy(const float* in, float* out, size_t count, const NodeProcessContext& ctx) {
    for (size_t i = 0; i < count; ++i) {
        float v = in ? in[i] : 0.0f;
        if (!std::isfinite(v)) { v = 0.0f; ctx.countNonFinite(); }
        else if (daw::dsp::sanitizeSample(v)) ctx.countDenormal();
        out[i] = v;
    }
}

// ============================================================================
// Runtime base helpers
// ============================================================================
class IoRuntime final : public NodeRuntime {
public:
    enum Mode { Input, Sidechain, Output };
    explicit IoRuntime(Mode m) : mode_(m) {}
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        if (mode_ == Output) in_ = portIndexById(*init.compiledNode, true, "in");
        else out_ = portIndexById(*init.compiledNode, false, "out");
        return mode_ == Output ? in_ >= 0 : out_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        if (mode_ == Output) {
            const float* in = ctx.floatInput(in_);
            float* master = ctx.masterOutput();
            if (!in || !master) return;
            const size_t n = static_cast<size_t>(ctx.frames) * 2u;
            for (size_t i = 0; i < n; ++i) master[i] += in[i];
            return;
        }
        const float* src = mode_ == Input ? ctx.externalStereoInput() : ctx.externalSidechainInput();
        float* out = ctx.floatOutput(out_);
        sanitizeCopy(src, out, static_cast<size_t>(ctx.frames) * 2u, ctx);
    }
private:
    Mode mode_;
    int in_ = -1, out_ = -1;
};

// Efectos nativos: un solo runtime generico para los 18 algoritmos compartidos.
class EffectRuntime final : public NodeRuntime {
public:
    EffectRuntime(std::string dspKind, std::string modParamId)
        : dspKind_(std::move(dspKind)), modParamId_(std::move(modParamId)) {}
    bool prepare(const NodeRuntimeInit& init, std::string& error) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        sidechain_ = portIndexById(n, true, "sidechain");
        mod_ = portIndexById(n, true, "mod");
        if (in_ < 0 || out_ < 0) { error = "nodo FX sin puertos in/out"; return false; }
        sampleRate_ = init.sampleRate;
        paramIds_.clear();
        paramIndices_.clear();
        modParam_ = -1;
        std::map<std::string, double> initial;
        for (const auto& p : n.params) initial[p.id] = p.initialReal;
        for (size_t i = 0; i < n.params.size(); ++i) {
            paramIds_.push_back(n.params[i].id);
            paramIndices_.push_back(static_cast<int>(i));
            if (n.params[i].id == modParamId_) modParam_ = static_cast<int>(i);
            lastValues_.push_back(n.params[i].initialReal);
        }
        proc_ = daw::dsp::createEffectProcessor(dspKind_, init.sampleRate, 2, initial);
        if (!proc_) { error = "no se pudo crear procesador DSP " + dspKind_; return false; }
        bypass_ = n.bypass;
        return true;
    }
    void reset() override { if (proc_) proc_->reset(); }
    double gainReductionDb() const override { return proc_ ? proc_->lastGainReductionDb() : 0.0; }
    void process(const NodeProcessContext& ctx) override {
        if (!proc_) return;
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        const size_t count = static_cast<size_t>(ctx.frames) * 2u;
        sanitizeCopy(in, out, count, ctx);
        if (bypass_) return;
        if (sidechain_ >= 0) {
            const float* sc = ctx.floatInput(sidechain_);
            proc_->setSidechainBuffer(sc, sc ? ctx.frames : 0);
        }
        const float* mod = mod_ >= 0 ? ctx.floatInput(mod_) : nullptr;
        const bool hasMod = mod != nullptr && modParam_ >= 0;
        bool stable = !hasMod;
        if (stable) {
            for (int pi : paramIndices_) if (!ctx.paramCanBlockEvaluate(pi, 0.0)) { stable = false; break; }
        }
        auto applyValues = [&](const NodeProcessContext& c, int start, int n, const float* modBuf, bool perFrame) {
            for (size_t i = 0; i < paramIndices_.size(); ++i) {
                const int pi = paramIndices_[i];
                double val = c.paramReal(pi, start, 0.0);
                if (perFrame) {
                    if (hasMod && static_cast<int>(i) == modParam_) {
                        for (int f = 0; f < n; ++f) val = c.paramReal(pi, start + f, modBuf[start + f]);
                    } else {
                        for (int f = 1; f < n; ++f) val = c.paramReal(pi, start + f, 0.0);
                    }
                }
                if (!near(val, lastValues_[i])) {
                    proc_->setParam(paramIds_[i], val);
                    lastValues_[i] = val;
                }
            }
        };
        if (stable) {
            applyValues(ctx, 0, ctx.frames, nullptr, false);
            proc_->process(out, ctx.frames, 2);
            return;
        }
        const int chunk = 16;
        for (int start = 0; start < ctx.frames; start += chunk) {
            const int n = std::min(chunk, ctx.frames - start);
            applyValues(ctx, start, n, mod, true);
            proc_->process(out + static_cast<size_t>(start) * 2u, n, 2);
        }
    }
private:
    std::string dspKind_, modParamId_;
    std::unique_ptr<daw::dsp::EffectProcessor> proc_;
    std::vector<std::string> paramIds_;
    std::vector<int> paramIndices_;
    std::vector<double> lastValues_;
    int in_ = -1, out_ = -1, sidechain_ = -1, mod_ = -1, modParam_ = -1;
    int sampleRate_ = 48000;
    bool bypass_ = false;
};

// Filtro RBJ (lowpass/highpass/bandpass/notch/shelves/bell).
class FilterRuntime final : public NodeRuntime {
public:
    explicit FilterRuntime(daw::dsp::FilterMode mode) : mode_(mode) {}
    bool prepare(const NodeRuntimeInit& init, std::string& error) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        mod_ = portIndexById(n, true, "mod");
        cutoff_ = paramIndexById(n, "cutoffHz");
        q_ = paramIndexById(n, "q");
        gain_ = paramIndexById(n, "gainDb");
        if (in_ < 0 || out_ < 0 || cutoff_ < 0 || q_ < 0 || gain_ < 0) {
            error = "filtro FX sin puertos/parǭmetros esperados";
            return false;
        }
        proc_ = std::make_unique<daw::dsp::FilterDsp>(mode_);
        proc_->prepare(init.sampleRate, 2, init.maxBlockFrames);
        std::map<std::string, double> p;
        p["cutoffHz"] = n.params[static_cast<size_t>(cutoff_)].initialReal;
        p["q"] = n.params[static_cast<size_t>(q_)].initialReal;
        p["gainDb"] = n.params[static_cast<size_t>(gain_)].initialReal;
        proc_->configure(p);
        proc_->reset();
        bypass_ = n.bypass;
        return true;
    }
    void reset() override { if (proc_) proc_->reset(); }
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        sanitizeCopy(in, out, static_cast<size_t>(ctx.frames) * 2u, ctx);
        if (bypass_) return;
        const float* mod = mod_ >= 0 ? ctx.floatInput(mod_) : nullptr;
        const bool stable = !mod && ctx.paramCanBlockEvaluate(cutoff_, 0.0) &&
                            ctx.paramCanBlockEvaluate(q_, 0.0) && ctx.paramCanBlockEvaluate(gain_, 0.0);
        if (stable) {
            proc_->setCutoffHz(ctx.paramReal(cutoff_, 0, 0.0));
            proc_->setQ(ctx.paramReal(q_, 0, 0.0));
            proc_->setGainDb(ctx.paramReal(gain_, 0, 0.0));
            proc_->process(out, ctx.frames, 2);
            return;
        }
        const int chunk = 16;
        for (int start = 0; start < ctx.frames; start += chunk) {
            const int n = std::min(chunk, ctx.frames - start);
            double cut = ctx.paramReal(cutoff_, start, 0.0);
            for (int f = 0; f < n; ++f) cut = ctx.paramReal(cutoff_, start + f, mod ? mod[start + f] : 0.0);
            double qv = ctx.paramReal(q_, start, 0.0);
            double gv = ctx.paramReal(gain_, start, 0.0);
            for (int f = 1; f < n; ++f) {
                qv = ctx.paramReal(q_, start + f, 0.0);
                gv = ctx.paramReal(gain_, start + f, 0.0);
            }
            proc_->setCutoffHz(cut);
            proc_->setQ(qv);
            proc_->setGainDb(gv);
            proc_->process(out + static_cast<size_t>(start) * 2u, n, 2);
        }
    }
private:
    daw::dsp::FilterMode mode_;
    std::unique_ptr<daw::dsp::FilterDsp> proc_;
    int in_ = -1, out_ = -1, mod_ = -1, cutoff_ = -1, q_ = -1, gain_ = -1;
    bool bypass_ = false;
};

class GainRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        mod_ = portIndexById(n, true, "mod");
        out_ = portIndexById(n, false, "out");
        gain_ = paramIndexById(n, "gainDb");
        bypass_ = n.bypass;
        return in_ >= 0 && out_ >= 0 && gain_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        if (bypass_) { sanitizeCopy(in, out, static_cast<size_t>(ctx.frames) * 2u, ctx); return; }
        const float* mod = mod_ >= 0 ? ctx.floatInput(mod_) : nullptr;
        for (int f = 0; f < ctx.frames; ++f) {
            const double db = ctx.paramReal(gain_, f, mod ? mod[f] : 0.0);
            const double lin = daw::dsp::dbToLinear(db);
            for (int c = 0; c < 2; ++c) {
                const size_t idx = static_cast<size_t>(f) * 2u + static_cast<size_t>(c);
                float y = static_cast<float>((in ? static_cast<double>(in[idx]) : 0.0) * lin);
                if (!std::isfinite(y)) { y = 0.0f; ctx.countNonFinite(); }
                else if (daw::dsp::sanitizeSample(y)) ctx.countDenormal();
                out[idx] = y;
            }
        }
    }
private:
    int in_ = -1, out_ = -1, mod_ = -1, gain_ = -1;
    bool bypass_ = false;
};

void panGains(double pan, double& l, double& r) {
    double angle = (std::clamp(pan, -1.0, 1.0) + 1.0) * kPi / 4.0;
    l = std::cos(angle);
    r = std::sin(angle);
}

class PanRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        mod_ = portIndexById(n, true, "mod");
        out_ = portIndexById(n, false, "out");
        pan_ = paramIndexById(n, "pan");
        bypass_ = n.bypass;
        return in_ >= 0 && out_ >= 0 && pan_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        if (bypass_) { sanitizeCopy(in, out, static_cast<size_t>(ctx.frames) * 2u, ctx); return; }
        const float* mod = mod_ >= 0 ? ctx.floatInput(mod_) : nullptr;
        for (int f = 0; f < ctx.frames; ++f) {
            const double pan = ctx.paramReal(pan_, f, mod ? mod[f] : 0.0);
            double gl = 1.0, gr = 1.0;
            panGains(pan, gl, gr);
            const size_t base = static_cast<size_t>(f) * 2u;
            const double l = in ? in[base] : 0.0;
            const double r = in ? in[base + 1] : 0.0;
            out[base] = static_cast<float>(l * gl);
            out[base + 1] = static_cast<float>(r * gr);
        }
    }
private:
    int in_ = -1, out_ = -1, mod_ = -1, pan_ = -1;
    bool bypass_ = false;
};

class StereoWidthRuntime final : public NodeRuntime {
public:
    StereoWidthRuntime() = default;
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        mod_ = portIndexById(n, true, "mod");
        out_ = portIndexById(n, false, "out");
        width_ = paramIndexById(n, "width");
        // fx.mid_side usa width + balance; el resto solo width.
        balance_ = paramIndexById(n, "balance");
        bypass_ = n.bypass;
        return in_ >= 0 && out_ >= 0 && width_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        if (bypass_) { sanitizeCopy(in, out, static_cast<size_t>(ctx.frames) * 2u, ctx); return; }
        const float* mod = mod_ >= 0 ? ctx.floatInput(mod_) : nullptr;
        for (int f = 0; f < ctx.frames; ++f) {
            const double width = ctx.paramReal(width_, f, mod ? mod[f] : 0.0);
            double bal = balance_ >= 0 ? ctx.paramReal(balance_, f, 0.0) : 0.0;
            const size_t base = static_cast<size_t>(f) * 2u;
            const double l = in ? in[base] : 0.0;
            const double r = in ? in[base + 1] : 0.0;
            double mid = (l + r) * 0.5;
            double side = (l - r) * 0.5 * width;
            double ol = mid + side;
            double orr = mid - side;
            const double bl = bal > 0 ? 1.0 - bal : 1.0;
            const double br = bal < 0 ? 1.0 + bal : 1.0;
            out[base] = static_cast<float>(ol * bl);
            out[base + 1] = static_cast<float>(orr * br);
        }
    }
private:
    int in_ = -1, out_ = -1, mod_ = -1, width_ = -1, balance_ = -1;
    bool bypass_ = false;
};

class BalanceRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        mod_ = portIndexById(n, true, "mod");
        out_ = portIndexById(n, false, "out");
        balance_ = paramIndexById(n, "balance");
        bypass_ = n.bypass;
        return in_ >= 0 && out_ >= 0 && balance_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        if (bypass_) { sanitizeCopy(in, out, static_cast<size_t>(ctx.frames) * 2u, ctx); return; }
        const float* mod = mod_ >= 0 ? ctx.floatInput(mod_) : nullptr;
        for (int f = 0; f < ctx.frames; ++f) {
            const double bal = std::clamp(ctx.paramReal(balance_, f, mod ? mod[f] : 0.0), -1.0, 1.0);
            const double gl = bal > 0 ? 1.0 - bal : 1.0;
            const double gr = bal < 0 ? 1.0 + bal : 1.0;
            const size_t base = static_cast<size_t>(f) * 2u;
            out[base] = static_cast<float>((in ? in[base] : 0.0) * gl);
            out[base + 1] = static_cast<float>((in ? in[base + 1] : 0.0) * gr);
        }
    }
private:
    int in_ = -1, out_ = -1, mod_ = -1, balance_ = -1;
    bool bypass_ = false;
};

class PhaseInvertRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        invertL_ = paramIndexById(n, "invertL");
        invertR_ = paramIndexById(n, "invertR");
        bypass_ = n.bypass;
        return in_ >= 0 && out_ >= 0 && invertL_ >= 0 && invertR_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        const bool fl = ctx.paramBool(invertL_) && !bypass_;
        const bool fr = ctx.paramBool(invertR_) && !bypass_;
        for (int f = 0; f < ctx.frames; ++f) {
            const size_t base = static_cast<size_t>(f) * 2u;
            out[base] = (in ? in[base] : 0.0f) * (fl ? -1.0f : 1.0f);
            out[base + 1] = (in ? in[base + 1] : 0.0f) * (fr ? -1.0f : 1.0f);
        }
    }
private:
    int in_ = -1, out_ = -1, invertL_ = -1, invertR_ = -1;
    bool bypass_ = false;
};

class MonoRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        return in_ >= 0 && out_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f) {
            const double l = in ? in[static_cast<size_t>(f) * 2u] : 0.0;
            const double r = in ? in[static_cast<size_t>(f) * 2u + 1] : 0.0;
            out[f] = static_cast<float>((l + r) * 0.5);
        }
    }
private:
    int in_ = -1, out_ = -1;
};

class ChannelSplitRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        left_ = portIndexById(n, false, "left");
        right_ = portIndexById(n, false, "right");
        return in_ >= 0 && left_ >= 0 && right_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* l = ctx.floatOutput(left_);
        float* r = ctx.floatOutput(right_);
        for (int f = 0; f < ctx.frames; ++f) {
            l[f] = in ? in[static_cast<size_t>(f) * 2u] : 0.0f;
            r[f] = in ? in[static_cast<size_t>(f) * 2u + 1] : 0.0f;
        }
    }
private:
    int in_ = -1, left_ = -1, right_ = -1;
};

class ChannelMergeRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        left_ = portIndexById(n, true, "left");
        right_ = portIndexById(n, true, "right");
        out_ = portIndexById(n, false, "out");
        return left_ >= 0 && right_ >= 0 && out_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* l = ctx.floatInput(left_);
        const float* r = ctx.floatInput(right_);
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f) {
            out[static_cast<size_t>(f) * 2u] = l ? l[f] : 0.0f;
            out[static_cast<size_t>(f) * 2u + 1] = r ? r[f] : 0.0f;
        }
    }
private:
    int left_ = -1, right_ = -1, out_ = -1;
};

class MidSideEncodeRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        mid_ = portIndexById(n, false, "mid");
        side_ = portIndexById(n, false, "side");
        return in_ >= 0 && mid_ >= 0 && side_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* mid = ctx.floatOutput(mid_);
        float* side = ctx.floatOutput(side_);
        for (int f = 0; f < ctx.frames; ++f) {
            const double l = in ? in[static_cast<size_t>(f) * 2u] : 0.0;
            const double r = in ? in[static_cast<size_t>(f) * 2u + 1] : 0.0;
            mid[f] = static_cast<float>((l + r) * 0.5);
            side[f] = static_cast<float>((l - r) * 0.5);
        }
    }
private:
    int in_ = -1, mid_ = -1, side_ = -1;
};

class MidSideDecodeRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        mid_ = portIndexById(n, true, "mid");
        side_ = portIndexById(n, true, "side");
        out_ = portIndexById(n, false, "out");
        return mid_ >= 0 && side_ >= 0 && out_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* mid = ctx.floatInput(mid_);
        const float* side = ctx.floatInput(side_);
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f) {
            const double m = mid ? mid[f] : 0.0;
            const double s = side ? side[f] : 0.0;
            out[static_cast<size_t>(f) * 2u] = static_cast<float>(m + s);
            out[static_cast<size_t>(f) * 2u + 1] = static_cast<float>(m - s);
        }
    }
private:
    int mid_ = -1, side_ = -1, out_ = -1;
};

class SplitterRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        a_ = portIndexById(n, false, "a");
        b_ = portIndexById(n, false, "b");
        return in_ >= 0 && a_ >= 0 && b_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* a = ctx.floatOutput(a_);
        float* b = ctx.floatOutput(b_);
        const size_t count = static_cast<size_t>(ctx.frames) * 2u;
        for (size_t i = 0; i < count; ++i) {
            const float v = in ? in[i] : 0.0f;
            a[i] = v; b[i] = v;
        }
    }
private:
    int in_ = -1, a_ = -1, b_ = -1;
};

class MixerRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        for (int i = 1; i <= 4; ++i) {
            int p = portIndexById(n, true, "in" + std::to_string(i));
            int g = paramIndexById(n, "gain" + std::to_string(i) + "Db");
            if (p < 0 || g < 0) return false;
            inputs_.push_back(p);
            gains_.push_back(g);
        }
        out_ = portIndexById(n, false, "out");
        return out_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        float* out = ctx.floatOutput(out_);
        const float* src[4] = {ctx.floatInput(inputs_[0]), ctx.floatInput(inputs_[1]),
                               ctx.floatInput(inputs_[2]), ctx.floatInput(inputs_[3])};
        for (int f = 0; f < ctx.frames; ++f) {
            double gl[4];
            for (int k = 0; k < 4; ++k) gl[k] = daw::dsp::dbToLinear(ctx.paramReal(gains_[k], f, 0.0));
            for (int c = 0; c < 2; ++c) {
                double sum = 0.0;
                const size_t idx = static_cast<size_t>(f) * 2u + static_cast<size_t>(c);
                for (int k = 0; k < 4; ++k) if (src[k]) sum += static_cast<double>(src[k][idx]) * gl[k];
                out[idx] = static_cast<float>(sum);
            }
        }
    }
private:
    std::vector<int> inputs_, gains_;
    int out_ = -1;
};

class CrossfaderRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        a_ = portIndexById(n, true, "a");
        b_ = portIndexById(n, true, "b");
        mod_ = portIndexById(n, true, "mod");
        out_ = portIndexById(n, false, "out");
        mix_ = paramIndexById(n, "mix");
        bypass_ = n.bypass;
        return a_ >= 0 && b_ >= 0 && out_ >= 0 && mix_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* a = ctx.floatInput(a_);
        const float* b = ctx.floatInput(b_);
        float* out = ctx.floatOutput(out_);
        const float* mod = mod_ >= 0 ? ctx.floatInput(mod_) : nullptr;
        for (int f = 0; f < ctx.frames; ++f) {
            const double mix = std::clamp(ctx.paramReal(mix_, f, mod ? mod[f] : 0.0), 0.0, 1.0);
            const double ga = std::cos(mix * kPi * 0.5);
            const double gb = std::sin(mix * kPi * 0.5);
            const size_t base = static_cast<size_t>(f) * 2u;
            out[base] = static_cast<float>((a ? a[base] : 0.0) * ga + (b ? b[base] : 0.0) * gb);
            out[base + 1] = static_cast<float>((a ? a[base + 1] : 0.0) * ga + (b ? b[base + 1] : 0.0) * gb);
        }
    }
private:
    int a_ = -1, b_ = -1, mod_ = -1, out_ = -1, mix_ = -1;
    bool bypass_ = false;
};

class DryWetRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        dry_ = portIndexById(n, true, "dry");
        wet_ = portIndexById(n, true, "wet");
        mod_ = portIndexById(n, true, "mod");
        out_ = portIndexById(n, false, "out");
        mix_ = paramIndexById(n, "mix");
        bypass_ = n.bypass;
        return dry_ >= 0 && wet_ >= 0 && out_ >= 0 && mix_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* dry = ctx.floatInput(dry_);
        const float* wet = ctx.floatInput(wet_);
        float* out = ctx.floatOutput(out_);
        if (bypass_) { sanitizeCopy(dry, out, static_cast<size_t>(ctx.frames) * 2u, ctx); return; }
        const float* mod = mod_ >= 0 ? ctx.floatInput(mod_) : nullptr;
        for (int f = 0; f < ctx.frames; ++f) {
            const double mix = std::clamp(ctx.paramReal(mix_, f, mod ? mod[f] : 0.0), 0.0, 1.0);
            const size_t base = static_cast<size_t>(f) * 2u;
            for (int c = 0; c < 2; ++c) {
                out[base + c] = static_cast<float>((dry ? dry[base + c] : 0.0) * (1.0 - mix) +
                                                   (wet ? wet[base + c] : 0.0) * mix);
            }
        }
    }
private:
    int dry_ = -1, wet_ = -1, mod_ = -1, out_ = -1, mix_ = -1;
    bool bypass_ = false;
};

class SelectorRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        for (int i = 1; i <= 4; ++i) {
            int p = portIndexById(n, true, "in" + std::to_string(i));
            if (p < 0) return false;
            inputs_.push_back(p);
        }
        out_ = portIndexById(n, false, "out");
        index_ = paramIndexById(n, "index");
        return out_ >= 0 && index_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const int idx = std::clamp(static_cast<int>(ctx.paramInteger(index_)), 0, 3);
        const float* in = ctx.floatInput(inputs_[static_cast<size_t>(idx)]);
        float* out = ctx.floatOutput(out_);
        sanitizeCopy(in, out, static_cast<size_t>(ctx.frames) * 2u, ctx);
    }
private:
    std::vector<int> inputs_;
    int out_ = -1, index_ = -1;
};

class DelayCompRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        latency_ = paramIndexById(n, "latencySamples");
        if (in_ < 0 || out_ < 0 || latency_ < 0) return false;
        latencySamples_ = std::clamp<int64_t>(static_cast<int64_t>(std::llround(n.params[static_cast<size_t>(latency_)].initialReal)),
                                              0, 8192);
        buf_.assign(static_cast<size_t>(std::max<int64_t>(1, latencySamples_)) * 2u, 0.0f);
        write_ = 0;
        bypass_ = n.bypass;
        return true;
    }
    void reset() override { std::fill(buf_.begin(), buf_.end(), 0.0f); write_ = 0; }
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        if (bypass_ || latencySamples_ <= 0) { sanitizeCopy(in, out, static_cast<size_t>(ctx.frames) * 2u, ctx); return; }
        const size_t n = static_cast<size_t>(latencySamples_);
        for (int f = 0; f < ctx.frames; ++f) {
            const size_t base = static_cast<size_t>(f) * 2u;
            const size_t r = (write_ + n - static_cast<size_t>(latencySamples_)) % n;
            out[base] = buf_[r * 2u];
            out[base + 1] = buf_[r * 2u + 1u];
            buf_[write_ * 2u] = in ? in[base] : 0.0f;
            buf_[write_ * 2u + 1u] = in ? in[base + 1] : 0.0f;
            write_ = (write_ + 1) % n;
        }
    }
private:
    std::vector<float> buf_;
    size_t write_ = 0;
    int in_ = -1, out_ = -1, latency_ = -1;
    int64_t latencySamples_ = 0;
    bool bypass_ = false;
};

// ============================================================================
// Modulacion
// ============================================================================
class ConstantModRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        out_ = portIndexById(n, false, "out");
        value_ = paramIndexById(n, "value");
        return out_ >= 0 && value_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f) out[f] = static_cast<float>(ctx.paramReal(value_, f, 0.0));
    }
private:
    int out_ = -1, value_ = -1;
};

class LfoRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        out_ = portIndexById(n, false, "out");
        rate_ = paramIndexById(n, "rateHz");
        depth_ = paramIndexById(n, "depth");
        phase_ = paramIndexById(n, "phase");
        shape_ = paramIndexById(n, "shape");
        if (out_ < 0 || rate_ < 0 || depth_ < 0 || phase_ < 0 || shape_ < 0) return false;
        sampleRate_ = static_cast<double>(init.sampleRate > 0 ? init.sampleRate : 48000);
        initialPhase_ = n.params[static_cast<size_t>(phase_)].initialReal;
        phaseValue_ = initialPhase_ - std::floor(initialPhase_);
        // Forma inicial estructural: enum en parǭmetro.
        static const char* names[] = {"sine", "triangle", "square", "saw"};
        const ParamValue& sh = n.params[static_cast<size_t>(shape_)].initialValue;
        shapeIndex_ = 0;
        if (const auto* s = std::get_if<std::string>(&sh)) {
            for (int i = 0; i < 4; ++i) if (*s == names[i]) shapeIndex_ = i;
        } else {
            shapeIndex_ = std::clamp(static_cast<int>(std::llround(n.params[static_cast<size_t>(shape_)].initialReal)), 0, 3);
        }
        return true;
    }
    void reset() override { phaseValue_ = initialPhase_ - std::floor(initialPhase_); }
    void process(const NodeProcessContext& ctx) override {
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f) {
            const double rate = ctx.paramReal(rate_, f, 0.0);
            const double depth = ctx.paramReal(depth_, f, 0.0);
            double w;
            const double ph = phaseValue_ - std::floor(phaseValue_);
            switch (shapeIndex_) {
                case 1: w = 1.0 - 4.0 * std::fabs(ph - 0.5); break; // triangle -1..1
                case 2: w = ph < 0.5 ? 1.0 : -1.0; break;
                case 3: w = 2.0 * ph - 1.0; break;
                default: w = std::sin(2.0 * kPi * ph); break;
            }
            out[f] = static_cast<float>(std::clamp(w * depth, -1.0, 1.0));
            phaseValue_ += rate / sampleRate_;
            phaseValue_ -= std::floor(phaseValue_);
        }
    }
private:
    int out_ = -1, rate_ = -1, depth_ = -1, phase_ = -1, shape_ = -1;
    int shapeIndex_ = 0;
    double sampleRate_ = 48000.0, initialPhase_ = 0.0, phaseValue_ = 0.0;
};

class SmoothRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        time_ = paramIndexById(n, "timeMs");
        sr_ = init.sampleRate > 0 ? init.sampleRate : 48000;
        state_ = 0.0;
        return out_ >= 0 && time_ >= 0;
    }
    void reset() override { state_ = 0.0; }
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f) {
            const double ms = std::max(0.0, ctx.paramReal(time_, f, 0.0));
            const double target = in ? in[f] : 0.0;
            if (ms <= 0.0) state_ = target;
            else {
                const double alpha = 1.0 - std::exp(-1.0 / (ms * 0.001 * sr_));
                state_ += alpha * (target - state_);
            }
            out[f] = static_cast<float>(state_);
        }
    }
private:
    int in_ = -1, out_ = -1, time_ = -1;
    int sr_ = 48000;
    double state_ = 0.0;
};

class ScaleRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        scale_ = paramIndexById(n, "scale");
        offset_ = paramIndexById(n, "offset");
        return out_ >= 0 && scale_ >= 0 && offset_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f) {
            const double s = ctx.paramReal(scale_, f, 0.0);
            const double o = ctx.paramReal(offset_, f, 0.0);
            out[f] = static_cast<float>((in ? in[f] : 0.0) * s + o);
        }
    }
private:
    int in_ = -1, out_ = -1, scale_ = -1, offset_ = -1;
};

class OffsetRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        offset_ = paramIndexById(n, "offset");
        return out_ >= 0 && offset_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f)
            out[f] = static_cast<float>((in ? in[f] : 0.0) + ctx.paramReal(offset_, f, 0.0));
    }
private:
    int in_ = -1, out_ = -1, offset_ = -1;
};

class ClampRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        min_ = paramIndexById(n, "min");
        max_ = paramIndexById(n, "max");
        return out_ >= 0 && min_ >= 0 && max_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f) {
            double lo = ctx.paramReal(min_, f, 0.0), hi = ctx.paramReal(max_, f, 0.0);
            if (lo > hi) std::swap(lo, hi);
            out[f] = static_cast<float>(std::clamp(in ? static_cast<double>(in[f]) : 0.0, lo, hi));
        }
    }
private:
    int in_ = -1, out_ = -1, min_ = -1, max_ = -1;
};

class BinaryModRuntime final : public NodeRuntime {
public:
    explicit BinaryModRuntime(bool multiply) : multiply_(multiply) {}
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        a_ = portIndexById(n, true, "a");
        b_ = portIndexById(n, true, "b");
        out_ = portIndexById(n, false, "out");
        return a_ >= 0 && b_ >= 0 && out_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* a = ctx.floatInput(a_);
        const float* b = ctx.floatInput(b_);
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f) {
            const double x = a ? a[f] : 0.0, y = b ? b[f] : 0.0;
            out[f] = static_cast<float>(multiply_ ? x * y : x + y);
        }
    }
private:
    bool multiply_;
    int a_ = -1, b_ = -1, out_ = -1;
};

class ModMixerRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        for (int i = 1; i <= 4; ++i) {
            int p = portIndexById(n, true, "in" + std::to_string(i));
            int g = paramIndexById(n, "gain" + std::to_string(i));
            if (p < 0 || g < 0) return false;
            inputs_.push_back(p);
            gains_.push_back(g);
        }
        out_ = portIndexById(n, false, "out");
        return out_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* src[4] = {ctx.floatInput(inputs_[0]), ctx.floatInput(inputs_[1]),
                               ctx.floatInput(inputs_[2]), ctx.floatInput(inputs_[3])};
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f) {
            double sum = 0.0;
            for (int k = 0; k < 4; ++k) {
                if (!src[k]) continue;
                sum += static_cast<double>(src[k][f]) * ctx.paramReal(gains_[k], f, 0.0);
            }
            out[f] = static_cast<float>(sum);
        }
    }
private:
    std::vector<int> inputs_, gains_;
    int out_ = -1;
};

class EnvelopeFollowerRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        attack_ = paramIndexById(n, "attackMs");
        release_ = paramIndexById(n, "releaseMs");
        gain_ = paramIndexById(n, "gain");
        sr_ = static_cast<double>(init.sampleRate > 0 ? init.sampleRate : 48000);
        if (in_ < 0 || out_ < 0 || attack_ < 0 || release_ < 0 || gain_ < 0) return false;
        env_ = 0.0;
        return true;
    }
    void reset() override { env_ = 0.0; }
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f) {
            const double att = std::max(0.01, ctx.paramReal(attack_, f, 0.0));
            const double rel = std::max(0.01, ctx.paramReal(release_, f, 0.0));
            const double gain = ctx.paramReal(gain_, f, 0.0);
            const double l = in ? in[static_cast<size_t>(f) * 2u] : 0.0;
            const double r = in ? in[static_cast<size_t>(f) * 2u + 1] : 0.0;
            const double level = std::max(std::fabs(l), std::fabs(r));
            const double tau = level > env_ ? att : rel;
            const double coeff = std::exp(-1.0 / std::max(1.0, tau * 0.001 * sr_));
            env_ = coeff * env_ + (1.0 - coeff) * level;
            out[f] = static_cast<float>(std::clamp(env_ * gain, 0.0, 1.0));
        }
    }
private:
    int in_ = -1, out_ = -1, attack_ = -1, release_ = -1, gain_ = -1;
    double sr_ = 48000.0, env_ = 0.0;
};

// ============================================================================
// Saturacion adicional / Medidores / Plugins
// ============================================================================
class ClipRuntime final : public NodeRuntime {
public:
    explicit ClipRuntime(bool hard) : hard_(hard) {}
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        ceiling_ = paramIndexById(n, "ceilingDb");
        drive_ = paramIndexById(n, "driveDb");
        mix_ = paramIndexById(n, "mix");
        bypass_ = n.bypass;
        return in_ >= 0 && out_ >= 0 && ceiling_ >= 0 && (drive_ >= 0 || hard_) && (mix_ >= 0 || hard_);
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f) {
            const double ceil = daw::dsp::dbToLinear(ctx.paramReal(ceiling_, f, 0.0));
            const double drive = drive_ >= 0 ? daw::dsp::dbToLinear(ctx.paramReal(drive_, f, 0.0)) : 1.0;
            const double mix = mix_ >= 0 ? std::clamp(ctx.paramReal(mix_, f, 0.0), 0.0, 1.0) : 1.0;
            for (int c = 0; c < 2; ++c) {
                const size_t idx = static_cast<size_t>(f) * 2u + static_cast<size_t>(c);
                const double dry = in ? in[idx] : 0.0;
                double y;
                if (hard_) y = std::clamp(dry, -ceil, ceil);
                else y = ceil * std::tanh((dry * drive) / std::max(1e-9, ceil));
                out[idx] = static_cast<float>(bypass_ ? dry : dry * (1.0 - mix) + y * mix);
            }
        }
    }
private:
    bool hard_;
    int in_ = -1, out_ = -1, ceiling_ = -1, drive_ = -1, mix_ = -1;
    bool bypass_ = false;
};

class MeterRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        return in_ >= 0 && out_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        sanitizeCopy(in, out, static_cast<size_t>(ctx.frames) * 2u, ctx);
    }
private:
    int in_ = -1, out_ = -1;
};

// Bridge runtime for VST3/CLAP; hosts are registered by dawlib.
class PluginRuntimeV2 final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string& error) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        if (in_ < 0 || out_ < 0) { error = "fx.plugin sin puertos in/out"; return false; }
        bypass_ = n.bypass;
        auto factory = fxPluginBridgeFactory();
        if (!factory) { error = "host VST3/CLAP no registrado en dawgraph (enlazar dawlib)"; return false; }
        bridge_ = factory(n.state, init.sampleRate, init.maxBlockFrames, error);
        if (!bridge_) return false;
        for (int i = 1; i <= 8; ++i) {
            std::string id = "param" + std::to_string(i);
            int pi = paramIndexById(n, id);
            if (pi < 0) continue;
            paramIndices_.push_back(pi);
            slots_.push_back(i - 1);
            lastValues_.push_back(n.params[static_cast<size_t>(pi)].initialReal);
            bridge_->setParam(i - 1, n.params[static_cast<size_t>(pi)].initialReal);
        }
        return true;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        sanitizeCopy(in, out, static_cast<size_t>(ctx.frames) * 2u, ctx);
        if (bypass_ || !bridge_) return;
        for (size_t k = 0; k < paramIndices_.size(); ++k) {
            const double v = ctx.paramReal(paramIndices_[k], 0, 0.0);
            if (!near(v, lastValues_[k])) {
                bridge_->setParam(slots_[k], v);
                lastValues_[k] = v;
            }
        }
        if (ctx.frames > 4096) return;
        float tmp[4096 * 2];
        std::string err;
        if (bridge_->process(out, tmp, ctx.frames, err)) {
            std::copy(tmp, tmp + static_cast<size_t>(ctx.frames) * 2u, out);
            lastError_.clear();
        } else {
            lastError_ = err;
            ctx.countNonFinite();
        }
    }
private:
    std::unique_ptr<FxPluginBridge> bridge_;
    std::vector<int> paramIndices_, slots_;
    std::vector<double> lastValues_;
    int in_ = -1, out_ = -1;
    bool bypass_ = false;
    std::string lastError_;
};

// ============================================================================
// Descriptores
// ============================================================================
struct ParamSeed {
    const char* id;
    const char* name;
    const char* unit;
    double mn, mx, def;
    ParamScale scale;
    bool structural;
    const char* description;
};

std::vector<ParamDescriptor> effectParams(const std::string& dspKind, int* modIndex = nullptr) {
    auto F = [&](const char* id, const char* name, const char* unit, double mn, double mx, double def,
                 bool auto_ = true, bool mod = false, double depth = 0.0, double smooth = 0.0,
                 ParamScale scale = ParamScale::Linear, bool structural = false, const char* desc = "") {
        return fp(id, name, unit, mn, mx, def, auto_, mod, depth, smooth, scale, structural, desc);
    };
    auto I = [&](const char* id, const char* name, const char* unit, int64_t mn, int64_t mx, int64_t def,
                 bool auto_ = false, bool structural = true, const char* desc = "") {
        return ip(id, name, unit, mn, mx, def, auto_, structural, desc);
    };
    std::vector<ParamDescriptor> out;
    auto add = [&](ParamDescriptor p) { out.push_back(std::move(p)); };
    if (dspKind == "eq") {
        add(F("hpFreq", "High-pass", "Hz", 0, 1000, 0, true, false, 0, 0, ParamScale::Linear, false, "Filtro paso alto de 12 dB/oct; 0 lo desactiva."));
        add(F("lpFreq", "Low-pass", "Hz", 0, 20000, 0, true, false, 0, 0, ParamScale::Logarithmic, false, "Filtro paso bajo de 12 dB/oct; 0 lo desactiva."));
        for (int b = 1; b <= 4; ++b) {
            std::string n = std::to_string(b);
            add(F(("f" + n).c_str(), ("Band " + n + " Freq").c_str(), "Hz", 20, 20000,
                  b == 1 ? 100 : (b == 2 ? 1000 : (b == 3 ? 4000 : 12000)), true, b == 1, b == 1 ? 1500.0 : 0.0,
                  0, ParamScale::Logarithmic, false, "Frecuencia central de la banda EQ."));
            add(F(("g" + n).c_str(), ("Band " + n + " Gain").c_str(), "dB", -15, 15, 0, true, b == 1, b == 1 ? 6.0 : 0.0,
                  5, ParamScale::Linear, false, "Ganancia/corte de la banda EQ en dB."));
            add(F(("q" + n).c_str(), ("Band " + n + " Q").c_str(), "", 0.1, 10, 1, true, false, 0, 0,
                  ParamScale::Logarithmic, false, "Ancho de banda (Q) de la banda EQ."));
        }
        if (modIndex) *modIndex = 1; // g1
    } else if (dspKind == "compressor") {
        add(F("thresholdDb", "Threshold", "dB", -60, 0, -18, true, true, 12.0, 5.0, ParamScale::Linear, false, "Nivel a partir del cual se comprime."));
        add(F("ratio", "Ratio", "ratio", 1, 20, 4, true, false, 0, 5, ParamScale::Linear, false, "Relaci��n de compresi��n (4 = 4:1)."));
        add(F("attackMs", "Attack", "ms", 0.01, 100, 10, true, false, 0, 0, ParamScale::Logarithmic, false, "Tiempo de ataque del detector."));
        add(F("releaseMs", "Release", "ms", 10, 1000, 100, true, false, 0, 0, ParamScale::Logarithmic, false, "Tiempo de liberaci��n."));
        add(F("kneeDb", "Knee", "dB", 0, 40, 6, true, false, 0, 0, ParamScale::Linear, false, "Anchura del codo soft-knee."));
        add(F("makeupDb", "Makeup", "dB", 0, 24, 0, true, false, 0, 5, ParamScale::Linear, false, "Ganancia de compensaci��n tras comprimir."));
        add(F("lookaheadMs", "Lookahead", "ms", 0, 50, 0, false, false, 0, 0, ParamScale::Linear, true, "Retardo de procesamiento para detectar picos antes; requiere republicar y genera PDC."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "delay") {
        add(F("delayMs", "Delay", "ms", 0.1, 2000, 250, true, true, 50.0, 10, ParamScale::Logarithmic, false, "Tiempo del eco; v��a seca sin retardo."));
        add(F("feedback", "Feedback", "normalized", 0, 0.9, 0.3, true, false, 0, 5, ParamScale::Linear, false, "Cantidad de repetici��n del eco."));
        add(F("mix", "Mix", "normalized", 0, 1, 0.3, true, false, 0, 5, ParamScale::Linear, false, "Mezcla seco/mojado del delay."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "limiter") {
        add(F("thresholdDb", "Threshold", "dB", -60, 0, -6, true, true, 12.0, 5, ParamScale::Linear, false, "Umbral de limitaci��n."));
        add(F("ceilingDb", "Ceiling", "dB", -12, 0, -0.3, true, false, 0, 5, ParamScale::Linear, false, "Techo m��ximo de salida."));
        add(F("releaseMs", "Release", "ms", 1, 1000, 100, true, false, 0, 0, ParamScale::Logarithmic, false, "Liberaci��n de ganancia."));
        add(F("makeupDb", "Makeup", "dB", -24, 24, 0, true, false, 0, 5, ParamScale::Linear, false, "Ganancia posterior al limitador."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "gate") {
        add(F("thresholdDb", "Threshold", "dB", -80, 0, -40, true, true, 24.0, 5, ParamScale::Linear, false, "Umbral de apertura de puerta."));
        add(F("attackMs", "Attack", "ms", 0.1, 200, 1, true, false, 0, 0, ParamScale::Logarithmic, false, "Apertura de la puerta."));
        add(F("holdMs", "Hold", "ms", 0, 1000, 50, true, false, 0, 0, ParamScale::Linear, false, "Mantiene abierta la puerta tras caer el nivel."));
        add(F("releaseMs", "Release", "ms", 1, 2000, 200, true, false, 0, 0, ParamScale::Logarithmic, false, "Cierre de la puerta."));
        add(F("rangeDb", "Range", "dB", 0, 80, 60, true, false, 0, 0, ParamScale::Linear, false, "Atenuaci��n m��xima cuando est�� cerrada."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "chorus") {
        add(F("rateHz", "Rate", "Hz", 0.01, 10, 0.8, true, true, 1.0, 5, ParamScale::Logarithmic, false, "Velocidad del LFO de coro."));
        add(F("depthMs", "Depth", "ms", 0, 25, 7, true, false, 0, 0, ParamScale::Linear, false, "Profundidad de modulaci��n del retardo."));
        add(F("mix", "Mix", "normalized", 0, 1, 0.5, true, false, 0, 5, ParamScale::Linear, false, "Mezcla seco/mojado."));
        add(F("feedback", "Feedback", "normalized", 0, 0.7, 0.3, true, false, 0, 0, ParamScale::Linear, false, "Realimentaci��n del coro."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "flanger") {
        add(F("rateHz", "Rate", "Hz", 0.01, 5, 0.3, true, true, 0.5, 5, ParamScale::Logarithmic, false, "Velocidad del LFO del flanger."));
        add(F("depthMs", "Depth", "ms", 0, 10, 2, true, false, 0, 0, ParamScale::Linear, false, "Profundidad del retardo modulado."));
        add(F("feedback", "Feedback", "normalized", 0, 0.9, 0.5, true, false, 0, 0, ParamScale::Linear, false, "Realimentaci��n resonante."));
        add(F("mix", "Mix", "normalized", 0, 1, 0.5, true, false, 0, 5, ParamScale::Linear, false, "Mezcla seco/mojado."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "phaser") {
        add(F("rateHz", "Rate", "Hz", 0.01, 5, 0.3, true, true, 0.5, 5, ParamScale::Logarithmic, false, "Velocidad del LFO del phaser."));
        add(F("depth", "Depth", "normalized", 0, 1, 0.7, true, false, 0, 5, ParamScale::Linear, false, "Recorrido de frecuencia de los all-pass."));
        add(I("stages", "Stages", "stages", 2, 12, 4, false, true, "N��mero de etapas all-pass; estructural."));
        add(F("feedback", "Feedback", "normalized", 0, 0.8, 0.3, true, false, 0, 0, ParamScale::Linear, false, "Realimentaci��n del phaser."));
        add(F("mix", "Mix", "normalized", 0, 1, 0.5, true, false, 0, 5, ParamScale::Linear, false, "Mezcla seco/mojado."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "reverb") {
        add(F("size", "Size", "normalized", 0, 1, 0.6, false, false, 0, 0, ParamScale::Linear, true, "Tama��o de la sala (longitud de combs); estructural."));
        add(F("damping", "Damping", "normalized", 0, 1, 0.5, true, false, 0, 5, ParamScale::Linear, false, "Absorci��n de agudos en la cola."));
        add(F("predelayMs", "Pre-delay", "ms", 0, 200, 0, false, false, 0, 0, ParamScale::Linear, true, "Retardo previo a la reverberaci��n; latencia declarada."));
        add(F("wet", "Wet", "normalized", 0, 1, 0.35, true, true, 0.5, 5, ParamScale::Linear, false, "Cantidad de se��al reverberada."));
        add(F("width", "Width", "normalized", 0, 1, 1.0, true, false, 0, 5, ParamScale::Linear, false, "Amplitud est��reo de la cola."));
        if (modIndex) *modIndex = 3;
    } else if (dspKind == "saturation") {
        add(F("driveDb", "Drive", "dB", 0, 36, 6, true, true, 12.0, 5, ParamScale::Linear, false, "Cantidad de saturaci��n."));
        add(F("mode", "Mode", "enum", 0, 2, 0, true, false, 0, 0, ParamScale::Linear, false, "0=tape (tanh 0.85), 1=clip suave, 2=asim��trico."));
        add(F("mix", "Mix", "normalized", 0, 1, 1, true, false, 0, 5, ParamScale::Linear, false, "Mezcla seco/saturado."));
        add(F("outputDb", "Output", "dB", -24, 24, 0, true, false, 0, 5, ParamScale::Linear, false, "Compensaci��n de salida."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "distortion") {
        add(F("driveDb", "Drive", "dB", 0, 48, 12, true, true, 18.0, 5, ParamScale::Linear, false, "Cantidad de distorsi��n."));
        add(F("toneHz", "Tone", "Hz", 100, 18000, 6000, true, false, 0, 0, ParamScale::Logarithmic, false, "Filtro paso bajo posterior."));
        add(F("mix", "Mix", "normalized", 0, 1, 1, true, false, 0, 5, ParamScale::Linear, false, "Mezcla seco/distorsionado."));
        add(F("outputDb", "Output", "dB", -24, 24, 0, true, false, 0, 5, ParamScale::Linear, false, "Compensaci��n de salida."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "clipper") {
        add(F("thresholdDb", "Threshold", "dB", -24, 0, -6, true, true, 12.0, 5, ParamScale::Linear, false, "Nivel donde empieza el clipping suave."));
        add(F("ceilingDb", "Ceiling", "dB", -12, 0, -0.3, true, false, 0, 5, ParamScale::Linear, false, "Techo m��ximo."));
        add(F("kneeDb", "Knee", "dB", 0, 24, 6, true, false, 0, 5, ParamScale::Linear, false, "Suavidad de la curva."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "stereo-imager") {
        add(F("width", "Width", "normalized", -1, 2, 1, true, true, 1.0, 5, ParamScale::Linear, false, "Amplitud Mid/Side; 0 mono, 1 original, negativo invierte side."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "transient-shaper") {
        add(F("attack", "Attack", "percent", -50, 50, 0, true, true, 50.0, 5, ParamScale::Linear, false, "Realce/atenuaci��n de transitorios."));
        add(F("sustain", "Sustain", "percent", -50, 50, 0, true, false, 0, 5, ParamScale::Linear, false, "Realce/atenuaci��n de sostenimiento."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "multiband-compressor") {
        add(F("freq1Hz", "Low/Mid Crossover", "Hz", 20, 5000, 200, true, false, 0, 0, ParamScale::Logarithmic, false, "Cruce de graves a medios."));
        add(F("freq2Hz", "Mid/High Crossover", "Hz", 500, 15000, 4000, true, false, 0, 0, ParamScale::Logarithmic, false, "Cruce de medios a agudos."));
        add(F("thresholdDb", "Threshold", "dB", -60, 0, -18, true, true, 12.0, 5, ParamScale::Linear, false, "Umbral com��n por banda."));
        add(F("ratio", "Ratio", "ratio", 1, 20, 3, true, false, 0, 5, ParamScale::Linear, false, "Relaci��n por banda."));
        add(F("attackMs", "Attack", "ms", 0.01, 100, 10, true, false, 0, 0, ParamScale::Logarithmic, false, "Ataque de los detectores."));
        add(F("releaseMs", "Release", "ms", 10, 1000, 120, true, false, 0, 0, ParamScale::Logarithmic, false, "Liberaci��n de los detectores."));
        add(F("gainLowDb", "Low Gain", "dB", -24, 24, 0, true, false, 0, 5, ParamScale::Linear, false, "Ganancia de banda baja."));
        add(F("gainMidDb", "Mid Gain", "dB", -24, 24, 0, true, false, 0, 5, ParamScale::Linear, false, "Ganancia de banda media."));
        add(F("gainHighDb", "High Gain", "dB", -24, 24, 0, true, false, 0, 5, ParamScale::Linear, false, "Ganancia de banda alta."));
        add(F("makeupDb", "Makeup", "dB", 0, 24, 0, true, false, 0, 5, ParamScale::Linear, false, "Ganancia de compensaci��n."));
        if (modIndex) *modIndex = 2;
    } else if (dspKind == "dynamic-eq") {
        add(F("freqHz", "Frequency", "Hz", 20, 18000, 3000, true, false, 0, 0, ParamScale::Logarithmic, false, "Frecuencia de la banda din��mica."));
        add(F("maxGainDb", "Max Gain", "dB", -15, 15, 6, true, true, 8.0, 5, ParamScale::Linear, false, "Ganancia m��xima aplicada."));
        add(F("q", "Q", "", 0.1, 10, 1, true, false, 0, 0, ParamScale::Logarithmic, false, "Ancho de banda."));
        add(F("thresholdDb", "Threshold", "dB", -60, 0, -30, true, false, 0, 0, ParamScale::Linear, false, "Umbral del detector."));
        add(F("rangeDb", "Range", "dB", 1, 40, 12, true, false, 0, 0, ParamScale::Linear, false, "Rango del detector en dB."));
        if (modIndex) *modIndex = 1;
    } else if (dspKind == "de-esser") {
        add(F("freqHz", "Frequency", "Hz", 1000, 12000, 6000, true, false, 0, 0, ParamScale::Logarithmic, false, "Banda sibilante detectada."));
        add(F("thresholdDb", "Threshold", "dB", -60, 0, -24, true, true, 12.0, 5, ParamScale::Linear, false, "Umbral de sibilancia."));
        add(F("ratio", "Ratio", "ratio", 1, 20, 4, true, false, 0, 5, ParamScale::Linear, false, "Relaci��n de reducci��n."));
        add(F("attackMs", "Attack", "ms", 0.01, 50, 1, true, false, 0, 0, ParamScale::Logarithmic, false, "Ataque."));
        add(F("releaseMs", "Release", "ms", 10, 1000, 100, true, false, 0, 0, ParamScale::Logarithmic, false, "Liberaci��n."));
        if (modIndex) *modIndex = 1;
    } else if (dspKind == "tape") {
        add(F("wowDepthMs", "Wow", "ms", 0, 5, 1.5, true, true, 2.0, 5, ParamScale::Linear, false, "Profundidad de wow (0.5 Hz)."));
        add(F("flutterDepthMs", "Flutter", "ms", 0, 1, 0.3, true, false, 0, 5, ParamScale::Linear, false, "Profundidad de flutter (6 Hz)."));
        add(F("driveDb", "Drive", "dB", 0, 24, 4, true, false, 0, 5, ParamScale::Linear, false, "Saturaci��n de cinta."));
        add(F("toneHz", "Tone", "Hz", 1000, 18000, 12000, true, false, 0, 0, ParamScale::Logarithmic, false, "Paso bajo del cabeceo."));
        add(F("mix", "Mix", "normalized", 0, 1, 1, true, false, 0, 5, ParamScale::Linear, false, "Mezcla seco/cinta."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "stereo-delay") {
        add(F("delayLeftMs", "Left Delay", "ms", 1, 2000, 250, true, true, 50.0, 10, ParamScale::Logarithmic, false, "Tiempo del eco izquierdo."));
        add(F("delayRightMs", "Right Delay", "ms", 1, 2000, 375, true, false, 0, 10, ParamScale::Logarithmic, false, "Tiempo del eco derecho."));
        add(F("feedback", "Feedback", "normalized", 0, 0.9, 0.3, true, false, 0, 5, ParamScale::Linear, false, "Repeticiones en el mismo canal."));
        add(F("crossFeedback", "Cross Feedback", "normalized", 0, 0.9, 0.0, true, false, 0, 5, ParamScale::Linear, false, "Realimentaci��n cruzada L/R."));
        add(F("mix", "Mix", "normalized", 0, 1, 0.3, true, false, 0, 5, ParamScale::Linear, false, "Mezcla seco/mojado."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "expander") {
        add(F("thresholdDb", "Threshold", "dB", -80, 0, -40, true, true, 24.0, 5, ParamScale::Linear, false, "Umbral por debajo del cual se expande."));
        add(F("ratio", "Ratio", "ratio", 1, 20, 2, true, false, 0, 5, ParamScale::Linear, false, "Relaci��n de expansi��n."));
        add(F("attackMs", "Attack", "ms", 0.1, 100, 1, true, false, 0, 0, ParamScale::Logarithmic, false, "Ataque."));
        add(F("releaseMs", "Release", "ms", 10, 1000, 150, true, false, 0, 0, ParamScale::Logarithmic, false, "Liberaci��n."));
        add(F("rangeDb", "Range", "dB", 0, 80, 40, true, false, 0, 0, ParamScale::Linear, false, "Atenuaci��n m��xima."));
        if (modIndex) *modIndex = 0;
    } else if (dspKind == "lowpass" || dspKind == "highpass" || dspKind == "bandpass" || dspKind == "notch" ||
               dspKind == "low_shelf" || dspKind == "high_shelf" || dspKind == "bell") {
        add(F("cutoffHz", "Cutoff", "Hz", 20, 20000, 1000, true, true, 4000.0, 5, ParamScale::Logarithmic, false, "Frecuencia de corte/centro del filtro."));
        add(F("q", "Resonance/Q", "", 0.1, 20, 0.70710678, true, false, 0, 0, ParamScale::Logarithmic, false, "Resonancia o ancho de banda."));
        if (dspKind == "low_shelf" || dspKind == "high_shelf" || dspKind == "bell")
            add(F("gainDb", "Gain", "dB", -24, 24, 0, true, false, 0, 5, ParamScale::Linear, false, "Ganancia de la banda/shelf."));
        else
            add(F("gainDb", "Gain (unused)", "dB", -24, 24, 0, false, false, 0, 0, ParamScale::Linear, false, "Reservado para compatibilidad de descriptor con shelves."));
        if (modIndex) *modIndex = 0;
    }
    return out;
}

std::string effectDisplayName(const std::string& dspKind) {
    static const std::map<std::string, std::pair<std::string, std::string>> names = {
        {"eq", {"Parametric EQ", "EQ"}}, {"compressor", {"Compressor", "Dynamics"}},
        {"delay", {"Delay", "Time"}}, {"limiter", {"Limiter", "Dynamics"}},
        {"gate", {"Gate", "Dynamics"}}, {"chorus", {"Chorus", "Modulation"}},
        {"flanger", {"Flanger", "Modulation"}}, {"phaser", {"Phaser", "Modulation"}},
        {"reverb", {"Reverb", "Time"}}, {"saturation", {"Saturation", "Distortion"}},
        {"distortion", {"Distortion", "Distortion"}}, {"clipper", {"Clipper", "Distortion"}},
        {"stereo-imager", {"Stereo Imager", "Routing"}}, {"transient-shaper", {"Transient Shaper", "Dynamics"}},
        {"multiband-compressor", {"Multiband Compressor", "Dynamics"}},
        {"dynamic-eq", {"Dynamic EQ", "EQ"}}, {"de-esser", {"De-Esser", "Dynamics"}},
        {"tape", {"Tape", "Distortion"}}, {"stereo-delay", {"Stereo Delay", "Time"}},
        {"expander", {"Expander", "Dynamics"}}, {"lowpass", {"Low-pass Filter", "Filter"}},
        {"highpass", {"High-pass Filter", "Filter"}}, {"bandpass", {"Band-pass Filter", "Filter"}},
        {"notch", {"Notch Filter", "Filter"}}, {"low_shelf", {"Low Shelf", "Filter"}},
        {"high_shelf", {"High Shelf", "Filter"}}, {"bell", {"Bell / Peak EQ", "Filter"}},
    };
    auto it = names.find(dspKind);
    return it == names.end() ? dspKind : it->second.first;
}
std::string effectCategory(const std::string& dspKind) {
    static const std::map<std::string, std::string> cats = {
        {"eq", "EQ"}, {"compressor", "Dynamics"}, {"delay", "Time"}, {"limiter", "Dynamics"},
        {"gate", "Dynamics"}, {"chorus", "Modulation"}, {"flanger", "Modulation"}, {"phaser", "Modulation"},
        {"reverb", "Time"}, {"saturation", "Distortion"}, {"distortion", "Distortion"}, {"clipper", "Distortion"},
        {"stereo-imager", "Routing"}, {"transient-shaper", "Dynamics"}, {"multiband-compressor", "Dynamics"},
        {"dynamic-eq", "EQ"}, {"de-esser", "Dynamics"}, {"tape", "Distortion"}, {"stereo-delay", "Time"},
        {"expander", "Dynamics"}, {"lowpass", "Filter"}, {"highpass", "Filter"}, {"bandpass", "Filter"},
        {"notch", "Filter"}, {"low_shelf", "Filter"}, {"high_shelf", "Filter"}, {"bell", "Filter"},
    };
    auto it = cats.find(dspKind);
    return it == cats.end() ? "FX" : it->second;
}

void registerEffectDescriptor(NodeRegistry& registry, const std::string& typeId, const std::string& dspKind) {
    int modIndex = -1;
    auto params = effectParams(dspKind, &modIndex);
    NodeDescriptor d = baseDesc(typeId, effectDisplayName(dspKind), effectCategory(dspKind),
                                "Procesador FX Grid que ejecuta el algoritmo compartido dawdsp '" + dspKind +
                                "' (mismo DSP que el efecto tradicional legacy).");
    d.parameters = std::move(params);
    d.supportsBypass = true;
    d.bypassBehavior = "pass_through_primary_input_to_output";
    d.capabilities = {"audio", "effects", "realtime", "offline", "automation", "modulation", "bypass", "fxgrid"};
    if (dspKind == "compressor") {
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   audioPort("sidechain", "Sidechain In", PortDirection::Input, SignalType::AudioStereo, 2, false, "sidechain"),
                   modPort("mod", "Threshold Mod", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
        d.latencyMode = "param_latency_samples";
        d.latencyParamId = "lookaheadMs";
        d.latencyParamIsMilliseconds = true;
        d.capabilities.push_back("pdc");
        d.capabilities.push_back("sidechain");
        d.restrictions = {"sidechain: solo audio estereo; se aplica antes del procesado del bloque",
                          "lookaheadMs es estructural: requiere republicar y afecta a PDC"};
    } else if (dspKind == "reverb") {
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   modPort("mod", "Wet Mod", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
        d.latencyMode = "param_latency_samples";
        d.latencyParamId = "predelayMs";
        d.latencyParamIsMilliseconds = true;
        d.capabilities.push_back("pdc");
        d.restrictions = {"size y predelayMs son estructurales", "predelayMs se declara como latencia compensable"};
    } else if (dspKind == "tape") {
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   modPort("mod", "Wow Mod", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
        d.latencyMode = "fixed_zero";
        d.fixedLatencyMs = 5.0;
        d.capabilities.push_back("pdc");
    } else if (dspKind == "phaser") {
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   modPort("mod", "Rate Mod", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
        d.restrictions = {"stages es estructural; cambiarlo requiere republicar"};
    } else {
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   modPort("mod", "Primary Param Mod", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
    }
    if (dspKind == "compressor" || dspKind == "multiband-compressor" || dspKind == "limiter" ||
        dspKind == "de-esser" || dspKind == "gate" || dspKind == "expander")
        d.capabilities.push_back("gain_reduction_telemetry");
    registry.registerDescriptor(d, true);
}

} // namespace

// Exposicion del puente de plugins (implementado en dawlib/audio/FxPluginBridge.cpp).
void setFxPluginBridgeFactory(FxPluginBridgeFactory factory) { g_pluginFactory = factory; }
FxPluginBridgeFactory fxPluginBridgeFactory() { return g_pluginFactory; }

bool isFxAudioOutputType(const std::string& typeId) { return typeId == "fx.audio_output"; }

void registerFxNodeDescriptors(NodeRegistry& registry) {
    // ---- I/O ----
    {
        NodeDescriptor d = baseDesc("fx.audio_input", "Audio Input", "I/O",
                                    "Entrada principal estereo del dispositivo FX Grid (audio de la cadena de efectos).");
        d.capabilities = {"audio", "source", "realtime", "offline", "fxgrid"};
        d.ports = {audioPort("out", "Audio Out", PortDirection::Output)};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.sidechain_input", "Sidechain Input", "I/O",
                                    "Entrada sidechain estereo externa del dispositivo FX Grid; silencio si no hay fuente sidechain enrutada.");
        d.capabilities = {"audio", "source", "realtime", "offline", "sidechain", "fxgrid"};
        d.ports = {audioPort("out", "Sidechain Out", PortDirection::Output)};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.audio_output", "Audio Output", "I/O",
                                    "Salida estereo del grafo FX Grid; varias instancias se suman en la salida del dispositivo.");
        d.capabilities = {"audio", "sink", "realtime", "offline", "fxgrid"};
        d.ports = {audioPort("in", "Audio In", PortDirection::Input, SignalType::AudioStereo, 2, false)};
        registry.registerDescriptor(d, true);
    }
    // ---- Estructura / mezcla ----
    {
        NodeDescriptor d = baseDesc("fx.gain", "Gain", "Routing",
                                    "Ganancia en dB con modulacion; suavizado 5 ms. Bypass deja pasar la entrada.");
        d.supportsBypass = true; d.bypassBehavior = "pass_through_primary_input_to_output";
        d.capabilities = {"audio", "realtime", "offline", "automation", "modulation", "bypass", "fxgrid"};
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   modPort("mod", "Gain Mod", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
        d.parameters = {fp("gainDb", "Gain", "dB", -60, 24, 0, true, true, 12.0, 5.0, ParamScale::Linear, false, "Ganancia aplicada a la se��al en dB.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.pan", "Pan", "Routing",
                                    "Panorama estereo de potencia constante (-1 izquierda, 0 centro -3.01 dB, +1 derecha) con modulacion.");
        d.supportsBypass = true; d.bypassBehavior = "pass_through_primary_input_to_output";
        d.capabilities = {"audio", "realtime", "offline", "automation", "modulation", "bypass", "fxgrid"};
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   modPort("mod", "Pan Mod", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
        d.parameters = {fp("pan", "Pan", "normalized", -1, 1, 0, true, true, 1.0, 5.0, ParamScale::Linear, false, "Posicion estereo de potencia constante.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.stereo_width", "Stereo Width", "Routing",
                                    "Control de amplitud Mid/Side (-1 invierte side, 0 mono, 1 identico, 2 doble side).");
        d.supportsBypass = true; d.bypassBehavior = "pass_through_primary_input_to_output";
        d.capabilities = {"audio", "realtime", "offline", "automation", "modulation", "bypass", "fxgrid"};
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   modPort("mod", "Width Mod", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
        d.parameters = {fp("width", "Width", "normalized", -1, 2, 1, true, true, 1.0, 5.0, ParamScale::Linear, false, "Factor de la componente Side respecto a Mid.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.balance", "Balance", "Routing",
                                    "Balance estereo: atenua un canal manteniendo el otro a unidad (-1 solo izquierda, +1 solo derecha).");
        d.supportsBypass = true; d.bypassBehavior = "pass_through_primary_input_to_output";
        d.capabilities = {"audio", "realtime", "offline", "automation", "modulation", "bypass", "fxgrid"};
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   modPort("mod", "Balance Mod", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
        d.parameters = {fp("balance", "Balance", "normalized", -1, 1, 0, true, true, 1.0, 5.0, ParamScale::Linear, false, "Atenuacion relativa L/R.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.phase_invert", "Phase Invert", "Routing",
                                    "Invierte la polaridad de L y/o R de forma independiente.");
        d.supportsBypass = true; d.bypassBehavior = "pass_through_primary_input_to_output";
        d.capabilities = {"audio", "realtime", "offline", "automation", "bypass", "fxgrid"};
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
        d.parameters = {bp("invertL", "Invert L", false, "Invierte el signo del canal izquierdo."),
                        bp("invertR", "Invert R", false, "Invierte el signo del canal derecho.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.mono", "Mono", "Routing",
                                    "Suma estereo a mono: 0.5*(L+R), salida AudioMono. Usar adapters para volver a estereo.");
        d.capabilities = {"audio", "realtime", "offline", "fxgrid"};
        d.ports = {audioPort("in", "Audio In Stereo", PortDirection::Input),
                   audioPort("out", "Audio Out Mono", PortDirection::Output, SignalType::AudioMono, 1)};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.channel_split", "Channel Split", "Routing",
                                    "Separa un estereo en dos salidas mono independientes (left, right).");
        d.capabilities = {"audio", "realtime", "offline", "fxgrid"};
        d.ports = {audioPort("in", "Audio In Stereo", PortDirection::Input),
                   audioPort("left", "Left Mono", PortDirection::Output, SignalType::AudioMono, 1),
                   audioPort("right", "Right Mono", PortDirection::Output, SignalType::AudioMono, 1)};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.channel_merge", "Channel Merge", "Routing",
                                    "Combina dos entradas mono (left, right) en una salida estereo.");
        d.capabilities = {"audio", "realtime", "offline", "fxgrid"};
        d.ports = {audioPort("left", "Left Mono", PortDirection::Input, SignalType::AudioMono, 1),
                   audioPort("right", "Right Mono", PortDirection::Input, SignalType::AudioMono, 1),
                   audioPort("out", "Audio Out Stereo", PortDirection::Output)};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.mid_side_encoder", "Mid/Side Encoder", "Routing",
                                    "Convierte estereo (L,R) a dos se��ales mono: mid=(L+R)/2 y side=(L-R)/2.");
        d.capabilities = {"audio", "mid_side", "realtime", "offline", "fxgrid"};
        d.ports = {audioPort("in", "Audio In Stereo", PortDirection::Input),
                   audioPort("mid", "Mid Mono", PortDirection::Output, SignalType::AudioMono, 1),
                   audioPort("side", "Side Mono", PortDirection::Output, SignalType::AudioMono, 1)};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.mid_side_decoder", "Mid/Side Decoder", "Routing",
                                    "Convierte dos se��ales mono (mid, side) a estereo L=mid+side, R=mid-side.");
        d.capabilities = {"audio", "mid_side", "realtime", "offline", "fxgrid"};
        d.ports = {audioPort("mid", "Mid Mono", PortDirection::Input, SignalType::AudioMono, 1),
                   audioPort("side", "Side Mono", PortDirection::Input, SignalType::AudioMono, 1),
                   audioPort("out", "Audio Out Stereo", PortDirection::Output)};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.mid_side", "Mid/Side Processor", "Routing",
                                    "Procesador combinado Mid/Side con control de width (-1..2) y balance L/R.");
        d.supportsBypass = true; d.bypassBehavior = "pass_through_primary_input_to_output";
        d.capabilities = {"audio", "mid_side", "realtime", "offline", "automation", "modulation", "bypass", "fxgrid"};
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   modPort("mod", "Width Mod", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
        d.parameters = {fp("width", "Width", "normalized", -1, 2, 1, true, true, 1.0, 5.0, ParamScale::Linear, false, "Amplitud de la componente Side."),
                        fp("balance", "Balance", "normalized", -1, 1, 0, true, false, 0, 5.0, ParamScale::Linear, false, "Balance de la salida decodificada.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.splitter", "Splitter", "Routing",
                                    "Duplica la entrada estereo en dos salidas identicas para procesamiento en paralelo.");
        d.capabilities = {"audio", "realtime", "offline", "fxgrid"};
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   audioPort("a", "Branch A", PortDirection::Output),
                   audioPort("b", "Branch B", PortDirection::Output)};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.mixer", "Mixer", "Routing",
                                    "Suma ponderada de hasta 4 ramas estereo; cada entrada tiene su ganancia en dB.");
        d.capabilities = {"audio", "realtime", "offline", "automation", "fxgrid"};
        d.ports = {audioPort("in1", "In 1", PortDirection::Input), audioPort("in2", "In 2", PortDirection::Input),
                   audioPort("in3", "In 3", PortDirection::Input), audioPort("in4", "In 4", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
        d.parameters = {fp("gain1Db", "Gain 1", "dB", -60, 12, 0, true, false, 0, 5, ParamScale::Linear, false, "Ganancia de la rama 1."),
                        fp("gain2Db", "Gain 2", "dB", -60, 12, 0, true, false, 0, 5, ParamScale::Linear, false, "Ganancia de la rama 2."),
                        fp("gain3Db", "Gain 3", "dB", -60, 12, 0, true, false, 0, 5, ParamScale::Linear, false, "Ganancia de la rama 3."),
                        fp("gain4Db", "Gain 4", "dB", -60, 12, 0, true, false, 0, 5, ParamScale::Linear, false, "Ganancia de la rama 4.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.crossfader", "Crossfader", "Routing",
                                    "Crossfade de potencia constante entre A y B con mix 0..1 y puerto de modulacion.");
        d.supportsBypass = true; d.bypassBehavior = "pass_through_primary_input_to_output";
        d.capabilities = {"audio", "realtime", "offline", "automation", "modulation", "bypass", "fxgrid"};
        d.ports = {audioPort("a", "Input A", PortDirection::Input), audioPort("b", "Input B", PortDirection::Input),
                   modPort("mod", "Mix Mod", PortDirection::Input), audioPort("out", "Audio Out", PortDirection::Output)};
        d.parameters = {fp("mix", "Mix", "normalized", 0, 1, 0.5, true, true, 0.5, 5, ParamScale::Linear, false, "0=A, 0.5=centro (-3 dB), 1=B.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.dry_wet", "Dry/Wet", "Routing",
                                    "Mezcla lineal entre las entradas dry y wet con control mix 0..1 modulable.");
        d.supportsBypass = true; d.bypassBehavior = "pass_through_primary_input_to_output";
        d.capabilities = {"audio", "realtime", "offline", "automation", "modulation", "bypass", "fxgrid"};
        d.ports = {audioPort("dry", "Dry In", PortDirection::Input), audioPort("wet", "Wet In", PortDirection::Input),
                   modPort("mod", "Mix Mod", PortDirection::Input), audioPort("out", "Audio Out", PortDirection::Output)};
        d.parameters = {fp("mix", "Mix", "normalized", 0, 1, 0.5, true, true, 0.5, 5, ParamScale::Linear, false, "0=solo dry, 1=solo wet.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.selector", "Selector", "Routing",
                                    "Selecciona una de 4 entradas estereo mediante index (0..3), conmutable en caliente.");
        d.capabilities = {"audio", "realtime", "offline", "automation", "fxgrid"};
        d.ports = {audioPort("in1", "In 1", PortDirection::Input), audioPort("in2", "In 2", PortDirection::Input),
                   audioPort("in3", "In 3", PortDirection::Input), audioPort("in4", "In 4", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
        d.parameters = {ip("index", "Index", "index", 0, 3, 0, true, false, "Entrada seleccionada (0..3).")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.delay_compensation", "Delay Compensation", "Routing",
                                    "Retardo de audio de latencia declarada para alinear ramas manualmente; participa en PDC.");
        d.supportsBypass = true; d.bypassBehavior = "pass_through_zero_latency";
        d.capabilities = {"audio", "realtime", "offline", "latency", "pdc", "bypass", "fxgrid"};
        d.latencyMode = "param_latency_samples"; d.latencyParamId = "latencySamples";
        d.ports = {audioPort("in", "Audio In", PortDirection::Input), audioPort("out", "Audio Out", PortDirection::Output)};
        d.parameters = {ip("latencySamples", "Latency", "samples", 0, 8192, 0, false, true, "Muestras de retardo; estructural y compensable por PDC.")};
        registry.registerDescriptor(d, true);
    }
    // ---- Efectos (18 algoritmos compartidos + filtros/dinamica/tiempo extra) ----
    registerEffectDescriptor(registry, "fx.eq", "eq");
    registerEffectDescriptor(registry, "fx.compressor", "compressor");
    registerEffectDescriptor(registry, "fx.delay", "delay");
    registerEffectDescriptor(registry, "fx.limiter", "limiter");
    registerEffectDescriptor(registry, "fx.gate", "gate");
    registerEffectDescriptor(registry, "fx.chorus", "chorus");
    registerEffectDescriptor(registry, "fx.flanger", "flanger");
    registerEffectDescriptor(registry, "fx.phaser", "phaser");
    registerEffectDescriptor(registry, "fx.reverb", "reverb");
    registerEffectDescriptor(registry, "fx.saturation", "saturation");
    registerEffectDescriptor(registry, "fx.distortion", "distortion");
    registerEffectDescriptor(registry, "fx.clipper", "clipper");
    registerEffectDescriptor(registry, "fx.stereo_imager", "stereo-imager");
    registerEffectDescriptor(registry, "fx.transient_shaper", "transient-shaper");
    registerEffectDescriptor(registry, "fx.multiband_compressor", "multiband-compressor");
    registerEffectDescriptor(registry, "fx.dynamic_eq", "dynamic-eq");
    registerEffectDescriptor(registry, "fx.de_esser", "de-esser");
    registerEffectDescriptor(registry, "fx.tape", "tape");
    registerEffectDescriptor(registry, "fx.stereo_delay", "stereo-delay");
    registerEffectDescriptor(registry, "fx.expander", "expander");
    registerEffectDescriptor(registry, "fx.lowpass", "lowpass");
    registerEffectDescriptor(registry, "fx.highpass", "highpass");
    registerEffectDescriptor(registry, "fx.bandpass", "bandpass");
    registerEffectDescriptor(registry, "fx.notch", "notch");
    registerEffectDescriptor(registry, "fx.low_shelf", "low_shelf");
    registerEffectDescriptor(registry, "fx.high_shelf", "high_shelf");
    registerEffectDescriptor(registry, "fx.bell", "bell");
    // ---- Saturacion adicional ----
    {
        NodeDescriptor d = baseDesc("fx.soft_clip", "Soft Clipper", "Distortion",
                                    "Clipping suave con tanh limitado por ceilingDb y driveDb; mix controla seco/procesado.");
        d.supportsBypass = true; d.bypassBehavior = "pass_through_primary_input_to_output";
        d.capabilities = {"audio", "realtime", "offline", "automation", "modulation", "bypass", "fxgrid"};
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   modPort("mod", "Ceiling Mod", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
        d.parameters = {fp("ceilingDb", "Ceiling", "dB", -24, 0, -3, true, true, 6.0, 5, ParamScale::Linear, false, "Techo maximo de salida."),
                        fp("driveDb", "Drive", "dB", 0, 36, 6, true, false, 0, 5, ParamScale::Linear, false, "Ganancia previa al tanh."),
                        fp("mix", "Mix", "normalized", 0, 1, 1, true, false, 0, 5, ParamScale::Linear, false, "Mezcla seco/procesado.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.hard_clip", "Hard Clipper", "Distortion",
                                    "Recorte duro simetrico en ±ceilingDb; util como limitador final deterministico.");
        d.supportsBypass = true; d.bypassBehavior = "pass_through_primary_input_to_output";
        d.capabilities = {"audio", "realtime", "offline", "automation", "modulation", "bypass", "fxgrid"};
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   modPort("mod", "Ceiling Mod", PortDirection::Input),
                   audioPort("out", "Audio Out", PortDirection::Output)};
        d.parameters = {fp("ceilingDb", "Ceiling", "dB", -24, 0, -3, true, true, 6.0, 5, ParamScale::Linear, false, "Techo de recorte duro.")};
        registry.registerDescriptor(d, true);
    }
    // ---- Modulacion / control ----
    {
        NodeDescriptor d = baseDesc("fx.constant", "Constant", "Modulation",
                                    "Fuente de modulacion bipolar constante [-1,1].");
        d.capabilities = {"modulation", "source", "realtime", "offline", "automation", "fxgrid"};
        d.ports = {modPort("out", "Mod Out", PortDirection::Output, 0.0)};
        d.parameters = {fp("value", "Value", "normalized", -1, 1, 0, true, false, 0, 5, ParamScale::Linear, false, "Valor constante emitido.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.lfo", "LFO", "Modulation",
                                    "Oscilador de baja frecuencia bipolar con formas sine/triangle/square/saw, frecuencia y profundidad.");
        d.capabilities = {"modulation", "source", "realtime", "offline", "automation", "fxgrid"};
        d.ports = {modPort("out", "Mod Out", PortDirection::Output, 0.0)};
        d.parameters = {fp("rateHz", "Rate", "Hz", 0.01, 100, 1.0, true, false, 0, 5, ParamScale::Logarithmic, false, "Frecuencia del LFO."),
                        fp("depth", "Depth", "normalized", 0, 1, 1.0, true, false, 0, 10, ParamScale::Linear, false, "Amplitud de salida (1 = +/-1)."),
                        fp("phase", "Initial Phase", "cycles", 0, 1, 0, false, false, 0, 0, ParamScale::Linear, true, "Fase inicial en ciclos; estructural."),
                        ep("shape", "Shape", {{"sine", "Sine"}, {"triangle", "Triangle"}, {"square", "Square"}, {"saw", "Saw"}}, "sine", true, "Forma de onda; estructural.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.smooth", "Smoothing", "Modulation",
                                    "Suavizado exponencial de una se��al de modulacion con constante de tiempo en ms.");
        d.capabilities = {"modulation", "realtime", "offline", "automation", "fxgrid"};
        d.ports = {modPort("in", "Mod In", PortDirection::Input), modPort("out", "Mod Out", PortDirection::Output, 0.0)};
        d.parameters = {fp("timeMs", "Time", "ms", 0, 1000, 10, true, false, 0, 0, ParamScale::Linear, false, "Constante de suavizado; 0 copia directa.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.scale", "Scale", "Modulation",
                                    "Escala y desplaza una se��al de modulacion: out = in * scale + offset.");
        d.capabilities = {"modulation", "realtime", "offline", "automation", "fxgrid"};
        d.ports = {modPort("in", "Mod In", PortDirection::Input), modPort("out", "Mod Out", PortDirection::Output, 0.0)};
        d.parameters = {fp("scale", "Scale", "ratio", -4, 4, 1, true, false, 0, 5, ParamScale::Linear, false, "Ganancia de la modulacion."),
                        fp("offset", "Offset", "normalized", -2, 2, 0, true, false, 0, 5, ParamScale::Linear, false, "Desplazamiento sumado.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.offset", "Offset", "Modulation",
                                    "Suma un desplazamiento constante a una se��al de modulacion.");
        d.capabilities = {"modulation", "realtime", "offline", "automation", "fxgrid"};
        d.ports = {modPort("in", "Mod In", PortDirection::Input), modPort("out", "Mod Out", PortDirection::Output, 0.0)};
        d.parameters = {fp("offset", "Offset", "normalized", -2, 2, 0, true, false, 0, 5, ParamScale::Linear, false, "Valor sumado a la entrada.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.clamp", "Clamp", "Modulation",
                                    "Limita una se��al de modulacion al rango [min,max].");
        d.capabilities = {"modulation", "realtime", "offline", "automation", "fxgrid"};
        d.ports = {modPort("in", "Mod In", PortDirection::Input), modPort("out", "Mod Out", PortDirection::Output, 0.0)};
        d.parameters = {fp("min", "Min", "normalized", -4, 4, -1, true, false, 0, 5, ParamScale::Linear, false, "Limite inferior."),
                        fp("max", "Max", "normalized", -4, 4, 1, true, false, 0, 5, ParamScale::Linear, false, "Limite superior.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.add", "Add", "Modulation", "Suma dos se��ales de modulacion (a + b).");
        d.capabilities = {"modulation", "realtime", "offline", "fxgrid"};
        d.ports = {modPort("a", "A", PortDirection::Input), modPort("b", "B", PortDirection::Input),
                   modPort("out", "Out", PortDirection::Output, 0.0)};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.multiply", "Multiply", "Modulation", "Multiplica dos se��ales de modulacion (a * b).");
        d.capabilities = {"modulation", "realtime", "offline", "fxgrid"};
        d.ports = {modPort("a", "A", PortDirection::Input), modPort("b", "B", PortDirection::Input),
                   modPort("out", "Out", PortDirection::Output, 0.0)};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.mod_mixer", "Modulation Mixer", "Modulation",
                                    "Mezcla ponderada de hasta 4 fuentes de modulacion con ganancias por entrada.");
        d.capabilities = {"modulation", "realtime", "offline", "automation", "fxgrid"};
        d.ports = {modPort("in1", "In 1", PortDirection::Input), modPort("in2", "In 2", PortDirection::Input),
                   modPort("in3", "In 3", PortDirection::Input), modPort("in4", "In 4", PortDirection::Input),
                   modPort("out", "Out", PortDirection::Output, 0.0)};
        d.parameters = {fp("gain1", "Gain 1", "ratio", -2, 2, 1, true, false, 0, 5, ParamScale::Linear, false, "Peso de la fuente 1."),
                        fp("gain2", "Gain 2", "ratio", -2, 2, 1, true, false, 0, 5, ParamScale::Linear, false, "Peso de la fuente 2."),
                        fp("gain3", "Gain 3", "ratio", -2, 2, 1, true, false, 0, 5, ParamScale::Linear, false, "Peso de la fuente 3."),
                        fp("gain4", "Gain 4", "ratio", -2, 2, 1, true, false, 0, 5, ParamScale::Linear, false, "Peso de la fuente 4.")};
        registry.registerDescriptor(d, true);
    }
    {
        NodeDescriptor d = baseDesc("fx.envelope_follower", "Envelope Follower", "Modulation",
                                    "Detector de envolvente peak stereo con ataque/release; emite modulacion unipolar [0,1].");
        d.capabilities = {"modulation", "analyzer", "realtime", "offline", "automation", "fxgrid"};
        d.ports = {audioPort("in", "Audio In", PortDirection::Input),
                   modPort("out", "Envelope Out", PortDirection::Output, 0.0, true)};
        d.parameters = {fp("attackMs", "Attack", "ms", 0.01, 500, 5, true, false, 0, 0, ParamScale::Logarithmic, false, "Tiempo de ataque de la envolvente."),
                        fp("releaseMs", "Release", "ms", 1, 2000, 100, true, false, 0, 0, ParamScale::Logarithmic, false, "Tiempo de liberacion."),
                        fp("gain", "Sensitivity", "ratio", 0, 8, 1, true, false, 0, 5, ParamScale::Linear, false, "Ganancia aplicada a la envolvente antes de limitar a [0,1].")};
        registry.registerDescriptor(d, true);
    }
    // ---- Analizadores (telemetria real por nodo, passthrough) ----
    for (const auto& [tid, nm, ds] : std::array<std::tuple<const char*, const char*, const char*>, 3>{{
             {"fx.peak_meter", "Peak Meter", "Medidor de pico real por bloque (telemetria atomica; no altera la se��al)."},
             {"fx.rms_meter", "RMS Meter", "Medidor RMS real acumulado por bloque (telemetria atomica; no altera la se��al)."},
             {"fx.oscilloscope", "Oscilloscope", "Captura una forma de onda real de 256 muestras por bloque en telemetria circular; passthrough."}}}) {
        NodeDescriptor d = baseDesc(tid, nm, "Analysis", ds);
        d.capabilities = {"audio", "analyzer", "passthrough", "telemetry", "realtime", "offline", "fxgrid"};
        d.supportsBypass = true; d.bypassBehavior = "pass_through_primary_input_to_output";
        d.ports = {audioPort("in", "Audio In", PortDirection::Input), audioPort("out", "Audio Out", PortDirection::Output)};
        registry.registerDescriptor(d, true);
    }
    // ---- Plugin externo (VST3/CLAP via hosts existentes, puente en dawlib) ----
    {
        NodeDescriptor d = baseDesc("fx.plugin", "External Plugin (VST3/CLAP)", "Plugin",
                                    "Nodo de plugin externo (efecto) usando los hosts VST3/CLAP existentes. "
                                    "La ruta de plugins no garantiza RT-safety (puede asignar/bloquear internamente).");
        d.capabilities = {"audio", "plugin", "realtime", "offline", "latency", "pdc", "fxgrid"};
        d.supportsBypass = true; d.bypassBehavior = "pass_through_zero_latency";
        d.latencyMode = "param_latency_samples"; d.latencyParamId = "latencySamples";
        d.ports = {audioPort("in", "Audio In", PortDirection::Input), audioPort("out", "Audio Out", PortDirection::Output)};
        d.parameters = {ip("latencySamples", "Declared Latency", "samples", 0, 192000, 0, false, true, "Latencia declarada del plugin (la fija fxgrid.add_node al escanear).")};
        for (int i = 1; i <= 8; ++i) {
            d.parameters.push_back(fp("param" + std::to_string(i), "Plugin Param " + std::to_string(i), "normalized",
                                      0, 1, 0.5, true, false, 0, 0, ParamScale::Linear, false,
                                      "Parametro normalizado del plugin (mapeado por orden a sus parametros expuestos)."));
        }
        d.requirements = {"pluginPath/pluginFormat en node.state", "host VST3/CLAP registrado por dawlib"};
        d.restrictions = {"sin editor nativo desde FX Grid en 2B.6 (error explicito)",
                          "sidechain no expuesto en fx.plugin (limitacion de hosts actuales)",
                          "sin garantia RT para codigo de plugin de terceros",
                          "editor y estado opaco completos requieren Fase 10"};
        registry.registerDescriptor(d, true);
    }
}

bool isFxNodeType(const std::string& t) {
    static const char* prefix = "fx.";
    return t.rfind(prefix, 0) == 0;
}

size_t estimateFxNodeStateBytes(const std::string& typeId, const std::vector<std::pair<std::string, ParamValue>>& params,
                                int sampleRate, int maxBlockFrames, int maxEventsPerBlock) {
    (void)maxBlockFrames; (void)maxEventsPerBlock;
    if (sampleRate <= 0) sampleRate = 48000;
    auto numeric = [&](const char* id, double dflt) {
        for (const auto& kv : params) {
            if (kv.first == id) {
                if (const auto* f = std::get_if<double>(&kv.second)) return *f;
                if (const auto* i = std::get_if<int64_t>(&kv.second)) return static_cast<double>(*i);
            }
        }
        return dflt;
    };
    if (typeId == "fx.delay" || typeId == "fx.stereo_delay")
        return static_cast<size_t>(std::ceil(2.0 * sampleRate)) * 2u * sizeof(float) + 512u;
    if (typeId == "fx.reverb") {
        double size = numeric("size", 0.6), pre = numeric("predelayMs", 0.0);
        // 16 combs + 8 allpass por 48000 muestras aprox. con scale.
        size_t comb = 0;
        for (int i = 0; i < 8; ++i) comb += static_cast<size_t>(2000.0 * (0.7 + 0.6 * size)) + 32;
        return (comb * 2u + 8u * 700u + static_cast<size_t>(std::ceil(std::max(0.0, pre) * 0.001 * sampleRate)) * 2u) *
                   sizeof(float) + 512u;
    }
    if (typeId == "fx.chorus") return static_cast<size_t>(sampleRate * 0.1 + 4) * 2u * sizeof(float) + 512u;
    if (typeId == "fx.flanger") return static_cast<size_t>(sampleRate * 0.02 + 4) * 2u * sizeof(float) + 512u;
    if (typeId == "fx.tape") return static_cast<size_t>(sampleRate * 0.02 + 8) * 2u * sizeof(float) + 512u;
    if (typeId == "fx.delay_compensation") {
        int64_t n = std::clamp<int64_t>(static_cast<int64_t>(std::llround(numeric("latencySamples", 0))), 0, 8192);
        return static_cast<size_t>(std::max<int64_t>(1, n)) * 2u * sizeof(float) + 256u;
    }
    if (typeId == "fx.plugin") return 512u * 1024u;
    return 1024u;
}

std::unique_ptr<internal::NodeRuntime> createFxNodeRuntime(const std::string& typeId, std::string& error) {
    if (typeId == "fx.audio_input") return std::make_unique<IoRuntime>(IoRuntime::Input);
    if (typeId == "fx.sidechain_input") return std::make_unique<IoRuntime>(IoRuntime::Sidechain);
    if (typeId == "fx.audio_output") return std::make_unique<IoRuntime>(IoRuntime::Output);
    if (typeId == "fx.gain") return std::make_unique<GainRuntime>();
    if (typeId == "fx.pan") return std::make_unique<PanRuntime>();
    if (typeId == "fx.stereo_width") return std::make_unique<StereoWidthRuntime>();
    if (typeId == "fx.balance") return std::make_unique<BalanceRuntime>();
    if (typeId == "fx.phase_invert") return std::make_unique<PhaseInvertRuntime>();
    if (typeId == "fx.mono") return std::make_unique<MonoRuntime>();
    if (typeId == "fx.channel_split") return std::make_unique<ChannelSplitRuntime>();
    if (typeId == "fx.channel_merge") return std::make_unique<ChannelMergeRuntime>();
    if (typeId == "fx.mid_side_encoder") return std::make_unique<MidSideEncodeRuntime>();
    if (typeId == "fx.mid_side_decoder") return std::make_unique<MidSideDecodeRuntime>();
    if (typeId == "fx.mid_side") return std::make_unique<StereoWidthRuntime>();
    if (typeId == "fx.splitter") return std::make_unique<SplitterRuntime>();
    if (typeId == "fx.mixer") return std::make_unique<MixerRuntime>();
    if (typeId == "fx.crossfader") return std::make_unique<CrossfaderRuntime>();
    if (typeId == "fx.dry_wet") return std::make_unique<DryWetRuntime>();
    if (typeId == "fx.selector") return std::make_unique<SelectorRuntime>();
    if (typeId == "fx.delay_compensation") return std::make_unique<DelayCompRuntime>();
    if (typeId == "fx.lowpass") return std::make_unique<FilterRuntime>(daw::dsp::FilterMode::Lowpass);
    if (typeId == "fx.highpass") return std::make_unique<FilterRuntime>(daw::dsp::FilterMode::Highpass);
    if (typeId == "fx.bandpass") return std::make_unique<FilterRuntime>(daw::dsp::FilterMode::Bandpass);
    if (typeId == "fx.notch") return std::make_unique<FilterRuntime>(daw::dsp::FilterMode::Notch);
    if (typeId == "fx.low_shelf") return std::make_unique<FilterRuntime>(daw::dsp::FilterMode::LowShelf);
    if (typeId == "fx.high_shelf") return std::make_unique<FilterRuntime>(daw::dsp::FilterMode::HighShelf);
    if (typeId == "fx.bell") return std::make_unique<FilterRuntime>(daw::dsp::FilterMode::Peak);
    if (typeId == "fx.soft_clip") return std::make_unique<ClipRuntime>(false);
    if (typeId == "fx.hard_clip") return std::make_unique<ClipRuntime>(true);
    if (typeId == "fx.constant") return std::make_unique<ConstantModRuntime>();
    if (typeId == "fx.lfo") return std::make_unique<LfoRuntime>();
    if (typeId == "fx.smooth") return std::make_unique<SmoothRuntime>();
    if (typeId == "fx.scale") return std::make_unique<ScaleRuntime>();
    if (typeId == "fx.offset") return std::make_unique<OffsetRuntime>();
    if (typeId == "fx.clamp") return std::make_unique<ClampRuntime>();
    if (typeId == "fx.add") return std::make_unique<BinaryModRuntime>(false);
    if (typeId == "fx.multiply") return std::make_unique<BinaryModRuntime>(true);
    if (typeId == "fx.mod_mixer") return std::make_unique<ModMixerRuntime>();
    if (typeId == "fx.envelope_follower") return std::make_unique<EnvelopeFollowerRuntime>();
    if (typeId == "fx.peak_meter" || typeId == "fx.rms_meter" || typeId == "fx.oscilloscope")
        return std::make_unique<MeterRuntime>();
    if (typeId == "fx.plugin") return std::make_unique<PluginRuntimeV2>();
    static const std::map<std::string, std::pair<std::string, std::string>> effects = {
        {"fx.eq", {"eq", "g1"}}, {"fx.compressor", {"compressor", "thresholdDb"}},
        {"fx.delay", {"delay", "delayMs"}}, {"fx.limiter", {"limiter", "thresholdDb"}},
        {"fx.gate", {"gate", "thresholdDb"}}, {"fx.chorus", {"chorus", "rateHz"}},
        {"fx.flanger", {"flanger", "rateHz"}}, {"fx.phaser", {"phaser", "rateHz"}},
        {"fx.reverb", {"reverb", "wet"}}, {"fx.saturation", {"saturation", "driveDb"}},
        {"fx.distortion", {"distortion", "driveDb"}}, {"fx.clipper", {"clipper", "thresholdDb"}},
        {"fx.stereo_imager", {"stereo-imager", "width"}}, {"fx.transient_shaper", {"transient-shaper", "attack"}},
        {"fx.multiband_compressor", {"multiband-compressor", "thresholdDb"}},
        {"fx.dynamic_eq", {"dynamic-eq", "maxGainDb"}}, {"fx.de_esser", {"de-esser", "thresholdDb"}},
        {"fx.tape", {"tape", "wowDepthMs"}}, {"fx.stereo_delay", {"stereo-delay", "delayLeftMs"}},
        {"fx.expander", {"expander", "thresholdDb"}},
    };
    auto it = effects.find(typeId);
    if (it != effects.end()) return std::make_unique<EffectRuntime>(it->second.first, it->second.second);
    error = "tipo de nodo FX sin runtime C++: " + typeId;
    return nullptr;
}

} // namespace daw::graph
