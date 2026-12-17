#include "client/SessionEventStream.hpp"
#include "ipc/Protocol.hpp"
#include <algorithm>

namespace daw::client {

namespace {

bool parseResponseError(const json::Value& resp, std::string& code, std::string& message) {
    const json::Value* okv = resp.find("ok");
    if (!okv || !okv->isBool() || okv->asBool()) return false;
    code = "PROTOCOL_ERROR";
    message = "respuesta de error sin detalle";
    if (const json::Value* ev = resp.find("error"); ev && ev->isObject()) {
        if (const json::Value* c = ev->find("code"); c && c->isString()) code = c->asString();
        if (const json::Value* m = ev->find("message"); m && m->isString()) message = m->asString();
    }
    return true;
}

bool exchange(daw::ipc::NamedPipeConnection& conn, json::Value msg, int64_t id,
              json::Value& respOut, std::string& errorCode, std::string& error) {
    msg.set("type", msg.find("type") ? *msg.find("type") : json::Value::str(""));
    msg.set("id", json::Value::integer(id));
    std::string werr;
    if (!conn.writeFrame(json::stringify(msg), werr)) {
        errorCode = "TRANSPORT_ERROR";
        error = "escritura IPC fallo: " + werr;
        return false;
    }
    std::string frame;
    if (!conn.readFrame(frame, werr)) {
        errorCode = "TRANSPORT_ERROR";
        error = "lectura IPC fallo: " + werr;
        return false;
    }
    std::string perr;
    if (!daw::ipc::parseJsonUtf8(frame, respOut, perr) || !respOut.isObject()) {
        errorCode = "PROTOCOL_ERROR";
        error = "respuesta IPC invalida: " + perr;
        return false;
    }
    if (const json::Value* rid = respOut.find("id"); rid && rid->type() == json::Value::Type::Int &&
        rid->asInt() != id) {
        errorCode = "PROTOCOL_ERROR";
        error = "id de respuesta IPC no coincide";
        return false;
    }
    if (parseResponseError(respOut, errorCode, error)) return false;
    return true;
}

} // namespace

SessionEventStream::~SessionEventStream() { stop(); }

std::string SessionEventStream::subscriptionId() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return subscriptionId_;
}

std::string SessionEventStream::resumeToken() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return resumeToken_;
}

bool SessionEventStream::start(const std::string& pipeName, const std::string& daemonToken,
                               const std::string& sessionId, const std::string& sessionToken,
                               const std::string& resumeToken, const std::string& clientName,
                               int64_t sinceSeq, const std::vector<std::string>& topics,
                               EventStreamCallbacks callbacks, std::string& error,
                               std::string* errorCodeOut) {
    stop();
    stop_.store(false, std::memory_order_release);
    callbacks_ = std::move(callbacks);
    auto fail = [&](const std::string& code, const std::string& msg) {
        if (errorCodeOut) *errorCodeOut = code;
        error = msg;
        stop_.store(false, std::memory_order_release);
        return false;
    };
    std::string e;
    auto conn = daw::ipc::NamedPipeConnection::connect(pipeName, 5000, e);
    if (!conn) return fail("TRANSPORT_ERROR", e);

    json::Value hello = json::Value::object();
    hello.set("type", json::Value::str("hello"));
    hello.set("protocol", json::Value::integer(daw::ipc::kProtocolVersion));
    hello.set("token", json::Value::str(daemonToken));
    hello.set("clientName", json::Value::str(clientName));
    json::Value resp;
    std::string code, msg;
    if (!exchange(*conn, hello, 1, resp, code, msg)) return fail(code, msg);
    if (const json::Value* caps = resp.find("result") ? resp.find("result")->find("capabilities") : nullptr;
        caps && caps->isArray()) {
        bool hasSubs = false;
        for (const auto& c : caps->asArray()) if (c.isString() && c.asString() == "subscriptions.v1") hasSubs = true;
        if (!hasSubs) return fail("UNSUPPORTED", "el daemon no anuncia suscripciones v1");
    } else {
        return fail("UNSUPPORTED", "el daemon no anuncia capacidades; no se puede suscribir");
    }

    json::Value attach = json::Value::object();
    attach.set("type", json::Value::str("session.attach"));
    attach.set("sessionId", json::Value::str(sessionId));
    attach.set("sessionToken", json::Value::str(sessionToken));
    attach.set("label", json::Value::str(clientName));
    if (!resumeToken.empty()) attach.set("resumeToken", json::Value::str(resumeToken));
    if (!exchange(*conn, attach, 2, resp, code, msg)) return fail(code, msg);
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (const json::Value* rt = resp.find("result") ? resp.find("result")->find("resumeToken") : nullptr;
            rt && rt->isString()) resumeToken_ = rt->asString();
        else resumeToken_ = resumeToken;
    }

    json::Value subscribe = json::Value::object();
    subscribe.set("type", json::Value::str("events.subscribe"));
    subscribe.set("sinceSeq", json::Value::integer(std::max<int64_t>(0, sinceSeq)));
    json::Value tarr = json::Value::array();
    for (const auto& t : topics) tarr.push(json::Value::str(t));
    subscribe.set("topics", std::move(tarr));
    if (!exchange(*conn, subscribe, 3, resp, code, msg)) return fail(code, msg);
    const json::Value& subRes = *resp.find("result");
    if (const json::Value* rr = subRes.find("resyncRequired"); rr && rr->isBool() && rr->asBool()) {
        std::string err = "RESYNC_REQUIRED";
        if (const json::Value* why = subRes.find("reason"); why && why->isString()) err += ": " + why->asString();
        return fail("RESYNC_REQUIRED", err);
    }
    {
        std::lock_guard<std::mutex> lk(mutex_);
        subscriptionId_.clear();
        if (const json::Value* sid = subRes.find("subscriptionId"); sid && sid->isString()) subscriptionId_ = sid->asString();
        if (const json::Value* es = subRes.find("eventSeq"); es && es->type() == json::Value::Type::Int)
            ackEventSeq_ = es->asInt();
    }
    conn_ = conn;
    running_.store(true, std::memory_order_release);
    thread_ = std::thread([this]() { readerLoop(); });
    return true;
}

void SessionEventStream::stop() {
    stop_.store(true, std::memory_order_release);
    if (conn_) conn_->close();
    if (thread_.joinable()) {
        if (thread_.get_id() != std::this_thread::get_id()) thread_.join();
    }
    running_.store(false, std::memory_order_release);
    conn_.reset();
    std::lock_guard<std::mutex> lk(mutex_);
    subscriptionId_.clear();
}

void SessionEventStream::readerLoop() {
    while (!stop_.load(std::memory_order_acquire)) {
        std::string frame, err;
        if (!conn_->readFrame(frame, err)) break;
        json::Value msg;
        std::string perr;
        if (!daw::ipc::parseJsonUtf8(frame, msg, perr) || !msg.isObject()) continue;
        const json::Value* tv = msg.find("type");
        if (!tv || !tv->isString()) continue;
        const std::string type = tv->asString();
        if (type == "event") {
            const json::Value* ev = msg.find("event");
            if (ev && ev->isObject() && callbacks_.onEvent) callbacks_.onEvent(*ev);
        } else if (type == "event.gap" || type == "event.session_closed") {
            if (callbacks_.onGap) callbacks_.onGap(msg);
            break;
        }
    }
    running_.store(false, std::memory_order_release);
    if (!stop_.load(std::memory_order_acquire) && callbacks_.onState)
        callbacks_.onState("disconnected", "stream de eventos cerrado");
}

} // namespace daw::client
