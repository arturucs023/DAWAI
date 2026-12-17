#include "client/CoreClient.hpp"
#include "ipc/NamedPipeTransport_Win32.hpp"
#include "ipc/Protocol.hpp"
#include "ipc/Security.hpp"

namespace daw::client {

CoreClient::CoreClient() = default;
CoreClient::~CoreClient() { disconnect(); }

bool CoreClient::isConnected() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return conn_ && conn_->isOpen();
}

void CoreClient::disconnect() {
    std::lock_guard<std::mutex> lk(mutex_);
    if (conn_) {
        conn_->close();
        conn_.reset();
    }
}

bool CoreClient::sendAndReceive(json::Value& msg, Reply& reply) {
    reply = Reply{};
    if (!conn_ || !conn_->isOpen()) {
        reply.error = daw::core::validationError("TRANSPORT_ERROR", "cliente no conectado al daemon");
        lastErrorCode_ = reply.error.code;
        lastErrorMessage_ = reply.error.message;
        return false;
    }
    if (!msg.isObject()) msg = json::Value::object();
    const uint64_t id = nextId_++;
    msg.set("id", json::Value::integer(static_cast<int64_t>(id)));
    const std::string payload = json::stringify(msg);
    std::string err;
    if (!conn_->writeFrame(payload, err)) {
        reply.error = daw::core::validationError("TRANSPORT_ERROR", "fallo de escritura IPC: " + err);
        lastErrorCode_ = reply.error.code;
        lastErrorMessage_ = reply.error.message;
        return false;
    }
    std::string frame;
    if (!conn_->readFrame(frame, err)) {
        reply.error = daw::core::validationError("TRANSPORT_ERROR", "fallo de lectura IPC: " + err);
        lastErrorCode_ = reply.error.code;
        lastErrorMessage_ = reply.error.message;
        return false;
    }
    json::Value resp;
    if (!daw::ipc::parseJsonUtf8(frame, resp, err) || !resp.isObject()) {
        reply.error = daw::core::validationError("PROTOCOL_ERROR", "respuesta IPC invalida: " + err);
        lastErrorCode_ = reply.error.code;
        lastErrorMessage_ = reply.error.message;
        return false;
    }
    if (const auto* rid = resp.find("id"); !rid || rid->type() != json::Value::Type::Int ||
        static_cast<uint64_t>(rid->asInt()) != id) {
        reply.error = daw::core::validationError("PROTOCOL_ERROR", "id de respuesta IPC no coincide");
        lastErrorCode_ = reply.error.code;
        lastErrorMessage_ = reply.error.message;
        return false;
    }
    if (const auto* rv = resp.find("revision"); rv && rv->type() == json::Value::Type::Int) reply.revision = rv->asInt();
    if (const auto* sv = resp.find("stateVersion"); sv && sv->type() == json::Value::Type::Int) reply.stateVersion = sv->asInt();
    if (const auto* es = resp.find("eventSeq"); es && es->type() == json::Value::Type::Int) reply.eventSeq = es->asInt();
    if (const auto* ir = resp.find("idempotentReplay"); ir && ir->isBool()) reply.idempotentReplay = ir->asBool();
    if (const auto* okv = resp.find("ok"); okv && okv->isBool()) reply.ok = okv->asBool();
    if (reply.ok) {
        if (const auto* res = resp.find("result")) reply.result = *res;
        revision_ = reply.revision;
        eventSeq_ = reply.eventSeq;
        return true;
    }
    if (const auto* ev = resp.find("error"); ev && ev->isObject()) {
        auto str = [&](const char* k) -> std::string {
            const auto* v = ev->find(k);
            return (v && v->isString()) ? v->asString() : std::string();
        };
        reply.error.code = str("code");
        reply.error.message = str("message");
        reply.error.field = str("field");
        if (const auto* rt = ev->find("retryable"); rt && rt->isBool()) reply.error.retryable = rt->asBool();
        if (const auto* det = ev->find("details"); det && det->isObject()) {
            if (const auto* fi = det->find("failedIndex"); fi && fi->type() == json::Value::Type::Int)
                reply.failedIndex = static_cast<int>(fi->asInt());
        }
    } else {
        reply.error = daw::core::validationError("PROTOCOL_ERROR", "respuesta de error sin objeto error");
    }
    lastErrorCode_ = reply.error.code;
    lastErrorMessage_ = reply.error.message;
    return false;
}

bool CoreClient::connect(const std::string& pipeName, const std::string& daemonToken,
                         const std::string& clientName, std::string& error) {
    disconnect();
    if (daemonToken.empty()) { error = "token de daemon vacio"; return false; }
    std::string err;
    auto conn = daw::ipc::NamedPipeConnection::connect(pipeName, 5000, err);
    if (!conn) { error = err; return false; }
    json::Value msg = json::Value::object();
    msg.set("type", json::Value::str("hello"));
    msg.set("protocol", json::Value::integer(daw::ipc::kProtocolVersion));
    msg.set("token", json::Value::str(daemonToken));
    msg.set("clientName", json::Value::str(clientName));
    Reply reply;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        conn_ = conn;
        if (!sendAndReceive(msg, reply)) {
            error = reply.error.code + ": " + reply.error.message;
            conn_->close();
            conn_.reset();
            return false;
        }
        if (const auto* r = reply.result.find("clientId"); r && r->isString()) clientId_ = r->asString();
    }
    return true;
}

