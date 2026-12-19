#include "graph/GraphCompiler.hpp"
#include "graph/GraphValidation.hpp"
#include "graph/BuiltinNodes.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <queue>
#include <set>
#include <sstream>

namespace daw::graph {
namespace {

bool cancelled(const CompileOptions& o) {
    return o.cancelRequested && o.cancelRequested->load(std::memory_order_relaxed);
}

struct Hasher {
    uint64_t h = 1469598103934665603ull;
    void bytes(const void* data, size_t n) {
        const auto* p = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < n; ++i) {
            h ^= static_cast<uint64_t>(p[i]);
            h *= 1099511628211ull;
        }
    }
    void str(const std::string& s) {
        uint64_t n = s.size();
        bytes(&n, sizeof(n));
        bytes(s.data(), s.size());
    }
    void u64(uint64_t v) { bytes(&v, sizeof(v)); }
};

const SubgraphDefinition* findSubgraph(const GraphDocument& doc, const std::string& id) {
    for (const auto& s : doc.subgraphs) if (s.subgraphId == id) return &s;
    return nullptr;
}

std::vector<PortDescriptor> portsOf(const NodeDescriptor& d, PortDirection dir) {
    std::vector<PortDescriptor> out;
    for (const auto& p : d.ports) if (p.direction == dir) out.push_back(p);
    return out;
}

std::vector<std::pair<std::string, ParamValue>> effectiveParams(const NodeInstance& n, const NodeDescriptor& d) {
    std::vector<std::pair<std::string, ParamValue>> out;
    out.reserve(d.parameters.size());
    for (const auto& p : d.parameters) {
        ParamValue v = defaultParamValue(p);
        if (const ParamValue* set = findNodeParameter(n, p.id)) v = *set;
        out.emplace_back(p.id, std::move(v));
    }
    return out;
}

int portIndexInDescriptor(const NodeDescriptor& d, bool input, const std::string& portId) {
    int idx = 0;
    for (const auto& p : d.ports) {
        if (p.direction != (input ? PortDirection::Input : PortDirection::Output)) continue;
        if (p.id == portId) return idx;
        ++idx;
    }
    return -1;
}

struct ExpandedState {
    const GraphDocument& doc;
    const CompileOptions& opt;
    std::vector<GraphError> errors;
    std::vector<NodeInstance> nodes;
    std::vector<Connection> connections;
    std::vector<AutomationLane> lanes;
    std::map<std::string, std::map<std::string, ParamValue>> overrides;
    int subgraphInstancesExpanded = 0;
    int maxDepthUsed = 0;
    bool cancelHit = false;
};

void addExpansionError(ExpandedState& st, const std::string& code, const std::string& msg, const std::string& nodeId = {},
                       const std::string& edgeId = {}) {
    GraphError e = makeGraphError(code, msg, nodeId, edgeId);
    e.graphId = st.doc.graphId;
    st.errors.push_back(std::move(e));
}

const NodeInstance* findGraphNode(const GraphDefinition& g, const std::string& id) {
    for (const auto& n : g.nodes) if (n.nodeId == id) return &n;
    return nullptr;
}

std::pair<std::string, std::string> resolveEndpoint(ExpandedState& st, const std::string& prefix, const GraphDefinition& g,
                                                    const std::string& nodeId, const std::string& portId,
                                                    bool output, int depth) {
    if (depth > st.opt.maxSubgraphDepth + 2) {
        addExpansionError(st, "GRAPH_SUBGRAPH_DEPTH_EXCEEDED", "profundidad de subgrafos excedida al resolver puerto");
        return {};
    }
    const NodeInstance* node = findGraphNode(g, nodeId);
    if (!node) {
        addExpansionError(st, "GRAPH_NODE_NOT_FOUND", "nodo inexistente durante expansión: " + nodeId);
        return {};
    }
    if (!isSubgraphTypeId(node->typeId)) return {prefix + nodeId, portId};
    const std::string sid = subgraphIdFromType(node->typeId);
    const SubgraphDefinition* def = findSubgraph(st.doc, sid);
    if (!def) {
        addExpansionError(st, "GRAPH_SUBGRAPH_NOT_FOUND", "subgrafo inexistente: " + sid, prefix + nodeId);
        return {};
    }
    if (node->typeVersion != def->subgraphVersion) {
        addExpansionError(st, "GRAPH_SUBGRAPH_UNSUPPORTED_VERSION", "versión de subgrafo no soportada: " + sid,
                          prefix + nodeId);
        return {};
    }
    const auto& mappings = output ? def->publicOutputs : def->publicInputs;
    for (const auto& pp : mappings) {
        if (pp.portId == portId) {
            const std::string innerPrefix = prefix + nodeId + "/";
            return resolveEndpoint(st, innerPrefix, def->graph, pp.innerNodeId, pp.innerPortId, output, depth + 1);
        }
    }
    addExpansionError(st, "GRAPH_SUBGRAPH_INTERFACE_INVALID",
                      "puerto público '" + portId + "' no existe en subgrafo '" + sid + "'", prefix + nodeId);
    return {};
}

std::pair<std::string, std::string> resolveExposedParam(ExpandedState& st, const std::string& prefix,
                                                        const GraphDefinition& g, const std::string& nodeId,
                                                        const std::string& paramId, int depth) {
    if (depth > st.opt.maxSubgraphDepth + 2) {
        addExpansionError(st, "GRAPH_SUBGRAPH_DEPTH_EXCEEDED", "profundidad de subgrafos excedida al resolver parámetro");
        return {};
    }
    const NodeInstance* node = findGraphNode(g, nodeId);
    if (!node) {
        addExpansionError(st, "GRAPH_NODE_NOT_FOUND", "nodo inexistente durante expansión: " + nodeId);
        return {};
    }
    if (!isSubgraphTypeId(node->typeId)) return {prefix + nodeId, paramId};
    const std::string sid = subgraphIdFromType(node->typeId);
    const SubgraphDefinition* def = findSubgraph(st.doc, sid);
    if (!def) {
        addExpansionError(st, "GRAPH_SUBGRAPH_NOT_FOUND", "subgrafo inexistente: " + sid, prefix + nodeId);
        return {};
    }
    for (const auto& ep : def->exposedParameters) {
        if (ep.paramId == paramId) {
            return resolveExposedParam(st, prefix + nodeId + "/", def->graph, ep.innerNodeId, ep.innerParameterId,
                                       depth + 1);
        }
    }
    addExpansionError(st, "GRAPH_SUBGRAPH_INTERFACE_INVALID",
                      "parámetro expuesto '" + paramId + "' no existe en subgrafo '" + sid + "'", prefix + nodeId);
    return {};
}

void expandDefinition(ExpandedState& st, const GraphDefinition& g, const std::string& prefix, int depth) {
    if (cancelled(st.opt)) {
        st.cancelHit = true;
        return;
    }
    st.maxDepthUsed = std::max(st.maxDepthUsed, depth);
    for (const auto& node : g.nodes) {
        if (cancelled(st.opt)) {
            st.cancelHit = true;
            return;
        }
        if (!isSubgraphTypeId(node.typeId)) {
            if (st.nodes.size() >= static_cast<size_t>(st.opt.maxExpandedNodes)) {
                addExpansionError(st, "GRAPH_LIMIT_EXPANDED_NODES", "la expansión de subgrafos excede el máximo de nodos",
                                  prefix + node.nodeId);
                return;
            }
            NodeInstance flat = node;
            // Conservar parámetros explícitos; los defaults se aplican al compilar.
            flat.nodeId = prefix + node.nodeId;
            st.nodes.push_back(std::move(flat));
            continue;
        }
        const std::string sid = subgraphIdFromType(node.typeId);
        const SubgraphDefinition* def = findSubgraph(st.doc, sid);
        if (!def) {
            addExpansionError(st, "GRAPH_SUBGRAPH_NOT_FOUND", "subgrafo inexistente: " + sid, prefix + node.nodeId);
            return;
        }
        if (node.typeVersion != def->subgraphVersion) {
            addExpansionError(st, "GRAPH_SUBGRAPH_UNSUPPORTED_VERSION", "versión de subgrafo no soportada: " + sid,
                              prefix + node.nodeId);
            return;
        }
        if (depth + 1 > st.opt.maxSubgraphDepth) {
            addExpansionError(st, "GRAPH_SUBGRAPH_DEPTH_EXCEEDED", "profundidad máxima de subgrafos excedida",
                              prefix + node.nodeId);
            return;
        }
        const std::string innerPrefix = prefix + node.nodeId + "/";
        ++st.subgraphInstancesExpanded;
        expandDefinition(st, def->graph, innerPrefix, depth + 1);
        if (st.cancelHit) return;
        // Parámetros del nodo instancia -> parámetros expuestos internos.
        for (const auto& kv : node.parameters) {
            const SubgraphExposedParameter* match = nullptr;
            for (const auto& ep : def->exposedParameters) {
                if (ep.paramId == kv.first) {
                    match = &ep;
                    break;
                }
            }
            if (!match) {
                addExpansionError(st, "GRAPH_UNKNOWN_PARAMETER",
                                  "parámetro desconocido '" + kv.first + "' en instancia de subgrafo", prefix + node.nodeId);
                continue;
            }
            auto target = resolveExposedParam(st, innerPrefix, def->graph, match->innerNodeId, match->innerParameterId, depth + 1);
            if (target.first.empty()) continue;
            st.overrides[target.first][target.second] = kv.second;
        }
    }
    for (const auto& c : g.connections) {
        if (cancelled(st.opt)) {
            st.cancelHit = true;
            return;
        }
        auto from = resolveEndpoint(st, prefix, g, c.from.nodeId, c.from.portId, true, depth);
        auto to = resolveEndpoint(st, prefix, g, c.to.nodeId, c.to.portId, false, depth);
        if (from.first.empty() || to.first.empty()) continue;
        Connection flat = c;
        flat.edgeId = prefix + c.edgeId;
        flat.from = {from.first, from.second};
        flat.to = {to.first, to.second};
        st.connections.push_back(std::move(flat));
    }
    for (const auto& lane : g.automation) {
        if (cancelled(st.opt)) {
            st.cancelHit = true;
            return;
        }
        const NodeInstance* targetNode = findGraphNode(g, lane.nodeId);
        if (!targetNode) {
            addExpansionError(st, "GRAPH_NODE_NOT_FOUND", "automatización referencia nodo inexistente", prefix + lane.nodeId);
            continue;
        }
        std::string targetNodeId = prefix + lane.nodeId;
        std::string targetParamId = lane.paramId;
        if (isSubgraphTypeId(targetNode->typeId)) {
            const std::string sid = subgraphIdFromType(targetNode->typeId);
            const SubgraphDefinition* def = findSubgraph(st.doc, sid);
            if (!def) {
                addExpansionError(st, "GRAPH_SUBGRAPH_NOT_FOUND", "subgrafo inexistente: " + sid, prefix + lane.nodeId);
                continue;
            }
            const SubgraphExposedParameter* match = nullptr;
            for (const auto& ep : def->exposedParameters) {
                if (ep.paramId == lane.paramId) {
                    match = &ep;
                    break;
                }
            }
            if (!match) {
                addExpansionError(st, "GRAPH_SUBGRAPH_INTERFACE_INVALID",
                                  "automatización sobre parámetro no expuesto '" + lane.paramId + "'", prefix + lane.nodeId);
                continue;
            }
            auto target = resolveExposedParam(st, prefix + lane.nodeId + "/", def->graph, match->innerNodeId,
                                              match->innerParameterId, depth + 1);
            if (target.first.empty()) continue;
            targetNodeId = target.first;
            targetParamId = target.second;
        }
        AutomationLane flat = lane;
        flat.laneId = prefix + lane.laneId;
        flat.nodeId = targetNodeId;
        flat.paramId = targetParamId;
        st.lanes.push_back(std::move(flat));
    }
}

} // namespace

