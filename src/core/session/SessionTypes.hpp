#pragma once
// Session types and profiles for the shared-core daemon (Fase 2B.1/2B.2).
#include "json/Json.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace daw::core::session {

using SessionId = std::string;
using ClientId = std::string;

struct ProfileSpec {
    std::string name;
    std::vector<std::string> permissions;
    bool canManageSession = false;
    bool canGrantPaths = false;
};

// Server-side permission profiles. None grants confirmation of destructive
// operations in 2B.1/2B.2 (approvals arrive in 2B.9); delete permission alone is
// not sufficient because destructive commands also require server-side confirm.
bool profileFromName(const std::string& name, ProfileSpec& out);
std::vector<std::string> allProfileNames();

struct ClientIdentity {
    SessionId sessionId;
    ClientId clientId;      // logical client identity (resumable via resumeToken)
    std::string label;
    std::string profile;
    std::string actor;      // server-derived effective actor
    std::vector<std::string> permissions;
    bool canManageSession = false;
    bool canGrantPaths = false;
};

struct SessionInfo {
    SessionId id;
    std::string name;
    int64_t revision = 0;
    int64_t stateVersion = 0;
    int64_t eventSeq = 0;
    int clientCount = 0;
    bool closing = false;
    bool dirty = false;
    bool audioReady = false;
    bool playing = false;
};

// Fase 2B.3: presencia de clientes logicos de una sesion (metadatos
// declarados por el cliente; nunca pruebas de identidad ni permisos).
struct ClientPresence {
    ClientId clientId;
    std::string actor;
    std::string profile;
    std::string label;
    bool connected = false;
    int activeConnections = 0;
};

struct EventRecord {
    int64_t seq = 0;
    int64_t revision = 0;
    int64_t previousRevision = 0;
    std::string type; // command | changeset | session | permission | ...
    std::string command;
    std::string actor;
    std::string clientId;
    std::string opId;
    bool ok = false;
    std::string errorCode;
    bool idempotentReplay = false;
    int64_t stateVersion = 0;
    int64_t timestampMs = 0;
    std::vector<std::string> topics;
    json::Value changeSet = json::Value::null();
    json::Value details = json::Value::null();
};

/// Serializes an EventRecord as a compact JSON object (including ChangeSet).
json::Value eventToJson(const EventRecord& e);

} // namespace daw::core::session
