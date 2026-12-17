// dawai-core: local headless shared-core daemon (Fase 2B.1, C++20, no Qt).
#include "core/session/SessionManager.hpp"
#include "core/session/SessionTypes.hpp"
#include "ipc/NamedPipeTransport_Win32.hpp"
#include "ipc/Protocol.hpp"
#include "ipc/Security.hpp"
#include "json/Json.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

// advapi32 (SetNamedSecurityInfoW / ConvertStringSecurityDescriptor)

namespace fs = std::filesystem;
namespace json = daw::json;
using daw::core::Error;
using daw::core::validationError;
using daw::core::session::ClientIdentity;
using daw::core::session::EventRecord;
using daw::core::session::ProjectSession;
using daw::core::session::SessionInfo;
using daw::core::session::SessionManager;

namespace {

constexpr const char* kVersion = "0.1.0-2b1";

void printHelp() {
    std::cout <<
        "dawai-core - daemon local headless de DAWAI (Fase 2B.1)\n"
        "Uso:\n"
        "  dawai-core [--pipe NOMBRE] [--token-file RUTA] [--allow-dir RUTA]...\n"
        "             [--idle-timeout SEGUNDOS] [--version] [--help]\n\n"
        "  --pipe NOMBRE         Nombre del named pipe (defecto: dawai-core)\n"
        "  --token-file RUTA     Fichero del token de daemon (si no existe se genera)\n"
        "  --allow-dir RUTA      Directorio permitido explicitamente para las sesiones\n"
        "  --idle-timeout SEG    Cierre de sesiones inactivas (0 = desactivado, defecto)\n\n"
        "No abre puertos de red. Los clientes se conectan con dawai-client o CoreClient.\n";
}

std::string defaultTokenFile() {
    const char* base = std::getenv("LOCALAPPDATA");
    fs::path dir = base && *base ? fs::path(base) / "DAWAI" : fs::current_path();
    return (dir / "daemon.token").string();
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

bool loadOrCreateToken(const std::string& path, std::string& tokenOut, std::string& error) {
    std::error_code ec;
    if (fs::exists(path, ec)) {
        std::ifstream in(path, std::ios::binary);
        if (!in) { error = "no se puede leer token-file"; return false; }
        std::stringstream ss;
        ss << in.rdbuf();
        tokenOut = trim(ss.str());
        if (tokenOut.size() < 16 || tokenOut.size() > 256) {
            error = "token-file invalido (longitud)";
            return false;
        }
        // Best-effort tighten existing token file to the current user.
        std::string aerr;
        if (!daw::ipc::restrictFileToCurrentUser(path, aerr))
            std::cerr << "[dawai-core] aviso: no se pudo restringir ACL de token-file: " << aerr << "\n";
        return true;
    }
    fs::path parent = fs::path(path).parent_path();
    if (!parent.empty()) {
        fs::create_directories(parent, ec);
        if (ec) { error = "no se pudo crear carpeta de token-file: " + ec.message(); return false; }
    }
    tokenOut = daw::ipc::generateSecureToken(32);
    if (tokenOut.size() < 32) { error = "no se pudo generar token seguro"; return false; }
    if (!daw::ipc::writePrivateFileUtf8(path, tokenOut + "\n", error)) return false;
    return true;
}

bool getIntField(const json::Value& obj, const char* key, int64_t& out, bool required, std::string& error) {
    const json::Value* v = obj.find(key);
    if (!v) {
        if (required) { error = std::string("falta campo ") + key; return false; }
        return true;
    }
    if (v->type() != json::Value::Type::Int) { error = std::string("se esperaba entero: ") + key; return false; }
    out = v->asInt();
    return true;
}

bool getStringField(const json::Value& obj, const char* key, std::string& out, bool required, size_t maxLen, std::string& error) {
    const json::Value* v = obj.find(key);
    if (!v) {
        if (required) { error = std::string("falta campo ") + key; return false; }
        return true;
    }
    if (!v->isString()) { error = std::string("se esperaba texto: ") + key; return false; }
    if (v->asString().size() > maxLen) { error = std::string("campo demasiado largo: ") + key; return false; }
    out = v->asString();
    return true;
}

bool getBoolField(const json::Value& obj, const char* key, bool& out, bool& present, std::string& error) {
    const json::Value* v = obj.find(key);
    present = false;
    if (!v) return true;
    if (!v->isBool()) { error = std::string("se esperaba booleano: ") + key; return false; }
    out = v->asBool();
    present = true;
    return true;
}

bool checkAllowedFields(const json::Value& obj, const std::vector<std::string>& allowed, std::string& unknown) {
    for (const auto& kv : obj.asObject()) {
        if (std::find(allowed.begin(), allowed.end(), kv.first) == allowed.end()) {
            unknown = kv.first;
            return false;
        }
    }
    return true;
}

json::Value errorObj(const std::string& code, const std::string& message, const std::string& field = "",
                     bool retryable = false) {
    return daw::ipc::errorJson(code, message, field, retryable);
}

json::Value errorObj(const Error& e) {
    return daw::ipc::errorJson(e.code, e.message, e.field, e.retryable);
}

json::Value permissionsJson(const std::vector<std::string>& perms) {
    json::Value arr = json::Value::array();
    for (const auto& p : perms) arr.push(json::Value::str(p));
    return arr;
}

json::Value sessionInfoJson(const SessionInfo& info) {
    json::Value j = json::Value::object();
    j.set("sessionId", json::Value::str(info.id));
    j.set("name", json::Value::str(info.name));
    j.set("revision", json::Value::integer(info.revision));
    j.set("stateVersion", json::Value::integer(info.stateVersion));
    j.set("eventSeq", json::Value::integer(info.eventSeq));
    j.set("clientCount", json::Value::integer(info.clientCount));
    j.set("closing", json::Value::boolean(info.closing));
    j.set("dirty", json::Value::boolean(info.dirty));
    j.set("audioReady", json::Value::boolean(info.audioReady));
    j.set("playing", json::Value::boolean(info.playing));
    return j;
}

struct ConnectionState {
    std::shared_ptr<daw::ipc::IConnection> conn;
    bool authenticated = false;
    std::string connectionId;
    std::shared_ptr<ProjectSession> session;
    ClientIdentity identity;
    bool clientRegistered = false;
};

struct DaemonContext {
    std::string pipeName;
    std::string daemonToken;
    std::string tokenFile;
    bool allowAudio = false;
    SessionManager manager;
    daw::ipc::NamedPipeServer server;
    std::mutex stopMutex;
    std::condition_variable stopCv;
    std::atomic<bool> stopRequested{false};
    std::mutex logMutex;

    explicit DaemonContext(std::vector<std::string> initialDirs)
        : manager(std::move(initialDirs)), server(daw::ipc::kMaxFrameBytes, 32) {}

    void log(const std::string& line) {
        std::lock_guard<std::mutex> lk(logMutex);
        std::cerr << "[dawai-core] " << line << "\n";
    }

    void requestStop() {
        stopRequested.store(true, std::memory_order_release);
        stopCv.notify_all();
    }
};

void sendResponse(DaemonContext& ctx, ConnectionState& st, const json::Value& id, bool ok,
                  const json::Value& result, const json::Value& error, int64_t revision = 0,
                  int64_t stateVersion = 0, int64_t eventSeq = 0, bool idempotentReplay = false) {
    json::Value resp = json::Value::object();
    resp.set("type", json::Value::str("response"));
    resp.set("id", id);
    resp.set("ok", json::Value::boolean(ok));
    resp.set("revision", json::Value::integer(revision));
    resp.set("stateVersion", json::Value::integer(stateVersion));
    resp.set("eventSeq", json::Value::integer(eventSeq));
    if (idempotentReplay) resp.set("idempotentReplay", json::Value::boolean(true));
    if (ok) resp.set("result", result);
    else resp.set("error", error);
    // No tokens or credentials are logged; the response is written only to the authenticated connection.
    std::string err;
    st.conn->writeFrame(json::stringify(resp), err);
    if (!err.empty()) ctx.log("fallo escribiendo respuesta: " + err);
}

void sendError(DaemonContext& ctx, ConnectionState& st, const json::Value& id, const std::string& code,
               const std::string& message, const std::string& field = "") {
    int64_t rev = 0, sv = 0, es = 0;
    if (st.session) {
        rev = st.session->revision();
        sv = rev;
        es = st.session->eventSeq();
    }
    sendResponse(ctx, st, id, false, json::Value::null(), errorObj(code, message, field), rev, sv, es);
}

void handleConnection(DaemonContext& ctx, std::shared_ptr<daw::ipc::IConnection> conn) {
    ConnectionState st;
    st.conn = std::move(conn);
    st.connectionId = "conn_" + daw::ipc::generateSecureToken(6);
    int parseErrors = 0;

    auto cleanup = [&]() {
        if (st.clientRegistered && st.session) st.session->removeClient();
        st.clientRegistered = false;
        st.session.reset();
        if (st.conn) st.conn->close();
    };

    while (!ctx.stopRequested.load(std::memory_order_acquire)) {
        std::string frame, rerr;
        if (!st.conn->readFrame(frame, rerr)) break;
        json::Value msg;
        std::string perr;
        if (!daw::ipc::parseJsonUtf8(frame, msg, perr) || !msg.isObject()) {
            ++parseErrors;
            json::Value id = json::Value::integer(0);
            sendError(ctx, st, id, "PROTOCOL_ERROR", "JSON invalido o no es objeto: " + perr);
            if (parseErrors >= 8) break;
            continue;
        }
        const json::Value* idv = msg.find("id");
        if (!idv || idv->type() != json::Value::Type::Int) {
            sendResponse(ctx, st, json::Value::integer(0), false, json::Value::null(),
                         errorObj("PROTOCOL_ERROR", "falta id entero"), 0, 0, 0);
            continue;
        }
        const json::Value id = *idv;
        if (const json::Value* pv = msg.find("protocol");
            pv && (pv->type() != json::Value::Type::Int || pv->asInt() != daw::ipc::kProtocolVersion)) {
            sendError(ctx, st, id, "PROTOCOL_VERSION_UNSUPPORTED", "version de protocolo no soportada");
            break;
        }
        const json::Value* tv = msg.find("type");
        if (!tv || !tv->isString()) {
            sendError(ctx, st, id, "PROTOCOL_ERROR", "falta type");
            continue;
        }
        const std::string type = tv->asString();

        // ---- hello (transport authentication) ----
        if (type == "hello") {
            if (st.authenticated) { sendError(ctx, st, id, "INVALID_OPERATION", "hello duplicado"); continue; }
            std::string unknown;
            if (!checkAllowedFields(msg, {"type", "id", "protocol", "token", "clientName"}, unknown)) {
                sendError(ctx, st, id, "VALIDATION_UNKNOWN_FIELD", "campo no permitido en hello: " + unknown, unknown);
                break;
            }
            std::string token;
            std::string ferr;
            if (!getStringField(msg, "token", token, true, 256, ferr)) {
                sendError(ctx, st, id, "AUTH_FAILED", "token de daemon requerido");
                break;
            }
            if (!daw::ipc::constantTimeEquals(token, ctx.daemonToken)) {
                // Do not reveal whether the pipe exists or details.
                sendError(ctx, st, id, "AUTH_FAILED", "autenticacion fallida");
                break;
            }
            const json::Value* pv = msg.find("protocol");
            if (!pv || pv->type() != json::Value::Type::Int) {
                sendError(ctx, st, id, "PROTOCOL_VERSION_UNSUPPORTED", "falta protocol en hello");
                break;
            }
            st.authenticated = true;
            json::Value result = json::Value::object();
            result.set("protocol", json::Value::integer(daw::ipc::kProtocolVersion));
            result.set("daemonVersion", json::Value::str(kVersion));
            result.set("clientId", json::Value::str(st.connectionId));
            result.set("maxFrameBytes", json::Value::integer(daw::ipc::kMaxFrameBytes));
            json::Value caps = json::Value::array();
            caps.push(json::Value::str("sessions.v1"));
            caps.push(json::Value::str("events.poll.v1"));
            result.set("capabilities", std::move(caps));
            sendResponse(ctx, st, id, true, result, json::Value::null());
            continue;
        }

        if (!st.authenticated) {
            sendError(ctx, st, id, "AUTH_FAILED", "conexion no autenticada");
            break;
        }

        // ---- session.create ----
        if (type == "session.create") {
            if (st.session) { sendError(ctx, st, id, "INVALID_OPERATION", "la conexion ya tiene una sesion"); continue; }
            std::string unknown;
            if (!checkAllowedFields(msg, {"type", "id", "protocol", "name", "audio"}, unknown)) {
                sendError(ctx, st, id, "VALIDATION_UNKNOWN_FIELD", "campo no permitido: " + unknown, unknown);
                continue;
            }
            std::string name = "Untitled Session", ferr;
            if (!getStringField(msg, "name", name, false, 128, ferr)) {
                sendError(ctx, st, id, "VALIDATION_OUT_OF_RANGE", ferr, "name"); continue;
            }
            bool audio = false, present = false;
            if (!getBoolField(msg, "audio", audio, present, ferr)) {
                sendError(ctx, st, id, "VALIDATION_INVALID_TYPE", ferr, "audio"); continue;
            }
            daw::core::session::CreateSessionResult cr;
            std::string sel;
            if (!ctx.manager.createSession(name, audio, cr, sel)) {
                sendError(ctx, st, id, "SESSION_ERROR", sel);
                continue;
            }
            ClientIdentity ident;
            if (!ctx.manager.attachSession(cr.sessionId, cr.sessionToken, "owner", ident, sel)) {
                std::string ignore;
                ctx.manager.closeSession(cr.sessionId, ignore);
                sendError(ctx, st, id, "SESSION_ERROR", sel);
                continue;
            }
            auto session = ctx.manager.findSession(cr.sessionId);
            if (!session) {
                sendError(ctx, st, id, "SESSION_NOT_FOUND", "sesion no encontrada tras crear");
                continue;
            }
            st.session = session;
            st.identity = ident;
            st.clientRegistered = true;
            json::Value result = json::Value::object();
            result.set("sessionId", json::Value::str(cr.sessionId));
            result.set("sessionToken", json::Value::str(cr.sessionToken));
            result.set("clientId", json::Value::str(ident.clientId));
            result.set("actor", json::Value::str(ident.actor));
            result.set("profile", json::Value::str(ident.profile));
            result.set("permissions", permissionsJson(ident.permissions));
            result.set("revision", json::Value::integer(session->revision()));
            result.set("eventSeq", json::Value::integer(session->eventSeq()));
            sendResponse(ctx, st, id, true, result, json::Value::null(), session->revision(),
                         session->revision(), session->eventSeq());
            ctx.log("sesion creada " + cr.sessionId + " (perfil owner)");
            continue;
        }

        if (type == "session.attach") {
            if (st.session) { sendError(ctx, st, id, "INVALID_OPERATION", "la conexion ya tiene una sesion"); continue; }
            std::string unknown;
            if (!checkAllowedFields(msg, {"type", "id", "protocol", "sessionId", "sessionToken", "label"}, unknown)) {
                sendError(ctx, st, id, "VALIDATION_UNKNOWN_FIELD", "campo no permitido: " + unknown, unknown);
                continue;
            }
            std::string sid, stoken, label, ferr;
            if (!getStringField(msg, "sessionId", sid, true, 128, ferr) ||
                !getStringField(msg, "sessionToken", stoken, true, 256, ferr) ||
                !getStringField(msg, "label", label, false, 128, ferr)) {
                sendError(ctx, st, id, "VALIDATION_INVALID_TYPE", ferr);
                continue;
            }
            ClientIdentity ident;
            std::string sel;
            if (!ctx.manager.attachSession(sid, stoken, label, ident, sel)) {
                sendError(ctx, st, id, "AUTH_FAILED", sel);
                continue;
            }
            auto session = ctx.manager.findSession(sid);
            if (!session) {
                sendError(ctx, st, id, "SESSION_NOT_FOUND", "sesion no encontrada");
                continue;
            }
            st.session = session;
            st.identity = ident;
            st.clientRegistered = true;
            json::Value result = json::Value::object();
            result.set("sessionId", json::Value::str(sid));
            result.set("clientId", json::Value::str(ident.clientId));
            result.set("actor", json::Value::str(ident.actor));
            result.set("profile", json::Value::str(ident.profile));
            result.set("permissions", permissionsJson(ident.permissions));
            result.set("revision", json::Value::integer(session->revision()));
            result.set("eventSeq", json::Value::integer(session->eventSeq()));
            sendResponse(ctx, st, id, true, result, json::Value::null(), session->revision(),
                         session->revision(), session->eventSeq());
            continue;
        }

        // ---- Everything below requires an attached session ----
        if (!st.session) {
            if (type == "daemon.info" || type == "daemon.shutdown") {
                // allowed with transport auth only
            } else {
                sendError(ctx, st, id, "INVALID_OPERATION", "conexion sin sesion adjunta; usa session.create o session.attach");
                continue;
            }
        }

        if (type == "request") {
            if (!st.session) { sendError(ctx, st, id, "SESSION_NOT_FOUND", "sin sesion"); continue; }
            std::string unknown;
            if (!checkAllowedFields(msg, {"type", "id", "protocol", "sessionId", "command", "params",
                                          "expectedRevision", "opId", "simulate"}, unknown)) {
                // permissions/actor/confirm etc. are rejected: clients cannot self-grant.
                sendError(ctx, st, id, "VALIDATION_UNKNOWN_FIELD", "campo no permitido en request: " + unknown, unknown);
                continue;
            }
            std::string command, ferr;
            if (!getStringField(msg, "command", command, true, 128, ferr) || command.empty()) {
                sendError(ctx, st, id, "VALIDATION_INVALID_TYPE", ferr.empty() ? "command vacio" : ferr, "command");
                continue;
            }
            if (const json::Value* sidv = msg.find("sessionId")) {
                if (!sidv->isString() || sidv->asString() != st.identity.sessionId) {
                    sendError(ctx, st, id, "SESSION_NOT_FOUND", "sessionId no coincide con la sesion adjunta", "sessionId");
                    continue;
                }
            }
            daw::core::session::RequestInput in;
            in.identity = st.identity;
            in.command = command;
            in.params = json::Value::object();
            if (const json::Value* pv = msg.find("params")) {
                if (!pv->isObject()) { sendError(ctx, st, id, "VALIDATION_INVALID_TYPE", "params debe ser objeto", "params"); continue; }
                in.params = *pv;
            }
            if (const json::Value* ev = msg.find("expectedRevision")) {
                if (ev->type() != json::Value::Type::Int) {
                    sendError(ctx, st, id, "VALIDATION_INVALID_TYPE", "expectedRevision entero", "expectedRevision");
                    continue;
                }
                in.expectedRevision = ev->asInt();
            }
            if (const json::Value* ov = msg.find("opId")) {
                if (!ov->isString() || ov->asString().empty() || ov->asString().size() > 128) {
                    sendError(ctx, st, id, "VALIDATION_OUT_OF_RANGE", "opId invalido (1..128)", "opId");
                    continue;
                }
                in.opId = ov->asString();
            }
            if (const json::Value* sv = msg.find("simulate")) {
                if (!sv->isBool()) { sendError(ctx, st, id, "VALIDATION_INVALID_TYPE", "simulate booleano", "simulate"); continue; }
                in.simulate = sv->asBool();
            }
            auto result = st.session->submit(std::move(in));
            if (result.ok) {
                sendResponse(ctx, st, id, true, result.result, json::Value::null(), result.revision,
                             result.stateVersion, result.eventSeq, result.idempotentReplay);
            } else {
                json::Value details = json::Value::null();
                if (result.failedIndex >= 0) {
                    details = json::Value::object();
                    details.set("failedIndex", json::Value::integer(result.failedIndex));
                }
                json::Value ev = daw::ipc::errorJson(result.error.code, result.error.message,
                                                     result.error.field, result.error.retryable, details);
                sendResponse(ctx, st, id, false, json::Value::null(), std::move(ev), result.revision,
                             result.stateVersion, result.eventSeq, result.idempotentReplay);
            }
            continue;
        }

        if (type == "session.info") {
            std::string unknown;
            if (!checkAllowedFields(msg, {"type", "id", "protocol"}, unknown)) {
                sendError(ctx, st, id, "VALIDATION_UNKNOWN_FIELD", "campo no permitido: " + unknown, unknown);
                continue;
            }
            SessionInfo info = st.session->info();
            sendResponse(ctx, st, id, true, sessionInfoJson(info), json::Value::null(), info.revision,
                         info.stateVersion, info.eventSeq);
            continue;
        }

        if (type == "session.issue_token") {
            if (!st.identity.canManageSession) {
                sendError(ctx, st, id, "PERMISSION_DENIED", "solo el owner puede emitir tokens");
                continue;
            }
            std::string unknown;
            if (!checkAllowedFields(msg, {"type", "id", "protocol", "profile", "label"}, unknown)) {
                sendError(ctx, st, id, "VALIDATION_UNKNOWN_FIELD", "campo no permitido: " + unknown, unknown);
                continue;
            }
            std::string profile, label, ferr;
            if (!getStringField(msg, "profile", profile, true, 32, ferr) ||
                !getStringField(msg, "label", label, false, 128, ferr)) {
                sendError(ctx, st, id, "VALIDATION_INVALID_TYPE", ferr);
                continue;
            }
            std::string token, sel;
            if (!ctx.manager.issueToken(st.identity.sessionId, profile, label, token, sel)) {
                sendError(ctx, st, id, "VALIDATION_OUT_OF_RANGE", sel, "profile");
                continue;
            }
            json::Value result = json::Value::object();
            result.set("token", json::Value::str(token));
            result.set("profile", json::Value::str(profile));
            sendResponse(ctx, st, id, true, result, json::Value::null(), st.session->revision(),
                         st.session->revision(), st.session->eventSeq());
            continue;
        }

        if (type == "session.grant_path") {
            if (!st.identity.canGrantPaths) {
                sendError(ctx, st, id, "PERMISSION_DENIED", "sin permiso para conceder rutas");
                continue;
            }
            std::string unknown;
            if (!checkAllowedFields(msg, {"type", "id", "protocol", "path", "ttlSeconds"}, unknown)) {
                sendError(ctx, st, id, "VALIDATION_UNKNOWN_FIELD", "campo no permitido: " + unknown, unknown);
                continue;
            }
            std::string path, ferr;
            if (!getStringField(msg, "path", path, true, 4096, ferr)) {
                sendError(ctx, st, id, "VALIDATION_INVALID_TYPE", ferr, "path");
                continue;
            }
            int64_t ttl = 0;
            if (!getIntField(msg, "ttlSeconds", ttl, false, ferr) || ttl < 0) {
                sendError(ctx, st, id, "VALIDATION_OUT_OF_RANGE", "ttlSeconds invalido", "ttlSeconds");
                continue;
            }
            std::string canon, grantId, sel;
            if (!st.session->grantPath(path, ttl, canon, grantId, sel)) {
                sendError(ctx, st, id, "VALIDATION_OUT_OF_RANGE", sel, "path");
                continue;
            }
            json::Value result = json::Value::object();
            result.set("grantId", json::Value::str(grantId));
            result.set("path", json::Value::str(canon));
            sendResponse(ctx, st, id, true, result, json::Value::null(), st.session->revision(),
                         st.session->revision(), st.session->eventSeq());
            continue;
        }

        if (type == "session.revoke_path") {
            if (!st.identity.canGrantPaths) {
                sendError(ctx, st, id, "PERMISSION_DENIED", "sin permiso para revocar rutas");
                continue;
            }
            std::string unknown;
            if (!checkAllowedFields(msg, {"type", "id", "protocol", "grantId"}, unknown)) {
                sendError(ctx, st, id, "VALIDATION_UNKNOWN_FIELD", "campo no permitido: " + unknown, unknown);
                continue;
            }
            std::string grantId, ferr;
            if (!getStringField(msg, "grantId", grantId, true, 128, ferr)) {
                sendError(ctx, st, id, "VALIDATION_INVALID_TYPE", ferr, "grantId");
                continue;
            }
            std::string sel;
            if (!st.session->revokePath(grantId, sel)) {
                sendError(ctx, st, id, "NOT_FOUND", sel, "grantId");
                continue;
            }
            json::Value result = json::Value::object();
            result.set("revoked", json::Value::str(grantId));
            sendResponse(ctx, st, id, true, result, json::Value::null(), st.session->revision(),
                         st.session->revision(), st.session->eventSeq());
            continue;
        }

        if (type == "session.list_grants") {
            std::string unknown;
            if (!checkAllowedFields(msg, {"type", "id", "protocol"}, unknown)) {
                sendError(ctx, st, id, "VALIDATION_UNKNOWN_FIELD", "campo no permitido: " + unknown, unknown);
                continue;
            }
            json::Value arr = json::Value::array();
            for (const auto& g : st.session->listGrants()) {
                json::Value gj = json::Value::object();
                gj.set("grantId", json::Value::str(g.id));
                gj.set("path", json::Value::str(g.canonicalPath));
                gj.set("expiresAtEpochMs", json::Value::integer(g.expiresAtEpochMs));
                arr.push(std::move(gj));
            }
            sendResponse(ctx, st, id, true, arr, json::Value::null(), st.session->revision(),
                         st.session->revision(), st.session->eventSeq());
            continue;
        }

        if (type == "events.poll") {
            std::string unknown;
            if (!checkAllowedFields(msg, {"type", "id", "protocol", "sinceSeq", "limit"}, unknown)) {
                sendError(ctx, st, id, "VALIDATION_UNKNOWN_FIELD", "campo no permitido: " + unknown, unknown);
                continue;
            }
            int64_t since = 0, limit = 100;
            std::string ferr;
            if (!getIntField(msg, "sinceSeq", since, false, ferr) || !getIntField(msg, "limit", limit, false, ferr) ||
                since < 0 || limit < 1 || limit > 1000) {
                sendError(ctx, st, id, "VALIDATION_OUT_OF_RANGE", "sinceSeq/limit invalidos");
                continue;
            }
            auto events = st.session->pollEvents(since, static_cast<size_t>(limit));
            json::Value arr = json::Value::array();
            int64_t nextSeq = since;
            for (const auto& e : events) {
                arr.push(daw::core::session::eventToJson(e));
                if (e.seq > nextSeq) nextSeq = e.seq;
            }
            json::Value result = json::Value::object();
            result.set("events", std::move(arr));
            result.set("nextSeq", json::Value::integer(nextSeq));
            result.set("lastSeq", json::Value::integer(st.session->eventSeq()));
            sendResponse(ctx, st, id, true, result, json::Value::null(), st.session->revision(),
                         st.session->revision(), st.session->eventSeq());
            continue;
        }

        if (type == "session.close") {
            if (!st.identity.canManageSession) {
                sendError(ctx, st, id, "PERMISSION_DENIED", "solo el owner puede cerrar la sesion");
                continue;
            }
            std::string unknown;
            if (!checkAllowedFields(msg, {"type", "id", "protocol"}, unknown)) {
                sendError(ctx, st, id, "VALIDATION_UNKNOWN_FIELD", "campo no permitido: " + unknown, unknown);
                continue;
            }
            const std::string sid = st.identity.sessionId;
            const int64_t rev = st.session->revision();
            const int64_t es = st.session->eventSeq();
            if (st.clientRegistered && st.session) st.session->removeClient();
            st.clientRegistered = false;
            std::string sel;
            const bool closed = ctx.manager.closeSession(sid, sel);
            st.session.reset();
            if (!closed) {
                sendError(ctx, st, id, "SESSION_NOT_FOUND", sel);
                continue;
            }
            json::Value result = json::Value::object();
            result.set("closed", json::Value::str(sid));
            sendResponse(ctx, st, id, true, result, json::Value::null(), rev, rev, es);
            ctx.log("sesion cerrada " + sid);
            continue;
        }

        if (type == "daemon.info") {
            std::string unknown;
            if (!checkAllowedFields(msg, {"type", "id", "protocol"}, unknown)) {
                sendError(ctx, st, id, "VALIDATION_UNKNOWN_FIELD", "campo no permitido: " + unknown, unknown);
                continue;
            }
            json::Value result = json::Value::object();
            result.set("version", json::Value::str(kVersion));
            result.set("protocol", json::Value::integer(daw::ipc::kProtocolVersion));
            result.set("pipe", json::Value::str(ctx.pipeName));
            result.set("maxFrameBytes", json::Value::integer(daw::ipc::kMaxFrameBytes));
            result.set("sessionCount", json::Value::integer(static_cast<int64_t>(ctx.manager.sessionCount())));
            sendResponse(ctx, st, id, true, result, json::Value::null());
            continue;
        }

        if (type == "daemon.shutdown") {
            std::string unknown;
            if (!checkAllowedFields(msg, {"type", "id", "protocol"}, unknown)) {
                sendError(ctx, st, id, "VALIDATION_UNKNOWN_FIELD", "campo no permitido: " + unknown, unknown);
                continue;
            }
            json::Value result = json::Value::object();
            result.set("shuttingDown", json::Value::boolean(true));
            sendResponse(ctx, st, id, true, result, json::Value::null());
            ctx.log("apagado solicitado por cliente autenticado");
            ctx.requestStop();
            break;
        }

        sendError(ctx, st, id, "PROTOCOL_ERROR", "tipo de mensaje desconocido: " + type);
    }
    cleanup();
}

} // namespace

int main(int argc, char** argv) {
    std::string pipeName = "dawai-core";
    std::string tokenFile;
    std::vector<std::string> allowDirs;
    int64_t idleTimeoutSeconds = 0;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--help" || a == "-h") { printHelp(); return 0; }
        if (a == "--version") { std::cout << "dawai-core " << kVersion << " (C++20, sin Qt)\n"; return 0; }
        if (a == "--pipe" && i + 1 < argc) { pipeName = argv[++i]; continue; }
        if (a == "--token-file" && i + 1 < argc) { tokenFile = argv[++i]; continue; }
        if (a == "--allow-dir" && i + 1 < argc) { allowDirs.push_back(argv[++i]); continue; }
        if (a == "--idle-timeout" && i + 1 < argc) {
            try { idleTimeoutSeconds = std::stoll(argv[++i]); } catch (...) { idleTimeoutSeconds = -1; }
            if (idleTimeoutSeconds < 0) { std::cerr << "idle-timeout invalido\n"; return 2; }
            continue;
        }
        if (a == "--audio") { /* reserved: per-session audio=true is explicit */ continue; }
        if (a == "--no-audio") { continue; }
        std::cerr << "opcion no reconocida: " << a << "\n";
        printHelp();
        return 2;
    }
    if (tokenFile.empty()) tokenFile = defaultTokenFile();
    std::string daemonToken, terr;
    if (!loadOrCreateToken(tokenFile, daemonToken, terr)) {
        std::cerr << "[dawai-core] error token-file: " << terr << "\n";
        return 1;
    }
    std::vector<std::string> canonicalDirs;
    for (const auto& d : allowDirs) {
        auto cp = daw::core::canonicalizePath(d);
        if (!cp.ok) {
            std::cerr << "[dawai-core] allow-dir invalido: " << cp.error << "\n";
            return 2;
        }
        canonicalDirs.push_back(cp.path);
    }

