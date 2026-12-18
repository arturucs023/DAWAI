#include "client/ConnectedMcpServer.hpp"
#include "core/Commands.hpp"
#include <iostream>

namespace daw::client {
using json::Value;
using namespace daw::core;

namespace {
const char* kOurProtocol = "2025-03-26";
const char* kServerVersion = "0.2.0-2b2";

Value rpcErrorObject(int code, const std::string& message) {
    Value e = Value::object();
    e.set("code", Value::integer(code));
    e.set("message", Value::str(message));
    return e;
}

Value metaSchema(const std::vector<std::pair<std::string, std::string>>& props,
                 const std::vector<std::string>& required = {}) {
    Value schema = Value::object();
    schema.set("type", Value::str("object"));
    Value p = Value::object();
    for (const auto& kv : props) {
        Value f = Value::object();
        f.set("type", Value::str(kv.second));
        p.set(kv.first, std::move(f));
    }
    schema.set("properties", std::move(p));
    Value req = Value::array();
    for (const auto& r : required) req.push(Value::str(r));
    schema.set("required", std::move(req));
    schema.set("additionalProperties", Value::boolean(false));
    return schema;
}

Value toolErrorResult(const Error& err, int64_t revision, int64_t eventSeq,
                      const std::string& extraDetails = std::string()) {
    Value ev = Value::object();
    ev.set("code", Value::str(err.code));
    ev.set("message", Value::str(err.message));
    if (!err.field.empty()) ev.set("field", Value::str(err.field));
    ev.set("retryable", Value::boolean(err.retryable));
    ev.set("revision", Value::integer(revision));
    ev.set("eventSeq", Value::integer(eventSeq));
    if (!err.details.isNull()) ev.set("details", err.details);
    if (!extraDetails.empty()) {
        std::string det = extraDetails;
        ev.set("details", Value::str(det));
    }
    Value r = Value::object();
    Value content = Value::array();
    Value textItem = Value::object();
    textItem.set("type", Value::str("text"));
    textItem.set("text", Value::str(json::stringify(ev)));
    content.push(std::move(textItem));
    r.set("content", std::move(content));
    r.set("isError", Value::boolean(true));
    return r;
}
} // namespace

ConnectedMcpServer::ConnectedMcpServer(Config config) : config_(std::move(config)) {}

bool ConnectedMcpServer::connect(std::string& error) {
    if (config_.daemonToken.empty() || config_.sessionId.empty() || config_.sessionToken.empty()) {
        error = "faltan credenciales (daemon token, sessionId y session token)";
        return false;
    }
    if (!client_.connect(config_.pipeName, config_.daemonToken, config_.label, error, 5000)) return false;
    Reply ar;
    if (!client_.attachSession(config_.sessionId, config_.sessionToken, config_.label, ar, config_.resumeToken)) {
        error = (ar.error.code.empty() ? std::string("AUTH_FAILED") : ar.error.code) + ": " + ar.error.message;
        client_.disconnect();
        return false;
    }
    if (!config_.expectedProfile.empty() && client_.profile() != config_.expectedProfile) {
        error = "el perfil de la sesion ('" + client_.profile() + "') no coincide con --profile '" +
                config_.expectedProfile + "'";
        client_.disconnect();
        return false;
    }
    config_.resumeToken = client_.resumeToken();
    lastNotifiedSeq_ = client_.eventSeq();
    std::cerr << "[daw-mcp] conectado al daemon (sesion " << config_.sessionId << ", perfil "
              << client_.profile() << ", actor " << client_.actor() << ", revision " << client_.revision() << ")\n";
    return true;
}

bool ConnectedMcpServer::reconnect(std::string& error) {
    client_.disconnect();
    return connect(error);
}

bool ConnectedMcpServer::ensureConnected(std::string& error) {
    if (client_.isConnected()) return true;
    // Los tokens de sesion/resume se conservan; reattach seguro sin reenviar
    // la operacion pendiente (nunca reintento automatico de mutaciones).
    std::string err;
    if (!client_.connect(config_.pipeName, config_.daemonToken, config_.label, err, 5000)) {
        error = "TRANSPORT_ERROR: " + err;
        return false;
    }
    Reply ar;
    if (!client_.attachSession(config_.sessionId, config_.sessionToken, config_.label, ar, client_.resumeToken())) {
        error = (ar.error.code.empty() ? std::string("AUTH_FAILED") : ar.error.code) + ": " + ar.error.message;
        client_.disconnect();
        return false;
    }
    config_.resumeToken = client_.resumeToken();
    return true;
}

Value ConnectedMcpServer::resultResponse(const Value& id, Value result) const {
    Value r = Value::object();
    r.set("jsonrpc", Value::str("2.0"));
    r.set("id", id);
    r.set("result", std::move(result));
    return r;
}

Value ConnectedMcpServer::errorResponse(const Value& id, int code, const std::string& message) const {
    Value r = Value::object();
    r.set("jsonrpc", Value::str("2.0"));
    r.set("id", id);
    r.set("error", rpcErrorObject(code, message));
    return r;
}

Value ConnectedMcpServer::toolList() const {
    Value tools = Value::array();
    // Mismo catalogo/esquemas que el modo standalone (paridad de comandos).
    for (const auto& spec : allCommandSpecs()) {
        Value t = Value::object();
        t.set("name", Value::str(spec.name));
        t.set("description", Value::str(spec.description));
        t.set("inputSchema", specToInputSchema(spec));
        Value ann = Value::object();
        ann.set("readOnlyHint", Value::boolean(spec.permission == "read" && !spec.mutating));
        ann.set("destructiveHint", Value::boolean(spec.destructive));
        t.set("annotations", std::move(ann));
        tools.push(std::move(t));
    }
    // Herramientas meta de sesion compartida.
    auto addMeta = [&](const char* name, const char* desc, Value schema, bool readOnly) {
        Value t = Value::object();
        t.set("name", Value::str(name));
        t.set("description", Value::str(desc));
        t.set("inputSchema", std::move(schema));
        Value ann = Value::object();
        ann.set("readOnlyHint", Value::boolean(readOnly));
        ann.set("destructiveHint", Value::boolean(false));
        t.set("annotations", std::move(ann));
        tools.push(std::move(t));
    };
    addMeta("session.status",
            "Estado de la sesion compartida: conexion, revision, eventSeq, perfil, actor, capabilities y telemetria.",
            metaSchema({}), true);
    addMeta("session.snapshot",
            "Snapshot completo y coherente del proyecto (revision + cursor de eventos) desde el daemon.",
            metaSchema({}), true);
    addMeta("session.events",
            "Eventos/ChangeSets de la sesion desde sinceSeq (detecta gaps y requiere resync).",
            metaSchema({{"sinceSeq", "integer"}, {"limit", "integer"}}), true);
    Value r = Value::object();
    r.set("tools", std::move(tools));
    return r;
}

Value ConnectedMcpServer::metaStatus() {
    Value res = Value::object();
    res.set("mode", Value::str("daemon"));
    res.set("connected", Value::boolean(client_.isConnected()));
    res.set("sessionId", Value::str(client_.sessionId()));
    res.set("clientId", Value::str(client_.clientId()));
    res.set("connectionId", Value::str(client_.connectionId()));
    res.set("actor", Value::str(client_.actor()));
    res.set("profile", Value::str(client_.profile()));
    Value perms = Value::array();
    for (const auto& p : client_.permissions()) perms.push(Value::str(p));
    res.set("permissions", std::move(perms));
    Value caps = Value::array();
    for (const auto& c : client_.capabilities()) caps.push(Value::str(c));
    res.set("capabilities", std::move(caps));
    res.set("revision", Value::integer(client_.revision()));
    res.set("eventSeq", Value::integer(client_.eventSeq()));
    res.set("resumed", Value::boolean(client_.lastResumed()));
    Reply info;
    if (client_.isConnected() && client_.sessionInfo(info) && info.ok) res.set("session", info.result);
    Reply tel;
    if (client_.isConnected() && client_.telemetryGet(tel) && tel.ok) res.set("telemetry", tel.result);
    return res;
}

Value ConnectedMcpServer::metaSnapshot() {
    Value snap;
    std::string err;
    if (!client_.fetchSnapshot(snap, err, 3)) {
        Error e;
        e.code = err.find("RESYNC_RETRY") != std::string::npos ? "RESYNC_RETRY" : "SNAPSHOT_FAILED";
        e.message = err;
        return toolErrorResult(e, client_.revision(), client_.eventSeq());
    }
    Value r = Value::object();
    Value content = Value::array();
    Value textItem = Value::object();
    textItem.set("type", Value::str("text"));
    textItem.set("text", Value::str(json::stringify(snap)));
    content.push(std::move(textItem));
    r.set("content", std::move(content));
    r.set("isError", Value::boolean(false));
    r.set("structuredContent", snap);
    return r;
}

Value ConnectedMcpServer::metaEvents(const Value& args) {
    int64_t since = 0, limit = 100;
    if (const Value* s = args.find("sinceSeq"); s && s->isNumber()) since = s->asInt();
    else since = client_.eventSeq();
    if (const Value* l = args.find("limit"); l && l->isNumber()) limit = l->asInt();
    if (since < 0) since = 0;
    if (limit < 1) limit = 1;
    if (limit > 1000) limit = 1000;
    Reply pr;
    if (!client_.pollEvents(since, static_cast<size_t>(limit), pr)) {
        return toolErrorResult(pr.error, client_.revision(), client_.eventSeq());
    }
    Value r = Value::object();
    Value content = Value::array();
    Value textItem = Value::object();
    textItem.set("type", Value::str("text"));
    textItem.set("text", Value::str(json::stringify(pr.result)));
    content.push(std::move(textItem));
    r.set("content", std::move(content));
    r.set("isError", Value::boolean(false));
    if (pr.result.isObject()) r.set("structuredContent", pr.result);
    return r;
}

Value ConnectedMcpServer::callTool(const Value& params) {
    const Value* nameV = params.find("name");
    if (!nameV || !nameV->isString()) {
        Value r = Value::object();
        r.set("content", Value::array());
        r.set("isError", Value::boolean(true));
        return r;
    }
    const std::string name = nameV->asString();
    Value args = Value::object();
    if (const Value* a = params.find("arguments"); a && a->isObject()) args = *a;

    std::string cerr;
    if (!ensureConnected(cerr)) {
        Error e;
        e.code = "TRANSPORT_ERROR";
        e.message = cerr;
        return toolErrorResult(e, client_.revision(), client_.eventSeq());
    }
    if (name == "session.status") {
        Value st = metaStatus();
        Value r = Value::object();
        Value content = Value::array();
        Value textItem = Value::object();
        textItem.set("type", Value::str("text"));
        textItem.set("text", Value::str(json::stringify(st)));
        content.push(std::move(textItem));
        r.set("content", std::move(content));
        r.set("isError", Value::boolean(false));
        r.set("structuredContent", st);
        return r;
    }
    if (name == "session.snapshot") return metaSnapshot();
    if (name == "session.events") return metaEvents(args);

    const auto specs = allCommandSpecs();
    if (!findCommandSpec(specs, name)) {
        Error e;
        e.code = "UNSUPPORTED";
        e.message = "comando no disponible: " + name;
        return toolErrorResult(e, client_.revision(), client_.eventSeq());
    }
    RequestOptions opts;
    if (const Value* s = params.find("_simulate"); s && s->isBool()) opts.simulate = s->asBool();
    if (const Value* s = params.find("simulate"); s && s->isBool()) opts.simulate = s->asBool();
    if (const Value* er = params.find("_expectedRevision"); er && er->isNumber()) opts.expectedRevision = er->asInt();
    if (const Value* op = params.find("_opId"); op && op->isString()) opts.opId = op->asString();

    Reply reply;
    const bool transportOk = client_.request(name, args, opts, reply);
    if (reply.ok) {
        Value r = Value::object();
        Value content = Value::array();
        Value textItem = Value::object();
        textItem.set("type", Value::str("text"));
        textItem.set("text", Value::str(json::stringify(reply.result)));
        content.push(std::move(textItem));
        r.set("content", std::move(content));
        r.set("isError", Value::boolean(false));
        if (reply.result.isObject()) r.set("structuredContent", reply.result);
        return r;
    }
    Error err = reply.error;
    if (!transportOk && err.code.empty()) {
        err.code = "TRANSPORT_ERROR";
        err.message = "fallo de transporte con el daemon";
    } else if (!transportOk && (err.code == "TRANSPORT_ERROR" || err.code == "PROTOCOL_ERROR")) {
        // Nunca reintentar automaticamente una mutacion con resultado incierto.
        const bool mutating = commandIsMutating(specs, name, args);
        if (mutating && !opts.simulate) {
            err.code = "OUTCOME_UNKNOWN";
            err.message = "conexion perdida durante la mutacion: resultado desconocido; verifique el estado";
        }
    }
    std::string details;
    if (reply.failedIndex >= 0) details = "failedIndex=" + std::to_string(reply.failedIndex);
    if (!reply.error.details.isNull()) err.details = reply.error.details;
    return toolErrorResult(err, reply.revision, reply.eventSeq, details);
}

std::optional<Value> ConnectedMcpServer::handleMessage(const Value& msg) {
    if (!msg.isObject()) return errorResponse(Value::null(), -32600, "mensaje no es un objeto JSON-RPC");
    const Value* idV = msg.find("id");
    Value id = idV ? *idV : Value::null();
    const bool isNotification = idV == nullptr;
    const Value* methodV = msg.find("method");
    if (!methodV || !methodV->isString()) {
        if (isNotification) return std::nullopt;
        return errorResponse(id, -32600, "falta method");
    }
    const std::string method = methodV->asString();
    const Value* paramsV = msg.find("params");
    Value params = paramsV ? *paramsV : Value::object();

    if (method == "initialize") {
        std::string clientVersion;
        if (const Value* pv = params.find("protocolVersion"); pv && pv->isString()) clientVersion = pv->asString();
        std::string negotiated = kOurProtocol;
        if (clientVersion == "2024-11-05" || clientVersion == "2025-03-26" || clientVersion == "2025-06-18")
            negotiated = clientVersion;
        Value result = Value::object();
        result.set("protocolVersion", Value::str(negotiated));
        Value caps = Value::object();
        Value toolsCap = Value::object();
        toolsCap.set("listChanged", Value::boolean(false));
        caps.set("tools", std::move(toolsCap));
        result.set("capabilities", std::move(caps));
        Value info = Value::object();
        info.set("name", Value::str("ai-native-daw"));
        info.set("version", Value::str(kServerVersion));
        result.set("serverInfo", std::move(info));
        initialized_ = true;
        return resultResponse(id, std::move(result));
    }
    if (method.rfind("notifications/", 0) == 0) return std::nullopt;
    if (!initialized_) return errorResponse(id, -32002, "servidor no inicializado: envía initialize primero");
    if (method == "ping") return resultResponse(id, Value::object());
    if (method == "tools/list") return resultResponse(id, toolList());
    if (method == "tools/call") return resultResponse(id, callTool(params));
    return errorResponse(id, -32601, "método no soportado: " + method);
}

void ConnectedMcpServer::emitEventNotifications() {
    if (!initialized_ || !client_.isConnected()) return;
    Reply pr;
    if (!client_.pollEvents(lastNotifiedSeq_, 100, pr) || !pr.ok) return;
    if (const Value* rr = pr.result.find("resyncRequired"); rr && rr->isBool() && rr->asBool()) {
        Value n = Value::object();
        n.set("jsonrpc", Value::str("2.0"));
        n.set("method", Value::str("notifications/message"));
        Value p = Value::object();
        p.set("level", Value::str("warning"));
        Value d = Value::object();
        d.set("type", Value::str("resync_required"));
        d.set("reason", Value::str("EVENTS_EVICTED"));
        d.set("eventSeq", Value::integer(client_.eventSeq()));
        p.set("data", Value::str(json::stringify(d)));
        n.set("params", std::move(p));
        std::cout << json::stringify(n) << "\n" << std::flush;
        lastNotifiedSeq_ = client_.eventSeq();
        return;
    }
    const Value* events = pr.result.find("events");
    if (!events || !events->isArray()) return;
    for (const auto& ev : events->asArray()) {
        if (!ev.isObject()) continue;
        int64_t seq = 0;
        if (const Value* sv = ev.find("seq"); sv && sv->isNumber()) seq = sv->asInt();
        if (seq <= lastNotifiedSeq_) continue;
        lastNotifiedSeq_ = seq;
        const Value* tv = ev.find("type");
        const std::string type = (tv && tv->isString()) ? tv->asString() : std::string();
        if (type == "command" && ev.find("idempotentReplay") == nullptr) {
            // Se notifican cambios y eventos de sesion/permisos; los comandos
            // de lectura sin changeset no generan ruido.
            bool interesting = false;
            if (const Value* topics = ev.find("topics"); topics && topics->isArray()) {
                for (const auto& t : topics->asArray()) {
                    if (t.isString() && (t.asString() == "session" || t.asString() == "permissions" ||
                                         t.asString() == "errors")) interesting = true;
                }
            }
            if (!interesting) continue;
        }
        Value n = Value::object();
        n.set("jsonrpc", Value::str("2.0"));
        n.set("method", Value::str("notifications/message"));
        Value p = Value::object();
        p.set("level", Value::str("info"));
        p.set("data", Value::str(json::stringify(ev)));
        n.set("params", std::move(p));
        std::cout << json::stringify(n) << "\n" << std::flush;
    }
}

int ConnectedMcpServer::serveStdio() {
    std::cerr << "[daw-mcp] modo daemon (sesion compartida; sin Dispatcher/Project local)\n";
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        auto parsed = json::parse(line);
        if (!parsed.value) {
            Value r = errorResponse(Value::null(), -32700, "parse error: " + parsed.error);
            std::cout << json::stringify(r) << "\n" << std::flush;
            continue;
        }
        auto resp = handleMessage(*parsed.value);
        if (resp) std::cout << json::stringify(*resp) << "\n" << std::flush;
        emitEventNotifications();
    }
    return 0;
}

} // namespace daw::client
