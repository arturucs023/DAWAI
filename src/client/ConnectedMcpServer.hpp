#pragma once
// Servidor MCP en modo daemon (Fase 2B.2): fachada sobre CoreClient.
// No crea Dispatcher ni Project local; todas las herramientas pasan por la
// sesion compartida del daemon. Stdout exclusivamente JSON-RPC; logs a stderr.
#include "client/CoreClient.hpp"
#include "json/Json.hpp"
#include <optional>
#include <string>
#include <vector>

namespace daw::client {

class ConnectedMcpServer {
public:
    struct Config {
        std::string pipeName = "dawai-core";
        std::string daemonToken;
        std::string sessionId;
        std::string sessionToken;
        std::string resumeToken;
        std::string label = "daw-mcp";
        std::string expectedProfile; // opcional: comprobar profile tras attach
    };

    explicit ConnectedMcpServer(Config config);

    // Conecta y adjunta la sesion (con resumeToken si existe). Devuelve false
    // y un error legible si el daemon/sesion/credenciales fallan.
    bool connect(std::string& error);
    bool reconnect(std::string& error);
    std::optional<json::Value> handleMessage(const json::Value& msg);
    int serveStdio();

    const CoreClient& client() const { return client_; }
    std::string resumeTokenOut() const { return client_.resumeToken(); }

private:
    json::Value resultResponse(const json::Value& id, json::Value result) const;
    json::Value errorResponse(const json::Value& id, int code, const std::string& message) const;
    json::Value toolList() const;
    json::Value callTool(const json::Value& params);
    json::Value metaStatus();
    json::Value metaSnapshot();
    json::Value metaEvents(const json::Value& args);
    bool ensureConnected(std::string& error);
    void emitEventNotifications();

    Config config_;
    CoreClient client_;
    bool initialized_ = false;
    int64_t lastNotifiedSeq_ = 0;
};

} // namespace daw::client
