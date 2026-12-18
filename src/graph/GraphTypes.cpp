#include "graph/GraphTypes.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace daw::graph {

std::string toString(GraphDomain d) {
    switch (d) {
        case GraphDomain::Generic: return "generic";
        case GraphDomain::Routing: return "routing";
        case GraphDomain::Fx: return "fx";
        case GraphDomain::Sound: return "sound";
    }
    return "generic";
}

std::optional<GraphDomain> parseGraphDomain(const std::string& s) {
    if (s == "generic") return GraphDomain::Generic;
    if (s == "routing") return GraphDomain::Routing;
    if (s == "fx") return GraphDomain::Fx;
    if (s == "sound") return GraphDomain::Sound;
    return std::nullopt;
}

std::string toString(GraphParamType t) {
    switch (t) {
        case GraphParamType::Float: return "float";
        case GraphParamType::Integer: return "integer";
        case GraphParamType::Boolean: return "boolean";
        case GraphParamType::Enum: return "enum";
    }
    return "float";
}

std::optional<GraphParamType> parseGraphParamType(const std::string& s) {
    if (s == "float") return GraphParamType::Float;
    if (s == "integer") return GraphParamType::Integer;
    if (s == "boolean") return GraphParamType::Boolean;
    if (s == "enum") return GraphParamType::Enum;
    return std::nullopt;
}

std::string toString(ParamScale s) { return s == ParamScale::Logarithmic ? "logarithmic" : "linear"; }

std::optional<ParamScale> parseParamScale(const std::string& s) {
    if (s == "linear") return ParamScale::Linear;
    if (s == "logarithmic") return ParamScale::Logarithmic;
    return std::nullopt;
}

GraphParamType paramValueType(const ParamValue& v) {
    if (std::holds_alternative<double>(v)) return GraphParamType::Float;
    if (std::holds_alternative<int64_t>(v)) return GraphParamType::Integer;
    if (std::holds_alternative<bool>(v)) return GraphParamType::Boolean;
    return GraphParamType::Enum;
}

const char* paramValueTypeName(GraphParamType t) {
    switch (t) {
        case GraphParamType::Float: return "float";
        case GraphParamType::Integer: return "integer";
        case GraphParamType::Boolean: return "boolean";
        case GraphParamType::Enum: return "enum";
    }
    return "float";
}

json::Value paramValueToJson(const ParamValue& v) {
    if (const auto* d = std::get_if<double>(&v)) return json::Value::number(*d);
    if (const auto* i = std::get_if<int64_t>(&v)) return json::Value::integer(*i);
    if (const auto* b = std::get_if<bool>(&v)) return json::Value::boolean(*b);
    return json::Value::str(std::get<std::string>(v));
}

bool paramValueFromJson(const json::Value& v, GraphParamType expected, ParamValue& out, std::string& error) {
    switch (expected) {
        case GraphParamType::Float:
            if (v.isNumber()) {
                const double d = v.asDouble();
                if (!std::isfinite(d)) { error = "valor no finito"; return false; }
                out = d;
                return true;
            }
            error = "se esperaba número float";
            return false;
        case GraphParamType::Integer:
            if (v.type() == json::Value::Type::Int) { out = static_cast<int64_t>(v.asInt()); return true; }
            if (v.type() == json::Value::Type::Double) {
                const double d = v.asDouble();
                if (std::isfinite(d) && std::floor(d) == d) { out = static_cast<int64_t>(d); return true; }
            }
            error = "se esperaba entero";
            return false;
        case GraphParamType::Boolean:
            if (v.isBool()) { out = v.asBool(); return true; }
            error = "se esperaba booleano";
            return false;
        case GraphParamType::Enum:
            if (v.isString()) { out = v.asString(); return true; }
            error = "se esperaba cadena enum";
            return false;
    }
    error = "tipo de parámetro desconocido";
    return false;
}

std::string paramValueToString(const ParamValue& v) {
    if (const auto* d = std::get_if<double>(&v)) {
        std::ostringstream os;
        os.precision(10);
        os << *d;
        return os.str();
    }
    if (const auto* i = std::get_if<int64_t>(&v)) return std::to_string(*i);
    if (const auto* b = std::get_if<bool>(&v)) return *b ? "true" : "false";
    return std::get<std::string>(v);
}

