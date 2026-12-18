#include "core/RoutingGraphModel.hpp"
#include "graph/GraphTypes.hpp"

namespace daw::core {

std::string toString(RoutingNodeKind k) {
    switch (k) {
        case RoutingNodeKind::Track: return "track";
        case RoutingNodeKind::Bus: return "bus";
        case RoutingNodeKind::Return: return "return";
        case RoutingNodeKind::Master: return "master";
    }
    return "track";
}
std::optional<RoutingNodeKind> parseRoutingNodeKind(const std::string& s) {
    if (s == "track") return RoutingNodeKind::Track;
    if (s == "bus") return RoutingNodeKind::Bus;
    if (s == "return") return RoutingNodeKind::Return;
    if (s == "master") return RoutingNodeKind::Master;
    return std::nullopt;
}
std::string toString(RoutingConnectionKind k) {
    switch (k) {
        case RoutingConnectionKind::Direct: return "direct";
        case RoutingConnectionKind::Send: return "send";
        case RoutingConnectionKind::Sidechain: return "sidechain";
    }
    return "direct";
}
std::optional<RoutingConnectionKind> parseRoutingConnectionKind(const std::string& s) {
    if (s == "direct") return RoutingConnectionKind::Direct;
    if (s == "send") return RoutingConnectionKind::Send;
    if (s == "sidechain") return RoutingConnectionKind::Sidechain;
    return std::nullopt;
}
std::string toString(RoutingSendMode m) {
    return m == RoutingSendMode::PreFader ? "pre_fader" : "post_fader";
}
std::optional<RoutingSendMode> parseRoutingSendMode(const std::string& s) {
    if (s == "post_fader") return RoutingSendMode::PostFader;
    if (s == "pre_fader") return RoutingSendMode::PreFader;
    return std::nullopt;
}

json::Value routingNodeToJson(const RoutingNode& n) {
    json::Value j = json::Value::object();
    j.set("id", json::Value::str(n.id));
    j.set("kind", json::Value::str(toString(n.kind)));
    j.set("trackId", json::Value::integer(static_cast<int64_t>(n.trackId)));
    j.set("metadata", n.metadata);
    return j;
}

json::Value routingConnectionToJson(const RoutingConnection& c) {
    json::Value j = json::Value::object();
    j.set("id", json::Value::str(c.id));
    j.set("source", json::Value::str(c.sourceNodeId));
    j.set("target", json::Value::str(c.targetNodeId));
    j.set("kind", json::Value::str(toString(c.kind)));
    j.set("gainDb", json::Value::number(c.gainDb));
    j.set("enabled", json::Value::boolean(c.enabled));
    j.set("sendMode", json::Value::str(toString(c.sendMode)));
    j.set("targetEffectId", json::Value::integer(static_cast<int64_t>(c.targetEffectId)));
    j.set("metadata", c.metadata);
    return j;
}

json::Value routingGraphToJson(const RoutingGraph& g) {
    json::Value j = json::Value::object();
    j.set("schemaVersion", json::Value::integer(g.schemaVersion));
    j.set("graphId", json::Value::str(g.graphId));
    json::Value nodes = json::Value::array();
    for (const auto& n : g.nodes) nodes.push(routingNodeToJson(n));
    j.set("nodes", std::move(nodes));
    json::Value conns = json::Value::array();
    for (const auto& c : g.connections) conns.push(routingConnectionToJson(c));
    j.set("connections", std::move(conns));
    j.set("nextConnectionSeq", json::Value::integer(static_cast<int64_t>(g.nextConnectionSeq)));
    return j;
}

} // namespace daw::core
