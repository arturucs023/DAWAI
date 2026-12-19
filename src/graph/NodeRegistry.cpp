#include "graph/NodeRegistry.hpp"
#include "graph/BuiltinNodes.hpp"
#include "graph/FxNodes.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace daw::graph {

std::string toString(PortDirection d) { return d == PortDirection::Input ? "input" : "output"; }
std::string toString(SignalType t) {
    switch (t) {
        case SignalType::AudioMono: return "audio_mono";
        case SignalType::AudioStereo: return "audio_stereo";
        case SignalType::AudioMulti: return "audio_multi";
        case SignalType::Midi: return "midi";
        case SignalType::MusicalEvent: return "musical_event";
        case SignalType::Gate: return "gate";
        case SignalType::Trigger: return "trigger";
        case SignalType::Pitch: return "pitch";
        case SignalType::Control: return "control";
        case SignalType::Modulation: return "modulation";
    }
    return "audio_stereo";
}
std::string toString(SignalRate r) {
    if (r == SignalRate::Audio) return "audio_rate";
    if (r == SignalRate::Control) return "control_rate";
    return "event_rate";
}
std::string toString(SignalScope s) { return s == SignalScope::PerVoice ? "per_voice" : "global"; }
std::string toString(Polarity p) {
    if (p == Polarity::Unipolar) return "unipolar";
    if (p == Polarity::Bipolar) return "bipolar";
    return "none";
}
std::string toString(UnconnectedBehavior b) {
    switch (b) {
        case UnconnectedBehavior::Silence: return "silence";
        case UnconnectedBehavior::Zero: return "zero";
        case UnconnectedBehavior::Disabled: return "disabled";
        case UnconnectedBehavior::Error: return "error";
        case UnconnectedBehavior::DefaultValue: return "default_value";
    }
    return "silence";
}

SignalType parseSignalTypeOrAudioStereo(const std::string& s) {
    if (s == "audio_mono") return SignalType::AudioMono;
    if (s == "audio_stereo") return SignalType::AudioStereo;
    if (s == "audio_multi") return SignalType::AudioMulti;
    if (s == "midi") return SignalType::Midi;
    if (s == "musical_event") return SignalType::MusicalEvent;
    if (s == "gate") return SignalType::Gate;
    if (s == "trigger") return SignalType::Trigger;
    if (s == "pitch") return SignalType::Pitch;
    if (s == "control") return SignalType::Control;
    if (s == "modulation") return SignalType::Modulation;
    return SignalType::AudioStereo;
}
PortDirection parsePortDirectionOrInput(const std::string& s) {
    return s == "output" ? PortDirection::Output : PortDirection::Input;
}

bool isAudioSignal(SignalType t) {
    return t == SignalType::AudioMono || t == SignalType::AudioStereo || t == SignalType::AudioMulti;
}
bool isDiscreteSignal(SignalType t) {
    return t == SignalType::Midi || t == SignalType::MusicalEvent || t == SignalType::Gate || t == SignalType::Trigger;
}
int audioChannelCount(SignalType t, int declaredChannels) {
    if (t == SignalType::AudioMono) return 1;
    if (t == SignalType::AudioStereo) return 2;
    if (t == SignalType::AudioMulti) return std::max(2, declaredChannels);
    return 0;
}
int signalWidth(SignalType t, int declaredChannels) {
    if (isAudioSignal(t)) return audioChannelCount(t, declaredChannels);
    if (isDiscreteSignal(t)) return 0;
    return 1;
}

PortCompatibility checkPortCompatibility(const PortDescriptor& outPort, const PortDescriptor& inPort) {
    if (outPort.direction != PortDirection::Output || inPort.direction != PortDirection::Input)
        return PortCompatibility::IncompatibleType;
    if (outPort.type != inPort.type) {
        if (isAudioSignal(outPort.type) && isAudioSignal(inPort.type))
            return PortCompatibility::IncompatibleChannels;
        return PortCompatibility::IncompatibleType;
    }
    if (isAudioSignal(outPort.type)) {
        if (audioChannelCount(outPort.type, outPort.channels) != audioChannelCount(inPort.type, inPort.channels))
            return PortCompatibility::IncompatibleChannels;
    }
    return PortCompatibility::Compatible;
}