bool paramValueEquals(const ParamValue& a, const ParamValue& b) {
    if (a.index() != b.index()) return false;
    if (const auto* da = std::get_if<double>(&a)) return *da == std::get<double>(b);
    if (const auto* ia = std::get_if<int64_t>(&a)) return *ia == std::get<int64_t>(b);
    if (const auto* ba = std::get_if<bool>(&a)) return *ba == std::get<bool>(b);
    return std::get<std::string>(a) == std::get<std::string>(b);
}

json::Value graphErrorToJson(const GraphError& e) {
    json::Value o = json::Value::object();
    o.set("code", json::Value::str(e.code));
    o.set("message", json::Value::str(e.message));
    o.set("severity", json::Value::str(e.severity));
    if (!e.graphId.empty()) o.set("graphId", json::Value::str(e.graphId));
    if (!e.nodeId.empty()) o.set("nodeId", json::Value::str(e.nodeId));
    if (!e.edgeId.empty()) o.set("edgeId", json::Value::str(e.edgeId));
    if (!e.portId.empty()) o.set("portId", json::Value::str(e.portId));
    if (!e.paramId.empty()) o.set("paramId", json::Value::str(e.paramId));
    if (e.details.isObject() && !e.details.asObject().empty()) o.set("details", e.details);
    return o;
}

std::string graphErrorsToString(const std::vector<GraphError>& errors) {
    std::ostringstream os;
    for (size_t i = 0; i < errors.size(); ++i) {
        if (i) os << "; ";
        os << errors[i].code << ": " << errors[i].message;
    }
    return os.str();
}

GraphError makeGraphError(const std::string& code, const std::string& message, const std::string& nodeId,
                          const std::string& edgeId, const std::string& portId, const std::string& paramId) {
    GraphError e;
    e.code = code;
    e.message = message;
    e.nodeId = nodeId;
    e.edgeId = edgeId;
    e.portId = portId;
    e.paramId = paramId;
    return e;
}

bool isValidIdentifier(const std::string& id) {
    if (id.empty() || id.size() > 80) return false;
    const char c0 = id[0];
    if (!((c0 >= 'A' && c0 <= 'Z') || (c0 >= 'a' && c0 <= 'z') || c0 == '_')) return false;
    for (char c : id) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                        c == '_' || c == '.' || c == '-';
        if (!ok) return false;
    }
    return true;
}

bool isValidTypeId(const std::string& typeId) {
    if (typeId.empty() || typeId.size() > 128) return false;
    if (typeId.rfind(kSubgraphTypePrefix, 0) == 0) {
        return isValidIdentifier(typeId.substr(std::char_traits<char>::length(kSubgraphTypePrefix)));
    }
    return isValidIdentifier(typeId);
}

bool isSubgraphTypeId(const std::string& typeId) {
    return typeId.rfind(kSubgraphTypePrefix, 0) == 0;
}

std::string subgraphIdFromType(const std::string& typeId) {
    if (!isSubgraphTypeId(typeId)) return {};
    return typeId.substr(std::char_traits<char>::length(kSubgraphTypePrefix));
}

int jsonDepth(const json::Value& v) {
    if (!v.isArray() && !v.isObject()) return 1;
    int child = 0;
    if (v.isArray()) {
        for (const auto& e : v.asArray()) child = std::max(child, jsonDepth(e));
    } else {
        for (const auto& kv : v.asObject()) child = std::max(child, jsonDepth(kv.second));
    }
    return 1 + child;
}

size_t jsonApproxBytes(const json::Value& v) {
    if (v.isNull()) return 4;
    if (v.isBool()) return 5;
    if (v.isNumber()) return 16;
    if (v.isString()) return v.asString().size() + 2;
    size_t total = 2;
    if (v.isArray()) {
        for (const auto& e : v.asArray()) total += jsonApproxBytes(e) + 1;
    } else {
        for (const auto& kv : v.asObject()) total += kv.first.size() + 4 + jsonApproxBytes(kv.second);
    }
    return total;
}

bool isMetadataJsonAllowed(const json::Value& v, std::string* why) {
    if (jsonDepth(v) > kMaxMetadataJsonDepth) {
        if (why) *why = "profundidad JSON de metadata excesiva";
        return false;
    }
    if (jsonApproxBytes(v) > kMaxMetadataJsonBytes) {
        if (why) *why = "tamaño JSON de metadata excesivo";
        return false;
    }
    return true;
}

GraphDocument createGraphDocument(const std::string& graphId, const std::string& name, GraphDomain domain) {
    GraphDocument d;
    d.graphId = graphId;
    d.name = name;
    d.domain = domain;
    return d;
}

