#include "graph/BuiltinNodes.hpp"
#include "graph/FxNodes.hpp"
#include "graph/NodeRuntimeInternal.hpp"
#include "dsp/DspPrimitives.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>

namespace daw::graph {
namespace {

using namespace daw::graph::internal;

PortDescriptor audioPort(const std::string& id, const std::string& name, PortDirection dir, SignalType type,
                         int channels, UnconnectedBehavior unconnected = UnconnectedBehavior::Silence) {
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
    p.multiConnection = false;
    p.defaultValue = 0.0;
    p.unconnected = unconnected;
    return p;
}

PortDescriptor controlPort(const std::string& id, const std::string& name, PortDirection dir, SignalType type,
                           UnconnectedBehavior unconnected, double defaultValue = 0.0) {
    PortDescriptor p;
    p.id = id;
    p.name = name;
    p.direction = dir;
    p.type = type;
    p.channels = 0;
    p.unit = "normalized";
    p.minValue = (type == SignalType::Modulation) ? -1.0 : 0.0;
    p.maxValue = 1.0;
    p.polarity = (type == SignalType::Modulation) ? Polarity::Bipolar : Polarity::Unipolar;
    p.rate = SignalRate::Control;
    p.scope = SignalScope::Global;
    p.updateDivisor = 1;
    p.multiConnection = false;
    p.defaultValue = defaultValue;
    p.unconnected = unconnected;
    return p;
}

PortDescriptor eventPort(const std::string& id, const std::string& name, PortDirection dir, SignalType type,
                         bool multiConnection = false) {
    PortDescriptor p;
    p.id = id;
    p.name = name;
    p.direction = dir;
    p.type = type;
    p.channels = 0;
    p.unit = "event";
    p.minValue = 0.0;
    p.maxValue = 0.0;
    p.polarity = Polarity::None;
    p.rate = SignalRate::Event;
    p.scope = SignalScope::Global;
    p.updateDivisor = 1;
    p.multiConnection = multiConnection;
    p.defaultValue = 0.0;
    p.unconnected = UnconnectedBehavior::Zero;
    return p;
}

ParamDescriptor floatParam(const std::string& id, const std::string& name, const std::string& unit, double mn,
                           double mx, double def, bool automatable = false, bool modulable = false,
                           double modulationDepth = 0.0, double smoothingMs = 0.0,
                           ParamScale scale = ParamScale::Linear, bool requiresRecompile = false) {
    ParamDescriptor p;
    p.id = id;
    p.name = name;
    p.type = GraphParamType::Float;
    p.unit = unit;
    p.minValue = mn;
    p.maxValue = mx;
    p.defaultValue = def;
    p.scale = scale;
    p.automatable = automatable;
    p.modulable = modulable;
    p.modulationDepth = modulationDepth;
    p.smoothingMs = smoothingMs;
    p.requiresRecompile = requiresRecompile;
    return p;
}

ParamDescriptor intParam(const std::string& id, const std::string& name, const std::string& unit, int64_t mn,
                         int64_t mx, int64_t def, bool requiresRecompile = true) {
    ParamDescriptor p;
    p.id = id;
    p.name = name;
    p.type = GraphParamType::Integer;
    p.unit = unit;
    p.minValue = static_cast<double>(mn);
    p.maxValue = static_cast<double>(mx);
    p.defaultValue = def;
    p.automatable = false;
    p.modulable = false;
    p.requiresRecompile = requiresRecompile;
    return p;
}

NodeDescriptor baseDescriptor(const std::string& typeId, const std::string& name, const std::string& category,
                              const std::string& description) {
    NodeDescriptor d;
    d.typeId = typeId;
    d.version = 1;
    d.name = name;
    d.category = category;
    d.description = description;
    d.capabilities = {"realtime", "offline"};
    return d;
}

double initialReal(const CompiledNode& n, const std::string& paramId) {
    for (const auto& p : n.params) if (p.id == paramId) return p.initialReal;
    return 0.0;
}
int64_t initialInteger(const CompiledNode& n, const std::string& paramId) {
    for (const auto& p : n.params) if (p.id == paramId) return static_cast<int64_t>(std::llround(p.initialReal));
    return 0;
}

void sanitizeCounted(float& x, const NodeProcessContext& ctx) {
    if (!std::isfinite(x)) {
        x = 0.0f;
        ctx.countNonFinite();
        return;
    }
    if (daw::dsp::sanitizeSample(x)) ctx.countDenormal();
}

bool eventBit(const std::array<uint64_t, 32>& bits, int channel, int note) {
    const int idx = channel * 128 + note;
    return (bits[static_cast<size_t>(idx / 64)] & (1ull << (idx % 64))) != 0;
}
void setEventBit(std::array<uint64_t, 32>& bits, int channel, int note) {
    const int idx = channel * 128 + note;
    bits[static_cast<size_t>(idx / 64)] |= (1ull << (idx % 64));
}
void clearEventBit(std::array<uint64_t, 32>& bits, int channel, int note) {
    const int idx = channel * 128 + note;
    bits[static_cast<size_t>(idx / 64)] &= ~(1ull << (idx % 64));
}

// ---------------- Nodos de audio/control ----------------

class AudioInputStereoRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        out_ = portIndexById(*init.compiledNode, false, "out");
        return out_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        float* out = ctx.floatOutput(out_);
        const float* in = ctx.externalStereoInput();
        const size_t n = static_cast<size_t>(ctx.frames) * 2u;
        for (size_t i = 0; i < n; ++i) {
            float v = in ? in[i] : 0.0f;
            sanitizeCounted(v, ctx);
            out[i] = v;
        }
    }

private:
    int out_ = -1;
};

class AudioInputMonoRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        out_ = portIndexById(*init.compiledNode, false, "out");
        return out_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        float* out = ctx.floatOutput(out_);
        const float* mono = ctx.externalMonoInput();
        const float* stereo = ctx.externalStereoInput();
        for (int f = 0; f < ctx.frames; ++f) {
            float v = mono ? mono[f] : (stereo ? stereo[static_cast<size_t>(f) * 2] : 0.0f);
            sanitizeCounted(v, ctx);
            out[f] = v;
        }
    }

