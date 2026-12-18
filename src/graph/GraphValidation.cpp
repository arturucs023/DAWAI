#include "graph/GraphValidation.hpp"
#include "graph/BuiltinNodes.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <queue>
#include <set>

namespace daw::graph {
namespace {

bool cancelled(const ValidationOptions& o) {
    return o.cancelRequested && o.cancelRequested->load(std::memory_order_relaxed);
}

void addError(ValidationResult& r, const std::string& code, const std::string& msg, const std::string& graphId = {},
              const std::string& nodeId = {}, const std::string& edgeId = {}, const std::string& portId = {},
              const std::string& paramId = {}) {
    GraphError e = makeGraphError(code, msg, nodeId, edgeId, portId, paramId);
    e.graphId = graphId;
    r.errors.push_back(std::move(e));
}

const SubgraphDefinition* findSubgraph(const GraphDocument& doc, const std::string& id) {
    for (const auto& s : doc.subgraphs) if (s.subgraphId == id) return &s;
    return nullptr;
}

bool isNamespacedIdentifier(const std::string& id) {
    if (id.empty() || id.size() > 1024) return false;
    size_t start = 0;
    while (start <= id.size()) {
        const size_t slash = id.find('/', start);
        const std::string part = slash == std::string::npos ? id.substr(start) : id.substr(start, slash - start);
        if (!isValidIdentifier(part)) return false;
        if (slash == std::string::npos) break;
        start = slash + 1;
        if (start == id.size()) return false;
    }
    return true;
}

bool validLocalId(const std::string& id, const ValidationOptions& opt) {
    return isValidIdentifier(id) || (opt.allowNamespacedIds && isNamespacedIdentifier(id));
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

// Resuelve el descriptor efectivo de un nodo (incluidos subgrafos, con
// detección de recursión y límite de profundidad).
std::optional<NodeDescriptor> resolveNodeDescriptor(const GraphDocument& doc, const NodeRegistry& registry,
                                                    const GraphDefinition& ownerGraph, const NodeInstance& node,
                                                    const ValidationOptions& opt, ValidationResult& result,
                                                    std::vector<std::string>& stack, const std::string& graphId) {
    if (!isSubgraphTypeId(node.typeId)) {
        const NodeDescriptor* d = registry.find(node.typeId, node.typeVersion);
        if (d) {
            if (!d->runtimeAvailable) {
                addError(result, "GRAPH_RUNTIME_TYPE_UNSUPPORTED",
                         "el descriptor '" + node.typeId + "' no tiene implementación runtime", graphId, node.nodeId);
            }
            return *d;
        }
        bool anyVersion = false;
        for (const auto* cand : registry.list()) if (cand->typeId == node.typeId) anyVersion = true;
        addError(result, anyVersion ? "GRAPH_UNSUPPORTED_NODE_VERSION" : "GRAPH_UNKNOWN_NODE_TYPE",
                 "tipo de nodo no soportado: " + node.typeId + "@" + std::to_string(node.typeVersion), graphId,
                 node.nodeId);
        return std::nullopt;
    }
    const std::string subId = subgraphIdFromType(node.typeId);
    const SubgraphDefinition* def = findSubgraph(doc, subId);
    if (!def) {
        addError(result, "GRAPH_SUBGRAPH_NOT_FOUND", "subgrafo inexistente: " + subId, graphId, node.nodeId);
        return std::nullopt;
    }
    if (node.typeVersion != def->subgraphVersion) {
        addError(result, "GRAPH_SUBGRAPH_UNSUPPORTED_VERSION",
                 "versión de subgrafo no soportada para '" + subId + "'", graphId, node.nodeId);
        return std::nullopt;
    }
    if (std::find(stack.begin(), stack.end(), subId) != stack.end()) {
        addError(result, "GRAPH_SUBGRAPH_RECURSION", "recursión de subgrafos detectada en '" + subId + "'", graphId,
                 node.nodeId);
        return std::nullopt;
    }
    if (static_cast<int>(stack.size()) + 1 > opt.maxSubgraphDepth) {
        addError(result, "GRAPH_SUBGRAPH_DEPTH_EXCEEDED", "profundidad máxima de subgrafos excedida", graphId, node.nodeId);
        return std::nullopt;
    }
    stack.push_back(subId);
    NodeDescriptor out;
    out.typeId = node.typeId;
    out.version = node.typeVersion;
    out.name = def->name.empty() ? def->subgraphId : def->name;
    out.category = "Subgraph";
    out.description = def->description;
    out.capabilities = {"subgraph", "realtime", "offline"};
    out.supportsBypass = false;
    out.bypassBehavior = "not_supported";
    out.runtimeAvailable = false;

    // Resolver descriptores internos una sola vez.
    std::vector<std::optional<NodeDescriptor>> innerDescs;
    innerDescs.reserve(def->graph.nodes.size());
    for (const auto& innerNode : def->graph.nodes) {
        if (cancelled(opt)) break;
        innerDescs.push_back(resolveNodeDescriptor(doc, registry, def->graph, innerNode, opt, result, stack, graphId));
    }
    auto innerNodeIndex = [&](const std::string& id) -> int {
        for (size_t i = 0; i < def->graph.nodes.size(); ++i) if (def->graph.nodes[i].nodeId == id) return static_cast<int>(i);
        return -1;
    };

    std::set<std::string> portIds;
    auto addPublicPort = [&](const SubgraphPublicPort& pp, bool input) -> bool {
        if (!isValidIdentifier(pp.portId) || !portIds.insert(pp.portId).second) {
            addError(result, "GRAPH_SUBGRAPH_INTERFACE_INVALID", "puerto público duplicado o inválido en subgrafo '" + subId + "'",
                     graphId, node.nodeId, {}, pp.portId);
            return false;
        }
        const int idx = innerNodeIndex(pp.innerNodeId);
        if (idx < 0 || !innerDescs[static_cast<size_t>(idx)]) {
            addError(result, "GRAPH_SUBGRAPH_INTERFACE_INVALID",
                     "puerto público '" + pp.portId + "' referencia nodo interno inexistente", graphId, node.nodeId, {},
                     pp.portId);
            return false;
        }
        const PortDescriptor* ip = innerDescs[static_cast<size_t>(idx)]->findPort(pp.innerPortId);
        if (!ip) {
            addError(result, "GRAPH_SUBGRAPH_INTERFACE_INVALID",
                     "puerto público '" + pp.portId + "' referencia puerto interno inexistente", graphId, node.nodeId, {},
                     pp.portId);
            return false;
        }
        const PortDirection expected = input ? PortDirection::Input : PortDirection::Output;
        if (ip->direction != expected) {
            addError(result, "GRAPH_SUBGRAPH_INTERFACE_INVALID",
                     "dirección incompatible en puerto público '" + pp.portId + "'", graphId, node.nodeId, {}, pp.portId);
            return false;
        }
        PortDescriptor p = *ip;
        p.id = pp.portId;
        p.name = pp.name.empty() ? pp.portId : pp.name;
        p.direction = expected;
        out.ports.push_back(std::move(p));
        return true;
    };
    for (const auto& pp : def->publicInputs) addPublicPort(pp, true);
    for (const auto& pp : def->publicOutputs) addPublicPort(pp, false);

    std::set<std::string> exposedIds;
    for (const auto& ep : def->exposedParameters) {
        if (!isValidIdentifier(ep.paramId) || !exposedIds.insert(ep.paramId).second) {
            addError(result, "GRAPH_SUBGRAPH_INTERFACE_INVALID",
                     "parámetro expuesto duplicado o inválido en subgrafo '" + subId + "'", graphId, node.nodeId, {}, {},
                     ep.paramId);
            continue;
        }
        const int idx = innerNodeIndex(ep.innerNodeId);
        if (idx < 0 || !innerDescs[static_cast<size_t>(idx)]) {
            addError(result, "GRAPH_SUBGRAPH_INTERFACE_INVALID", "parámetro expuesto referencia nodo interno inexistente",
                     graphId, node.nodeId, {}, {}, ep.paramId);
            continue;
        }
        const ParamDescriptor* ip = innerDescs[static_cast<size_t>(idx)]->findParam(ep.innerParameterId);
        if (!ip) {
            addError(result, "GRAPH_SUBGRAPH_INTERFACE_INVALID", "parámetro expuesto referencia parámetro interno inexistente",
                     graphId, node.nodeId, {}, {}, ep.paramId);
            continue;
        }
        ParamDescriptor p = *ip;
        p.id = ep.paramId;
        p.name = ep.name.empty() ? ep.paramId : ep.name;
        out.parameters.push_back(std::move(p));
    }
    stack.pop_back();
    return out;
}

bool edgeInCycle(const std::string& fromId, const std::string& toId,
                 const std::map<std::string, std::vector<std::string>>& adj) {
    // ¿Existe camino toId -> fromId (excluyendo el propio edge de feedback)?
    std::set<std::string> seen;
    std::queue<std::string> q;
    q.push(toId);
    seen.insert(toId);
    while (!q.empty()) {
        std::string u = q.front();
        q.pop();
        if (u == fromId) return true;
        auto it = adj.find(u);
        if (it == adj.end()) continue;
        for (const auto& v : it->second) {
            if (seen.insert(v).second) q.push(v);
        }
    }
    return false;
}

struct NodeResolved {
    bool valid = false;
    NodeDescriptor descriptor;
};

void validateDefinition(const GraphDocument& doc, const GraphDefinition& g, const NodeRegistry& registry,
                        const ValidationOptions& opt, ValidationResult& result, const std::string& scopeName,
                        bool checkLimits) {
    if (cancelled(opt)) {
        addError(result, "GRAPH_COMPILE_CANCELLED", "validación cancelada", doc.graphId);
        return;
    }
    const std::string graphTag = doc.graphId + (scopeName.empty() ? "" : ("/" + scopeName));
    if (checkLimits) {
        if (static_cast<int>(g.nodes.size()) > opt.maxNodes)
            addError(result, "GRAPH_LIMIT_NODES", "demasiados nodos en el grafo (" + std::to_string(g.nodes.size()) + ")",
                     graphTag);
        if (static_cast<int>(g.connections.size()) > opt.maxConnections)
            addError(result, "GRAPH_LIMIT_CONNECTIONS",
                     "demasiadas conexiones en el grafo (" + std::to_string(g.connections.size()) + ")", graphTag);
    }

    // IDs de nodos
    std::set<std::string> nodeIds;
    for (const auto& n : g.nodes) {
        if (cancelled(opt)) break;
        if (!validLocalId(n.nodeId, opt)) {
            addError(result, "GRAPH_INVALID_ID", "nodeId inválido: '" + n.nodeId + "'", graphTag, n.nodeId);
            continue;
        }
        if (!nodeIds.insert(n.nodeId).second) {
            addError(result, "GRAPH_DUPLICATE_ID", "nodeId duplicado: '" + n.nodeId + "'", graphTag, n.nodeId);
        }
        if (!isValidTypeId(n.typeId) || n.typeVersion <= 0) {
            addError(result, "GRAPH_INVALID_TYPE", "typeId/typeVersion inválido en nodo '" + n.nodeId + "'", graphTag,
                     n.nodeId);
        }
        if (n.name.size() > 256) {
            addError(result, "GRAPH_LIMIT_STRING", "nombre de nodo demasiado largo", graphTag, n.nodeId);
        }
        if (!isMetadataJsonAllowed(n.metadata)) {
            addError(result, "GRAPH_METADATA_LIMIT", "metadata de nodo inválida o excesiva", graphTag, n.nodeId);
        }
        if (!isMetadataJsonAllowed(n.state)) {
            addError(result, "GRAPH_STATE_LIMIT", "state de nodo inválido o excesivo", graphTag, n.nodeId);
        }
        if (static_cast<int>(n.parameters.size()) > kMaxNodeParameters) {
            addError(result, "GRAPH_LIMIT_PARAMETERS", "demasiados parámetros en nodo '" + n.nodeId + "'", graphTag, n.nodeId);
        }
        std::set<std::string> paramIds;
        for (const auto& kv : n.parameters) {
            if (!isValidIdentifier(kv.first) || !paramIds.insert(kv.first).second) {
                addError(result, "GRAPH_INVALID_ID", "parámetro duplicado o inválido '" + kv.first + "'", graphTag,
                         n.nodeId, {}, {}, kv.first);
            }
        }
    }

    // Descriptores efectivos
    std::vector<NodeResolved> resolved(g.nodes.size());
    std::vector<std::string> stack;
    size_t estimatedBytes = 0;
    for (size_t i = 0; i < g.nodes.size(); ++i) {
        if (cancelled(opt)) break;
        const NodeInstance& n = g.nodes[i];
        auto d = resolveNodeDescriptor(doc, registry, g, n, opt, result, stack, graphTag);
        if (!d) continue;
        resolved[i].valid = true;
        resolved[i].descriptor = std::move(*d);
        const NodeDescriptor& rd = resolved[i].descriptor;
        if (rd.ports.size() > static_cast<size_t>(kMaxNodePorts)) {
            addError(result, "GRAPH_LIMIT_PORTS", "descriptor con demasiados puertos", graphTag, n.nodeId);
        }
        if (n.bypass) {
            if (!rd.supportsBypass || rd.bypassBehavior == "not_supported") {
                addError(result, "GRAPH_BYPASS_NOT_SUPPORTED", "el nodo '" + n.nodeId + "' no soporta bypass", graphTag,
                         n.nodeId);
            }
        }
        // Parámetros: tipo, NaN/Inf, rango, enum, desconocidos.
        for (const auto& kv : n.parameters) {
            const ParamDescriptor* pd = rd.findParam(kv.first);
            if (!pd) {
                addError(result, "GRAPH_UNKNOWN_PARAMETER", "parámetro desconocido '" + kv.first + "'", graphTag, n.nodeId,
                         {}, {}, kv.first);
                continue;
            }
            GraphError pe;
            if (!validateParamValue(*pd, kv.second, pe)) {
                pe.graphId = graphTag;
                pe.nodeId = n.nodeId;
                pe.paramId = kv.first;
                result.errors.push_back(std::move(pe));
            }
        }
        // Memoria de estado de nodos nativos (los subgrafos se contabilizan al compilar).
        if (!isSubgraphTypeId(n.typeId)) {
            estimatedBytes += estimateBuiltinNodeStateBytes(n.typeId, effectiveParams(n, rd), opt.sampleRate,
                                                            opt.maxBlockFrames, opt.maxEventsPerBlock);
            for (const auto& p : rd.ports) {
                if (p.direction == PortDirection::Output && isDiscreteSignal(p.type)) {
                    estimatedBytes += static_cast<size_t>(std::max(1, opt.maxEventsPerBlock)) * sizeof(MidiEvent) +
                                      1024u;
                }
            }
        }
    }

    // Conexiones
    std::set<std::string> edgeIds;
    std::map<std::string, int> incomingCount; // key nodeId + '\x1f' + portId
    std::map<std::string, bool> incomingMulti;
    struct EdgeValid {
        bool valid = false;
        std::string fromId, toId;
        bool feedback = false;
    };
    std::vector<EdgeValid> edgeValid(g.connections.size());
    for (size_t ci = 0; ci < g.connections.size(); ++ci) {
        if (cancelled(opt)) break;
        const Connection& c = g.connections[ci];
        if (!validLocalId(c.edgeId, opt)) {
            addError(result, "GRAPH_INVALID_ID", "edgeId inválido: '" + c.edgeId + "'", graphTag, {}, c.edgeId);
        } else if (!edgeIds.insert(c.edgeId).second) {
            addError(result, "GRAPH_DUPLICATE_ID", "edgeId duplicado: '" + c.edgeId + "'", graphTag, {}, c.edgeId);
        }
        if (c.from.nodeId.empty() || c.to.nodeId.empty() || c.from.portId.empty() || c.to.portId.empty()) {
            addError(result, "GRAPH_INVALID_CONNECTION", "conexión con referencia vacía", graphTag, {}, c.edgeId);
            continue;
        }
        if (!isMetadataJsonAllowed(c.metadata)) {
            addError(result, "GRAPH_METADATA_LIMIT", "metadata de conexión inválida o excesiva", graphTag, {}, c.edgeId);
        }
        auto findNodeIndex = [&](const std::string& id) -> int {
            for (size_t i = 0; i < g.nodes.size(); ++i) if (g.nodes[i].nodeId == id) return static_cast<int>(i);
            return -1;
        };
        const int fi = findNodeIndex(c.from.nodeId);
        const int ti = findNodeIndex(c.to.nodeId);
        if (fi < 0) {
            addError(result, "GRAPH_NODE_NOT_FOUND", "nodo origen inexistente: '" + c.from.nodeId + "'", graphTag,
                     c.from.nodeId, c.edgeId, c.from.portId);
            continue;
        }
        if (ti < 0) {
            addError(result, "GRAPH_NODE_NOT_FOUND", "nodo destino inexistente: '" + c.to.nodeId + "'", graphTag,
                     c.to.nodeId, c.edgeId, c.to.portId);
            continue;
        }
        if (!resolved[static_cast<size_t>(fi)].valid || !resolved[static_cast<size_t>(ti)].valid) continue;
        const NodeDescriptor& fd = resolved[static_cast<size_t>(fi)].descriptor;
        const NodeDescriptor& td = resolved[static_cast<size_t>(ti)].descriptor;
        const PortDescriptor* fp = fd.findPort(c.from.portId);
        const PortDescriptor* tp = td.findPort(c.to.portId);
        if (!fp) {
            addError(result, "GRAPH_PORT_NOT_FOUND", "puerto origen inexistente '" + c.from.portId + "'", graphTag,
                     c.from.nodeId, c.edgeId, c.from.portId);
            continue;
        }
        if (!tp) {
            addError(result, "GRAPH_PORT_NOT_FOUND", "puerto destino inexistente '" + c.to.portId + "'", graphTag,
                     c.to.nodeId, c.edgeId, c.to.portId);
            continue;
        }
        if (fp->direction != PortDirection::Output || tp->direction != PortDirection::Input) {
            addError(result, "GRAPH_INVALID_PORT_DIRECTION", "dirección de puerto incompatible en conexión", graphTag,
                     c.to.nodeId, c.edgeId, c.to.portId);
            continue;
        }
        const PortCompatibility compat = checkPortCompatibility(*fp, *tp);
        if (compat != PortCompatibility::Compatible) {
            GraphError e = makeGraphError(
                "GRAPH_INCOMPATIBLE_PORTS",
                "puertos incompatibles: " + toString(fp->type) + " -> " + toString(tp->type), c.to.nodeId, c.edgeId,
                c.to.portId);
            e.graphId = graphTag;
            json::Value d = json::Value::object();
            d.set("fromSignalType", json::Value::str(toString(fp->type)));
            d.set("toSignalType", json::Value::str(toString(tp->type)));
            d.set("fromChannels", json::Value::integer(audioChannelCount(fp->type, fp->channels)));
            d.set("toChannels", json::Value::integer(audioChannelCount(tp->type, tp->channels)));
            e.details = std::move(d);
            result.errors.push_back(std::move(e));
            continue;
        }
        if (!std::isfinite(c.feedbackGain)) {
            addError(result, "GRAPH_NON_FINITE_PARAMETER", "feedbackGain no finito", graphTag, c.to.nodeId, c.edgeId);
            continue;
        }
        if (c.feedback) {
            if (!isAudioSignal(fp->type)) {
                addError(result, "GRAPH_UNSUPPORTED_FEEDBACK",
                         "en 2B.4 solo se soporta feedback de audio por bloque", graphTag, c.to.nodeId, c.edgeId,
                         c.to.portId);
                continue;
            }
            if (std::abs(c.feedbackGain) > 1.0) {
                addError(result, "GRAPH_FEEDBACK_GAIN_OUT_OF_RANGE",
                         "feedbackGain debe estar en [-1, 1] para evitar crecimiento no acotado", graphTag, c.to.nodeId,
                         c.edgeId);
                continue;
            }
        }
        edgeValid[ci] = {true, c.from.nodeId, c.to.nodeId, c.feedback};
        const std::string key = c.to.nodeId + '\x1f' + c.to.portId;
        incomingCount[key] += 1;
        incomingMulti[key] = tp->multiConnection;
        if (!tp->multiConnection && incomingCount[key] > 1) {
            addError(result, "GRAPH_INPUT_MULTIPLE_CONNECTIONS",
                     "entrada con múltiples conexiones no permitidas: '" + c.to.portId + "'", graphTag, c.to.nodeId,
                     c.edgeId, c.to.portId);
        }
        if (c.to.portId == c.from.portId && c.to.nodeId == c.from.nodeId && !c.feedback) {
            addError(result, "GRAPH_CYCLE_NOT_ALLOWED", "auto-conexión sin feedback explícito", graphTag, c.to.nodeId,
                     c.edgeId);
        }
    }

    // Entradas requeridas sin conexión.
    for (size_t i = 0; i < g.nodes.size(); ++i) {
        if (!resolved[i].valid) continue;
        for (const auto& p : resolved[i].descriptor.ports) {
            if (p.direction != PortDirection::Input) continue;
            const std::string key = g.nodes[i].nodeId + '\x1f' + p.id;
            if (incomingCount.find(key) == incomingCount.end() && p.unconnected == UnconnectedBehavior::Error) {
                addError(result, "GRAPH_UNCONNECTED_REQUIRED_PORT", "entrada requerida sin conexión '" + p.id + "'", graphTag,
                         g.nodes[i].nodeId, {}, p.id);
            }
        }
    }

    // Conexiones duplicadas (mismo origen y destino).
    std::set<std::string> endpoints;
    for (const auto& c : g.connections) {
        // Varias fuentes sidechain al mismo nodo (cada una a un efecto distinto)
        // son validas; el RoutingGraph valida el efecto destino efectivo.
        if (c.to.portId == "sidechain") continue;
        const std::string ep = c.from.nodeId + '\x1f' + c.from.portId + '\x1e' + c.to.nodeId + '\x1f' + c.to.portId;
        if (!endpoints.insert(ep).second) {
            addError(result, "GRAPH_DUPLICATE_CONNECTION", "conexión duplicada", graphTag, c.to.nodeId, c.edgeId,
                     c.to.portId);
        }
    }

    // Automatización
    std::set<std::string> laneIds;
    std::set<std::string> laneTargets;
    for (const auto& lane : g.automation) {
        if (!validLocalId(lane.laneId, opt)) {
            addError(result, "GRAPH_INVALID_ID", "laneId inválido", graphTag, lane.nodeId, {}, {}, lane.paramId);
            continue;
        }
        if (!laneIds.insert(lane.laneId).second) {
            addError(result, "GRAPH_DUPLICATE_ID", "laneId duplicado: '" + lane.laneId + "'", graphTag, lane.nodeId);
        }
        int ni = -1;
        for (size_t i = 0; i < g.nodes.size(); ++i) if (g.nodes[i].nodeId == lane.nodeId) ni = static_cast<int>(i);
        if (ni < 0) {
            addError(result, "GRAPH_NODE_NOT_FOUND", "automatización referencia nodo inexistente", graphTag, lane.nodeId,
                     {}, {}, lane.paramId);
            continue;
        }
        if (!resolved[static_cast<size_t>(ni)].valid) continue;
        const ParamDescriptor* pd = resolved[static_cast<size_t>(ni)].descriptor.findParam(lane.paramId);
        if (!pd) {
            addError(result, "GRAPH_UNKNOWN_PARAMETER", "automatización referencia parámetro inexistente", graphTag,
                     lane.nodeId, {}, {}, lane.paramId);
            continue;
        }
        if (!pd->automatable) {
            addError(result, "GRAPH_PARAM_NOT_AUTOMATABLE", "parámetro no automatizable '" + lane.paramId + "'", graphTag,
                     lane.nodeId, {}, {}, lane.paramId);
        }
        const std::string targetKey = lane.nodeId + '\x1f' + lane.paramId;
        if (!laneTargets.insert(targetKey).second) {
            addError(result, "GRAPH_DUPLICATE_AUTOMATION_TARGET", "más de una lane para el mismo parámetro", graphTag,
                     lane.nodeId, {}, {}, lane.paramId);
        }
        if (lane.points.empty()) {
            addError(result, "GRAPH_AUTOMATION_EMPTY", "lane de automatización sin puntos", graphTag, lane.nodeId, {}, {},
                     lane.paramId);
            continue;
        }
        double prevTime = -1e300;
        for (const auto& pt : lane.points) {
            if (!std::isfinite(pt.timeMs) || !std::isfinite(pt.value)) {
                addError(result, "GRAPH_NON_FINITE_PARAMETER", "punto de automatización no finito", graphTag, lane.nodeId,
                         {}, {}, lane.paramId);
                continue;
            }
            if (pt.timeMs < 0.0) {
                addError(result, "GRAPH_PARAMETER_OUT_OF_RANGE", "tiempo de automatización negativo", graphTag, lane.nodeId,
                         {}, {}, lane.paramId);
            }
            if (pt.timeMs <= prevTime) {
                addError(result, "GRAPH_AUTOMATION_TIME_ORDER",
                         "puntos de automatización deben tener tiempo estrictamente creciente", graphTag, lane.nodeId, {},
                         {}, lane.paramId);
            }
            prevTime = pt.timeMs;
            if (pd->type == GraphParamType::Float && (pt.value < pd->minValue || pt.value > pd->maxValue)) {
                addError(result, "GRAPH_PARAMETER_OUT_OF_RANGE", "valor de automatización fuera de rango", graphTag,
                         lane.nodeId, {}, {}, lane.paramId);
            }
            if (pt.curve != "linear" && pt.curve != "step") {
                addError(result, "GRAPH_INVALID_AUTOMATION_CURVE", "curva de automatización inválida: '" + pt.curve + "'",
                         graphTag, lane.nodeId, {}, {}, lane.paramId);
            }
        }
    }

    // Grafo de conexiones para ciclos/feedback.
    std::map<std::string, std::vector<std::string>> fullAdj;
    std::map<std::string, std::vector<std::string>> dagAdj;
    for (const auto& ev : edgeValid) {
        if (!ev.valid) continue;
        fullAdj[ev.fromId].push_back(ev.toId);
        if (!ev.feedback) dagAdj[ev.fromId].push_back(ev.toId);
    }
    for (size_t ci = 0; ci < g.connections.size(); ++ci) {
        if (!edgeValid[ci].valid || !g.connections[ci].feedback) continue;
        const auto& c = g.connections[ci];
        if (!edgeInCycle(c.from.nodeId, c.to.nodeId, fullAdj)) {
            addError(result, "GRAPH_FEEDBACK_EDGE_NOT_IN_CYCLE",
                     "edge marcado feedback no forma parte de un ciclo", graphTag, c.to.nodeId, c.edgeId);
        }
    }
    // Kahn sobre aristas no-feedback: si quedan nodos, hay ciclo algebraico.
    std::map<std::string, int> indeg;
    for (const auto& n : g.nodes) indeg[n.nodeId] = 0;
    for (const auto& kv : dagAdj) for (const auto& v : kv.second) indeg[v] += 1;
    std::queue<std::string> zero;
    for (const auto& kv : indeg) if (kv.second == 0) zero.push(kv.first);
    size_t visited = 0;
    while (!zero.empty()) {
        std::string u = zero.front();
        zero.pop();
        ++visited;
        auto it = dagAdj.find(u);
        if (it == dagAdj.end()) continue;
        for (const auto& v : it->second) {
            if (--indeg[v] == 0) zero.push(v);
        }
    }
    if (visited != g.nodes.size()) {
        std::vector<std::string> stuck;
        for (const auto& kv : indeg) if (kv.second > 0) stuck.push_back(kv.first);
        GraphError e = makeGraphError("GRAPH_CYCLE_NOT_ALLOWED",
                                      "ciclo sin arista de feedback explícito; usar feedback=true con retardo causal por bloque");
        e.graphId = graphTag;
        json::Value d = json::Value::array();
        for (const auto& s : stuck) d.push(json::Value::str(s));
        e.details = json::Value::object();
        e.details.set("nodes", std::move(d));
        result.errors.push_back(std::move(e));
    }

    // Límite de memoria de nodos nativos (estimación estructural; el compilador
    // calcula además el plan exacto de buffers/latencias tras expandir subgrafos).
    if (estimatedBytes > opt.maxMemoryBytes) {
        GraphError e = makeGraphError("GRAPH_MEMORY_LIMIT_EXCEEDED",
                                      "consumo de memoria estimado excede el límite");
        e.graphId = graphTag;
        e.details = json::Value::object();
        e.details.set("estimatedBytes", json::Value::integer(static_cast<int64_t>(estimatedBytes)));
        e.details.set("limitBytes", json::Value::integer(static_cast<int64_t>(opt.maxMemoryBytes)));
        result.errors.push_back(std::move(e));
    }
}

} // namespace

ValidationResult validateGraphDocument(const GraphDocument& doc, const NodeRegistry& registry,
                                       const ValidationOptions& options) {
    ValidationResult result;
    if (cancelled(options)) {
        addError(result, "GRAPH_COMPILE_CANCELLED", "validación cancelada", doc.graphId);
        return result;
    }
    if (doc.schemaVersion != kGraphSchemaVersion) {
        addError(result, "GRAPH_UNSUPPORTED_SCHEMA",
                 "schemaVersion de grafo no soportado: " + std::to_string(doc.schemaVersion), doc.graphId);
        return result;
    }
    if (!isValidIdentifier(doc.graphId)) {
        addError(result, "GRAPH_INVALID_ID", "graphId inválido: '" + doc.graphId + "'", doc.graphId);
    }
    if (doc.name.size() > 256) addError(result, "GRAPH_LIMIT_STRING", "nombre de grafo demasiado largo", doc.graphId);
    if (doc.graphVersion <= 0) addError(result, "GRAPH_INVALID_VERSION", "graphVersion debe ser >= 1", doc.graphId);
    if (doc.processing.maxBlockFrames < 1 || doc.processing.maxBlockFrames > 8192)
        addError(result, "GRAPH_INVALID_PROCESSING_CONFIG", "maxBlockFrames fuera de rango [1,8192]", doc.graphId);
    if (doc.processing.maxEventsPerBlock < 1 || doc.processing.maxEventsPerBlock > 65536)
        addError(result, "GRAPH_INVALID_PROCESSING_CONFIG", "maxEventsPerBlock fuera de rango [1,65536]", doc.graphId);
    if (!isMetadataJsonAllowed(doc.metadata)) {
        addError(result, "GRAPH_METADATA_LIMIT", "metadata de grafo inválida o excesiva", doc.graphId);
    }
    if (static_cast<int>(doc.subgraphs.size()) > options.maxSubgraphs) {
        addError(result, "GRAPH_LIMIT_SUBGRAPHS", "demasiados subgrafos en el documento", doc.graphId);
    }
    if (static_cast<int>(doc.graph.nodes.size()) > options.maxNodes) {
        addError(result, "GRAPH_LIMIT_NODES", "demasiados nodos en el grafo", doc.graphId);
    }
    if (static_cast<int>(doc.graph.connections.size()) > options.maxConnections) {
        addError(result, "GRAPH_LIMIT_CONNECTIONS", "demasiadas conexiones en el grafo", doc.graphId);
    }
    if (doc.resources.size() > 1024) {
        addError(result, "GRAPH_LIMIT_RESOURCES", "demasiados recursos declarados", doc.graphId);
    }
    std::set<std::string> resIds;
    for (const auto& r : doc.resources) {
        if (!isValidIdentifier(r.resourceId) || !resIds.insert(r.resourceId).second) {
            addError(result, "GRAPH_INVALID_RESOURCE", "recurso con id inválido o duplicado", doc.graphId);
            continue;
        }
        if (!r.authorized || options.authorizedResourceIds.find(r.resourceId) == options.authorizedResourceIds.end()) {
            addError(result, "GRAPH_RESOURCE_NOT_AUTHORIZED",
                     "recurso no autorizado o inexistente: '" + r.resourceId + "'", doc.graphId);
        }
    }

    // Subgrafos: IDs únicos y estructura.
    std::set<std::string> subIds;
    for (const auto& s : doc.subgraphs) {
        if (!isValidIdentifier(s.subgraphId) || !subIds.insert(s.subgraphId).second) {
            addError(result, "GRAPH_DUPLICATE_ID", "subgraphId inválido o duplicado: '" + s.subgraphId + "'", doc.graphId);
        }
        if (s.subgraphVersion <= 0) {
            addError(result, "GRAPH_INVALID_VERSION", "subgraphVersion debe ser >= 1", doc.graphId);
        }
        if (!isMetadataJsonAllowed(s.metadata)) {
            addError(result, "GRAPH_METADATA_LIMIT", "metadata de subgrafo inválida o excesiva", doc.graphId);
        }
    }

    // Validar grafo principal y cada definición de subgrafo.
    validateDefinition(doc, doc.graph, registry, options, result, "", true);
    if (cancelled(options)) {
        addError(result, "GRAPH_COMPILE_CANCELLED", "validación cancelada", doc.graphId);
        return result;
    }
    for (const auto& s : doc.subgraphs) {
        if (cancelled(options)) break;
        validateDefinition(doc, s.graph, registry, options, result, "subgraph:" + s.subgraphId, true);
    }

    // Validar interfaces públicas de cada subgrafo resolviendo su descriptor.
    // Se hace mediante un nodo sintético para reutilizar resolución/recursión.
    for (const auto& s : doc.subgraphs) {
        if (cancelled(options)) break;
        NodeInstance synthetic;
        synthetic.nodeId = "__subgraph_check__";
        synthetic.typeId = kSubgraphTypePrefix + s.subgraphId;
        synthetic.typeVersion = s.subgraphVersion;
        std::vector<std::string> stack;
        ValidationResult temp; // solo para no duplicar errores de nodos internos ya validados
        GraphDefinition dummy;
        resolveNodeDescriptor(doc, registry, dummy, synthetic, options, temp, stack, doc.graphId);
        for (auto& e : temp.errors) {
            if (e.code.rfind("GRAPH_SUBGRAPH_", 0) == 0) {
                e.nodeId.clear();
                e.graphId = doc.graphId;
                result.errors.push_back(std::move(e));
            }
        }
    }

    // Límite de nodos expandidos estimado y detección de recursión desde el
    // grafo principal (aunque no se instancien todos los subgrafos).
    // El compilador hace la expansión exacta; aquí evitamos aceptar documentos
    // con recursión incluso si el grafo principal no usa el subgrafo.
    if (result.errors.empty()) {
        struct ExpandCount {
            size_t nodes = 0;
        };
        std::function<size_t(const std::string&, std::vector<std::string>&, int)> countExpanded =
            [&](const std::string& typeId, std::vector<std::string>& st, int depth) -> size_t {
            if (!isSubgraphTypeId(typeId)) return 1;
            const std::string id = subgraphIdFromType(typeId);
            const SubgraphDefinition* def = findSubgraph(doc, id);
            if (!def) return 0;
            if (std::find(st.begin(), st.end(), id) != st.end()) return 0; // ya reportado
            if (depth + 1 > options.maxSubgraphDepth) return 0;
            st.push_back(id);
            size_t total = 0;
            for (const auto& n : def->graph.nodes) {
                total += countExpanded(n.typeId, st, depth + 1);
                if (total > static_cast<size_t>(options.maxExpandedNodes)) break;
            }
            st.pop_back();
            return total;
        };
        std::vector<std::string> st;
        size_t expanded = 0;
        for (const auto& n : doc.graph.nodes) {
            expanded += countExpanded(n.typeId, st, 0);
            if (expanded > static_cast<size_t>(options.maxExpandedNodes)) break;
        }
        if (expanded > static_cast<size_t>(options.maxExpandedNodes)) {
            addError(result, "GRAPH_LIMIT_EXPANDED_NODES", "la expansión de subgrafos excede el máximo de nodos",
                     doc.graphId);
        }
        // Recursión en definiciones no instanciadas: resolver cada nodo de cada
        // subgrafo ya la detectó en validateDefinition (resolveNodeDescriptor
        // empieza con pila vacía pero detecta A->B->A).
    }

    result.valid = result.errors.empty();
    return result;
}

} // namespace daw::graph