NodeInstance* findNode(GraphDefinition& g, const std::string& nodeId) {
    for (auto& n : g.nodes) if (n.nodeId == nodeId) return &n;
    return nullptr;
}

const NodeInstance* findNode(const GraphDefinition& g, const std::string& nodeId) {
    for (const auto& n : g.nodes) if (n.nodeId == nodeId) return &n;
    return nullptr;
}

Connection* findConnection(GraphDefinition& g, const std::string& edgeId) {
    for (auto& c : g.connections) if (c.edgeId == edgeId) return &c;
    return nullptr;
}

const Connection* findConnection(const GraphDefinition& g, const std::string& edgeId) {
    for (const auto& c : g.connections) if (c.edgeId == edgeId) return &c;
    return nullptr;
}

AutomationLane* findLane(GraphDefinition& g, const std::string& laneId) {
    for (auto& l : g.automation) if (l.laneId == laneId) return &l;
    return nullptr;
}

ParamValue* findNodeParameter(NodeInstance& n, const std::string& paramId) {
    for (auto& kv : n.parameters) if (kv.first == paramId) return &kv.second;
    return nullptr;
}

const ParamValue* findNodeParameter(const NodeInstance& n, const std::string& paramId) {
    for (const auto& kv : n.parameters) if (kv.first == paramId) return &kv.second;
    return nullptr;
}

NodeInstance& addNode(GraphDocument& doc, const std::string& nodeId, const std::string& typeId,
                      int typeVersion, const std::string& name) {
    NodeInstance n;
    n.nodeId = nodeId;
    n.typeId = typeId;
    n.typeVersion = typeVersion;
    n.name = name.empty() ? nodeId : name;
    doc.graph.nodes.push_back(std::move(n));
    return doc.graph.nodes.back();
}

bool removeNode(GraphDocument& doc, const std::string& nodeId) {
    auto& nodes = doc.graph.nodes;
    const auto it = std::find_if(nodes.begin(), nodes.end(), [&](const NodeInstance& n) { return n.nodeId == nodeId; });
    if (it == nodes.end()) return false;
    nodes.erase(it);
    auto& conns = doc.graph.connections;
    conns.erase(std::remove_if(conns.begin(), conns.end(), [&](const Connection& c) {
                    return c.from.nodeId == nodeId || c.to.nodeId == nodeId;
                }),
                conns.end());
    auto& lanes = doc.graph.automation;
    lanes.erase(std::remove_if(lanes.begin(), lanes.end(), [&](const AutomationLane& l) { return l.nodeId == nodeId; }),
                lanes.end());
    return true;
}

Connection* addConnection(GraphDocument& doc, const std::string& edgeId, const std::string& fromNode,
                          const std::string& fromPort, const std::string& toNode, const std::string& toPort,
                          bool feedback, double feedbackGain) {
    Connection c;
    c.edgeId = edgeId;
    c.from = {fromNode, fromPort};
    c.to = {toNode, toPort};
    c.feedback = feedback;
    c.feedbackGain = feedbackGain;
    doc.graph.connections.push_back(std::move(c));
    return &doc.graph.connections.back();
}

bool removeConnection(GraphDocument& doc, const std::string& edgeId) {
    auto& conns = doc.graph.connections;
    const auto it = std::find_if(conns.begin(), conns.end(), [&](const Connection& c) { return c.edgeId == edgeId; });
    if (it == conns.end()) return false;
    conns.erase(it);
    return true;
}

bool setNodeParameter(GraphDocument& doc, const std::string& nodeId, const std::string& paramId, ParamValue value) {
    NodeInstance* n = findNode(doc.graph, nodeId);
    if (!n) return false;
    for (auto& kv : n->parameters) {
        if (kv.first == paramId) { kv.second = std::move(value); return true; }
    }
    n->parameters.emplace_back(paramId, std::move(value));
    return true;
}

bool setAutomationLane(GraphDocument& doc, const std::string& laneId, const std::string& nodeId,
                       const std::string& paramId, std::vector<AutomationPoint> points) {
    for (auto& l : doc.graph.automation) {
        if (l.laneId == laneId) {
            l.nodeId = nodeId;
            l.paramId = paramId;
            l.points = std::move(points);
            return true;
        }
    }
    AutomationLane lane;
    lane.laneId = laneId;
    lane.nodeId = nodeId;
    lane.paramId = paramId;
    lane.points = std::move(points);
    doc.graph.automation.push_back(std::move(lane));
    return true;
}

} // namespace daw::graph