double clampParamReal(const ParamDescriptor& d, double real) {
    if (!std::isfinite(real)) return 0.0;
    if (d.type == GraphParamType::Boolean) return real >= 0.5 ? 1.0 : 0.0;
    if (d.type == GraphParamType::Enum) {
        const int n = static_cast<int>(d.enumValues.size());
        if (n <= 0) return 0.0;
        const double idx = std::floor(real + 0.5);
        return std::clamp(idx, 0.0, static_cast<double>(n - 1));
    }
    if (d.type == GraphParamType::Integer) {
        double v = std::floor(real + 0.5);
        v = std::clamp(v, d.minValue, d.maxValue);
        return v;
    }
    return std::clamp(real, d.minValue, d.maxValue);
}

double paramNormalize(const ParamDescriptor& d, double real) {
    if (!std::isfinite(real)) return 0.0;
    switch (d.type) {
        case GraphParamType::Boolean:
            return real >= 0.5 ? 1.0 : 0.0;
        case GraphParamType::Enum: {
            const int n = static_cast<int>(d.enumValues.size());
            if (n <= 1) return 0.0;
            const double idx = clampParamReal(d, real);
            return idx / static_cast<double>(n - 1);
        }
        case GraphParamType::Integer:
        case GraphParamType::Float: {
            const double v = clampParamReal(d, real);
            const double span = d.maxValue - d.minValue;
            if (span <= 0.0) return 0.0;
            if (d.scale == ParamScale::Logarithmic && d.minValue > 0.0 && d.maxValue > d.minValue) {
                return std::clamp(std::log(v / d.minValue) / std::log(d.maxValue / d.minValue), 0.0, 1.0);
            }
            return std::clamp((v - d.minValue) / span, 0.0, 1.0);
        }
    }
    return 0.0;
}

double paramDenormalize(const ParamDescriptor& d, double normalized) {
    if (!std::isfinite(normalized)) normalized = 0.0;
    normalized = std::clamp(normalized, 0.0, 1.0);
    switch (d.type) {
        case GraphParamType::Boolean:
            return normalized >= 0.5 ? 1.0 : 0.0;
        case GraphParamType::Enum: {
            const int n = static_cast<int>(d.enumValues.size());
            if (n <= 0) return 0.0;
            return clampParamReal(d, normalized * static_cast<double>(n - 1));
        }
        case GraphParamType::Integer:
        case GraphParamType::Float: {
            if (d.maxValue <= d.minValue) return d.minValue;
            double v = d.minValue;
            if (d.scale == ParamScale::Logarithmic && d.minValue > 0.0 && d.maxValue > d.minValue) {
                v = d.minValue * std::pow(d.maxValue / d.minValue, normalized);
            } else {
                v = d.minValue + normalized * (d.maxValue - d.minValue);
            }
            return clampParamReal(d, v);
        }
    }
    return 0.0;
}

bool paramValueToReal(const ParamDescriptor& d, const ParamValue& v, double& outReal) {
    if (paramValueType(v) != d.type) return false;
    if (const auto* f = std::get_if<double>(&v)) {
        if (!std::isfinite(*f)) return false;
        outReal = clampParamReal(d, *f);
        return true;
    }
    if (const auto* i = std::get_if<int64_t>(&v)) {
        outReal = clampParamReal(d, static_cast<double>(*i));
        return true;
    }
    if (const auto* b = std::get_if<bool>(&v)) {
        outReal = *b ? 1.0 : 0.0;
        return true;
    }
    const std::string& s = std::get<std::string>(v);
    for (size_t idx = 0; idx < d.enumValues.size(); ++idx) {
        if (d.enumValues[idx].value == s) {
            outReal = static_cast<double>(idx);
            return true;
        }
    }
    return false;
}

ParamValue paramValueFromReal(const ParamDescriptor& d, double real) {
    const double clamped = clampParamReal(d, real);
    switch (d.type) {
        case GraphParamType::Float: return clamped;
        case GraphParamType::Integer: return static_cast<int64_t>(std::llround(clamped));
        case GraphParamType::Boolean: return clamped >= 0.5;
        case GraphParamType::Enum: {
            const int idx = static_cast<int>(std::llround(clamped));
            if (idx >= 0 && idx < static_cast<int>(d.enumValues.size())) return d.enumValues[static_cast<size_t>(idx)].value;
            return std::string();
        }
    }
    return 0.0;
}

