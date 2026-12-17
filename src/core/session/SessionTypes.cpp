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
    j.set("previousRevision", json::Value::integer(e.previousRevision));
    j.set("type", json::Value::str(e.type));
    if (!e.command.empty()) j.set("command", json::Value::str(e.command));
    j.set("actor", json::Value::str(e.actor));
    j.set("clientId", json::Value::str(e.clientId));
    if (!e.opId.empty()) j.set("opId", json::Value::str(e.opId));
    j.set("ok", json::Value::boolean(e.ok));
    if (!e.errorCode.empty()) j.set("errorCode", json::Value::str(e.errorCode));
    if (e.idempotentReplay) j.set("idempotentReplay", json::Value::boolean(true));
    j.set("stateVersion", json::Value::integer(e.stateVersion));
    j.set("timestampMs", json::Value::integer(e.timestampMs));
    json::Value topics = json::Value::array();
    for (const auto& t : e.topics) topics.push(json::Value::str(t));
    j.set("topics", std::move(topics));
    if (!e.topics.empty()) j.set("topic", json::Value::str(e.topics.front()));
    if (e.changeSet.isObject()) {
        json::Value cs = e.changeSet;
        cs.set("eventSeq", json::Value::integer(e.seq));
        cs.set("timestampMs", json::Value::integer(e.timestampMs));
        cs.set("revision", json::Value::integer(e.revision));
        cs.set("previousRevision", json::Value::integer(e.previousRevision));
        j.set("changeSet", std::move(cs));
    }
    if (!e.details.isNull()) j.set("details", e.details);
    return j;
}

} // namespace daw::core::session
