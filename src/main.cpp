#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// Punto de entrada CLI. Modos: mcp | serve | render | info | script.
// GUI y scripting comparten el mismo Dispatcher (paridad interfaz/API).
#include "ai/McpServer.hpp"
#include "audio/Wasapi.hpp"
#include "plugins/ClapHost.hpp"
#include "plugins/Vst3Host.hpp"
#include "plugins/WorkerProcess.hpp"
#include "core/Commands.hpp"
#include "json/Json.hpp"
#include <filesystem>
#include <algorithm>
#include <process.h>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace daw::core;
namespace json = daw::json;
namespace fs = std::filesystem;

namespace {

void printHelp() {
    std::cout <<
        "AI-Native DAW (Fase 1) - uso:\n"
        "  daw mcp [--allow read,edit,export,file] [--allow-dir RUTA]...\n"
        "      Servidor MCP por stdio para agentes IA.\n"
        "  daw serve [--allow ...] [--allow-dir RUTA]... [--no-audio]\n"
        "      API local JSONL: una línea de comando JSON por petición.\n"
        "      Ej.: {\"id\":1,\"command\":\"track.create\",\"params\":{\"kind\":\"midi\"},"
        "\"permissions\":[\"read\",\"edit\"]}\n"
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
};

Args parseArgs(const std::vector<std::string>& argv, size_t start) {
    Args a;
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
        } else if (!s.empty() && s[0] == '-') {
            std::cerr << "opción no reconocida: " << s << "\n";
            a.ok = false;
        } else {
            a.positional.push_back(s);
        }
    }
    return a;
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
    return json::stringify(ev);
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
        Dispatcher d;
        for (const auto& dir : parsed.allowDirs) d.allowDir(dir);
        auto engine = attachAudio(d, !parsed.noAudio);
        daw::ai::McpServer server(d, parsed.permissions);
        int rc = server.serveStdio();
        (void)engine;
        return rc;
    }
    if (mode == "serve") {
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
