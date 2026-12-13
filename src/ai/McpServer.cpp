#include "McpServer.hpp"
#include <iostream>

namespace daw::ai {
using json::Value;
using namespace daw::core;

namespace {
const char* kOurProtocol = "2025-03-26";
Value rpcErrorObject(int code, const std::string& message) {
    Value e = Value::object();
    e.set("code", Value::integer(code));
    e.set("message", Value::str(message));
    return e;
}
}

Value McpServer::resultResponse(const Value& id, Value result) {
    Value r = Value::object();
    r.set("jsonrpc", Value::str("2.0"));
    r.set("id", id);
    r.set("result", std::move(result));
    return r;
}
Value McpServer::errorResponse(const Value& id, int code, const std::string& message) {
    Value r = Value::object();
    r.set("jsonrpc", Value::str("2.0"));
    r.set("id", id);
    r.set("error", rpcErrorObject(code, message));
    return r;
}

Value McpServer::toolList() const {
    Value tools = Value::array();
    for (const auto& spec : dispatcher_.specs()) {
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
    Value r = Value::object();
    r.set("tools", std::move(tools));
    return r;
}

Value McpServer::callTool(const Value& params) {
    const Value* nameV = params.find("name");
    if (!nameV || !nameV->isString()) {
        Value r = Value::object();
        r.set("content", Value::array());
        r.set("isError", Value::boolean(true));
        return r;
    }
    std::string name = nameV->asString();
    Value args = Value::object();
    if (const Value* a = params.find("arguments")) {
        if (a->isObject()) args = *a;
    }
    CallContext ctx;
    ctx.permissions = permissions_;
    ctx.actor = "mcp";
    if (const Value* a = params.find("_actor")) { if (a->isString()) ctx.actor = a->asString(); }
    if (const Value* a = params.find("actor")) { if (a->isString()) ctx.actor = a->asString(); }
    if (const Value* c = params.find("_confirm")) ctx.confirm = c->asBool();
    if (const Value* c = params.find("confirm")) ctx.confirm = c->asBool();
    if (const Value* s = params.find("_simulate")) ctx.simulate = s->asBool();
    if (const Value* s = params.find("simulate")) ctx.simulate = s->asBool();

    ExecResult res = dispatcher_.execute(name, args, ctx);
    Value r = Value::object();
    Value content = Value::array();
    Value textItem = Value::object();
    textItem.set("type", Value::str("text"));
    if (res.ok) {
        textItem.set("text", Value::str(json::stringify(res.result)));
        content.push(std::move(textItem));
        r.set("content", std::move(content));
        r.set("isError", Value::boolean(false));
        if (res.result.isObject()) r.set("structuredContent", res.result);
    } else {
        Value ev = Value::object();
        ev.set("code", Value::str(res.error.code));
        ev.set("message", Value::str(res.error.message));
        if (!res.error.field.empty()) ev.set("field", Value::str(res.error.field));
        textItem.set("text", Value::str(json::stringify(ev)));
        content.push(std::move(textItem));
        r.set("content", std::move(content));
        r.set("isError", Value::boolean(true));
    }
    return r;
}

std::optional<Value> McpServer::handleMessage(const Value& msg) {
    if (!msg.isObject()) return errorResponse(Value::null(), -32600, "mensaje no es un objeto JSON-RPC");
    const Value* idV = msg.find("id");
    Value id = idV ? *idV : Value::null();
    const bool isNotification = idV == nullptr;
    const Value* methodV = msg.find("method");
    if (!methodV || !methodV->isString()) {
        if (isNotification) return std::nullopt;
        return errorResponse(id, -32600, "falta method");
    }
    std::string method = methodV->asString();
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
        info.set("version", Value::str("0.1.0-phase1"));
        result.set("serverInfo", std::move(info));
        initialized_ = true;
        lastNotifiedSeq_ = dispatcher_.lastLogSeq();
        return resultResponse(id, std::move(result));
    }
    if (method.rfind("notifications/", 0) == 0) {
        return std::nullopt;
    }
    if (!initialized_) {
        return errorResponse(id, -32002, "servidor no inicializado: envía initialize primero");
    }
    if (method == "ping") {
        return resultResponse(id, Value::object());
    }
    if (method == "tools/list") {
        return resultResponse(id, toolList());
    }
    if (method == "tools/call") {
        return resultResponse(id, callTool(params));
    }
    return errorResponse(id, -32601, "método no soportado: " + method);
}

int McpServer::serveStdio() {
    std::string line;
    std::cerr << "[daw-mcp] listo (stdio). permisos del proceso activos.\n";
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
        // Notificaciones de eventos nuevos (bitácora del dispatcher).
        if (initialized_) {
            auto entries = dispatcher_.logSince(lastNotifiedSeq_, 100);
            for (const auto& e : entries) {
                Value n = Value::object();
                n.set("jsonrpc", Value::str("2.0"));
                n.set("method", Value::str("notifications/message"));
                Value prm = Value::object();
                prm.set("level", Value::str("info"));
                prm.set("data", Value::str(json::stringify(dispatcher_.logEntryToJson(e))));
                n.set("params", std::move(prm));
                std::cout << json::stringify(n) << "\n" << std::flush;
                lastNotifiedSeq_ = e.seq;
            }
        }
    }
    return 0;
}

} // namespace daw::ai