private:
    int out_ = -1;
};

class AudioOutputRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        in_ = portIndexById(*init.compiledNode, true, "in");
        return in_ >= 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        float* master = ctx.masterOutput();
        const float* in = ctx.floatInput(in_);
        if (!in) return;
        const size_t n = static_cast<size_t>(ctx.frames) * 2u;
        for (size_t i = 0; i < n; ++i) master[i] += in[i];
    }

private:
    int in_ = -1;
};

class SineRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        out_ = portIndexById(n, false, "out");
        freq_ = paramIndexById(n, "frequencyHz");
        amp_ = paramIndexById(n, "amplitude");
        phase_ = paramIndexById(n, "phase");
        if (out_ < 0 || freq_ < 0 || amp_ < 0 || phase_ < 0) return false;
        sampleRate_ = static_cast<double>(init.sampleRate);
        osc_.prepare(sampleRate_, initialReal(n, "phase"));
        return true;
    }
    void reset() override { osc_.reset(); }
    void process(const NodeProcessContext& ctx) override {
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f) {
            const double freq = ctx.paramReal(freq_, f, 0.0);
            const double amp = ctx.paramReal(amp_, f, 0.0);
            float s = static_cast<float>(osc_.next(freq) * amp);
            sanitizeCounted(s, ctx);
            out[static_cast<size_t>(f) * 2] = s;
            out[static_cast<size_t>(f) * 2 + 1] = s;
        }
    }

private:
    int out_ = -1, freq_ = -1, amp_ = -1, phase_ = -1;
    double sampleRate_ = 48000.0;
    daw::dsp::SineOscillator osc_;
};

class ConstantRuntime final : public NodeRuntime {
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
        for (int f = 0; f < ctx.frames; ++f) {
            float v = static_cast<float>(ctx.paramReal(value_, f, 0.0));
            sanitizeCounted(v, ctx);
            out[static_cast<size_t>(f) * 2] = v;
            out[static_cast<size_t>(f) * 2 + 1] = v;
        }
    }

private:
    int out_ = -1, value_ = -1;
};

class GainRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        mod_ = portIndexById(n, true, "gainMod");
        out_ = portIndexById(n, false, "out");
        gain_ = paramIndexById(n, "gainDb");
        if (in_ < 0 || mod_ < 0 || out_ < 0 || gain_ < 0) return false;
        const auto& outPort = n.outputPorts[static_cast<size_t>(out_)];
        width_ = outPort.width;
        bypass_ = n.bypass;
        return width_ > 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        if (bypass_) {
            const size_t count = static_cast<size_t>(ctx.frames) * static_cast<size_t>(width_);
            for (size_t i = 0; i < count; ++i) {
                float v = in ? in[i] : 0.0f;
                sanitizeCounted(v, ctx);
                out[i] = v;
            }
            return;
        }
        const float* mod = ctx.floatInput(mod_);
        // Fast path: parámetro estable sin automatización ni modulación cambiante.
        if (!mod && ctx.paramCanBlockEvaluate(gain_, 0.0)) {
            const double db = ctx.paramReal(gain_, 0, 0.0);
            const double lin = daw::dsp::dbToLinear(db);
            const size_t count = static_cast<size_t>(ctx.frames) * static_cast<size_t>(width_);
            for (size_t i = 0; i < count; ++i) {
                float y = static_cast<float>((in ? static_cast<double>(in[i]) : 0.0) * lin);
                sanitizeCounted(y, ctx);
                out[i] = y;
            }
            return;
        }
        double prevDb = std::numeric_limits<double>::quiet_NaN();
        double lin = 1.0;
        for (int f = 0; f < ctx.frames; ++f) {
            const double db = ctx.paramReal(gain_, f, mod ? static_cast<double>(mod[f]) : 0.0);
            if (std::isnan(prevDb) || db != prevDb) {
                lin = daw::dsp::dbToLinear(db);
                prevDb = db;
            }
            for (int c = 0; c < width_; ++c) {
                const size_t idx = static_cast<size_t>(f) * static_cast<size_t>(width_) + static_cast<size_t>(c);
                float y = static_cast<float>((in ? static_cast<double>(in[idx]) : 0.0) * lin);
                sanitizeCounted(y, ctx);
                out[idx] = y;
            }
        }
    }

private:
    int in_ = -1, mod_ = -1, out_ = -1, gain_ = -1, width_ = 2;
    bool bypass_ = false;
};

class MixerRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        for (int i = 1; i <= 4; ++i) {
            int idx = portIndexById(n, true, "in" + std::to_string(i));
            if (idx < 0) return false;
            inputs_.push_back(idx);
        }
        out_ = portIndexById(n, false, "out");
        if (out_ < 0) return false;
        width_ = n.outputPorts[static_cast<size_t>(out_)].width;
        return width_ > 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        float* out = ctx.floatOutput(out_);
        const float* src[4] = {ctx.floatInput(inputs_[0]), ctx.floatInput(inputs_[1]), ctx.floatInput(inputs_[2]),
                               ctx.floatInput(inputs_[3])};
        for (int f = 0; f < ctx.frames; ++f) {
            for (int c = 0; c < width_; ++c) {
                const size_t idx = static_cast<size_t>(f) * static_cast<size_t>(width_) + static_cast<size_t>(c);
                double sum = 0.0;
                for (int k = 0; k < 4; ++k) if (src[k]) sum += static_cast<double>(src[k][idx]);
                float y = static_cast<float>(sum);
                sanitizeCounted(y, ctx);
                out[idx] = y;
            }
        }
    }

private:
    std::vector<int> inputs_;
    int out_ = -1, width_ = 2;
};

class SplitterRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        outA_ = portIndexById(n, false, "a");
        outB_ = portIndexById(n, false, "b");
        if (in_ < 0 || outA_ < 0 || outB_ < 0) return false;
        width_ = n.outputPorts[static_cast<size_t>(outA_)].width;
        return width_ > 0;
    }
    void reset() override {}
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* a = ctx.floatOutput(outA_);
        float* b = ctx.floatOutput(outB_);
        const size_t count = static_cast<size_t>(ctx.frames) * static_cast<size_t>(width_);
        for (size_t i = 0; i < count; ++i) {
            float v = in ? in[i] : 0.0f;
            sanitizeCounted(v, ctx);
            a[i] = v;
            b[i] = v;
        }
    }

private:
    int in_ = -1, outA_ = -1, outB_ = -1, width_ = 2;
};

class DelayRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        delayMs_ = paramIndexById(n, "delayMs");
        feedback_ = paramIndexById(n, "feedback");
        mix_ = paramIndexById(n, "mix");
        if (in_ < 0 || out_ < 0 || delayMs_ < 0 || feedback_ < 0 || mix_ < 0) return false;
        sampleRate_ = init.sampleRate;
        maxDelay_ = static_cast<int>(std::ceil(2000.0 * 0.001 * sampleRate_)) + 1;
        delay_.prepare(maxDelay_, 2);
        bypass_ = n.bypass;
        return true;
    }
    void reset() override { delay_.reset(); }
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        if (bypass_) {
            for (int f = 0; f < ctx.frames; ++f) {
                for (int c = 0; c < 2; ++c) {
                    float v = in ? in[static_cast<size_t>(f) * 2 + c] : 0.0f;
                    sanitizeCounted(v, ctx);
                    out[static_cast<size_t>(f) * 2 + c] = v;
                }
            }
            return;
        }
        for (int f = 0; f < ctx.frames; ++f) {
            const double delayMs = ctx.paramReal(delayMs_, f, 0.0);
            const double fb = ctx.paramReal(feedback_, f, 0.0);
            const double mix = ctx.paramReal(mix_, f, 0.0);
            int d = static_cast<int>(std::llround(delayMs * 0.001 * sampleRate_));
            d = std::clamp(d, 1, maxDelay_);
            double dry[2] = {0.0, 0.0};
            double wet[2] = {0.0, 0.0};
            for (int c = 0; c < 2; ++c) {
                wet[c] = static_cast<double>(delay_.read(c, d));
                dry[c] = in ? static_cast<double>(in[static_cast<size_t>(f) * 2 + c]) : 0.0;
            }
            for (int c = 0; c < 2; ++c) {
                float y = static_cast<float>(dry[c] * (1.0 - mix) + wet[c] * mix);
                sanitizeCounted(y, ctx);
                out[static_cast<size_t>(f) * 2 + c] = y;
                float feed = static_cast<float>(dry[c] + wet[c] * fb);
                sanitizeCounted(feed, ctx);
                delay_.write(c, feed);
            }
            delay_.advance();
        }
    }

private:
    int in_ = -1, out_ = -1, delayMs_ = -1, feedback_ = -1, mix_ = -1;
    int sampleRate_ = 48000;
    int maxDelay_ = 1;
    bool bypass_ = false;
    daw::dsp::DelayLine delay_;
};

class LookaheadGainRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        gain_ = paramIndexById(n, "gainDb");
        latency_ = paramIndexById(n, "latencySamples");
        if (in_ < 0 || out_ < 0 || gain_ < 0 || latency_ < 0) return false;
        latencySamples_ = static_cast<int>(std::clamp<int64_t>(initialInteger(n, "latencySamples"), 0, 4800));
        if (latencySamples_ > 0) delay_.prepare(latencySamples_, 2);
        bypass_ = n.bypass;
        return true;
    }
    void reset() override { delay_.reset(); }
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        if (bypass_ || latencySamples_ == 0) {
            for (int f = 0; f < ctx.frames; ++f) {
                const double db = ctx.paramReal(gain_, f, 0.0);
                const double lin = daw::dsp::dbToLinear(db);
                for (int c = 0; c < 2; ++c) {
                    const size_t idx = static_cast<size_t>(f) * 2 + c;
                    float y = static_cast<float>((in ? static_cast<double>(in[idx]) : 0.0) * lin);
                    sanitizeCounted(y, ctx);
                    out[idx] = y;
                }
            }
            return;
        }
        for (int f = 0; f < ctx.frames; ++f) {
            const double db = ctx.paramReal(gain_, f, 0.0);
            const double lin = daw::dsp::dbToLinear(db);
            double orig[2] = {in ? static_cast<double>(in[static_cast<size_t>(f) * 2]) : 0.0,
                              in ? static_cast<double>(in[static_cast<size_t>(f) * 2 + 1]) : 0.0};
            for (int c = 0; c < 2; ++c) {
                const double delayed = static_cast<double>(delay_.read(c, latencySamples_));
                float y = static_cast<float>(delayed * lin);
                sanitizeCounted(y, ctx);
                out[static_cast<size_t>(f) * 2 + c] = y;
            }
            for (int c = 0; c < 2; ++c) {
                float w = static_cast<float>(orig[c]);
                sanitizeCounted(w, ctx);
                delay_.write(c, w);
            }
            delay_.advance();
        }
    }

private:
    int in_ = -1, out_ = -1, gain_ = -1, latency_ = -1;
    int latencySamples_ = 0;
    bool bypass_ = false;
    daw::dsp::DelayLine delay_;
};

class AnalyzerPassthroughRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, "in");
        out_ = portIndexById(n, false, "out");
        slot_ = init.analyzerSlot;
        bypass_ = n.bypass;
        return in_ >= 0 && out_ >= 0;
    }
    void reset() override {
        if (slot_) {
            slot_->peak.store(0.0, std::memory_order_relaxed);
            slot_->sumSquares.store(0.0, std::memory_order_relaxed);
            slot_->samples.store(0, std::memory_order_relaxed);
        }
    }
    void process(const NodeProcessContext& ctx) override {
        const float* in = ctx.floatInput(in_);
        float* out = ctx.floatOutput(out_);
        const size_t count = static_cast<size_t>(ctx.frames) * 2u;
        double peak = 0.0, sumSq = 0.0;
        uint64_t samples = 0;
        for (size_t i = 0; i < count; ++i) {
            float v = in ? in[i] : 0.0f;
            if (!std::isfinite(v)) {
                v = 0.0f;
                ctx.countNonFinite();
            } else {
                daw::dsp::sanitizeSample(v);
            }
            out[i] = v;
            const double a = std::abs(static_cast<double>(v));
            if (a > peak) peak = a;
            sumSq += static_cast<double>(v) * static_cast<double>(v);
            ++samples;
        }
        if (slot_ && !bypass_) {
            const double oldPeak = slot_->peak.load(std::memory_order_relaxed);
            if (peak > oldPeak) slot_->peak.store(peak, std::memory_order_relaxed);
            slot_->sumSquares.store(slot_->sumSquares.load(std::memory_order_relaxed) + sumSq, std::memory_order_relaxed);
            slot_->samples.store(slot_->samples.load(std::memory_order_relaxed) + samples, std::memory_order_relaxed);
        }
    }

private:
    int in_ = -1, out_ = -1;
    AnalyzerSlot* slot_ = nullptr;
    bool bypass_ = false;
};

class ControlSourceRuntime final : public NodeRuntime {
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
        for (int f = 0; f < ctx.frames; ++f) {
            float v = static_cast<float>(std::clamp(ctx.paramReal(value_, f, 0.0), 0.0, 1.0));
            sanitizeCounted(v, ctx);
            out[f] = v;
        }
    }

private:
    int out_ = -1, value_ = -1;
};

class ControlLfoRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        out_ = portIndexById(n, false, "out");
        rate_ = paramIndexById(n, "rateHz");
        depth_ = paramIndexById(n, "depth");
        phase_ = paramIndexById(n, "phase");
        if (out_ < 0 || rate_ < 0 || depth_ < 0 || phase_ < 0) return false;
        sampleRate_ = static_cast<double>(init.sampleRate);
        initialPhase_ = initialReal(n, "phase");
        phaseValue_ = initialPhase_ - std::floor(initialPhase_);
        return true;
    }
    void reset() override { phaseValue_ = initialPhase_ - std::floor(initialPhase_); }
    void process(const NodeProcessContext& ctx) override {
        float* out = ctx.floatOutput(out_);
        for (int f = 0; f < ctx.frames; ++f) {
            const double rate = ctx.paramReal(rate_, f, 0.0);
            const double depth = ctx.paramReal(depth_, f, 0.0);
            float v = static_cast<float>(depth * std::sin(2.0 * daw::dsp::kPi * phaseValue_));
            sanitizeCounted(v, ctx);
            out[f] = v;
            phaseValue_ += rate / sampleRate_;
            phaseValue_ -= std::floor(phaseValue_);
        }
    }

private:
    int out_ = -1, rate_ = -1, depth_ = -1, phase_ = -1;
    double sampleRate_ = 48000.0;
    double initialPhase_ = 0.0;
    double phaseValue_ = 0.0;
};

class MonoToStereoRuntime final : public NodeRuntime {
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
            float v = in ? in[f] : 0.0f;
            sanitizeCounted(v, ctx);
            out[static_cast<size_t>(f) * 2] = v;
            out[static_cast<size_t>(f) * 2 + 1] = v;
        }
    }

private:
    int in_ = -1, out_ = -1;
};

class StereoToMonoRuntime final : public NodeRuntime {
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
            const double l = in ? static_cast<double>(in[static_cast<size_t>(f) * 2]) : 0.0;
            const double r = in ? static_cast<double>(in[static_cast<size_t>(f) * 2 + 1]) : 0.0;
            float v = static_cast<float>((l + r) * 0.5);
            sanitizeCounted(v, ctx);
            out[f] = v;
        }
    }

private:
    int in_ = -1, out_ = -1;
};

class ControlToModulationRuntime final : public NodeRuntime {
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
            const double raw = in ? std::clamp(static_cast<double>(in[f]), 0.0, 1.0) : 0.5;
            float v = static_cast<float>(2.0 * raw - 1.0);
            sanitizeCounted(v, ctx);
            out[f] = v;
        }
    }

private:
    int in_ = -1, out_ = -1;
};

// ---------------- Nodos de eventos ----------------

class EventSourceRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        out_ = portIndexById(n, false, n.typeId.find("musical") != std::string::npos ? "events" : "midi");
        if (out_ < 0) return false;
        interval_ = static_cast<int>(std::clamp<int64_t>(initialInteger(n, "intervalSamples"), 2, 192000));
        gate_ = static_cast<int>(std::clamp<int64_t>(initialInteger(n, "gateSamples"), 1, 192000));
        gate_ = std::clamp(gate_, 1, interval_ - 1);
        note_ = static_cast<int>(std::clamp<int64_t>(initialInteger(n, "note"), 0, 127));
        velocity_ = static_cast<int>(std::clamp<int64_t>(initialInteger(n, "velocity"), 1, 127));
        channel_ = static_cast<int>(std::clamp<int64_t>(initialInteger(n, "channel"), 0, 15));
        return true;
    }
    void reset() override {
        active_.fill(0);
        pending_.fill(0);
    }
    void process(const NodeProcessContext& ctx) override {
        EventList* out = ctx.eventOutput(out_);
        if (!out) return;
        // Recuperación: primero NoteOff pendientes de desbordes anteriores.
        for (int idx = 0; idx < 16 * 128; ++idx) {
            const int ch = idx / 128, nt = idx % 128;
            if (!eventBit(pending_, ch, nt)) continue;
            MidiEvent off;
            off.sampleOffset = 0;
            off.kind = MidiEventKind::NoteOff;
            off.channel = static_cast<uint8_t>(ch);
            off.data1 = static_cast<uint8_t>(nt);
            off.data2 = 0;
            if (!out->tryPush(off)) {
                ctx.countEventOverflow();
                ctx.countDroppedEvents();
                break;
            }
            clearEventBit(pending_, ch, nt);
            clearEventBit(active_, ch, nt);
        }
        const int64_t begin = ctx.startSample;
        const int64_t end = ctx.startSample + ctx.frames;
        for (int64_t q = begin; q < end; ++q) {
            const int64_t mod = q % interval_;
            if (mod == 0) {
                MidiEvent on;
                on.sampleOffset = static_cast<int32_t>(q - begin);
                on.kind = MidiEventKind::NoteOn;
                on.channel = static_cast<uint8_t>(channel_);
                on.data1 = static_cast<uint8_t>(note_);
                on.data2 = static_cast<uint8_t>(velocity_);
                if (out->tryPush(on)) setEventBit(active_, channel_, note_);
                else {
                    ctx.countEventOverflow();
                    ctx.countDroppedEvents();
                }
            } else if (mod == gate_) {
                MidiEvent off;
                off.sampleOffset = static_cast<int32_t>(q - begin);
                off.kind = MidiEventKind::NoteOff;
                off.channel = static_cast<uint8_t>(channel_);
                off.data1 = static_cast<uint8_t>(note_);
                off.data2 = 0;
                if (out->tryPush(off)) clearEventBit(active_, channel_, note_);
                else {
                    ctx.countEventOverflow();
                    ctx.countDroppedEvents();
                    if (eventBit(active_, channel_, note_)) setEventBit(pending_, channel_, note_);
                }
            }
        }
    }