ParamValue defaultParamValue(const ParamDescriptor& d) {
    if (paramValueType(d.defaultValue) == d.type) return d.defaultValue;
    double real = 0.0;
    if (!paramValueToReal(d, d.defaultValue, real)) real = d.minValue;
    return paramValueFromReal(d, real);
}

bool validateParamValue(const ParamDescriptor& d, const ParamValue& v, GraphError& outError) {
    if (paramValueType(v) != d.type) {
        outError = makeGraphError("GRAPH_INVALID_PARAMETER_TYPE",
                                  "tipo de parámetro incorrecto para '" + d.id + "' (esperado " + toString(d.type) + ")",
                                  {}, {}, {}, d.id);
        return false;
    }
    if (const auto* f = std::get_if<double>(&v)) {
        if (!std::isfinite(*f)) {
            outError = makeGraphError("GRAPH_NON_FINITE_PARAMETER", "NaN/infinito en parámetro '" + d.id + "'", {}, {}, {}, d.id);
            return false;
        }
        if (*f < d.minValue || *f > d.maxValue) {
            outError = makeGraphError("GRAPH_PARAMETER_OUT_OF_RANGE",
                                      "parámetro '" + d.id + "' fuera de rango [" + std::to_string(d.minValue) + ", " +
                                          std::to_string(d.maxValue) + "]",
                                      {}, {}, {}, d.id);
            return false;
        }
        return true;
    }
    if (const auto* i = std::get_if<int64_t>(&v)) {
        const double dv = static_cast<double>(*i);
        if (!std::isfinite(dv)) {
            outError = makeGraphError("GRAPH_NON_FINITE_PARAMETER", "entero no finito en parámetro '" + d.id + "'", {}, {}, {}, d.id);
            return false;
        }
        if (dv < d.minValue || dv > d.maxValue) {
            outError = makeGraphError("GRAPH_PARAMETER_OUT_OF_RANGE", "parámetro '" + d.id + "' fuera de rango", {}, {}, {}, d.id);
            return false;
        }
        return true;
    }
    if (std::holds_alternative<bool>(v)) return true;
    const std::string& s = std::get<std::string>(v);
    for (const auto& opt : d.enumValues) if (opt.value == s) return true;
    outError = makeGraphError("GRAPH_INVALID_ENUM_VALUE", "valor enum inválido para '" + d.id + "'", {}, {}, {}, d.id);
    return false;
}

json::Value portDescriptorToJson(const PortDescriptor& p) {
    json::Value o = json::Value::object();
    o.set("portId", json::Value::str(p.id));
    o.set("name", json::Value::str(p.name));
    o.set("direction", json::Value::str(toString(p.direction)));
    o.set("signalType", json::Value::str(toString(p.type)));
    o.set("channels", json::Value::integer(isAudioSignal(p.type) ? audioChannelCount(p.type, p.channels) : 0));
    o.set("unit", json::Value::str(p.unit));
    o.set("minValue", json::Value::number(p.minValue));
    o.set("maxValue", json::Value::number(p.maxValue));
    o.set("polarity", json::Value::str(toString(p.polarity)));
    o.set("rate", json::Value::str(toString(p.rate)));
    o.set("scope", json::Value::str(toString(p.scope)));
    o.set("updateDivisor", json::Value::integer(p.updateDivisor));
    o.set("multiConnection", json::Value::boolean(p.multiConnection));
    o.set("defaultValue", json::Value::number(p.defaultValue));
    o.set("unconnectedBehavior", json::Value::str(toString(p.unconnected)));
    if (!p.semantic.empty()) o.set("semantic", json::Value::str(p.semantic));
    else o.set("semantic", json::Value::str(""));
    return o;
}

json::Value paramDescriptorToJson(const ParamDescriptor& p) {
    json::Value o = json::Value::object();
    o.set("paramId", json::Value::str(p.id));
    o.set("name", json::Value::str(p.name));
    o.set("type", json::Value::str(toString(p.type)));
    o.set("unit", json::Value::str(p.unit));
    o.set("minValue", json::Value::number(p.minValue));
    o.set("maxValue", json::Value::number(p.maxValue));
    o.set("defaultValue", paramValueToJson(defaultParamValue(p)));
    o.set("step", json::Value::number(p.step));
    o.set("scale", json::Value::str(toString(p.scale)));
    if (!p.enumValues.empty()) {
        json::Value opts = json::Value::array();
        for (const auto& e : p.enumValues) {
            json::Value eo = json::Value::object();
            eo.set("value", json::Value::str(e.value));
            eo.set("label", json::Value::str(e.label));
            opts.push(std::move(eo));
        }
        o.set("enumValues", std::move(opts));
    } else {
        o.set("enumValues", json::Value::array());
    }
    o.set("automatable", json::Value::boolean(p.automatable));
    o.set("modulable", json::Value::boolean(p.modulable));
    o.set("modulationDepth", json::Value::number(p.modulationDepth));
    o.set("smoothingMs", json::Value::number(p.smoothingMs));
    o.set("requiresRecompile", json::Value::boolean(p.requiresRecompile));
    o.set("description", json::Value::str(p.description));
    return o;
}

