#pragma once
// Modelo puro de RoutingGraph (Fase 2B.5), sin dependencias de Project para
// poder integrarse en Project.hpp sin ciclos de cabeceras.
#include "json/Json.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace daw::core {

inline constexpr int kRoutingSchemaVersion = 1;
inline constexpr const char* kRoutingMasterNodeId = "master";
inline constexpr size_t kMaxRoutingNodes = 2048;
inline constexpr size_t kMaxRoutingConnections = 8192;

enum class RoutingNodeKind { Track = 0, Bus, Return, Master };
enum class RoutingConnectionKind { Direct = 0, Send, Sidechain };
enum class RoutingSendMode { PostFader = 0, PreFader };

std::string toString(RoutingNodeKind k);
std::optional<RoutingNodeKind> parseRoutingNodeKind(const std::string& s);
std::string toString(RoutingConnectionKind k);
std::optional<RoutingConnectionKind> parseRoutingConnectionKind(const std::string& s);
std::string toString(RoutingSendMode m);
std::optional<RoutingSendMode> parseRoutingSendMode(const std::string& s);

struct RoutingNode {
    std::string id;             // estable: track.<id> | bus.<id> | return.<id> | master
    RoutingNodeKind kind = RoutingNodeKind::Track;
    int64_t trackId = 0;        // 0 solo para master
    json::Value metadata = json::Value::object(); // UI (posicion/color/grupo), no acustico
};

struct RoutingConnection {
    std::string id;             // estable, unico
    std::string sourceNodeId;
    std::string targetNodeId;
    RoutingConnectionKind kind = RoutingConnectionKind::Direct;
    double gainDb = 0.0;        // -60..12
    bool enabled = true;
    RoutingSendMode sendMode = RoutingSendMode::PostFader; // Send
    int64_t targetEffectId = 0; // Sidechain: efecto compresor destino
    json::Value metadata = json::Value::object();
};

struct RoutingGraph {
    int schemaVersion = kRoutingSchemaVersion;
    std::string graphId = "project.routing";
    std::vector<RoutingNode> nodes;
    std::vector<RoutingConnection> connections;
    uint64_t nextConnectionSeq = 1;
};

json::Value routingNodeToJson(const RoutingNode& n);
json::Value routingConnectionToJson(const RoutingConnection& c);
json::Value routingGraphToJson(const RoutingGraph& g);

} // namespace daw::core
