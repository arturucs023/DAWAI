#pragma once
// Session types and profiles for the shared-core daemon (Fase 2B.1).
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
// operations in 2B.1 (approvals arrive in 2B.9); delete permission alone is not
// sufficient because destructive commands also require server-side confirm.
bool profileFromName(const std::string& name, ProfileSpec& out);
std::vector<std::string> allProfileNames();

struct ClientIdentity {
    SessionId sessionId;
    ClientId clientId;
    std::string label;
    std::string profile;
    std::string actor; // server-derived effective actor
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

struct EventRecord {
    int64_t seq = 0;
    int64_t revision = 0;
    std::string type;
    std::string command;
    std::string actor;
    std::string clientId;
    bool ok = false;
    std::string errorCode;
    bool idempotentReplay = false;
    int64_t stateVersion = 0;
    int64_t timestampMs = 0;
};

/// Serializes an EventRecord as a compact JSON object.
json::Value eventToJson(const EventRecord& e);

} // namespace daw::core::session