CompileResult compileGraph(const GraphDocument& doc, const NodeRegistry& registry, const CompileOptions& options) {
    CompileResult result;
    auto fail = [&](const GraphError& e) {
        result.ok = false;
        result.errors.push_back(e);
        return result;
    };
    if (cancelled(options)) {
        result.cancelled = true;
        fail(makeGraphError("GRAPH_COMPILE_CANCELLED", "compilación cancelada"));
        return result;
    }
    const int effectiveMaxFrames = options.maxBlockFrames > 0 ? options.maxBlockFrames : doc.processing.maxBlockFrames;
    const int effectiveMaxEvents = options.maxEventsPerBlock > 0 ? options.maxEventsPerBlock : doc.processing.maxEventsPerBlock;
    if (options.sampleRate < 8000 || options.sampleRate > 384000) {
        fail(makeGraphError("GRAPH_INVALID_PROCESSING_CONFIG", "sampleRate fuera de rango [8000,384000]"));
        return result;
    }
    if (effectiveMaxFrames < 1 || effectiveMaxFrames > 8192) {
        fail(makeGraphError("GRAPH_INVALID_PROCESSING_CONFIG", "maxBlockFrames fuera de rango"));
        return result;
    }
    if (effectiveMaxEvents < 1 || effectiveMaxEvents > 65536) {
        fail(makeGraphError("GRAPH_INVALID_PROCESSING_CONFIG", "maxEventsPerBlock fuera de rango"));
        return result;
    }

    ValidationOptions vopt;
    vopt.maxNodes = options.maxNodes;
    vopt.maxConnections = options.maxConnections;
    vopt.maxSubgraphs = options.maxSubgraphs;
    vopt.maxSubgraphDepth = options.maxSubgraphDepth;
    vopt.maxExpandedNodes = options.maxExpandedNodes;
    vopt.sampleRate = options.sampleRate;
    vopt.maxBlockFrames = effectiveMaxFrames;
    vopt.maxEventsPerBlock = effectiveMaxEvents;
    vopt.maxMemoryBytes = options.maxMemoryBytes;
    vopt.cancelRequested = options.cancelRequested;
    ValidationResult vr = validateGraphDocument(doc, registry, vopt);
    if (!vr.valid) {
        result.errors = vr.errors;
        result.cancelled = false;
        for (const auto& e : result.errors) if (e.code == "GRAPH_COMPILE_CANCELLED") result.cancelled = true;
        return result;
    }
    result.warnings = vr.warnings;

    // Expansión de subgrafos con namespacing y aplicación de parámetros expuestos.
    ExpandedState st{doc, options, {}, {}, {}, {}, {}, 0, 0, false};
    expandDefinition(st, doc.graph, "", 0);
    if (st.cancelHit || cancelled(options)) {
        result.cancelled = true;
        fail(makeGraphError("GRAPH_COMPILE_CANCELLED", "compilación cancelada"));
        return result;
    }
    if (!st.errors.empty()) {
        result.errors = std::move(st.errors);
        return result;
    }
    if (static_cast<int>(st.nodes.size()) > options.maxExpandedNodes) {
        fail(makeGraphError("GRAPH_LIMIT_EXPANDED_NODES", "la expansión excede maxExpandedNodes"));
        return result;
    }
    if (static_cast<int>(st.connections.size()) > options.maxConnections) {
        fail(makeGraphError("GRAPH_LIMIT_CONNECTIONS", "la expansión excede maxConnections"));
        return result;
    }
    // Aplicar overrides de parámetros expuestos a nodos hoja.
    for (const auto& kv : st.overrides) {
        for (auto& n : st.nodes) {
            if (n.nodeId != kv.first) continue;
            for (const auto& pv : kv.second) {
                bool replaced = false;
                for (auto& existing : n.parameters) {
                    if (existing.first == pv.first) {
                        existing.second = pv.second;
                        replaced = true;
                        break;
                    }
                }
                if (!replaced) n.parameters.emplace_back(pv.first, pv.second);
            }
        }
    }

    // Validar el grafo expandido (detecta conflictos en fronteras de subgrafo,
    // doble excitación de entradas, tipos, parámetros, ciclos...).
    GraphDocument flatDoc;
    flatDoc.schemaVersion = doc.schemaVersion;
    flatDoc.graphId = doc.graphId;
    flatDoc.name = doc.name;
    flatDoc.graphVersion = doc.graphVersion;
    flatDoc.domain = doc.domain;
    flatDoc.processing = doc.processing;
    flatDoc.graph.nodes = st.nodes;
    flatDoc.graph.connections = st.connections;
    flatDoc.graph.automation = st.lanes;
    ValidationOptions fopt = vopt;
    fopt.maxNodes = options.maxExpandedNodes;
    fopt.maxConnections = options.maxConnections;
    fopt.allowNamespacedIds = true;
    ValidationResult fvr = validateGraphDocument(flatDoc, registry, fopt);
    if (!fvr.valid) {
        result.errors = fvr.errors;
        for (const auto& e : result.errors) if (e.code == "GRAPH_COMPILE_CANCELLED") result.cancelled = true;
        return result;
    }

    // Resolver descriptores y construir nodos en orden topológico determinista.
    std::map<std::string, int> flatIndexById;
    for (size_t i = 0; i < flatDoc.graph.nodes.size(); ++i) flatIndexById[flatDoc.graph.nodes[i].nodeId] = static_cast<int>(i);
    std::vector<const NodeDescriptor*> descByFlat(flatDoc.graph.nodes.size(), nullptr);
    for (size_t i = 0; i < flatDoc.graph.nodes.size(); ++i) {
        const NodeInstance& n = flatDoc.graph.nodes[i];
        descByFlat[i] = registry.find(n.typeId, n.typeVersion);
        if (!descByFlat[i]) {
            fail(makeGraphError("GRAPH_UNKNOWN_NODE_TYPE", "descriptor perdido tras validación: " + n.typeId, n.nodeId));
            return result;
        }
    }

    // Topológico sobre aristas no-feedback; cola ordenada por nodeId para
    // determinismo independiente del orden de edición.
    std::map<std::string, std::vector<std::string>> dagAdj;
    std::map<std::string, int> indeg;
    for (const auto& n : flatDoc.graph.nodes) indeg[n.nodeId] = 0;
    for (const auto& c : flatDoc.graph.connections) {
        if (c.feedback) continue;
        dagAdj[c.from.nodeId].push_back(c.to.nodeId);
        indeg[c.to.nodeId] += 1;
    }
    std::priority_queue<std::string, std::vector<std::string>, std::greater<std::string>> ready;
    for (const auto& kv : indeg) if (kv.second == 0) ready.push(kv.first);
    std::vector<std::string> topoOrder;
    while (!ready.empty()) {
        std::string u = ready.top();
        ready.pop();
        topoOrder.push_back(u);
        for (const auto& v : dagAdj[u]) {
            if (--indeg[v] == 0) ready.push(v);
        }
    }
    if (topoOrder.size() != flatDoc.graph.nodes.size()) {
        fail(makeGraphError("GRAPH_CYCLE_NOT_ALLOWED", "ciclo sin feedback explícito durante orden topológico"));
        return result;
    }
    std::map<std::string, int> topoIndex;
    for (size_t i = 0; i < topoOrder.size(); ++i) topoIndex[topoOrder[i]] = static_cast<int>(i);

    auto compiled = std::make_shared<CompiledGraph>();
    compiled->schemaVersion = doc.schemaVersion;
    compiled->graphId = doc.graphId;
    compiled->name = doc.name;
    compiled->domain = doc.domain;
    compiled->sampleRate = options.sampleRate;
    compiled->maxBlockFrames = effectiveMaxFrames;
    compiled->maxEventsPerBlock = effectiveMaxEvents;
    compiled->maxChannels = std::max(1, options.maxChannels);
    compiled->pdcEnabled = options.applyPdc && doc.processing.pdcEnabled;
    compiled->expandedNodeCount = static_cast<int>(topoOrder.size());
    compiled->expandedSubgraphCount = st.subgraphInstancesExpanded;
    compiled->maxSubgraphDepthUsed = st.maxDepthUsed;
    compiled->warnings.clear();
    compiled->nodes.resize(topoOrder.size());

    size_t stateMemory = 0;
    Hasher hasher;

    for (size_t oi = 0; oi < topoOrder.size(); ++oi) {
        const std::string& nodeId = topoOrder[oi];
        const NodeInstance& src = flatDoc.graph.nodes[static_cast<size_t>(flatIndexById[nodeId])];
        const NodeDescriptor& d = *descByFlat[static_cast<size_t>(flatIndexById[nodeId])];
        CompiledNode cn;
        cn.nodeId = nodeId;
        cn.typeId = src.typeId;
        cn.name = src.name;
        cn.typeVersion = src.typeVersion;
        cn.bypass = src.bypass;
        // Parámetros efectivos (defaults + explícitos ya con overrides).
        NodeInstance effective = src;
        for (const auto& pd : d.parameters) {
            if (!findNodeParameter(effective, pd.id)) effective.parameters.emplace_back(pd.id, defaultParamValue(pd));
        }
        for (const auto& pd : d.parameters) {
            CompiledParam cp;
            cp.id = pd.id;
            cp.descriptor = pd;
            const ParamValue* set = findNodeParameter(effective, pd.id);
            cp.initialValue = set ? *set : defaultParamValue(pd);
            double real = 0.0;
            if (!paramValueToReal(pd, cp.initialValue, real)) {
                fail(makeGraphError("GRAPH_INVALID_PARAMETER_TYPE", "parámetro inválido al compilar", nodeId, {}, {}, pd.id));
                return result;
            }
            cp.initialReal = real;
            cn.params.push_back(std::move(cp));
        }
        cn.inputPorts.clear();
        for (const auto& p : portsOf(d, PortDirection::Input)) {
            CompiledPort cp;
            cp.id = p.id;
            cp.descriptor = p;
            cp.width = signalWidth(p.type, p.channels);
            if (cp.width > compiled->maxChannels) {
                fail(makeGraphError("GRAPH_CHANNEL_LIMIT_EXCEEDED", "puerto excede maxChannels", nodeId, {}, p.id));
                return result;
            }
            cn.inputPorts.push_back(std::move(cp));
        }
        cn.outputPorts.clear();
        for (const auto& p : portsOf(d, PortDirection::Output)) {
            CompiledPort cp;
            cp.id = p.id;
            cp.descriptor = p;
            cp.width = signalWidth(p.type, p.channels);
            if (cp.width > compiled->maxChannels) {
                fail(makeGraphError("GRAPH_CHANNEL_LIMIT_EXCEEDED", "puerto excede maxChannels", nodeId, {}, p.id));
                return result;
            }
            cn.outputPorts.push_back(std::move(cp));
        }
        cn.inputs.assign(cn.inputPorts.size(), CompiledInputBinding{});
        cn.declaredLatencySamples = descriptorLatencySamples(d, effective, src.bypass, options.sampleRate);
        cn.state = src.state;
        cn.isAudioOutput = (src.typeId == "io.audio_output" || src.typeId == "routing.master" ||
                            src.typeId == "fx.audio_output");
        if (cn.declaredLatencySamples > options.maxLatencySamples) {
            fail(makeGraphError("GRAPH_LATENCY_LIMIT_EXCEEDED", "latencia declarada excede maxLatencySamples", nodeId));
            return result;
        }
        // Estado interno + buffers de evento de salida.
        std::vector<std::pair<std::string, ParamValue>> effParams;
        for (const auto& p : cn.params) effParams.emplace_back(p.id, p.initialValue);
        stateMemory += estimateBuiltinNodeStateBytes(cn.typeId, effParams, options.sampleRate, effectiveMaxFrames,
                                                     effectiveMaxEvents);
        for (auto& out : cn.outputPorts) {
            if (isDiscreteSignal(out.descriptor.type)) {
                EventBufferPlan eb;
                eb.index = static_cast<int>(compiled->eventBuffers.size());
                eb.capacity = effectiveMaxEvents;
                eb.bytes = static_cast<size_t>(eb.capacity) * sizeof(MidiEvent);
                eb.owner = nodeId + ":" + out.id;
                out.eventBuffer = eb.index;
                compiled->eventBuffers.push_back(eb);
            }
        }
        // Huella acústica: identidad, tipo, bypass y parámetros (sin metadata).
        hasher.str(cn.nodeId);
        hasher.str(cn.typeId);
        hasher.u64(static_cast<uint64_t>(cn.typeVersion));
        hasher.u64(cn.bypass ? 1 : 0);
        if (cn.state.isObject() && !cn.state.asObject().empty()) hasher.str(json::stringify(cn.state));
        for (const auto& p : cn.params) {
            hasher.str(p.id);
            hasher.str(json::stringify(paramValueToJson(p.initialValue)));
        }
        compiled->nodes[oi] = std::move(cn);
    }

    // Conexiones: bindings de entrada, feedback y huella.
    for (size_t ci = 0; ci < flatDoc.graph.connections.size(); ++ci) {
        const Connection& c = flatDoc.graph.connections[ci];
        const int fi = topoIndex[c.from.nodeId];
        const int ti = topoIndex[c.to.nodeId];
        const NodeDescriptor& fd = *descByFlat[static_cast<size_t>(flatIndexById[c.from.nodeId])];
        const NodeDescriptor& td = *descByFlat[static_cast<size_t>(flatIndexById[c.to.nodeId])];
        const PortDescriptor* fp = fd.findPort(c.from.portId);
        const PortDescriptor* tp = td.findPort(c.to.portId);
        if (!fp || !tp) {
            fail(makeGraphError("GRAPH_PORT_NOT_FOUND", "puerto perdido tras validación", c.to.nodeId, c.edgeId, c.to.portId));
            return result;
        }
        const int fop = portIndexInDescriptor(fd, false, c.from.portId);
        const int tip = portIndexInDescriptor(td, true, c.to.portId);
        if (fop < 0 || tip < 0) {
            fail(makeGraphError("GRAPH_PORT_NOT_FOUND", "índice de puerto perdido", c.to.nodeId, c.edgeId, c.to.portId));
            return result;
        }
        CompiledConnection cc;
        cc.edgeId = c.edgeId;
        cc.fromNodeId = c.from.nodeId;
        cc.fromPortId = c.from.portId;
        cc.toNodeId = c.to.nodeId;
        cc.toPortId = c.to.portId;
        cc.fromNode = fi;
        cc.fromOutputPort = fop;
        cc.toNode = ti;
        cc.toInputPort = tip;
        cc.feedback = c.feedback;
        cc.feedbackGain = c.feedbackGain;
        const int connIndex = static_cast<int>(compiled->connections.size());
        compiled->connections.push_back(cc);
        CompiledNode& dest = compiled->nodes[static_cast<size_t>(ti)];
        CompiledInputBinding& binding = dest.inputs[static_cast<size_t>(tip)];
        binding.connected = true;
        binding.sources.push_back({fi, fop});
        if (cc.feedback) {
            FeedbackDelayPlan fb;
            fb.index = static_cast<int>(compiled->feedbackDelays.size());
            fb.connectionIndex = connIndex;
            fb.sourceNode = fi;
            fb.sourceOutputPort = fop;
            fb.width = compiled->nodes[static_cast<size_t>(fi)].outputPorts[static_cast<size_t>(fop)].width;
            fb.maxFrames = effectiveMaxFrames;
            fb.bytes = static_cast<size_t>(2) * fb.maxFrames * static_cast<size_t>(std::max(1, fb.width)) * sizeof(float);
            binding.feedbackIndex = fb.index;
            compiled->feedbackDelays.push_back(fb);
            compiled->hasFeedback = true;
        }
        hasher.str(cc.fromNodeId);
        hasher.str(cc.fromPortId);
        hasher.str(cc.toNodeId);
        hasher.str(cc.toPortId);
        hasher.u64(cc.feedback ? 1 : 0);
        uint64_t gainBits = 0;
        std::memcpy(&gainBits, &cc.feedbackGain, sizeof(gainBits));
        hasher.u64(gainBits);
    }

    // Planificación de latencia y PDC (solo aristas de audio no-feedback).
    std::vector<int64_t> inputArrival(compiled->nodes.size(), 0);
    for (size_t oi = 0; oi < compiled->nodes.size(); ++oi) {
        const CompiledNode& node = compiled->nodes[oi];
        int64_t maxIn = 0;
        if (!node.isAudioOutput) {
            for (const auto& b : node.inputs) {
                if (!b.connected || b.feedbackIndex >= 0) continue;
                for (const auto& s : b.sources) {
                    // La latencia solo se propaga por puertos de audio.
                    const CompiledNode& sn = compiled->nodes[static_cast<size_t>(s.sourceNode)];
                    if (s.sourceOutputPort < 0 || s.sourceOutputPort >= static_cast<int>(sn.outputPorts.size())) continue;
                    if (!isAudioSignal(sn.outputPorts[static_cast<size_t>(s.sourceOutputPort)].descriptor.type)) continue;
                    maxIn = std::max(maxIn, sn.outputArrivalSamples);
                }
            }
        } else {
            for (const auto& b : node.inputs) {
                if (!b.connected || b.feedbackIndex >= 0) continue;
                for (const auto& s : b.sources) {
                    const CompiledNode& sn = compiled->nodes[static_cast<size_t>(s.sourceNode)];
                    if (s.sourceOutputPort >= 0 && s.sourceOutputPort < static_cast<int>(sn.outputPorts.size()) &&
                        isAudioSignal(sn.outputPorts[static_cast<size_t>(s.sourceOutputPort)].descriptor.type)) {
                        maxIn = std::max(maxIn, sn.outputArrivalSamples);
                    }
                }
            }
        }
        inputArrival[oi] = maxIn;
        compiled->nodes[oi].inputArrivalSamples = maxIn;
        compiled->nodes[oi].outputArrivalSamples = maxIn + compiled->nodes[oi].declaredLatencySamples;
        if (compiled->nodes[oi].outputArrivalSamples > options.maxLatencySamples) {
            fail(makeGraphError("GRAPH_LATENCY_LIMIT_EXCEEDED", "latencia acumulada excede maxLatencySamples",
                                compiled->nodes[oi].nodeId));
            return result;
        }
    }
    for (size_t ci = 0; ci < compiled->connections.size(); ++ci) {
        CompiledConnection& c = compiled->connections[ci];
        if (c.feedback) continue;
        const CompiledNode& src = compiled->nodes[static_cast<size_t>(c.fromNode)];
        const CompiledNode& dst = compiled->nodes[static_cast<size_t>(c.toNode)];
        if (c.fromOutputPort < 0 || c.fromOutputPort >= static_cast<int>(src.outputPorts.size())) continue;
        if (c.toInputPort < 0 || c.toInputPort >= static_cast<int>(dst.inputPorts.size())) continue;
        if (!isAudioSignal(src.outputPorts[static_cast<size_t>(c.fromOutputPort)].descriptor.type)) continue;
        const int64_t delay = inputArrival[static_cast<size_t>(c.toNode)] - src.outputArrivalSamples;
        if (delay < 0) continue; // no debería ocurrir
        if (compiled->pdcEnabled && delay > 0) {
            CompensationDelayPlan plan;
            plan.index = static_cast<int>(compiled->compensationDelays.size());
            plan.connectionIndex = static_cast<int>(ci);
            plan.width = src.outputPorts[static_cast<size_t>(c.fromOutputPort)].width;
            plan.delaySamples = delay;
            plan.maxFrames = effectiveMaxFrames;
            plan.bytes = (static_cast<size_t>(delay) * static_cast<size_t>(std::max(1, plan.width)) +
                          static_cast<size_t>(plan.maxFrames) * static_cast<size_t>(std::max(1, plan.width))) *
                         sizeof(float);
            c.compensationDelaySamples = delay;
            c.compensationDelayIndex = plan.index;
            CompiledNode& dest = compiled->nodes[static_cast<size_t>(c.toNode)];
            dest.inputs[static_cast<size_t>(c.toInputPort)].compensationDelayIndex = plan.index;
            compiled->compensationDelays.push_back(plan);
        }
    }
    int64_t outputLatency = 0;
    for (const auto& n : compiled->nodes) {
        if (n.isAudioOutput) outputLatency = std::max(outputLatency, n.outputArrivalSamples);
    }
    if (outputLatency > options.maxLatencySamples) {
        fail(makeGraphError("GRAPH_LATENCY_LIMIT_EXCEEDED", "latencia de salida excede maxLatencySamples"));
        return result;
    }
    compiled->outputLatencySamples = outputLatency;

    // Planificación de buffers float con reutilización por liveness.
    std::vector<std::vector<int>> lastUse(compiled->nodes.size());
    for (size_t oi = 0; oi < compiled->nodes.size(); ++oi) {
        lastUse[oi].assign(compiled->nodes[oi].outputPorts.size(), static_cast<int>(oi));
    }
    for (const auto& c : compiled->connections) {
        if (c.feedback) continue;
        if (c.fromOutputPort >= 0 && c.fromOutputPort < static_cast<int>(lastUse[static_cast<size_t>(c.fromNode)].size())) {
            if (c.toNode > lastUse[static_cast<size_t>(c.fromNode)][static_cast<size_t>(c.fromOutputPort)])
                lastUse[static_cast<size_t>(c.fromNode)][static_cast<size_t>(c.fromOutputPort)] = c.toNode;
        }
    }
    std::vector<int> slotLastUse;
    for (int oi = 0; oi < static_cast<int>(compiled->nodes.size()); ++oi) {
        CompiledNode& node = compiled->nodes[static_cast<size_t>(oi)];
        for (size_t op = 0; op < node.outputPorts.size(); ++op) {
            CompiledPort& port = node.outputPorts[op];
            if (port.width <= 0) continue;
            const int portLastUse = std::max(oi, lastUse[static_cast<size_t>(oi)][op]);
            int chosen = -1;
            for (size_t s = 0; s < slotLastUse.size(); ++s) {
                if (slotLastUse[s] < oi) {
                    chosen = static_cast<int>(s);
                    break;
                }
            }
            if (chosen >= 0) {
                ++compiled->bufferSlots[static_cast<size_t>(chosen)].reuseCount;
                ++compiled->buffersReusedCount;
                slotLastUse[static_cast<size_t>(chosen)] = std::max(slotLastUse[static_cast<size_t>(chosen)], portLastUse);
                auto& ps = compiled->bufferSlots[static_cast<size_t>(chosen)];
                ps.maxChannels = std::max(ps.maxChannels, port.width);
                ps.assignedPorts.push_back(node.nodeId + ":" + port.id);
                port.bufferSlot = chosen;
            } else {
                BufferSlotPlan plan;
                plan.slot = static_cast<int>(compiled->bufferSlots.size());
                plan.maxChannels = port.width;
                plan.maxFrames = effectiveMaxFrames;
                plan.alignmentBytes = 64;
                plan.reuseCount = 0;
                plan.assignedPorts.push_back(node.nodeId + ":" + port.id);
                plan.bytes = static_cast<size_t>(plan.maxFrames) * static_cast<size_t>(plan.maxChannels) * sizeof(float);
                compiled->bufferSlots.push_back(std::move(plan));
                slotLastUse.push_back(portLastUse);
                port.bufferSlot = static_cast<int>(compiled->bufferSlots.size()) - 1;
            }
        }
    }
    size_t bufferMemory = 0;
    for (auto& s : compiled->bufferSlots) {
        s.bytes = static_cast<size_t>(s.maxFrames) * static_cast<size_t>(s.maxChannels) * sizeof(float);
        bufferMemory += s.bytes;
    }
    size_t eventMemory = 0;
    for (const auto& e : compiled->eventBuffers) eventMemory += e.bytes;
    size_t feedbackMemory = 0;
    for (const auto& f : compiled->feedbackDelays) feedbackMemory += f.bytes;
    size_t compMemory = 0;
    for (const auto& c : compiled->compensationDelays) compMemory += c.bytes;
    compiled->memoryEstimateBytes = stateMemory + bufferMemory + eventMemory + feedbackMemory + compMemory;
    if (compiled->memoryEstimateBytes > options.maxMemoryBytes) {
        GraphError e = makeGraphError("GRAPH_MEMORY_LIMIT_EXCEEDED", "el plan compilado excede el límite de memoria");
        e.details = json::Value::object();
        e.details.set("estimatedBytes", json::Value::integer(static_cast<int64_t>(compiled->memoryEstimateBytes)));
        e.details.set("limitBytes", json::Value::integer(static_cast<int64_t>(options.maxMemoryBytes)));
        e.details.set("bufferBytes", json::Value::integer(static_cast<int64_t>(bufferMemory)));
        e.details.set("eventBytes", json::Value::integer(static_cast<int64_t>(eventMemory)));
        e.details.set("feedbackBytes", json::Value::integer(static_cast<int64_t>(feedbackMemory)));
        e.details.set("compensationBytes", json::Value::integer(static_cast<int64_t>(compMemory)));
        e.details.set("nodeStateBytes", json::Value::integer(static_cast<int64_t>(stateMemory)));
        result.errors.push_back(std::move(e));
        return result;
    }

    // Automatización compilada.
    for (const auto& lane : flatDoc.graph.automation) {
        auto nit = topoIndex.find(lane.nodeId);
        if (nit == topoIndex.end()) continue;
        CompiledNode& node = compiled->nodes[static_cast<size_t>(nit->second)];
        int pidx = -1;
        for (size_t i = 0; i < node.params.size(); ++i) if (node.params[i].id == lane.paramId) pidx = static_cast<int>(i);
        if (pidx < 0) {
            fail(makeGraphError("GRAPH_UNKNOWN_PARAMETER", "parámetro de automatización no encontrado", lane.nodeId, {}, {},
                                lane.paramId));
            return result;
        }
        CompiledAutomationLane cl;
        cl.laneId = lane.laneId;
        cl.nodeId = lane.nodeId;
        cl.paramId = lane.paramId;
        cl.nodeIndex = nit->second;
        cl.paramIndex = pidx;
        for (const auto& pt : lane.points) cl.points.push_back({pt.timeMs, pt.value, pt.curve == "step"});
        compiled->automation.push_back(std::move(cl));
        hasher.str(cl.laneId);
        hasher.str(cl.nodeId);
        hasher.str(cl.paramId);
        for (const auto& pt : cl.points) {
            uint64_t tbits = 0, vbits = 0;
            std::memcpy(&tbits, &pt.timeMs, sizeof(tbits));
            std::memcpy(&vbits, &pt.value, sizeof(vbits));
            hasher.u64(tbits);
            hasher.u64(vbits);
            hasher.u64(pt.step ? 1 : 0);
        }
    }

    // Configuración de procesamiento y fingerprint final.
    compiled->acousticFingerprint = hasher.h;
    result.compiled = compiled;
    result.ok = true;
    result.errors.clear();
    return result;
}

