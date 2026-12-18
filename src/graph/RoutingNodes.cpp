// Nodos de dominio Routing (Fase 2B.5): descriptores y runtime generico.
// Representan pistas, buses, returns y master en el GraphDocument derivado del
// RoutingGraph del proyecto para reutilizar GraphValidation/GraphCompiler
// (orden topologico, PDD/PDC por arista, diagnostico y fingerprint).
#include "graph/BuiltinNodes.hpp"
#include "graph/NodeRuntimeInternal.hpp"
#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace daw::graph {
namespace {

PortDescriptor routingAudioPort(const std::string& id, const std::string& name, PortDirection dir,
                                bool multi = false, bool sidechain = false) {
    PortDescriptor p;
    p.id = id;
    p.name = name;
    p.direction = dir;
    p.type = SignalType::AudioStereo;
    p.channels = 2;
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
    if (sidechain) p.semantic = "sidechain";
    return p;
}

ParamDescriptor routingLatencyParam() {
    ParamDescriptor p;
    p.id = "latencySamples";
    p.name = "Chain Latency";
    p.type = GraphParamType::Integer;
    p.unit = "samples";
    p.minValue = 0.0;
    p.maxValue = 192000.0;
    p.defaultValue = static_cast<int64_t>(0);
    p.step = 1.0;
    p.scale = ParamScale::Linear;
    p.automatable = false;
    p.modulable = false;
    p.requiresRecompile = true;
    return p;
}

NodeDescriptor routingDescriptor(const std::string& typeId, const std::string& name, const std::string& desc) {
    NodeDescriptor d;
    d.typeId = typeId;
    d.version = 1;
    d.name = name;
    d.category = "Routing";
    d.description = desc;
    d.supportsBypass = false;
    d.bypassBehavior = "not_supported";
    d.latencyMode = "param_latency_samples";
    d.latencyParamId = "latencySamples";
    d.fixedLatencySamples = 0;
    d.runtimeAvailable = true;
    d.ports = {
        routingAudioPort("in", "Audio In", PortDirection::Input, true),
        routingAudioPort("sidechain", "Sidechain In", PortDirection::Input, true, true),
        routingAudioPort("out", "Audio Out", PortDirection::Output, false),
    };
    d.parameters = {routingLatencyParam()};
    d.capabilities = {"audio", "routing", "realtime", "offline", "pdc", "latency"};
    d.restrictions = {"nodo de dominio routing; no es un efecto de audio generico",
                      "el feedback libre no esta permitido en el RoutingGraph del proyecto"};
    return d;
}

class RoutingNodeRuntime final : public internal::NodeRuntime {
public:
    bool prepare(const internal::NodeRuntimeInit& init, std::string& error) override {
        if (!init.compiledNode) { error = "nodo routing sin plan"; return false; }
        int64_t lat = 0;
        for (const auto& p : init.compiledNode->params) {
            if (p.id == "latencySamples") lat = static_cast<int64_t>(std::llround(p.initialReal));
        }
        latency_ = std::max<int64_t>(0, lat);
        maxFrames_ = std::max(1, init.maxBlockFrames);
        if (latency_ > 0) {
            buf_.assign(static_cast<size_t>(latency_) * 2u, 0.0f);
            write_ = 0;
        } else {
            buf_.clear();
            write_ = 0;
        }
        return true;
    }
    void reset() override {
        std::fill(buf_.begin(), buf_.end(), 0.0f);
        write_ = 0;
    }
    void process(const internal::NodeProcessContext& ctx) override {
        float* out = ctx.floatOutput(0);
        if (!out) return;
        const int n = std::max(0, ctx.frames);
        std::fill(out, out + static_cast<size_t>(n) * 2u, 0.0f);
        // Suma todas las conexiones de entrada 'in' (multiConnection). El
        // GraphRuntime expone la primera fuente por floatInput; para el resto
        // se usa eventInputConnectionCount como numero de conexiones y se
        // reconstruye mediante el contexto extendido no disponible aqui; el
        // runtime de proyecto (GraphMixEngine) es quien ejecuta la mezcla real.
        // Este runtime generico realiza passthrough de la primera entrada y
        // aplica la latencia declarada, suficiente para validar el plan.
        const float* in = ctx.floatInput(0);
        if (in) std::memcpy(out, in, static_cast<size_t>(n) * 2u * sizeof(float));
        if (latency_ > 0 && !buf_.empty()) {
            const size_t ring = static_cast<size_t>(latency_);
            for (int f = 0; f < n; ++f) {
                const size_t r = (write_ + static_cast<size_t>(f)) % ring;
                const size_t o = static_cast<size_t>(f) * 2u;
                float dl = buf_[r * 2u];
                float dr = buf_[r * 2u + 1u];
                buf_[r * 2u] = out[o];
                buf_[r * 2u + 1u] = out[o + 1u];
                out[o] = dl;
                out[o + 1u] = dr;
            }
            write_ = (write_ + static_cast<size_t>(n)) % ring;
        }
    }

private:
    int64_t latency_ = 0;
    int maxFrames_ = 512;
    std::vector<float> buf_;
    size_t write_ = 0;
};

} // namespace

void registerRoutingNodeDescriptors(NodeRegistry& registry) {
    registry.registerDescriptor(routingDescriptor(
        "routing.track", "Routing Track",
        "Nodo de pista (fuente post-FX) en el RoutingGraph del proyecto."), true);
    registry.registerDescriptor(routingDescriptor(
        "routing.bus", "Routing Bus",
        "Nodo de bus que suma entradas y aplica su cadena/fader antes de salir."), true);
    registry.registerDescriptor(routingDescriptor(
        "routing.return", "Routing Return",
        "Nodo de retorno auxiliar (bus especializado) con cadena propia."), true);
    registry.registerDescriptor(routingDescriptor(
        "routing.master", "Routing Master",
        "Nodo sumidero master del proyecto; salida al dispositivo/WAV."), true);
}

std::unique_ptr<internal::NodeRuntime> createRoutingNodeRuntime(const std::string& typeId, std::string& error) {
    if (typeId == "routing.track" || typeId == "routing.bus" || typeId == "routing.return" ||
        typeId == "routing.master") {
        return std::make_unique<RoutingNodeRuntime>();
    }
    error = "tipo routing sin runtime: " + typeId;
    return nullptr;
}

bool isRoutingNodeType(const std::string& typeId) {
    return typeId == "routing.track" || typeId == "routing.bus" || typeId == "routing.return" ||
           typeId == "routing.master";
}

} // namespace daw::graph
