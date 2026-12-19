#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// Punto de entrada CLI. Modos: mcp | serve | render | info | script.
// GUI y scripting comparten el mismo Dispatcher (paridad interfaz/API).
#include "ai/McpServer.hpp"
#include "audio/Wasapi.hpp"
#include "client/ConnectedMcpServer.hpp"
#include "client/CoreClient.hpp"
#include "plugins/ClapHost.hpp"
#include "plugins/Vst3Host.hpp"
#include "plugins/WorkerProcess.hpp"
#include "core/Commands.hpp"
#include "json/Json.hpp"
#include <filesystem>
#include <algorithm>
#include <process.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace daw::core;
namespace json = daw::json;
namespace fs = std::filesystem;

namespace {

void printHelp() {
    std::cout <<
        "AI-Native DAW (Fase 2B.2) - uso:\n"
        "  daw mcp [--allow read,edit,export,file] [--allow-dir RUTA]... [--standalone]\n"
        "      Servidor MCP por stdio en modo standalone (Dispatcher local).\n"
        "  daw mcp --connect --pipe NOMBRE --token-file RUTA --session ID \\\n"
        "          --session-token-file RUTA [--resume-token-file RUTA] [--label L] [--profile P]\n"
        "      Servidor MCP como fachada del daemon (sin Project local).\n"
        "  daw serve [--allow ...] [--allow-dir RUTA]... [--no-audio]\n"
        "      API local JSONL standalone: una linea de comando JSON por peticion.\n"
        "  daw serve --connect --pipe NOMBRE --token-file RUTA --session ID \\\n"
        "          --session-token-file RUTA [--resume-token-file RUTA] [--label L] [--profile P]\n"
        "      API JSONL conectada a una sesion compartida del daemon.\n"
        "      (--connect-create [--session-name N] [--audio] [--session-token-out RUTA]\n"
        "       [--resume-token-out RUTA]) crea la sesion y escribe sus tokens en ficheros.\n"
        "  daw render <proyecto.daw.json> <salida.wav> [startTick] [endTick]\n"
        "      Render offline sin GUI ni dispositivo.\n"
        "  daw info\n"
        "      Info del sistema/capacidades (JSON).\n"
        "  daw script <script.py> [--allow perms] [--allow-dir RUTA] [-- args]\n"
        "      Ejecuta un script Python contra el dispatcher (SDK en sdk/python).\n";
}

struct Args {
    std::vector<std::string> positional;
    std::vector<std::string> permissions = {"read", "edit", "export", "file"};
    std::vector<std::string> allowDirs;
    bool noAudio = false;
    bool ok = true;
    // Fase 2B.2: modo conectado al daemon (mcp/serve).
    bool connect = false;
    bool connectCreate = false;
    bool standaloneFlag = false;
    bool audio = false;
    std::string pipe = "dawai-core";
    std::string tokenFile;
    std::string sessionId;
    std::string sessionTokenFile;
    std::string resumeTokenFile;
    std::string sessionTokenOut;
    std::string resumeTokenOut;
    std::string label;
    std::string profile;
    std::string sessionName = "Untitled Session";
};

Args parseArgs(const std::vector<std::string>& argv, size_t start) {
    Args a;
    auto needValue = [&](size_t& i, const std::string& opt, std::string& out) -> bool {
        if (i + 1 >= argv.size()) {
            std::cerr << "falta valor para " << opt << "\n";
            a.ok = false;
            return false;
        }
        out = argv[++i];
        return true;
    };
    for (size_t i = start; i < argv.size(); ++i) {
        const std::string& s = argv[i];
        if (s == "--allow" && i + 1 < argv.size()) {
            a.permissions.clear();
            std::string list = argv[++i];
            size_t pos = 0;
            while (pos <= list.size()) {
                size_t comma = list.find(',', pos);
                std::string tok = list.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
                if (!tok.empty()) a.permissions.push_back(tok);
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
        } else if (s == "--allow-dir" && i + 1 < argv.size()) {
            a.allowDirs.push_back(argv[++i]);
        } else if (s == "--no-audio") {
            a.noAudio = true;
        } else if (s == "--audio") {
            a.audio = true;
        } else if (s == "--standalone") {
            a.standaloneFlag = true;
        } else if (s == "--connect") {
            a.connect = true;
        } else if (s == "--connect-create") {
            a.connect = true;
            a.connectCreate = true;
        } else if (s == "--pipe") {
            needValue(i, s, a.pipe);
        } else if (s == "--token-file") {
            needValue(i, s, a.tokenFile);
        } else if (s == "--session") {
            needValue(i, s, a.sessionId);
        } else if (s == "--session-token-file") {
            needValue(i, s, a.sessionTokenFile);
        } else if (s == "--resume-token-file") {
            needValue(i, s, a.resumeTokenFile);
        } else if (s == "--session-token-out") {
            needValue(i, s, a.sessionTokenOut);
        } else if (s == "--resume-token-out") {
            needValue(i, s, a.resumeTokenOut);
        } else if (s == "--label") {
            needValue(i, s, a.label);
        } else if (s == "--profile") {
            needValue(i, s, a.profile);
        } else if (s == "--session-name") {
            needValue(i, s, a.sessionName);
        } else if (!s.empty() && s[0] == '-') {
            std::cerr << "opción no reconocida: " << s << "\n";
            a.ok = false;
        } else {
            a.positional.push_back(s);
        }
    }
    if (a.standaloneFlag && a.connect) {
        std::cerr << "--standalone y --connect son excluyentes\n";
        a.ok = false;
    }
    return a;
}

std::string defaultDaemonTokenFile() {
    const char* base = std::getenv("LOCALAPPDATA");
    fs::path dir = (base && *base) ? fs::path(base) / "DAWAI" : fs::current_path();
    return (dir / "daemon.token").string();
}

std::string trimCopy(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

bool readTokenFile(const std::string& path, std::string& out) {
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    out = trimCopy(ss.str());
    return !out.empty();
}

bool writeTokenFile(const std::string& path, const std::string& value) {
    if (path.empty()) return true;
    std::error_code ec;
    fs::path p(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << value << "\n";
    return static_cast<bool>(out);
}

std::unique_ptr<daw::audio::WasapiEngine> attachAudio(Dispatcher& d, bool enabled) {
    auto engine = std::make_unique<daw::audio::WasapiEngine>();
    if (!enabled) return engine;
    daw::audio::WasapiEngine* eng = engine.get();
    d.transport.publish = [eng](const Project& proj) -> std::optional<std::string> {
        std::string base = ".";
        if (!proj.filePath.empty()) {
            fs::path pp(proj.filePath);
            if (pp.has_parent_path()) base = pp.parent_path().string();
        }
        std::string e;
        if (!eng->publish(proj, base, e)) return e;
        return std::nullopt;
    };
    d.transport.play = [eng]() -> std::optional<std::string> {
        std::string e;
        if (!eng->play(e)) return e;
        return std::nullopt;
    };
    d.transport.stop = [eng]() { eng->stopPlayback(); };
    d.transport.isPlaying = [eng]() { return eng->isPlaying(); };
    d.transport.positionTicks = [eng, &d]() -> int64_t {
        int sr = eng->sampleRate();
        if (sr <= 0) return 0;
        return daw::audio::samplesToTicks(d.project(), eng->positionSamples(), sr);
    };
    d.transport.seekTicks = [eng, &d](int64_t tick) {
        int sr = eng->sampleRate();
        if (sr <= 0) return;
        eng->seekSamples(daw::audio::ticksToSamples(d.project(), tick, sr));
    };
    d.transport.deviceName = [eng]() { return eng->deviceName(); };
    d.transport.sampleRate = [eng]() { return eng->sampleRate(); };
    d.transport.outputDevices = []() { return daw::audio::enumerateOutputDevices(); };
    d.transport.setMonitorRing = [eng](std::shared_ptr<daw::audio::SampleRing> ring) { eng->setMonitorRing(ring); };
    d.transport.openEditor = [eng](int64_t trackId, int64_t effectId, uint64_t parentHwnd) -> std::optional<std::string> {
        std::string e;
        if (!eng->openEditorFor(trackId, effectId, reinterpret_cast<void*>(static_cast<uintptr_t>(parentHwnd)), e)) return e;
        return std::nullopt;
    };
    d.transport.closeEditor = [eng](int64_t trackId, int64_t effectId) { return eng->closeEditorFor(trackId, effectId); };
    d.transport.capturePluginState = [eng](int64_t trackId, int64_t effectId, std::string& out, std::string& e) {
        return eng->capturePluginStateFor(trackId, effectId, out, e);
    };
    d.transport.routingEngineInfo = [eng]() -> std::string { return eng->routingEngineInfoJson(); };
    d.transport.routingLevels = [eng]() -> std::string { return eng->routingLevelsJson(); };
    d.transport.fxGridEngineInfo = [eng]() -> std::string { return eng->fxGridEngineInfoJson(); };
    d.transport.fxGridLevels = [eng]() -> std::string { return eng->fxGridLevelsJson(); };
    std::string err;
    if (!eng->start(-1, err)) {
        std::cerr << "[daw] WASAPI no disponible: " << err << " (se continúa sin reproducción en vivo)\n";
        return engine;
    }
    std::cerr << "[daw] WASAPI listo: " << eng->deviceName() << " @ " << eng->sampleRate() << " Hz\n";
    d.transport.publish(d.project());
    return engine;
}

std::string errorJson(const Error& e) {
    json::Value ev = json::Value::object();
    ev.set("code", json::Value::str(e.code));
    ev.set("message", json::Value::str(e.message));
    if (!e.field.empty()) ev.set("field", json::Value::str(e.field));
    ev.set("retryable", json::Value::boolean(e.retryable));
    if (!e.details.isNull()) ev.set("details", e.details);
    return json::stringify(ev);
}

int runServe(const Args& args);

int runServeConnected(const Args& args) {
    using daw::client::CoreClient;
    using daw::client::Reply;
    using daw::client::RequestOptions;
    std::string daemonToken;
    const std::string tokenFile = args.tokenFile.empty() ? defaultDaemonTokenFile() : args.tokenFile;
    if (!readTokenFile(tokenFile, daemonToken)) {
        std::cerr << "[daw-serve] no se pudo leer --token-file: " << tokenFile << "\n";
        return 2;
    }
    CoreClient client;
    std::string err;
    const std::string label = args.label.empty() ? "local-api" : args.label;
    if (!client.connect(args.pipe, daemonToken, label, err, 5000)) {
        std::cerr << "[daw-serve] no se pudo conectar al daemon: " << err << "\n";
        return 1;
    }
    std::string sid = args.sessionId;
    std::string sessionToken;
    std::string resumeToken;
    if (args.connectCreate) {
        if (args.sessionTokenOut.empty() || args.resumeTokenOut.empty()) {
            std::cerr << "[daw-serve] --connect-create exige --session-token-out y --resume-token-out (tokens nunca por stdout)\n";
            client.disconnect();
            return 2;
        }
        Reply cr;
        if (!client.createSession(args.sessionName, args.audio, cr)) {
            std::cerr << "[daw-serve] session.create fallo: " << cr.error.code << ": " << cr.error.message << "\n";
            client.disconnect();
            return 1;
        }
        sid = client.sessionId();
        sessionToken = client.sessionToken();
        resumeToken = client.resumeToken();
        if (!writeTokenFile(args.sessionTokenOut, sessionToken) || !writeTokenFile(args.resumeTokenOut, resumeToken)) {
            std::cerr << "[daw-serve] no se pudieron escribir los ficheros de tokens\n";
            client.disconnect();
            return 1;
        }
        std::cerr << "[daw-serve] sesion creada " << sid << " (tokens en ficheros)\n";
    } else {
        if (args.sessionId.empty() || args.sessionTokenFile.empty()) {
            std::cerr << "[daw-serve] --connect exige --session y --session-token-file\n";
            client.disconnect();
            return 2;
        }
        if (!readTokenFile(args.sessionTokenFile, sessionToken)) {
            std::cerr << "[daw-serve] no se pudo leer --session-token-file\n";
            client.disconnect();
            return 2;
        }
        if (!args.resumeTokenFile.empty()) {
            std::error_code ec;
            if (fs::exists(args.resumeTokenFile, ec) && !readTokenFile(args.resumeTokenFile, resumeToken)) {
                std::cerr << "[daw-serve] --resume-token-file existe pero no se pudo leer\n";
                client.disconnect();
                return 2;
            }
        }
        Reply ar;
        if (!client.attachSession(sid, sessionToken, label, ar, resumeToken)) {
            std::cerr << "[daw-serve] session.attach fallo: " << ar.error.code << ": " << ar.error.message << "\n";
            client.disconnect();
            return 1;
        }
        if (!args.profile.empty() && client.profile() != args.profile) {
            std::cerr << "[daw-serve] el perfil de la sesion ('" << client.profile()
                      << "') no coincide con --profile '" << args.profile << "'\n";
            client.disconnect();
            return 1;
        }
        resumeToken = client.resumeToken();
        if (!args.resumeTokenFile.empty() && !writeTokenFile(args.resumeTokenFile, resumeToken)) {
            std::cerr << "[daw-serve] no se pudo actualizar --resume-token-file\n";
            client.disconnect();
            return 1;
        }
        std::cerr << "[daw-serve] conectado a " << sid << " como " << client.actor()
                  << " (" << client.profile() << ", revision " << client.revision() << ")\n";
    }

    std::string effectiveResume = client.resumeToken();
    auto tryReattach = [&]() -> bool {
        if (client.isConnected()) return true;
        std::string cerr;
        client.disconnect();
        if (!client.connect(args.pipe, daemonToken, label, cerr, 5000)) return false;
        Reply ar;
        if (!client.attachSession(sid, sessionToken, label, ar, effectiveResume)) {
            client.disconnect();
            return false;
        }
        effectiveResume = client.resumeToken();
        if (!args.resumeTokenFile.empty()) writeTokenFile(args.resumeTokenFile, effectiveResume);
        return true;
    };

    const auto specs = daw::core::allCommandSpecs();
    auto emit = [](const json::Value& resp) {
        std::cout << json::stringify(resp) << "\n" << std::flush;
    };
    auto baseResp = [](const json::Value& id, const std::string& command, bool ok) {
        json::Value resp = json::Value::object();
        resp.set("id", id);
        resp.set("command", json::Value::str(command));
        resp.set("ok", json::Value::boolean(ok));
        return resp;
    };
    auto errValue = [](const daw::core::Error& e, const std::string& overrideCode = std::string(),
                       const std::string& overrideMsg = std::string()) {
        json::Value ev = json::Value::object();
        ev.set("code", json::Value::str(overrideCode.empty() ? e.code : overrideCode));
        ev.set("message", json::Value::str(overrideMsg.empty() ? e.message : overrideMsg));
        if (!e.field.empty()) ev.set("field", json::Value::str(e.field));
        ev.set("retryable", json::Value::boolean(e.retryable));
        return ev;
    };

    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        auto parsed = json::parse(line);
        if (!parsed.value || !parsed.value->isObject()) {
            json::Value resp = baseResp(json::Value::null(), "", false);
            daw::core::Error e;
            e.code = "PARSE_ERROR";
            e.message = parsed.value ? "el mensaje debe ser un objeto JSON" : parsed.error;
            resp.set("error", errValue(e));
            emit(resp);
            continue;
        }
        const json::Value& env = *parsed.value;
        json::Value id = env.has("id") ? *env.find("id") : json::Value::null();
        std::string command;
        if (env.has("command") && env.find("command")->isString()) command = env.find("command")->asString();
        json::Value params = json::Value::object();
        if (env.has("params") && env.find("params")->isObject()) params = *env.find("params");
        if (command.empty()) {
            json::Value resp = baseResp(id, command, false);
            daw::core::Error e;
            e.code = "VALIDATION_MISSING_FIELD";
            e.message = "falta command";
            resp.set("error", errValue(e));
            emit(resp);
            continue;
        }
        // Reconexion segura para la *siguiente* peticion; nunca se reenvia la
        // peticion anterior (evita repetir mutaciones inciertas).
        if (!tryReattach()) {
            json::Value resp = baseResp(id, command, false);
            daw::core::Error e;
            e.code = "TRANSPORT_ERROR";
            e.message = "sin conexion con el daemon (y fallo el reattach)";
            resp.set("error", errValue(e));
            resp.set("revision", json::Value::integer(client.revision()));
            resp.set("stateVersion", json::Value::integer(client.revision()));
            resp.set("eventSeq", json::Value::integer(client.eventSeq()));
            emit(resp);
            continue;
        }
        // Comandos meta de la sesion compartida (no pasan por Dispatcher).
        if (command == "session.status" || command == "session.info") {
            Reply info;
            client.sessionInfo(info);
            Reply tel;
            client.telemetryGet(tel);
            json::Value res = json::Value::object();
            res.set("mode", json::Value::str("daemon"));
            res.set("connected", json::Value::boolean(client.isConnected()));
            res.set("sessionId", json::Value::str(client.sessionId()));
            res.set("clientId", json::Value::str(client.clientId()));
            res.set("connectionId", json::Value::str(client.connectionId()));
            res.set("actor", json::Value::str(client.actor()));
            res.set("profile", json::Value::str(client.profile()));
            json::Value perms = json::Value::array();
            for (const auto& p : client.permissions()) perms.push(json::Value::str(p));
            res.set("permissions", std::move(perms));
            json::Value caps = json::Value::array();
            for (const auto& c : client.capabilities()) caps.push(json::Value::str(c));
            res.set("capabilities", std::move(caps));
            res.set("revision", json::Value::integer(client.revision()));
            res.set("eventSeq", json::Value::integer(client.eventSeq()));
            res.set("resumed", json::Value::boolean(client.lastResumed()));
            if (info.ok) {
                res.set("session", info.result);
                if (command == "session.info") res = info.result;
            }
            if (command == "session.status" && tel.ok) res.set("telemetry", tel.result);
            json::Value resp = baseResp(id, command, true);
            resp.set("result", std::move(res));
            resp.set("stateVersion", json::Value::integer(client.revision()));
            resp.set("revision", json::Value::integer(client.revision()));
            resp.set("eventSeq", json::Value::integer(client.eventSeq()));
            emit(resp);
            continue;
        }
        if (command == "session.snapshot") {
            json::Value snap;
            std::string ferr;
            if (!client.fetchSnapshot(snap, ferr, 3)) {
                json::Value resp = baseResp(id, command, false);
                daw::core::Error e;
                e.code = "SNAPSHOT_FAILED";
                e.message = ferr;
                resp.set("error", errValue(e));
                resp.set("revision", json::Value::integer(client.revision()));
                resp.set("stateVersion", json::Value::integer(client.revision()));
                resp.set("eventSeq", json::Value::integer(client.eventSeq()));
                emit(resp);
                continue;
            }
            json::Value resp = baseResp(id, command, true);
            resp.set("result", snap);
            resp.set("revision", snap.find("revision") ? *snap.find("revision") : json::Value::integer(client.revision()));
            resp.set("stateVersion", json::Value::integer(client.revision()));
            resp.set("eventSeq", snap.find("eventSeq") ? *snap.find("eventSeq") : json::Value::integer(client.eventSeq()));
            emit(resp);
            continue;
        }
        if (command == "session.events" || command == "events.poll") {
            int64_t since = client.eventSeq(), limit = 100;
            if (const auto* sv = params.find("sinceSeq"); sv && sv->isNumber()) since = sv->asInt();
            if (const auto* lv = params.find("limit"); lv && lv->isNumber()) limit = lv->asInt();
            if (since < 0) since = 0;
            if (limit < 1) limit = 1;
            if (limit > 1000) limit = 1000;
            Reply pr;
            if (!client.pollEvents(since, static_cast<size_t>(limit), pr)) {
                json::Value resp = baseResp(id, command, false);
                resp.set("error", errValue(pr.error));
                resp.set("revision", json::Value::integer(client.revision()));
                resp.set("stateVersion", json::Value::integer(client.revision()));
                resp.set("eventSeq", json::Value::integer(client.eventSeq()));
                emit(resp);
                continue;
            }
            json::Value resp = baseResp(id, command, true);
            resp.set("result", pr.result);
            resp.set("revision", json::Value::integer(pr.revision));
            resp.set("stateVersion", json::Value::integer(pr.stateVersion));
            resp.set("eventSeq", json::Value::integer(pr.eventSeq));
            emit(resp);
            continue;
        }
        if (command == "telemetry.get") {
            Reply tel;
            if (!client.telemetryGet(tel)) {
                json::Value resp = baseResp(id, command, false);
                resp.set("error", errValue(tel.error));
                resp.set("revision", json::Value::integer(client.revision()));
                resp.set("stateVersion", json::Value::integer(client.revision()));
                resp.set("eventSeq", json::Value::integer(client.eventSeq()));
                emit(resp);
                continue;
            }
            json::Value resp = baseResp(id, command, true);
            resp.set("result", tel.result);
            resp.set("revision", json::Value::integer(tel.revision));
            resp.set("stateVersion", json::Value::integer(tel.stateVersion));
            resp.set("eventSeq", json::Value::integer(tel.eventSeq));
            emit(resp);
            continue;
        }

        RequestOptions opts;
        if (const auto* er = env.find("expectedRevision"); er && er->isNumber()) opts.expectedRevision = er->asInt();
        if (const auto* op = env.find("opId"); op && op->isString()) opts.opId = op->asString();
        if (const auto* sim = env.find("simulate"); sim && sim->isBool()) opts.simulate = sim->asBool();
        Reply reply;
        const bool transportOk = client.request(command, params, opts, reply);
        json::Value resp = baseResp(id, command, reply.ok);
        resp.set("revision", json::Value::integer(reply.revision));
        resp.set("stateVersion", json::Value::integer(reply.stateVersion));
        resp.set("eventSeq", json::Value::integer(reply.eventSeq));
        if (reply.idempotentReplay) resp.set("idempotentReplay", json::Value::boolean(true));
        if (reply.ok) {
            resp.set("result", reply.result);
        } else {
            daw::core::Error e = reply.error;
            std::string code = e.code, msg = e.message;
            if (!transportOk && (code == "TRANSPORT_ERROR" || code == "PROTOCOL_ERROR")) {
                if (daw::core::commandIsMutating(specs, command, params) && !opts.simulate) {
                    code = "OUTCOME_UNKNOWN";
                    msg = "conexion perdida durante la mutacion: resultado desconocido; verifique el estado antes de reintentar";
                }
            }
            json::Value ev = errValue(e, code, msg);
            if (reply.failedIndex >= 0) {
                json::Value det = json::Value::object();
                det.set("failedIndex", json::Value::integer(reply.failedIndex));
                ev.set("details", std::move(det));
            }
            resp.set("error", std::move(ev));
            if (reply.failedIndex >= 0) resp.set("failedIndex", json::Value::integer(reply.failedIndex));
        }
        emit(resp);
    }
    client.disconnect();
    return 0;
}

int runMcpConnected(const Args& args) {
    std::string daemonToken;
    const std::string tokenFile = args.tokenFile.empty() ? defaultDaemonTokenFile() : args.tokenFile;
    if (!readTokenFile(tokenFile, daemonToken)) {
        std::cerr << "[daw-mcp] no se pudo leer --token-file: " << tokenFile << "\n";
        return 2;
    }
    if (args.sessionId.empty() || args.sessionTokenFile.empty()) {
        std::cerr << "[daw-mcp] --connect exige --session y --session-token-file\n";
        return 2;
    }
    std::string sessionToken, resumeToken;
    if (!readTokenFile(args.sessionTokenFile, sessionToken)) {
        std::cerr << "[daw-mcp] no se pudo leer --session-token-file\n";
        return 2;
    }
    if (!args.resumeTokenFile.empty()) {
        std::error_code ec;
        if (fs::exists(args.resumeTokenFile, ec) && !readTokenFile(args.resumeTokenFile, resumeToken)) {
            std::cerr << "[daw-mcp] --resume-token-file existe pero no se pudo leer\n";
            return 2;
        }
    }
    daw::client::ConnectedMcpServer::Config cfg;
    cfg.pipeName = args.pipe;
    cfg.daemonToken = daemonToken;
    cfg.sessionId = args.sessionId;
    cfg.sessionToken = sessionToken;
    cfg.resumeToken = resumeToken;
    cfg.label = args.label.empty() ? "daw-mcp" : args.label;
    cfg.expectedProfile = args.profile;
    daw::client::ConnectedMcpServer server(cfg);
    std::string err;
    if (!server.connect(err)) {
        std::cerr << "[daw-mcp] no se pudo conectar a la sesion: " << err << "\n";
        return 1;
    }
    const std::string updatedResume = server.resumeTokenOut();
    if (!args.resumeTokenFile.empty() && !updatedResume.empty())
        writeTokenFile(args.resumeTokenFile, updatedResume);
    int rc = server.serveStdio();
    if (!args.resumeTokenFile.empty()) {
        const std::string rt = server.resumeTokenOut();
        if (!rt.empty()) writeTokenFile(args.resumeTokenFile, rt);
    }
    return rc;
}

int runServe(const Args& args) {
    Dispatcher d;
    for (const auto& dir : args.allowDirs) d.allowDir(dir);
    auto engine = attachAudio(d, !args.noAudio);
    std::cerr << "[daw-serve] API local JSONL lista en stdin/stdout.\n";
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        json::Value resp = json::Value::object();
        auto parsed = json::parse(line);
        if (!parsed.value) {
            resp.set("ok", json::Value::boolean(false));
            resp.set("error", json::Value::object());
            auto* ev = resp.findMut("error");
            ev->set("code", json::Value::str("PARSE_ERROR"));
            ev->set("message", json::Value::str(parsed.error));
            std::cout << json::stringify(resp) << "\n" << std::flush;
            continue;
        }
        const json::Value& env = *parsed.value;
        json::Value id = env.isObject() && env.has("id") ? *env.find("id") : json::Value::null();
        std::string command;
        if (env.isObject() && env.has("command") && env.find("command")->isString()) command = env.find("command")->asString();
        json::Value params = json::Value::object();
        if (env.isObject() && env.has("params") && env.find("params")->isObject()) params = *env.find("params");
        CallContext ctx;
        ctx.permissions = args.permissions;
        if (env.isObject() && env.has("permissions") && env.find("permissions")->isArray()) {
            // Security (Fase 2B.1): a request may only narrow the process
            // permission profile; it can never self-grant additional permissions.
            std::vector<std::string> requested;
            for (const auto& pv : env.find("permissions")->asArray())
                if (pv.isString()) requested.push_back(pv.asString());
            std::vector<std::string> effective;
            for (const auto& p : args.permissions) {
                if (std::find(requested.begin(), requested.end(), p) != requested.end()) effective.push_back(p);
            }
            ctx.permissions = effective;
        }
        // Actor identity is server-derived for this transport; client-supplied
        // actor/confirm fields are ignored. Sensitive confirmations cannot be
        // self-asserted; server-side approvals arrive in Fase 2B.9.
        ctx.actor = "local-api";
        ctx.confirm = false;
        if (env.isObject() && env.has("simulate") && env.find("simulate")->isBool())
            ctx.simulate = env.find("simulate")->asBool();
        ExecResult r = d.execute(command, params, ctx);
        resp.set("id", id);
        resp.set("command", json::Value::str(command));
        resp.set("ok", json::Value::boolean(r.ok));
        resp.set("stateVersion", json::Value::integer(d.stateVersion()));
        if (r.ok) {
            resp.set("result", r.result);
        } else {
            auto parsedErr = json::parse(errorJson(r.error));
            resp.set("error", parsedErr.value ? *parsedErr.value : json::Value::null());
            if (r.failedIndex >= 0) resp.set("failedIndex", json::Value::integer(r.failedIndex));
        }
        std::cout << json::stringify(resp) << "\n" << std::flush;
    }
    (void)engine;
    return 0;
}

int runRender(const Args& args) {
    if (args.positional.size() < 2) {
        std::cerr << "uso: daw render <proyecto> <salida.wav> [startTick] [endTick]\n";
        return 2;
    }
    Dispatcher d;
    fs::path proj = fs::absolute(args.positional[0]);
    fs::path out = fs::absolute(args.positional[1]);
    d.allowDir(proj.parent_path().string());
    d.allowDir(out.parent_path().string());
    CallContext ctx;
    ctx.permissions = {"read", "edit", "delete", "export", "file"};
    ctx.confirm = true;
    json::Value loadParams = json::Value::object();
    loadParams.set("path", json::Value::str(proj.string()));
    ExecResult load = d.execute("project.load", loadParams, ctx);
    if (!load.ok) {
        std::cerr << "no se pudo cargar el proyecto: " << load.error.code << " - " << load.error.message << "\n";
        return 1;
    }
    json::Value renderParams = json::Value::object();
    renderParams.set("outputPath", json::Value::str(out.string()));
    if (args.positional.size() >= 3) renderParams.set("startTick", json::Value::integer(std::stoll(args.positional[2])));
    if (args.positional.size() >= 4) renderParams.set("endTick", json::Value::integer(std::stoll(args.positional[3])));
    ExecResult rr = d.execute("render.offline", renderParams, ctx);
    if (!rr.ok) {
        std::cerr << "render falló: " << rr.error.code << " - " << rr.error.message << "\n";
        return 1;
    }
    std::cout << json::stringify(rr.result, true) << "\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args(argv, argv + argc);
    if (args.size() < 2 || args[1] == "--help" || args[1] == "-h" || args[1] == "help") {
        printHelp();
        return args.size() < 2 ? 2 : 0;
    }
    std::string mode = args[1];
    Args parsed = parseArgs(args, 2);
    if (!parsed.ok) return 2;

    if (mode == "plugin-scan-worker" || mode == "plugin-scan-worker-clap") {
        if (args.size() < 3) {
            std::cout << "{\"error\":\"uso: plugin-scan-worker <ruta>\"}\n";
            return 2;
        }
        std::string path = args[2];
        std::string serr;
        if (mode == "plugin-scan-worker-clap") {
            daw::plugins::PluginInfo info;
            if (!daw::plugins::scanClapPluginInProcess(path, info, serr)) {
                std::cout << "{\"error\":" << json::escapeString(serr) << "}\n";
                return 1;
            }
            std::cout << json::stringify(daw::plugins::worker::pluginInfoToJson(info)) << "\n";
            return 0;
        }
        auto classes = daw::plugins::scanVst3ClassesInProcess(path, serr);
        if (classes.empty() && !serr.empty()) {
            std::cout << "{\"error\":" << json::escapeString(serr) << "}\n";
            return 1;
        }
        json::Value arr = json::Value::array();
        for (const auto& ci : classes) arr.push(daw::plugins::worker::pluginInfoToJson(ci));
        std::cout << json::stringify(arr) << "\n";
        return 0;
    }

    if (mode == "info") {
        Dispatcher d;
        CallContext ctx;
        ctx.permissions = {"read"};
        ExecResult r = d.execute("system.info", json::Value::object(), ctx);
        ExecResult c = d.execute("system.capabilities", json::Value::object(), ctx);
        json::Value out = json::Value::object();
        out.set("info", r.result);
        out.set("capabilities", c.result);
        auto devs = daw::audio::enumerateOutputDevices();
        json::Value devArr = json::Value::array();
        for (const auto& s : devs) devArr.push(json::Value::str(s));
        out.set("outputDevices", std::move(devArr));
        std::cout << json::stringify(out, true) << "\n";
        return 0;
    }
    if (mode == "mcp") {
        if (parsed.connect) return runMcpConnected(parsed);
        Dispatcher d;
        for (const auto& dir : parsed.allowDirs) d.allowDir(dir);
        auto engine = attachAudio(d, !parsed.noAudio);
        daw::ai::McpServer server(d, parsed.permissions);
        int rc = server.serveStdio();
        (void)engine;
        return rc;
    }
    if (mode == "serve") {
        if (parsed.connect) return runServeConnected(parsed);
        return runServe(parsed);
    }
    if (mode == "render") {
        return runRender(parsed);
    }
    if (mode == "script") {
        // daw script <script.py> [--allow ...] [--actor ...] [--allow-dir ...] [-- args...]
        if (parsed.positional.empty()) {
            std::cerr << "uso: daw script <script.py> [--allow perms] [--allow-dir RUTA] [-- args]\n";
            return 2;
        }
        std::string script = parsed.positional[0];
        // Localizar runner.py del SDK junto al ejecutable o en el cwd.
        char exeBuf[MAX_PATH] = {};
        GetModuleFileNameA(nullptr, exeBuf, MAX_PATH);
        fs::path exeDir = fs::path(exeBuf).parent_path();
        std::vector<fs::path> cands = {exeDir / "sdk" / "python" / "runner.py",
                                       exeDir / ".." / "sdk" / "python" / "runner.py",
                                       fs::current_path() / "sdk" / "python" / "runner.py"};
        std::string runner;
        std::error_code ec;
        for (const auto& c : cands) if (fs::exists(c, ec)) { runner = fs::absolute(c, ec).string(); break; }
        if (runner.empty()) {
            std::cerr << "runner del SDK no encontrado (sdk/python/runner.py junto a daw.exe)\n";
            return 2;
        }
        const char* pyEnv = std::getenv("PYTHON");
        std::string python = pyEnv ? pyEnv : "python";
        std::string allowJoin;
        for (const auto& p : parsed.permissions) { if (!allowJoin.empty()) allowJoin += ","; allowJoin += p; }
        std::vector<std::string> argv;
        argv.push_back(python);
        argv.push_back(runner);
        argv.push_back(script);
        argv.push_back("--exe");
        argv.push_back(exeBuf);
        argv.push_back("--allow");
        argv.push_back(allowJoin);
        argv.push_back("--actor");
        argv.push_back("script");
        for (const auto& d : parsed.allowDirs) { argv.push_back("--allow-dir"); argv.push_back(d); }
        // Separador y args del script: recalcular desde argv original.
        bool dashdash = false;
        bool afterScript = false;
        for (size_t i = 2; i < args.size(); ++i) {
            if (!dashdash && args[i] == "--") { dashdash = true; argv.push_back("--"); continue; }
            if (dashdash) argv.push_back(args[i]);
            else if (args[i] == script) afterScript = true;
            else if (afterScript && args[i] != "--allow" && args[i] != "--allow-dir" && args[i] != "--no-audio") {
                // valores sueltos tras flags ya consumidas: ignorar (parseArgs los gestiono)
            }
        }
        std::vector<char*> cargv;
        for (auto& s : argv) cargv.push_back(s.data());
        cargv.push_back(nullptr);
        int rc = _spawnv(_P_WAIT, python.c_str(), cargv.data());
        if (rc < 0) {
            std::cerr << "no se pudo lanzar Python (PYTHON='" << python << "'): " << std::strerror(errno) << "\n";
            return 2;
        }
        return rc;
    }
    std::cerr << "modo desconocido: " << mode << "\n";
    printHelp();
    return 2;
}
