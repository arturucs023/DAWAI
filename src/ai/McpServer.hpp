#pragma once
// Servidor MCP (Model Context Protocol) por stdio: initialize, tools/list,
// tools/call, ping. Cada herramienta es un comando del Dispatcher (paridad).
#include "core/Commands.hpp"
#include "json/Json.hpp"
#include <optional>
#include <string>
#include <vector>

namespace daw::ai {

class McpServer {
public:
    McpServer(daw::core::Dispatcher& dispatcher, std::vector<std::string> permissions,
              std::string actor = "mcp")
        : dispatcher_(dispatcher), permissions_(std::move(permissions)), actor_(std::move(actor)) {}

    // Procesa un mensaje JSON-RPC. nullopt = notificación (sin respuesta).
    std::optional<json::Value> handleMessage(const json::Value& msg);
    // Bucle sobre stdin/stdout (una línea JSON por mensaje). Logs a stderr.
    int serveStdio();

private:
    json::Value resultResponse(const json::Value& id, json::Value result);
    json::Value errorResponse(const json::Value& id, int code, const std::string& message);
    json::Value toolList() const;
    json::Value callTool(const json::Value& params);

    daw::core::Dispatcher& dispatcher_;
    std::vector<std::string> permissions_;
    std::string actor_ = "mcp";
    bool initialized_ = false;
    int64_t lastNotifiedSeq_ = 0;
};

} // namespace daw::ai