const PortDescriptor* NodeDescriptor::findPort(const std::string& portId) const {
    for (const auto& p : ports) if (p.id == portId) return &p;
    return nullptr;
}
const ParamDescriptor* NodeDescriptor::findParam(const std::string& paramId) const {
    for (const auto& p : parameters) if (p.id == paramId) return &p;
    return nullptr;
}

int64_t descriptorLatencySamples(const NodeDescriptor& d, const NodeInstance& node, bool bypass,
                                 int sampleRate) {
    if (bypass) {
        if (d.bypassBehavior == "pass_through_zero_latency") return 0;
        if (d.bypassBehavior != "pass_through_primary_input_to_output") return 0;
    }
    if (d.latencyMode == "param_latency_samples" && !d.latencyParamId.empty()) {
        const ParamDescriptor* p = d.findParam(d.latencyParamId);
        if (p) {
            const ParamValue* v = findNodeParameter(node, d.latencyParamId);
            const ParamValue val = v ? *v : defaultParamValue(*p);
            double real = 0.0;
            if (paramValueToReal(*p, val, real)) {
                if (d.latencyParamIsMilliseconds) real = real * static_cast<double>(sampleRate > 0 ? sampleRate : 48000) / 1000.0;
                return std::max<int64_t>(0, static_cast<int64_t>(std::llround(real)));
            }
        }
        return 0;
    }
    if (d.fixedLatencySamples > 0) return d.fixedLatencySamples;
    if (d.fixedLatencyMs > 0.0)
        return std::max<int64_t>(0, static_cast<int64_t>(std::llround(d.fixedLatencyMs * static_cast<double>(sampleRate > 0 ? sampleRate : 48000) / 1000.0)));
    return 0;
}

json::Value nodeDescriptorToJson(const NodeDescriptor& d) {
    json::Value o = json::Value::object();
    o.set("descriptorSchemaVersion", json::Value::integer(kDescriptorSchemaVersion));
    o.set("typeId", json::Value::str(d.typeId));
    o.set("typeVersion", json::Value::integer(d.version));
    o.set("name", json::Value::str(d.name));
    o.set("category", json::Value::str(d.category));
    o.set("description", json::Value::str(d.description));
    json::Value ports = json::Value::array();
    for (const auto& p : d.ports) ports.push(portDescriptorToJson(p));
    o.set("ports", std::move(ports));
    json::Value params = json::Value::array();
    for (const auto& p : d.parameters) params.push(paramDescriptorToJson(p));
    o.set("parameters", std::move(params));
    json::Value caps = json::Value::array();
    for (const auto& c : d.capabilities) caps.push(json::Value::str(c));
    o.set("capabilities", std::move(caps));
    o.set("supportsBypass", json::Value::boolean(d.supportsBypass));
    o.set("bypassBehavior", json::Value::str(d.bypassBehavior));
    json::Value latency = json::Value::object();
    latency.set("mode", json::Value::str(d.latencyMode));
    latency.set("paramId", json::Value::str(d.latencyParamId));
    latency.set("fixedSamples", json::Value::integer(d.fixedLatencySamples));
    if (d.fixedLatencyMs > 0.0) latency.set("fixedMs", json::Value::number(d.fixedLatencyMs));
    if (d.latencyParamIsMilliseconds) latency.set("paramIsMilliseconds", json::Value::boolean(true));
    latency.set("unit", json::Value::str("samples"));
    o.set("latency", std::move(latency));
    json::Value reqs = json::Value::array();
    for (const auto& r : d.requirements) reqs.push(json::Value::str(r));
    o.set("requirements", std::move(reqs));
    json::Value restrictions = json::Value::array();
    for (const auto& r : d.restrictions) restrictions.push(json::Value::str(r));
    o.set("restrictions", std::move(restrictions));
    o.set("runtimeAvailable", json::Value::boolean(d.runtimeAvailable));
    // Coste estimado: no se publica porque 2B.4 no tiene una metodología de
    // coste validada por tipo/nodo; los benchmarks reales están en evidencia.
    o.set("estimatedCost", json::Value::null());
    return o;
}