private:
    int out_ = -1;
    int interval_ = 480, gate_ = 240, note_ = 60, velocity_ = 100, channel_ = 0;
    std::array<uint64_t, 32> active_{};
    std::array<uint64_t, 32> pending_{};
};

class EventSinkRuntime final : public NodeRuntime {
public:
    bool prepare(const NodeRuntimeInit& init, std::string&) override {
        const CompiledNode& n = *init.compiledNode;
        in_ = portIndexById(n, true, n.typeId.find("musical") != std::string::npos ? "events" : "midi");
        if (in_ < 0) return false;
        storage_.assign(static_cast<size_t>(std::max(1, init.maxEventsPerBlock)), MidiEvent{});
        captured_.events = storage_.data();
        captured_.capacity = static_cast<int>(storage_.size());
        captured_.count = 0;
        active_.fill(0);
        pending_.fill(0);
        return true;
    }
    void reset() override {
        captured_.count = 0;
        dropped_ = 0;
        active_.fill(0);
        pending_.fill(0);
    }
    void process(const NodeProcessContext& ctx) override {
        captured_.clear();
        auto flushOne = [&](int ch, int nt) -> bool {
            MidiEvent off;
            off.sampleOffset = 0;
            off.kind = MidiEventKind::NoteOff;
            off.channel = static_cast<uint8_t>(ch);
            off.data1 = static_cast<uint8_t>(nt);
            off.data2 = 0;
            if (!captured_.tryPush(off)) return false;
            clearEventBit(pending_, ch, nt);
            clearEventBit(active_, ch, nt);
            return true;
        };
        bool pendingBlocked = false;
        for (int idx = 0; idx < 16 * 128; ++idx) {
            const int ch = idx / 128, nt = idx % 128;
            if (!eventBit(pending_, ch, nt)) continue;
            if (!flushOne(ch, nt)) {
                pendingBlocked = true;
                break;
            }
        }
        if (pendingBlocked) return;
        const int conns = ctx.eventInputConnectionCount(in_);
        for (int c = 0; c < conns; ++c) {
            const EventList* src = ctx.eventInputConnection(in_, c);
            if (!src) continue;
            for (int i = 0; i < src->count; ++i) {
                MidiEvent ev = src->events[i];
                if (ev.sampleOffset < 0 || ev.sampleOffset >= ctx.frames) {
                    ctx.countDroppedEvents();
                    ++dropped_;
                    continue;
                }
                if (captured_.tryPush(ev)) {
                    if (ev.kind == MidiEventKind::NoteOn) {
                        setEventBit(active_, ev.channel, ev.data1 & 0x7f);
                    } else if (ev.kind == MidiEventKind::NoteOff) {
                        clearEventBit(active_, ev.channel, ev.data1 & 0x7f);
                        clearEventBit(pending_, ev.channel, ev.data1 & 0x7f);
                    }
                } else {
                    ctx.countEventOverflow();
                    ctx.countDroppedEvents();
                    ++dropped_;
                    if (ev.kind == MidiEventKind::NoteOff && eventBit(active_, ev.channel, ev.data1 & 0x7f)) {
                        setEventBit(pending_, ev.channel, ev.data1 & 0x7f);
                    }
                }
            }
        }
    }
    const EventList* capturedEvents() const override { return &captured_; }
    uint64_t droppedEvents() const override { return dropped_; }

private:
    int in_ = -1;
    std::vector<MidiEvent> storage_;
    EventList captured_;
    uint64_t dropped_ = 0;
    std::array<uint64_t, 32> active_{};
    std::array<uint64_t, 32> pending_{};
};

} // namespace

// ---------------- Registro de descriptores ----------------

