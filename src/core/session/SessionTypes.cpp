#include "core/session/SessionTypes.hpp"

namespace daw::core::session {

bool profileFromName(const std::string& name, ProfileSpec& out) {
    out = ProfileSpec{};
    if (name == "owner") {
        out.name = "owner";
        out.permissions = {"read", "edit", "delete", "file", "export"};
        out.canManageSession = true;
        out.canGrantPaths = true;
        return true;
    }
    if (name == "editor") {
        out.name = "editor";
        out.permissions = {"read", "edit", "file", "export"};
        out.canManageSession = false;
        out.canGrantPaths = false;
        return true;
    }
    if (name == "restricted") {
        out.name = "restricted";
        out.permissions = {"read"};
        out.canManageSession = false;
        out.canGrantPaths = false;
        return true;
    }
    return false;
}

std::vector<std::string> allProfileNames() {
    return {"owner", "editor", "restricted"};
}

json::Value eventToJson(const EventRecord& e) {
    json::Value j = json::Value::object();
    j.set("seq", json::Value::integer(e.seq));
    j.set("revision", json::Value::integer(e.revision));
    j.set("type", json::Value::str(e.type));
    if (!e.command.empty()) j.set("command", json::Value::str(e.command));
    j.set("actor", json::Value::str(e.actor));
    j.set("clientId", json::Value::str(e.clientId));
    j.set("ok", json::Value::boolean(e.ok));
    if (!e.errorCode.empty()) j.set("errorCode", json::Value::str(e.errorCode));
    if (e.idempotentReplay) j.set("idempotentReplay", json::Value::boolean(true));
    j.set("stateVersion", json::Value::integer(e.stateVersion));
    j.set("timestampMs", json::Value::integer(e.timestampMs));
    return j;
}

} // namespace daw::core::session