struct NodeRegistry::Impl {
    std::vector<NodeDescriptor> descriptors;
};

NodeRegistry::NodeRegistry() : impl_(new Impl()) {
    registerBuiltinNodeDescriptors(*this);
    registerRoutingNodeDescriptors(*this);
    registerFxNodeDescriptors(*this);
}
NodeRegistry::~NodeRegistry() { delete impl_; }
NodeRegistry::NodeRegistry(const NodeRegistry& other) : impl_(new Impl(*other.impl_)) {}
NodeRegistry& NodeRegistry::operator=(const NodeRegistry& other) {
    if (this != &other) *impl_ = *other.impl_;
    return *this;
}
NodeRegistry::NodeRegistry(NodeRegistry&& other) noexcept : impl_(other.impl_) { other.impl_ = nullptr; }
NodeRegistry& NodeRegistry::operator=(NodeRegistry&& other) noexcept {
    if (this != &other) {
        delete impl_;
        impl_ = other.impl_;
        other.impl_ = nullptr;
    }
    return *this;
}

bool NodeRegistry::registerDescriptor(NodeDescriptor d, bool runtimeAvailable) {
    if (!impl_ || !isValidTypeId(d.typeId) || d.version <= 0 || d.name.empty()) return false;
    for (const auto& existing : impl_->descriptors) {
        if (existing.typeId == d.typeId && existing.version == d.version) return false;
    }
    if (d.ports.size() > static_cast<size_t>(kMaxNodePorts)) return false;
    if (d.parameters.size() > static_cast<size_t>(kMaxNodeParameters)) return false;
    std::set<std::string> portIds;
    for (const auto& p : d.ports) {
        if (!isValidIdentifier(p.id) || !portIds.insert(p.id).second) return false;
        if (isAudioSignal(p.type) && p.channels < 1) return false;
    }
    std::set<std::string> paramIds;
    for (const auto& p : d.parameters) {
        if (!isValidIdentifier(p.id) || !paramIds.insert(p.id).second) return false;
    }
    d.runtimeAvailable = runtimeAvailable;
    impl_->descriptors.push_back(std::move(d));
    return true;
}

const NodeDescriptor* NodeRegistry::find(const std::string& typeId, int version) const {
    if (!impl_) return nullptr;
    for (const auto& d : impl_->descriptors) {
        if (d.typeId == typeId && d.version == version) return &d;
    }
    return nullptr;
}

std::vector<const NodeDescriptor*> NodeRegistry::list() const {
    std::vector<const NodeDescriptor*> out;
    if (!impl_) return out;
    for (const auto& d : impl_->descriptors) out.push_back(&d);
    std::sort(out.begin(), out.end(), [](const NodeDescriptor* a, const NodeDescriptor* b) {
        if (a->typeId != b->typeId) return a->typeId < b->typeId;
        return a->version < b->version;
    });
    return out;
}

json::Value NodeRegistry::listJson(size_t offset, size_t limit, size_t* totalOut) const {
    auto all = list();
    if (totalOut) *totalOut = all.size();
    if (limit == 0 || limit > 100) limit = 100;
    json::Value root = json::Value::object();
    root.set("descriptorSchemaVersion", json::Value::integer(kDescriptorSchemaVersion));
    root.set("total", json::Value::integer(static_cast<int64_t>(all.size())));
    root.set("offset", json::Value::integer(static_cast<int64_t>(offset)));
    root.set("limit", json::Value::integer(static_cast<int64_t>(limit)));
    json::Value arr = json::Value::array();
    for (size_t i = offset; i < all.size() && i < offset + limit; ++i) arr.push(describeJson(all[i]->typeId, all[i]->version).value_or(json::Value::object()));
    root.set("types", std::move(arr));
    return root;
}

std::optional<json::Value> NodeRegistry::describeJson(const std::string& typeId, int version) const {
    const NodeDescriptor* d = find(typeId, version);
    if (!d) return std::nullopt;
    return nodeDescriptorToJson(*d);
}

} // namespace daw::graph