void registerBuiltinNodeDescriptors(NodeRegistry& registry) {
    {
        auto d = baseDescriptor("io.audio_input", "Audio Input", "I/O", "Entrada de audio estéreo suministrada por el host en cada bloque.");
        d.capabilities = {"audio", "source", "realtime", "offline"};
        d.ports = {audioPort("out", "Out Stereo", PortDirection::Output, SignalType::AudioStereo, 2)};
        registry.registerDescriptor(d, true);
    }
    {
        auto d = baseDescriptor("io.audio_input_mono", "Audio Input Mono", "I/O", "Entrada de audio mono suministrada por el host; si no hay entrada mono usa el canal izquierdo de la estéreo.");
        d.capabilities = {"audio", "source", "realtime", "offline"};
        d.ports = {audioPort("out", "Out Mono", PortDirection::Output, SignalType::AudioMono, 1)};
        registry.registerDescriptor(d, true);
    }
    {
        auto d = baseDescriptor("io.audio_output", "Audio Output", "I/O", "Salida de audio estéreo del grafo; varias instancias se suman en la salida del runtime.");
        d.capabilities = {"audio", "sink", "realtime", "offline"};
        d.ports = {audioPort("in", "In Stereo", PortDirection::Input, SignalType::AudioStereo, 2)};
        registry.registerDescriptor(d, true);
    }
    {
        auto d = baseDescriptor("signal.sine", "Sine Oscillator", "Source", "Oscilador senoidal estéreo determinista con fase inicial y parámetros automatizables.");
        d.capabilities = {"audio", "source", "realtime", "offline", "automation"};
        d.ports = {audioPort("out", "Out Stereo", PortDirection::Output, SignalType::AudioStereo, 2)};
        d.parameters = {
            floatParam("frequencyHz", "Frequency", "Hz", 1.0, 20000.0, 440.0, true, false, 0.0, 0.0, ParamScale::Logarithmic),
            floatParam("amplitude", "Amplitude", "linear_amplitude", 0.0, 1.0, 0.5, true, false),
            floatParam("phase", "Initial Phase", "cycles", 0.0, 1.0, 0.0, false, false, 0.0, 0.0, ParamScale::Linear, true)};
        registry.registerDescriptor(d, true);
    }
    {
        auto d = baseDescriptor("signal.constant", "Constant", "Source", "Fuente de nivel constante (DC) estéreo.");
        d.capabilities = {"audio", "source", "realtime", "offline", "automation"};
        d.ports = {audioPort("out", "Out Stereo", PortDirection::Output, SignalType::AudioStereo, 2)};
        d.parameters = {floatParam("value", "Value", "linear_amplitude", -1.0, 1.0, 0.0, true, false)};
        registry.registerDescriptor(d, true);
    }
    for (int mono = 0; mono < 2; ++mono) {
        auto d = baseDescriptor(mono ? "dsp.gain_mono" : "dsp.gain", mono ? "Gain Mono" : "Gain", "DSP",
                                "Ganancia en dB con puerto de modulación opcional; gainDb es automatizable/modulable y suavizado (5 ms).");
        d.capabilities = {"audio", "realtime", "offline", "automation", "modulation", "bypass"};
        d.supportsBypass = true;
        d.bypassBehavior = "pass_through_primary_input_to_output";
        const SignalType at = mono ? SignalType::AudioMono : SignalType::AudioStereo;
        const int ch = mono ? 1 : 2;
        d.ports = {audioPort("in", "In", PortDirection::Input, at, ch),
                   controlPort("gainMod", "Gain Modulation", PortDirection::Input, SignalType::Modulation,
                               UnconnectedBehavior::Zero, 0.0),
                   audioPort("out", "Out", PortDirection::Output, at, ch)};
        d.parameters = {floatParam("gainDb", "Gain", "dB", -60.0, 24.0, 0.0, true, true, 12.0, 5.0)};
        registry.registerDescriptor(d, true);
    }
    for (int mono = 0; mono < 2; ++mono) {
        auto d = baseDescriptor(mono ? "dsp.mixer_mono" : "dsp.mixer", mono ? "Mixer Mono" : "Mixer", "DSP",
                                "Suma determinista de hasta 4 entradas de audio; las entradas sin conexión son silencio.");
        d.capabilities = {"audio", "realtime", "offline"};
        const SignalType at = mono ? SignalType::AudioMono : SignalType::AudioStereo;
        const int ch = mono ? 1 : 2;
        d.ports = {audioPort("in1", "In 1", PortDirection::Input, at, ch, UnconnectedBehavior::Silence),
                   audioPort("in2", "In 2", PortDirection::Input, at, ch, UnconnectedBehavior::Silence),
                   audioPort("in3", "In 3", PortDirection::Input, at, ch, UnconnectedBehavior::Silence),
                   audioPort("in4", "In 4", PortDirection::Input, at, ch, UnconnectedBehavior::Silence),
                   audioPort("out", "Out", PortDirection::Output, at, ch)};
        registry.registerDescriptor(d, true);
    }
    for (int mono = 0; mono < 2; ++mono) {
        auto d = baseDescriptor(mono ? "dsp.splitter_mono" : "dsp.splitter", mono ? "Splitter Mono" : "Splitter", "DSP",
                                "Duplica una entrada de audio en dos salidas idénticas.");
        d.capabilities = {"audio", "realtime", "offline"};
        const SignalType at = mono ? SignalType::AudioMono : SignalType::AudioStereo;
        const int ch = mono ? 1 : 2;
        d.ports = {audioPort("in", "In", PortDirection::Input, at, ch),
                   audioPort("a", "Out A", PortDirection::Output, at, ch),
                   audioPort("b", "Out B", PortDirection::Output, at, ch)};
        registry.registerDescriptor(d, true);
    }
    {
        auto d = baseDescriptor("dsp.delay", "Delay", "DSP/Time",
                                "Delay estéreo creativo con mezcla dry/wet y feedback; la vía seca no se retarda (latencia PDC 0; mínimo causal 1 muestra en la vía húmeda).");
        d.capabilities = {"audio", "realtime", "offline", "automation", "bypass", "creative_delay"};
        d.ports = {audioPort("in", "In", PortDirection::Input, SignalType::AudioStereo, 2),
                   audioPort("out", "Out", PortDirection::Output, SignalType::AudioStereo, 2)};
        d.supportsBypass = true;
        d.bypassBehavior = "pass_through_primary_input_to_output";
        d.latencyMode = "fixed_zero";
        d.parameters = {
            floatParam("delayMs", "Delay", "ms", 0.0, 2000.0, 250.0, true, false),
            floatParam("feedback", "Feedback", "normalized", 0.0, 0.95, 0.3, true, false),
            floatParam("mix", "Wet/Dry Mix", "normalized", 0.0, 1.0, 0.3, true, false)};
        d.restrictions = {"delayMs=0 resuelve a 1 muestra de retardo causal mínimo en la vía húmeda",
                          "buffer máximo preasignado para 2000 ms al sample rate de prepare"};
        registry.registerDescriptor(d, true);
    }
    {
        auto d = baseDescriptor("dsp.lookahead_gain", "Lookahead Gain", "DSP/Latency",
                                "Ganancia con retardo de procesamiento declarado (latencia compensable por PDC); bypass lo convierte en pass-through sin latencia.");
        d.capabilities = {"audio", "realtime", "offline", "latency", "pdc", "bypass"};
        d.ports = {audioPort("in", "In", PortDirection::Input, SignalType::AudioStereo, 2),
                   audioPort("out", "Out", PortDirection::Output, SignalType::AudioStereo, 2)};
        d.supportsBypass = true;
        d.bypassBehavior = "pass_through_zero_latency";
        d.latencyMode = "param_latency_samples";
        d.latencyParamId = "latencySamples";
        d.parameters = {
            floatParam("gainDb", "Gain", "dB", -60.0, 24.0, 0.0, true, false),
            intParam("latencySamples", "Latency", "samples", 0, 4800, 64, true)};
        d.restrictions = {"latencySamples es estructural: cambiarlo requiere recompilar/publicar"};
        registry.registerDescriptor(d, true);
    }
    {
        auto d = baseDescriptor("analysis.passthrough", "Analyzer Passthrough", "Analysis",
                                "Copia exacta de la señal (no la altera) y captura Peak/RMS reales por bloque en telemetría ligera fuera del camino de datos.");
        d.capabilities = {"audio", "analyzer", "passthrough", "realtime", "offline", "bypass", "telemetry"};
        d.ports = {audioPort("in", "In", PortDirection::Input, SignalType::AudioStereo, 2),
                   audioPort("out", "Out", PortDirection::Output, SignalType::AudioStereo, 2)};
        d.supportsBypass = true;
        d.bypassBehavior = "pass_through_primary_input_to_output";
        registry.registerDescriptor(d, true);
    }
    {
        auto d = baseDescriptor("control.source", "Control Source", "Control", "Fuente de control normalizado constante [0,1].");
        d.capabilities = {"control", "source", "realtime", "offline", "automation"};
        d.ports = {controlPort("out", "Out Control", PortDirection::Output, SignalType::Control, UnconnectedBehavior::Zero, 0.0)};
        d.parameters = {floatParam("value", "Value", "normalized", 0.0, 1.0, 0.5, true, false)};
        registry.registerDescriptor(d, true);
    }
    {
        auto d = baseDescriptor("control.lfo", "Control LFO", "Modulation", "LFO senoidal global que emite una señal Modulation bipolar [-1,1] con fase/frecuencia/profundidad reales.");
        d.capabilities = {"modulation", "source", "realtime", "offline", "automation"};
        d.ports = {controlPort("out", "Out Modulation", PortDirection::Output, SignalType::Modulation, UnconnectedBehavior::Zero, 0.0)};
        d.parameters = {
            floatParam("rateHz", "Rate", "Hz", 0.01, 100.0, 1.0, true, false, 0.0, 0.0, ParamScale::Logarithmic),
            floatParam("depth", "Depth", "normalized", 0.0, 1.0, 1.0, true, false, 0.0, 10.0),
            floatParam("phase", "Initial Phase", "cycles", 0.0, 1.0, 0.0, false, false, 0.0, 0.0, ParamScale::Linear, true)};
        registry.registerDescriptor(d, true);
    }
    {
        auto d = baseDescriptor("adapter.mono_to_stereo", "Mono to Stereo Adapter", "Adapter",
                                "Adaptador explícito determinista: duplica la señal mono en L y R a unidad.");
        d.capabilities = {"audio", "adapter", "realtime", "offline"};
        d.ports = {audioPort("in", "In Mono", PortDirection::Input, SignalType::AudioMono, 1),
                   audioPort("out", "Out Stereo", PortDirection::Output, SignalType::AudioStereo, 2)};
        registry.registerDescriptor(d, true);
    }
    {
        auto d = baseDescriptor("adapter.stereo_to_mono", "Stereo to Mono Adapter", "Adapter",
                                "Adaptador explícito determinista: mono = 0.5 * (L + R).");
        d.capabilities = {"audio", "adapter", "realtime", "offline"};
        d.ports = {audioPort("in", "In Stereo", PortDirection::Input, SignalType::AudioStereo, 2),
                   audioPort("out", "Out Mono", PortDirection::Output, SignalType::AudioMono, 1)};
        registry.registerDescriptor(d, true);
    }
    {
        auto d = baseDescriptor("adapter.control_to_modulation", "Control to Modulation Adapter", "Adapter",
                                "Adaptador explícito determinista: Modulation = 2 * clamp(Control,0,1) - 1; sin conexión usa 0.5 (modulación 0).");
        d.capabilities = {"control", "adapter", "realtime", "offline"};
        d.ports = {controlPort("in", "In Control", PortDirection::Input, SignalType::Control, UnconnectedBehavior::DefaultValue, 0.5),
                   controlPort("out", "Out Modulation", PortDirection::Output, SignalType::Modulation, UnconnectedBehavior::Zero, 0.0)};
        registry.registerDescriptor(d, true);
    }
    for (int musical = 0; musical < 2; ++musical) {
        auto d = baseDescriptor(musical ? "event.musical_source" : "event.midi_source",
                                musical ? "Musical Event Source" : "MIDI Event Source", "Event",
                                "Fuente periódica determinista de NoteOn/NoteOff con offsets de muestra dentro del bloque; en overflow recupera NoteOff pendientes.");
        d.capabilities = {"events", "source", "realtime", "offline"};
        d.ports = {eventPort(musical ? "events" : "midi", musical ? "Events" : "MIDI", PortDirection::Output,
                             musical ? SignalType::MusicalEvent : SignalType::Midi)};
        d.parameters = {
            intParam("intervalSamples", "Interval", "samples", 2, 192000, 480, true),
            intParam("gateSamples", "Gate", "samples", 1, 192000, 240, true),
            intParam("note", "Note", "midi_note", 0, 127, 60, true),
            intParam("velocity", "Velocity", "velocity", 1, 127, 100, true),
            intParam("channel", "Channel", "channel", 0, 15, 0, true)};
        d.restrictions = {"gateSamples se limita a intervalSamples-1 en runtime",
                          "parámetros estructurales: cambiarlos requiere recompilar/publicar"};
        registry.registerDescriptor(d, true);
    }
    for (int musical = 0; musical < 2; ++musical) {
        auto d = baseDescriptor(musical ? "event.musical_sink" : "event.midi_sink",
                                musical ? "Musical Event Sink" : "MIDI Event Sink", "Event",
                                "Sumidero de eventos con buffer acotado; en overflow descarta lo más nuevo, lo cuenta y reprograma NoteOff para no dejar notas colgadas.");
        d.capabilities = {"events", "sink", "realtime", "offline"};
        d.ports = {eventPort(musical ? "events" : "midi", musical ? "Events" : "MIDI", PortDirection::Input,
                             musical ? SignalType::MusicalEvent : SignalType::Midi, true)};
        d.restrictions = {"buffer de captura acotado por maxEventsPerBlock"};
        registry.registerDescriptor(d, true);
    }
}