    DaemonContext ctx(canonicalDirs);
    ctx.pipeName = daw::ipc::NamedPipeServer::normalizePipeName(pipeName);
    ctx.daemonToken = daemonToken;
    ctx.tokenFile = tokenFile;

    std::string serr;
    if (!ctx.server.start(ctx.pipeName, [&ctx](std::shared_ptr<daw::ipc::IConnection> conn) {
            handleConnection(ctx, std::move(conn));
        }, serr)) {
        std::cerr << "[dawai-core] no se pudo iniciar: " << serr << "\n";
        return 1;
    }
    ctx.log(std::string("escuchando en ") + ctx.pipeName + " (token-file: " + tokenFile + ")");
    ctx.log("allow-dir iniciales: " + std::to_string(canonicalDirs.size()) +
            " | idle-timeout: " + (idleTimeoutSeconds > 0 ? std::to_string(idleTimeoutSeconds) + "s" : std::string("desactivado")));

    while (!ctx.stopRequested.load(std::memory_order_acquire)) {
        std::unique_lock<std::mutex> lk(ctx.stopMutex);
        ctx.stopCv.wait_for(lk, std::chrono::milliseconds(1000), [&]() {
            return ctx.stopRequested.load(std::memory_order_acquire);
        });
        if (ctx.stopRequested.load(std::memory_order_acquire)) break;
        if (idleTimeoutSeconds > 0) ctx.manager.pruneIdle(idleTimeoutSeconds);
    }
    ctx.log("cerrando sesiones...");
    ctx.manager.shutdownAll();
    ctx.server.stop();
    ctx.log("apagado limpio");
    return 0;
}