json::Value compiledGraphDiagnosticsToJson(const CompiledGraph& g) {
    json::Value root = json::Value::object();
    root.set("schemaVersion", json::Value::integer(g.schemaVersion));
    root.set("graphId", json::Value::str(g.graphId));
    root.set("name", json::Value::str(g.name));
    root.set("domain", json::Value::str(toString(g.domain)));
    root.set("sampleRate", json::Value::integer(g.sampleRate));
    root.set("maxBlockFrames", json::Value::integer(g.maxBlockFrames));
    root.set("maxChannels", json::Value::integer(g.maxChannels));
    root.set("maxEventsPerBlock", json::Value::integer(g.maxEventsPerBlock));
    root.set("pdcEnabled", json::Value::boolean(g.pdcEnabled));
    root.set("outputLatencySamples", json::Value::integer(g.outputLatencySamples));
    root.set("memoryEstimateBytes", json::Value::integer(static_cast<int64_t>(g.memoryEstimateBytes)));
    root.set("buffersReusedCount", json::Value::integer(static_cast<int64_t>(g.buffersReusedCount)));
    root.set("expandedNodeCount", json::Value::integer(g.expandedNodeCount));
    root.set("expandedSubgraphCount", json::Value::integer(g.expandedSubgraphCount));
    root.set("maxSubgraphDepthUsed", json::Value::integer(g.maxSubgraphDepthUsed));
    root.set("hasFeedback", json::Value::boolean(g.hasFeedback));
    std::ostringstream fp;
    fp << std::hex << g.acousticFingerprint;
    root.set("acousticFingerprint", json::Value::str(fp.str()));
    json::Value nodes = json::Value::array();
    for (size_t i = 0; i < g.nodes.size(); ++i) {
        const auto& n = g.nodes[i];
        json::Value no = json::Value::object();
        no.set("processOrder", json::Value::integer(static_cast<int64_t>(i)));
        no.set("nodeId", json::Value::str(n.nodeId));
        no.set("typeId", json::Value::str(n.typeId));
        no.set("typeVersion", json::Value::integer(n.typeVersion));
        no.set("bypass", json::Value::boolean(n.bypass));
        no.set("latencySamples", json::Value::integer(n.declaredLatencySamples));
        no.set("inputArrivalSamples", json::Value::integer(n.inputArrivalSamples));
        no.set("outputArrivalSamples", json::Value::integer(n.outputArrivalSamples));
        no.set("isAudioOutput", json::Value::boolean(n.isAudioOutput));
        json::Value params = json::Value::array();
        for (const auto& p : n.params) {
            json::Value po = json::Value::object();
            po.set("paramId", json::Value::str(p.id));
            po.set("value", paramValueToJson(p.initialValue));
            po.set("initialReal", json::Value::number(p.initialReal));
            po.set("unit", json::Value::str(p.descriptor.unit));
            params.push(std::move(po));
        }
        no.set("parameters", std::move(params));
        json::Value outs = json::Value::array();
        for (const auto& p : n.outputPorts) {
            json::Value po = json::Value::object();
            po.set("portId", json::Value::str(p.id));
            po.set("signalType", json::Value::str(toString(p.descriptor.type)));
            po.set("width", json::Value::integer(p.width));
            po.set("bufferSlot", json::Value::integer(p.bufferSlot));
            po.set("eventBuffer", json::Value::integer(p.eventBuffer));
            outs.push(std::move(po));
        }
        no.set("outputs", std::move(outs));
        json::Value ins = json::Value::array();
        for (size_t ip = 0; ip < n.inputPorts.size(); ++ip) {
            const auto& p = n.inputPorts[ip];
            const auto& b = n.inputs[ip];
            json::Value po = json::Value::object();
            po.set("portId", json::Value::str(p.id));
            po.set("signalType", json::Value::str(toString(p.descriptor.type)));
            po.set("connected", json::Value::boolean(b.connected));
            po.set("feedback", json::Value::boolean(b.feedbackIndex >= 0));
            po.set("compensationDelayIndex", json::Value::integer(b.compensationDelayIndex));
            po.set("sourceCount", json::Value::integer(static_cast<int64_t>(b.sources.size())));
            ins.push(std::move(po));
        }
        no.set("inputs", std::move(ins));
        nodes.push(std::move(no));
    }
    root.set("nodes", std::move(nodes));
    json::Value conns = json::Value::array();
    for (const auto& c : g.connections) {
        json::Value co = json::Value::object();
        co.set("edgeId", json::Value::str(c.edgeId));
        co.set("fromNode", json::Value::str(c.fromNodeId));
        co.set("fromPort", json::Value::str(c.fromPortId));
        co.set("toNode", json::Value::str(c.toNodeId));
        co.set("toPort", json::Value::str(c.toPortId));
        co.set("feedback", json::Value::boolean(c.feedback));
        co.set("feedbackGain", json::Value::number(c.feedbackGain));
        co.set("compensationDelaySamples", json::Value::integer(c.compensationDelaySamples));
        conns.push(std::move(co));
    }
    root.set("connections", std::move(conns));
    json::Value slots = json::Value::array();
    for (const auto& s : g.bufferSlots) {
        json::Value so = json::Value::object();
        so.set("slot", json::Value::integer(s.slot));
        so.set("maxChannels", json::Value::integer(s.maxChannels));
        so.set("maxFrames", json::Value::integer(s.maxFrames));
        so.set("bytes", json::Value::integer(static_cast<int64_t>(s.bytes)));
        so.set("alignmentBytes", json::Value::integer(s.alignmentBytes));
        so.set("reuseCount", json::Value::integer(s.reuseCount));
        json::Value ap = json::Value::array();
        for (const auto& a : s.assignedPorts) ap.push(json::Value::str(a));
        so.set("assignedPorts", std::move(ap));
        slots.push(std::move(so));
    }
    root.set("bufferSlots", std::move(slots));
    json::Value ebs = json::Value::array();
    for (const auto& e : g.eventBuffers) {
        json::Value eo = json::Value::object();
        eo.set("index", json::Value::integer(e.index));
        eo.set("capacity", json::Value::integer(e.capacity));
        eo.set("bytes", json::Value::integer(static_cast<int64_t>(e.bytes)));
        eo.set("owner", json::Value::str(e.owner));
        ebs.push(std::move(eo));
    }
    root.set("eventBuffers", std::move(ebs));
    json::Value comps = json::Value::array();
    for (const auto& c : g.compensationDelays) {
        json::Value co = json::Value::object();
        co.set("index", json::Value::integer(c.index));
        co.set("connectionIndex", json::Value::integer(c.connectionIndex));
        co.set("delaySamples", json::Value::integer(c.delaySamples));
        co.set("width", json::Value::integer(c.width));
        co.set("bytes", json::Value::integer(static_cast<int64_t>(c.bytes)));
        comps.push(std::move(co));
    }
    root.set("compensationDelays", std::move(comps));
    json::Value fbs = json::Value::array();
    for (const auto& f : g.feedbackDelays) {
        json::Value fo = json::Value::object();
        fo.set("index", json::Value::integer(f.index));
        fo.set("connectionIndex", json::Value::integer(f.connectionIndex));
        fo.set("sourceNode", json::Value::str(g.nodes[static_cast<size_t>(f.sourceNode)].nodeId));
        fo.set("delayBlocks", json::Value::integer(1));
        fo.set("width", json::Value::integer(f.width));
        fo.set("bytes", json::Value::integer(static_cast<int64_t>(f.bytes)));
        fbs.push(std::move(fo));
    }
    root.set("feedbackDelays", std::move(fbs));
    json::Value lanes = json::Value::array();
    for (const auto& l : g.automation) {
        json::Value lo = json::Value::object();
        lo.set("laneId", json::Value::str(l.laneId));
        lo.set("nodeId", json::Value::str(l.nodeId));
        lo.set("paramId", json::Value::str(l.paramId));
        lo.set("points", json::Value::integer(static_cast<int64_t>(l.points.size())));
        lanes.push(std::move(lo));
    }
    root.set("automationLanes", std::move(lanes));
    json::Value warns = json::Value::array();
    for (const auto& w : g.warnings) warns.push(json::Value::str(w));
    root.set("warnings", std::move(warns));
    return root;
}

} // namespace daw::graph