size_t estimateBuiltinNodeStateBytes(const std::string& typeId,
                                     const std::vector<std::pair<std::string, ParamValue>>& effectiveParams,
                                     int sampleRate, int maxBlockFrames, int maxEventsPerBlock) {
    (void)maxBlockFrames;
    if (sampleRate <= 0) sampleRate = 48000;
    if (isFxNodeType(typeId)) return estimateFxNodeStateBytes(typeId, effectiveParams, sampleRate, maxBlockFrames, maxEventsPerBlock);
    if (isRoutingNodeType(typeId)) {
        int64_t latency = 0;
        for (const auto& kv : effectiveParams) {
            if (kv.first == "latencySamples") {
                if (const auto* i = std::get_if<int64_t>(&kv.second)) latency = *i;
            }
        }
        latency = std::clamp<int64_t>(latency, 0, 192000);
        return static_cast<size_t>(latency) * 2u * sizeof(float) + 256u;
    }
    if (typeId == "dsp.delay") {
        const int capacity = static_cast<int>(std::ceil(2000.0 * 0.001 * sampleRate)) + 1;
        return static_cast<size_t>(capacity) * 2u * sizeof(float) + 256u;
    }
    if (typeId == "dsp.lookahead_gain") {
        int64_t latency = 64;
        for (const auto& kv : effectiveParams) {
            if (kv.first == "latencySamples") {
                if (const auto* i = std::get_if<int64_t>(&kv.second)) latency = *i;
            }
        }
        latency = std::clamp<int64_t>(latency, 0, 4800);
        return static_cast<size_t>(latency) * 2u * sizeof(float) + 256u;
    }
    if (typeId == "event.midi_sink" || typeId == "event.musical_sink") {
        return static_cast<size_t>(std::max(1, maxEventsPerBlock)) * sizeof(MidiEvent) + 1024u;
    }
    if (typeId == "event.midi_source" || typeId == "event.musical_source") return 1024u;
    return 256u;
}