void CoreClient::applySessionResultLocked(const json::Value& result) {
    auto str = [&](const char* k) {
        const auto* v = result.find(k);
        return (v && v->isString()) ? v->asString() : std::string();
    };
    if (!str("sessionId").empty()) sessionId_ = str("sessionId");
    if (!str("sessionToken").empty()) sessionToken_ = str("sessionToken");
    if (!str("clientId").empty()) clientId_ = str("clientId");
    if (!str("actor").empty()) actor_ = str("actor");
    if (!str("profile").empty()) profile_ = str("profile");
    if (const auto* perms = result.find("permissions"); perms && perms->isArray()) {
        permissions_.clear();
        for (const auto& p : perms->asArray()) if (p.isString()) permissions_.push_back(p.asString());
    }
    if (const auto* rev = result.find("revision"); rev && rev->type() == json::Value::Type::Int) revision_ = rev->asInt();
    if (const auto* es = result.find("eventSeq"); es && es->type() == json::Value::Type::Int) eventSeq_ = es->asInt();
}

bool CoreClient::sendControl(const std::string& type, json::Value msg, Reply& reply) {
    std::lock_guard<std::mutex> lk(mutex_);
    msg.set("type", json::Value::str(type));
    return sendAndReceive(msg, reply);
}

bool CoreClient::createSession(const std::string& name, bool audio, Reply& reply) {
    json::Value msg = json::Value::object();
    msg.set("name", json::Value::str(name));
    msg.set("audio", json::Value::boolean(audio));
    if (!sendControl("session.create", msg, reply)) return false;
    std::lock_guard<std::mutex> lk(mutex_);
    applySessionResultLocked(reply.result);
    return true;
}

bool CoreClient::attachSession(const std::string& sessionId, const std::string& sessionToken,
                               const std::string& label, Reply& reply) {
    json::Value msg = json::Value::object();
    msg.set("sessionId", json::Value::str(sessionId));
    msg.set("sessionToken", json::Value::str(sessionToken));
    msg.set("label", json::Value::str(label));
    if (!sendControl("session.attach", msg, reply)) return false;
    std::lock_guard<std::mutex> lk(mutex_);
    sessionId_ = sessionId;
    sessionToken_ = sessionToken;
    applySessionResultLocked(reply.result);
    return true;
}

bool CoreClient::issueToken(const std::string& profile, const std::string& label, Reply& reply) {
    json::Value msg = json::Value::object();
    msg.set("profile", json::Value::str(profile));
    msg.set("label", json::Value::str(label));
    return sendControl("session.issue_token", msg, reply);
}

bool CoreClient::grantPath(const std::string& path, int64_t ttlSeconds, Reply& reply) {
    json::Value msg = json::Value::object();
    msg.set("path", json::Value::str(path));
    msg.set("ttlSeconds", json::Value::integer(ttlSeconds));
    return sendControl("session.grant_path", msg, reply);
}

bool CoreClient::revokePath(const std::string& grantId, Reply& reply) {
    json::Value msg = json::Value::object();
    msg.set("grantId", json::Value::str(grantId));
    return sendControl("session.revoke_path", msg, reply);
}

bool CoreClient::listGrants(Reply& reply) {
    json::Value msg = json::Value::object();
    return sendControl("session.list_grants", msg, reply);
}

bool CoreClient::request(const std::string& command, const json::Value& params,
                         const RequestOptions& opts, Reply& reply) {
    std::lock_guard<std::mutex> lk(mutex_);
    if (sessionId_.empty()) {
        reply = Reply{};
        reply.error = daw::core::validationError("INVALID_OPERATION", "cliente sin sesion adjunta");
        return false;
    }
    json::Value msg = json::Value::object();
    msg.set("type", json::Value::str("request"));
    msg.set("sessionId", json::Value::str(sessionId_));
    msg.set("command", json::Value::str(command));
    msg.set("params", params);
    if (opts.expectedRevision.has_value()) msg.set("expectedRevision", json::Value::integer(*opts.expectedRevision));
    if (!opts.opId.empty()) msg.set("opId", json::Value::str(opts.opId));
    if (opts.simulate) msg.set("simulate", json::Value::boolean(true));
    return sendAndReceive(msg, reply);
}

bool CoreClient::pollEvents(int64_t sinceSeq, size_t limit, Reply& reply) {
    json::Value msg = json::Value::object();
    msg.set("sinceSeq", json::Value::integer(sinceSeq));
    msg.set("limit", json::Value::integer(static_cast<int64_t>(limit)));
    return sendControl("events.poll", msg, reply);
}

bool CoreClient::closeSession(Reply& reply) {
    json::Value msg = json::Value::object();
    bool ok = sendControl("session.close", msg, reply);
    if (ok) {
        std::lock_guard<std::mutex> lk(mutex_);
        sessionId_.clear();
        actor_.clear();
        clientId_.clear();
        profile_.clear();
        permissions_.clear();
    }
    return ok;
}

bool CoreClient::shutdownDaemon(Reply& reply) {
    json::Value msg = json::Value::object();
    return sendControl("daemon.shutdown", msg, reply);
}

} // namespace daw::client