namespace internal {

int portIndexById(const CompiledNode& node, bool input, const std::string& portId) {
    const auto& ports = input ? node.inputPorts : node.outputPorts;
    for (size_t i = 0; i < ports.size(); ++i) if (ports[i].id == portId) return static_cast<int>(i);
    return -1;
}

int paramIndexById(const CompiledNode& node, const std::string& paramId) {
    for (size_t i = 0; i < node.params.size(); ++i) if (node.params[i].id == paramId) return static_cast<int>(i);
    return -1;
}

std::unique_ptr<NodeRuntime> createBuiltinNodeRuntime(const std::string& typeId, std::string& error) {
    if (isRoutingNodeType(typeId)) return createRoutingNodeRuntime(typeId, error);
    if (isFxNodeType(typeId)) return createFxNodeRuntime(typeId, error);
    if (typeId == "io.audio_input") return std::make_unique<AudioInputStereoRuntime>();
    if (typeId == "io.audio_input_mono") return std::make_unique<AudioInputMonoRuntime>();
    if (typeId == "io.audio_output") return std::make_unique<AudioOutputRuntime>();
    if (typeId == "signal.sine") return std::make_unique<SineRuntime>();
    if (typeId == "signal.constant") return std::make_unique<ConstantRuntime>();
    if (typeId == "dsp.gain" || typeId == "dsp.gain_mono") return std::make_unique<GainRuntime>();
    if (typeId == "dsp.mixer" || typeId == "dsp.mixer_mono") return std::make_unique<MixerRuntime>();
    if (typeId == "dsp.splitter" || typeId == "dsp.splitter_mono") return std::make_unique<SplitterRuntime>();
    if (typeId == "dsp.delay") return std::make_unique<DelayRuntime>();
    if (typeId == "dsp.lookahead_gain") return std::make_unique<LookaheadGainRuntime>();
    if (typeId == "analysis.passthrough") return std::make_unique<AnalyzerPassthroughRuntime>();
    if (typeId == "control.source") return std::make_unique<ControlSourceRuntime>();
    if (typeId == "control.lfo") return std::make_unique<ControlLfoRuntime>();
    if (typeId == "adapter.mono_to_stereo") return std::make_unique<MonoToStereoRuntime>();
    if (typeId == "adapter.stereo_to_mono") return std::make_unique<StereoToMonoRuntime>();
    if (typeId == "adapter.control_to_modulation") return std::make_unique<ControlToModulationRuntime>();
    if (typeId == "event.midi_source" || typeId == "event.musical_source") return std::make_unique<EventSourceRuntime>();
    if (typeId == "event.midi_sink" || typeId == "event.musical_sink") return std::make_unique<EventSinkRuntime>();
    error = "tipo de nodo sin runtime C++ implementado: " + typeId;
    return nullptr;
}

} // namespace internal
} // namespace daw::graph
