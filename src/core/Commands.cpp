#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "Commands.hpp"
#include "core/session/PathGrants.hpp"
#include "core/RoutingGraph.hpp"
#include "audio/RoutingPlan.hpp"
#include "graph/GraphCompiler.hpp"
#include "ipc/NamedPipeTransport_Win32.hpp"
#include "ipc/Protocol.hpp"
#include "ipc/Security.hpp"
#include "audio/Analysis.hpp"
#include "audio/AudioFile.hpp"
#include "audio/Loudness.hpp"
#include "audio/TimeStretch.hpp"
#include "audio/Mp3.hpp"
#include "audio/Wav.hpp"
#include "audio/Effects.hpp"
#include "audio/Pdc.hpp"
#include "plugins/ClapHost.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <complex>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>

namespace daw::core {
namespace fs = std::filesystem;
using json::Value;

namespace {

void ensureErrorDetails(Error& e) {
    if (e.details.isObject()) {
        if (!e.details.find("projectChanged")) e.details.set("projectChanged", Value::boolean(false));
        if (!e.field.empty() && !e.details.find("field")) e.details.set("field", Value::str(e.field));
        return;
    }
    Value d = Value::object();
    if (!e.field.empty()) d.set("field", Value::str(e.field));
    d.set("projectChanged", Value::boolean(false));
    e.details = std::move(d);
}
CommandOutcome okOut(Value v) { CommandOutcome o; o.ok = true; o.result = std::move(v); return o; }
CommandOutcome errOut(Error e) { ensureErrorDetails(e); CommandOutcome o; o.ok = false; o.error = std::move(e); return o; }
CommandOutcome errOut(const std::string& code, const std::string& msg, const std::string& field = "") {
    return errOut(validationError(code, msg, field));
}

bool isObjectOrNull(const Value& v) { return v.isObject(); }

std::optional<Error> checkUnknown(const Value& params, const CommandSpec& spec) {
    if (!params.isObject()) return validationError("VALIDATION_INVALID_TYPE", "params debe ser un objeto");
    for (const auto& kv : params.asObject()) {
        bool known = false;
        for (const auto& p : spec.params) if (p.name == kv.first) known = true;
        if (!known) return validationError("VALIDATION_UNKNOWN_FIELD", "campo no admitido: " + kv.first, kv.first);
    }
    return std::nullopt;
}

std::optional<Error> reqInt(const Value& p, const char* name, int64_t& out, const CommandSpec& spec) {
    (void)spec;
    const Value* v = p.find(name);
    if (!v) return validationError("VALIDATION_MISSING_FIELD", std::string("falta campo requerido: ") + name, name);
    if (v->type() != Value::Type::Int) return validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba entero: ") + name, name);
    out = v->asInt();
    return std::nullopt;
}
std::optional<Error> optInt(const Value& p, const char* name, int64_t& out) {
    const Value* v = p.find(name);
    if (!v) return std::nullopt;
    if (v->type() != Value::Type::Int) return validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba entero: ") + name, name);
    out = v->asInt();
    return std::nullopt;
}
std::optional<Error> reqStr(const Value& p, const char* name, std::string& out) {
    const Value* v = p.find(name);
    if (!v) return validationError("VALIDATION_MISSING_FIELD", std::string("falta campo requerido: ") + name, name);
    if (!v->isString()) return validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba texto: ") + name, name);
    out = v->asString();
    return std::nullopt;
}
std::optional<Error> optStr(const Value& p, const char* name, std::string& out) {
    const Value* v = p.find(name);
    if (!v) return std::nullopt;
    if (!v->isString()) return validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba texto: ") + name, name);
    out = v->asString();
    return std::nullopt;
}
std::optional<Error> optNum(const Value& p, const char* name, double& out) {
    const Value* v = p.find(name);
    if (!v) return std::nullopt;
    if (!v->isNumber()) return validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba número: ") + name, name);
    out = v->asDouble();
    return std::nullopt;
}
std::optional<Error> optBool(const Value& p, const char* name, bool& out) {
    const Value* v = p.find(name);
    if (!v) return std::nullopt;
    if (!v->isBool()) return validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba booleano: ") + name, name);
    out = v->asBool();
    return std::nullopt;
}

bool rangeCheckInt(int64_t v, int64_t lo, int64_t hi, const char* field, Error& err) {
    if (v < lo || v > hi) { err = validationError("VALIDATION_OUT_OF_RANGE", std::string(field) + " fuera de rango", field); return false; }
    return true;
}
bool rangeCheckNum(double v, double lo, double hi, const char* field, Error& err) {
    if (!(v >= lo && v <= hi)) { err = validationError("VALIDATION_OUT_OF_RANGE", std::string(field) + " fuera de rango", field); return false; }
    return true;
}

Value trackSummaryJson(const Track& t) {
    Value j = Value::object();
    j.set("id", Value::integer(t.id));
    j.set("kind", Value::str(toString(t.kind)));
    j.set("name", Value::str(t.name));
    j.set("gainDb", Value::number(t.gainDb));
    j.set("pan", Value::number(t.pan));
    j.set("mute", Value::boolean(t.mute));
    j.set("solo", Value::boolean(t.solo));
    j.set("midiClipCount", Value::integer(static_cast<int64_t>(t.midiClips.size())));
    j.set("audioClipCount", Value::integer(static_cast<int64_t>(t.audioClips.size())));
    if (t.instrument) {
        Value ins = Value::object();
        ins.set("kind", Value::str(t.instrument->kind));
        ins.set("preset", Value::str(t.instrument->preset));
        j.set("instrument", std::move(ins));
    }
    return j;
}

Value statsToJson(const audio::RenderStats& st) {
    Value j = Value::object();
    j.set("peak", Value::number(st.peak));
    j.set("rms", Value::number(st.rms));
    j.set("frames", Value::integer(st.frames));
    j.set("durationSeconds", Value::number(st.durationSeconds));
    j.set("sampleRate", Value::integer(st.sampleRate));
    j.set("channels", Value::integer(st.channels));
    j.set("silent", Value::boolean(st.silent));
    return j;
}

std::string canonicalString(const fs::path& p) {
    const auto u8 = p.u8string();
    std::string raw(u8.begin(), u8.end());
    CanonicalPath cp = canonicalizePath(raw);
    if (!cp.ok) return raw;
    return cp.path;
}

std::wstring utf8ToWidePath(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) {
        n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
        if (n <= 0) return {};
        std::wstring w(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(CP_ACP, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
        return w;
    }
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

bool writeTextAtomic(const std::string& path, const std::string& content, std::string& error) {
    std::wstring wtarget = utf8ToWidePath(path);
    if (wtarget.empty()) { error = "ruta invalida"; return false; }
    std::wstring wtmp = wtarget + L".tmp";
    HANDLE h = CreateFileW(wtmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { error = "no se puede escribir: " + path; return false; }
    bool ok = true;
    size_t done = 0;
    while (done < content.size()) {
        DWORD wrote = 0;
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(content.size() - done, 1u << 20));
        if (!WriteFile(h, content.data() + done, chunk, &wrote, nullptr) || wrote == 0) { ok = false; break; }
        done += wrote;
    }
    if (ok) FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(wtmp.c_str());
        error = "error escribiendo";
        return false;
    }
    DWORD attr = GetFileAttributesW(wtarget.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        std::wstring wbak = wtarget + L".bak";
        CopyFileW(wtarget.c_str(), wbak.c_str(), FALSE);
    }
    if (!MoveFileExW(wtmp.c_str(), wtarget.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD e = GetLastError();
        DeleteFileW(wtmp.c_str());
        error = "no se pudo publicar el archivo (error " + std::to_string(static_cast<unsigned long>(e)) + ")";
        return false;
    }
    return true;
}

// Ejecuta un proceso capturando stdout+stderr con timeout (aislamiento de
// extensiones/scripts: corren como subproceso, nunca en el hilo de audio).
struct ProcResult {
    bool spawned = false;
    bool timedOut = false;
    unsigned long exitCode = 0;
    std::string output;
};

std::string quoteArg(const std::string& a) {
    if (a.find_first_of(" \t\"") == std::string::npos) return a;
    std::string out = "\"";
    for (char c : a) {
        if (c == '"') out += "\\\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

ProcResult runProcessCapture(const std::vector<std::string>& args, int timeoutMs) {
    ProcResult res;
    std::string cmdline;
    for (const auto& a : args) {
        if (!cmdline.empty()) cmdline.push_back(' ');
        cmdline += quoteArg(a);
    }
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hRead = nullptr, hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return res;
    SetHandleInformation(hWrite, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);
    HANDLE hNul = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = hNul ? hNul : INVALID_HANDLE_VALUE;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    PROCESS_INFORMATION pi{};
    std::wstring wcmd;
    {
        int len = MultiByteToWideChar(CP_UTF8, 0, cmdline.c_str(), -1, nullptr, 0);
        wcmd.assign(static_cast<size_t>(std::max(0, len - 1)), L'\0');
        if (len > 1) MultiByteToWideChar(CP_UTF8, 0, cmdline.c_str(), -1, wcmd.data(), len);
    }
    BOOL ok = CreateProcessW(nullptr, wcmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi);
    CloseHandle(hWrite);
    if (hNul) CloseHandle(hNul);
    if (!ok) { CloseHandle(hRead); return res; }
    res.spawned = true;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    char buf[4096];
    while (true) {
        // Check deadline/exit even if the child keeps producing output (timeout starvation fix).
        DWORD wr = WaitForSingleObject(pi.hProcess, 0);
        for (;;) {
            DWORD avail = 0;
            if (!PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) break;
            DWORD n = 0;
            if (!ReadFile(hRead, buf, static_cast<DWORD>(std::min<size_t>(sizeof(buf), avail)), &n, nullptr) || n == 0) break;
            if (res.output.size() < 8u * 1024u * 1024u) res.output.append(buf, n);
        }
        if (wr == WAIT_OBJECT_0) break;
        if (std::chrono::steady_clock::now() > deadline) {
            res.timedOut = true;
            TerminateProcess(pi.hProcess, 124);
            WaitForSingleObject(pi.hProcess, 5000);
            break;
        }
        Sleep(5);
    }
    GetExitCodeProcess(pi.hProcess, &res.exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(hRead);
    return res;
}

std::string currentExeDir() {
    char buf[MAX_PATH] = {};
    DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (n == 0) return ".";
    fs::path p(std::string(buf, n));
    return p.parent_path().string();
}

std::string findSdkFile(const std::string& name) {
    std::vector<fs::path> cands;
    fs::path exeDir = currentExeDir();
    cands.push_back(exeDir / "sdk" / "python" / name);
    cands.push_back(exeDir / ".." / "sdk" / "python" / name);
    cands.push_back(fs::current_path() / "sdk" / "python" / name);
    for (const auto& c : cands) {
        std::error_code ec;
        if (fs::exists(c, ec)) return fs::absolute(c, ec).string();
    }
    return "";
}

std::string findPythonExe() {
    if (const char* env = std::getenv("PYTHON")) return env;
    return "python";
}

std::string findDawExe() {
    fs::path cand = fs::path(currentExeDir()) / "daw.exe";
    std::error_code ec;
    if (fs::exists(cand, ec)) return cand.string();
    return "";
}

// Puente de extensiones autenticado (Fase 2B.1): named pipe local con ACL del
// usuario, token de un solo uso y ejecucion de peticiones en el hilo del
// Dispatcher (nunca desde el hilo del pipe). Sustituye al antiguo TCP loopback.
struct BridgeReplySlot {
    std::mutex mutex;
    std::condition_variable cv;
    bool ready = false;
    std::string responseJson;
};

struct ExtensionCallState {
    std::string token;
    std::mutex mutex;
    struct Pending {
        json::Value id;
        std::string command;
        json::Value params;
        std::shared_ptr<BridgeReplySlot> slot;
    };
    std::deque<Pending> pending;
    bool stopping = false;
};

void resolveExtensionSlot(const std::shared_ptr<BridgeReplySlot>& slot, const std::string& json) {
    {
        std::lock_guard<std::mutex> lk(slot->mutex);
        slot->responseJson = json;
        slot->ready = true;
    }
    slot->cv.notify_all();
}

void extensionConnectionHandler(std::shared_ptr<daw::ipc::IConnection> conn,
                                std::shared_ptr<ExtensionCallState> state) {
    std::string err;
    std::string frame;
    if (!conn->readFrame(frame, err)) { conn->close(); return; }
    json::Value authMsg;
    if (!daw::ipc::parseJsonUtf8(frame, authMsg, err) || !authMsg.isObject()) { conn->close(); return; }
    const json::Value* tok = authMsg.find("auth");
    if (!tok || !tok->isString() || !daw::ipc::constantTimeEquals(tok->asString(), state->token)) {
        conn->close();
        return;
    }
    json::Value ok = json::Value::object();
    ok.set("ok", json::Value::boolean(true));
    if (!conn->writeFrame(json::stringify(ok), err)) { conn->close(); return; }
    while (true) {
        std::string f;
        if (!conn->readFrame(f, err)) break;
        json::Value msg;
        if (!daw::ipc::parseJsonUtf8(f, msg, err) || !msg.isObject()) {
            json::Value resp = json::Value::object();
            resp.set("id", json::Value::null());
            resp.set("ok", json::Value::boolean(false));
            json::Value ev = json::Value::object();
            ev.set("code", json::Value::str("PARSE_ERROR"));
            ev.set("message", json::Value::str("mensaje del puente invalido"));
            resp.set("error", std::move(ev));
            conn->writeFrame(json::stringify(resp), err);
            continue;
        }
        const json::Value* idv = msg.find("id");
        json::Value id = idv ? *idv : json::Value::null();
        std::string command;
        if (const json::Value* cv = msg.find("command"); cv && cv->isString()) command = cv->asString();
        json::Value params = json::Value::object();
        if (const json::Value* pv = msg.find("params"); pv && pv->isObject()) params = *pv;
        if (command.empty()) {
            json::Value resp = json::Value::object();
            resp.set("id", id);
            resp.set("ok", json::Value::boolean(false));
            json::Value ev = json::Value::object();
            ev.set("code", json::Value::str("VALIDATION_MISSING_FIELD"));
            ev.set("message", json::Value::str("falta command"));
            resp.set("error", std::move(ev));
            conn->writeFrame(json::stringify(resp), err);
            continue;
        }
        auto slot = std::make_shared<BridgeReplySlot>();
        bool queueFull = false;
        {
            std::lock_guard<std::mutex> lk(state->mutex);
            if (state->stopping) break;
            if (state->pending.size() >= 64) {
                queueFull = true;
            } else {
                ExtensionCallState::Pending p;
                p.id = id;
                p.command = command;
                p.params = std::move(params);
                p.slot = slot;
                state->pending.push_back(std::move(p));
            }
        }
        if (queueFull) {
            json::Value resp = json::Value::object();
            resp.set("id", id);
            resp.set("ok", json::Value::boolean(false));
            json::Value ev = json::Value::object();
            ev.set("code", json::Value::str("QUEUE_FULL"));
            ev.set("message", json::Value::str("demasiadas peticiones pendientes del puente"));
            resp.set("error", std::move(ev));
            conn->writeFrame(json::stringify(resp), err);
            continue;
        }
        std::string response;
        {
            std::unique_lock<std::mutex> lk(slot->mutex);
            slot->cv.wait(lk, [&]() { return slot->ready; });
            response = slot->responseJson;
        }
        if (!conn->writeFrame(response, err)) break;
    }
    conn->close();
}

bool spawnProcessForExtension(const std::vector<std::string>& args, HANDLE& hProcess, HANDLE& hRead, std::string& error) {
    hProcess = nullptr;
    hRead = nullptr;
    std::string cmdline;
    for (const auto& a : args) {
        if (!cmdline.empty()) cmdline.push_back(' ');
        cmdline += quoteArg(a);
    }
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) { error = "CreatePipe fallo"; return false; }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul ? nul : INVALID_HANDLE_VALUE;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    PROCESS_INFORMATION pi{};
    std::wstring wcmd;
    {
        int len = MultiByteToWideChar(CP_UTF8, 0, cmdline.c_str(), -1, nullptr, 0);
        wcmd.assign(static_cast<size_t>(std::max(0, len - 1)), L'\0');
        if (len > 1) MultiByteToWideChar(CP_UTF8, 0, cmdline.c_str(), -1, wcmd.data(), len);
    }
    BOOL ok = CreateProcessW(nullptr, wcmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(writePipe);
    if (nul) CloseHandle(nul);
    if (!ok) {
        CloseHandle(readPipe);
        error = "no se pudo lanzar el subproceso de extension";
        return false;
    }
    CloseHandle(pi.hThread);
    hProcess = pi.hProcess;
    hRead = readPipe;
    return true;
}

bool readTextFile(const std::string& path, std::string& out, std::string& error) {
    std::wstring w = utf8ToWidePath(path);
    if (w.empty()) { error = "ruta invalida"; return false; }
    HANDLE h = CreateFileW(w.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { error = "no se puede abrir: " + path; return false; }
    out.clear();
    char buf[64 * 1024];
    while (true) {
        DWORD got = 0;
        if (!ReadFile(h, buf, sizeof(buf), &got, nullptr)) {
            CloseHandle(h);
            error = "error leyendo: " + path;
            return false;
        }
        if (got == 0) break;
        out.append(buf, got);
        if (out.size() > 128u * 1024u * 1024u) {
            CloseHandle(h);
            error = "archivo demasiado grande: " + path;
            return false;
        }
    }
    CloseHandle(h);
    return true;
}

std::vector<CommandSpec> buildSpecs() {
    using P = ParamSpec;
    auto S = [](const char* n, const char* d, const char* perm, bool destructive, bool mutating, std::vector<P> ps) {
        CommandSpec s; s.name = n; s.description = d; s.permission = perm; s.destructive = destructive; s.mutating = mutating; s.params = std::move(ps); return s;
    };
    return {
        S("system.info", "Información del servidor y del proyecto cargado.", "read", false, false, {}),
        S("system.capabilities", "Capacidades reales por fase (nunca simuladas).", "read", false, false, {}),
        S("system.batch", "Ejecuta una lista de comandos de forma atómica (todo o nada, un solo undo).", "edit", false, true,
          {P{"commands", "array", true, "Array de {command, params}"}}),
        S("project.get", "Estado completo del proyecto.", "read", false, false, {}),
        S("project.create", "Crea un proyecto vacío nuevo (sustituye al actual; confirm si no está vacío).", "edit", false, true,
          {P{"name", "string", false, "Nombre del proyecto"}, P{"tempoBpm", "number", false, "Tempo 20..300"}}),
        S("project.save", "Guarda el proyecto (.daw.json) de forma atómica.", "file", false, false,
          {P{"path", "string", true, "Ruta destino"}, P{"pretty", "boolean", false, "JSON legible"}, P{"formatVersion", "integer", false, "7|8; defecto auto (v7 si es representable sin perdida)"}}),
        S("project.load", "Carga un proyecto desde disco (confirm si el actual no está vacío).", "file", false, true,
          {P{"path", "string", true, "Ruta a cargar"}}),
        S("project.load_backup", "Carga <ruta>.bak (copia de la versión anterior al último guardado).", "file", false, true,
          {P{"path", "string", true, "Ruta del proyecto (se añade .bak)"}}),
        S("track.list", "Lista las pistas (resumen).", "read", false, false, {}),
        S("track.get", "Pista completa por id.", "read", false, false, {P{"trackId", "integer", true, "Id de pista"}}),
        S("track.create", "Crea una pista (kind: audio|midi|bus).", "edit", false, true,
          {P{"kind", "string", true, "audio|midi|bus"}, P{"name", "string", false, "Nombre"}, P{"gainDb", "number", false, "-60..24"}, P{"pan", "number", false, "-1..1"}}),
        S("track.update", "Modifica nombre/ganancia/pan/mute/solo/color.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"name", "string", false, ""}, P{"gainDb", "number", false, ""}, P{"pan", "number", false, ""},
           P{"mute", "boolean", false, ""}, P{"solo", "boolean", false, ""}, P{"color", "string", false, ""}}),
        S("track.delete", "Elimina una pista (destructivo; requiere permiso delete + confirm).", "delete", true, true,
          {P{"trackId", "integer", true, ""}}),
        S("track.duplicate", "Duplica una pista con ids nuevos.", "edit", false, true, {P{"trackId", "integer", true, ""}}),
        S("midi.create_clip", "Crea un clip MIDI en una pista midi.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"name", "string", false, ""}, P{"startTick", "integer", false, ""}, P{"lengthTicks", "integer", false, "defecto 3840"}}),
        S("midi.list_clips", "Lista los clips MIDI de una pista.", "read", false, false, {P{"trackId", "integer", true, ""}}),
        S("midi.get_clip", "Clip MIDI completo (con notas).", "read", false, false,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}}),
        S("midi.add_note", "Añade una nota (debe caber en el clip).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}, P{"pitch", "integer", true, "0..127"},
           P{"startTick", "integer", true, "relativo al clip"}, P{"lengthTicks", "integer", true, ">0"},
           P{"velocity", "integer", false, "1..127 def 100"}, P{"channel", "integer", false, "0..15"},
           P{"probability", "integer", false, "0..100 def 100"}}),
        S("midi.update_note", "Modifica una nota.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}, P{"noteId", "integer", true, ""},
           P{"pitch", "integer", false, ""}, P{"startTick", "integer", false, ""}, P{"lengthTicks", "integer", false, ""},
           P{"velocity", "integer", false, ""}, P{"channel", "integer", false, ""}, P{"probability", "integer", false, ""}}),
        S("midi.delete_note", "Elimina una nota (requiere permiso delete).", "delete", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}, P{"noteId", "integer", true, ""}}),
        S("midi.clear_clip", "Vacía un clip MIDI (destructivo).", "delete", true, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}}),
        S("audio.create_clip", "Referencia un WAV como clip de audio (valida el archivo).", "file", false, true,
          {P{"trackId", "integer", true, ""}, P{"sourcePath", "string", true, "Ruta del WAV"},
           P{"name", "string", false, ""}, P{"startTick", "integer", false, "defecto 0"},
           P{"lengthTicks", "integer", false, "defecto: duración del archivo"}, P{"offsetTicks", "integer", false, "defecto 0"}}),
        S("audio.list_clips", "Lista los clips de audio de una pista.", "read", false, false, {P{"trackId", "integer", true, ""}}),
        S("audio.delete_clip", "Elimina un clip de audio (destructivo).", "delete", true, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}}),
        S("audio.preview", "Previsualiza un WAV en el motor de preview (no toca el transporte).", "file", false, false,
          {P{"path", "string", true, "Ruta del WAV"}}),
        S("audio.preview_stop", "Detiene la previsualizacion de audio.", "edit", false, false, {}),
        S("audio.preview_status", "Estado de la previsualizacion (playing/path/disponible).", "read", false, false, {}),
        S("audio.process_stretch", "Time-stretch/pitch-shift offline de un WAV a otro archivo (phase vocoder).", "file", false, false,
          {P{"sourcePath", "string", true, ""}, P{"outputPath", "string", true, ""},
           P{"tempoFactor", "number", false, "0.1..8 defecto 1"}, P{"pitchSemitones", "integer", false, "-24..24 defecto 0"},
           P{"bitDepth", "string", false, "pcm16|pcm24|float32"}}),
        S("analysis.transients", "Detecta transitorios (onsets) en un WAV por novedad de energia.", "read", false, false,
          {P{"path", "string", true, ""}}),
        S("analysis.stereo", "Analiza imagen estereo de un WAV (correlacion, energia mid/side).", "read", false, false,
          {P{"path", "string", true, ""}}),
        S("sound.analyze_samples", "Sound Intelligence: rasgos medidos por sample (ataque, decaimiento, bandas, crest, transitorios, ZCR) + rol sugerido por funcion.", "read", false, false,
          {P{"paths", "array", true, "rutas permitidas (max 500)"}}),
        S("render.master", "Mastering: render + normalizacion LUFS + limiter de techo true-peak + dither.", "export", false, false,
          {P{"outputPath", "string", true, ""}, P{"targetLufs", "number", false, "defecto -14"},
           P{"ceilingDbTp", "number", false, "defecto -1"}, P{"sampleRate", "integer", false, ""},
           P{"bitDepth", "string", false, "pcm16|pcm24|float32"}}),
        S("transport.get", "Estado del transporte.", "read", false, false, {}),
        S("transport.set_tempo", "Fija el tempo del proyecto (20..300 BPM).", "edit", false, true, {P{"bpm", "number", true, ""}}),
        S("transport.set_position", "Mueve la posición de reproducción (ticks).", "edit", false, false, {P{"tick", "integer", true, ">=0"}}),
        S("transport.play", "Reproduce (error TRANSPORT_ERROR si no hay motor/dispositivo).", "edit", false, false, {}),
        S("transport.stop", "Detiene la reproducción.", "edit", false, false, {}),
        S("mixer.get_channel", "Canal de mezcla de una pista.", "read", false, false, {P{"trackId", "integer", true, ""}}),
        S("mixer.set_gain_db", "Ganancia de pista en dB (-60..24).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"gainDb", "number", true, ""}}),
        S("mixer.set_pan", "Panorama (-1..1).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"pan", "number", true, ""}}),
        S("mixer.set_mute", "Silencia una pista.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"mute", "boolean", true, ""}}),
        S("mixer.set_solo", "Solo de una pista.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"solo", "boolean", true, ""}}),
        S("mixer.set_master_gain", "Ganancia master del proyecto en dB (-60..12).", "edit", false, true,
          {P{"gainDb", "number", true, ""}}),
        S("render.offline", "Renderiza a WAV (offline) y devuelve estadísticas reales.", "export", false, false,
          {P{"outputPath", "string", true, "Ruta WAV destino"}, P{"startTick", "integer", false, "defecto 0"},
           P{"endTick", "integer", false, "defecto fin del proyecto"}, P{"sampleRate", "integer", false, "defecto el del proyecto"},
           P{"bitDepth", "string", false, "pcm16|pcm24|float32"}, P{"normalize", "boolean", false, "normalizar a 0.999"}}),
        S("analysis.project_summary", "Resumen musical objetivo del proyecto.", "read", false, false, {}),
        S("music.evaluate", "Evaluacion musical MIDI del proyecto (densidad, repeticion por compas, solape kick-bajo, clipping del ultimo render). Diagnostico, no veredicto artistico.", "read", false, false, {}),
        S("analysis.render_stats", "Estadísticas del último render (INVALID_OPERATION si no hay).", "read", false, false, {}),
        S("history.list", "Profundidad del historial.", "read", false, false, {}),
        S("history.undo", "Deshace la última operación.", "edit", false, true, {}),
        S("history.redo", "Rehace la última operación deshecha.", "edit", false, true, {}),
        S("activity.list", "Bitacora: entradas desde seq (filtros actor/ok).", "read", false, false,
          {P{"sinceSeq", "integer", false, ""}, P{"limit", "integer", false, "defecto 100, max 1000"},
           P{"actor", "string", false, ""}, P{"ok", "boolean", false, ""}}),
        S("activity.summary", "Resumen de la bitacora por actor, categoria y fallo.", "read", false, false, {}),
        S("events.subscribe", "Crea una suscripcion a eventos (categorias opcionales).", "read", false, false,
          {P{"categories", "array", false, "ej. [\"track\",\"transport\",\"plugin\"]"}}),
        S("events.poll", "Lee eventos nuevos de una suscripcion y avanza el cursor.", "read", false, false,
          {P{"subscriptionId", "integer", true, ""}, P{"limit", "integer", false, "defecto 100"}}),
        S("events.unsubscribe", "Cancela una suscripcion.", "read", false, false,
          {P{"subscriptionId", "integer", true, ""}}),
        S("jobs.start", "Inicia una tarea larga (render.wav|render.mp3|analysis.wav) con progreso y cancelacion.", "read", false, false,
          {P{"kind", "string", true, ""}, P{"params", "object", false, "mismos params que el comando sincrono equivalente"}}),
        S("jobs.status", "Estado/progreso/resultado de una tarea.", "read", false, false, {P{"jobId", "integer", true, ""}}),
        S("jobs.cancel", "Solicita cancelar una tarea en curso.", "edit", false, false, {P{"jobId", "integer", true, ""}}),
        S("jobs.list", "Lista las tareas de la sesion.", "read", false, false, {}),
        S("extensions.load", "Registra una extension (manifiesto extension.json, apiVersion 1).", "file", false, false,
          {P{"path", "string", true, "Ruta al manifiesto o a la carpeta de la extension"}}),
        S("extensions.list", "Extensiones registradas en la sesion.", "read", false, false, {}),
        S("extensions.info", "Ficha de una extension registrada.", "read", false, false, {P{"extensionId", "string", true, ""}}),
        S("extensions.unload", "Retira una extension del registro.", "edit", false, false, {P{"extensionId", "string", true, ""}}),
        S("extensions.call", "Ejecuta una accion de extension (subproceso Python, permisos minimos).", "edit", false, true,
          {P{"extensionId", "string", true, ""}, P{"action", "string", true, ""}, P{"params", "object", false, ""}}),
        S("learn.list", "Catalogo de lecciones interactivas del Learning System.", "read", false, false, {}),
        S("learn.start", "Inicia (o continua) una leccion interactiva.", "read", false, false, {P{"lessonId", "string", true, ""}}),
        S("learn.state", "Progreso actual: leccion, paso y completadas.", "read", false, false, {}),
        S("learn.check", "Comprueba la postcondicion del paso actual contra el proyecto real y avanza si se cumple.", "edit", false, false, {}),
        S("learn.skip", "Abandona la leccion actual (queda registrada como omitida).", "edit", false, false, {}),
        S("learn.pause", "Pausa o reanuda la leccion activa.", "edit", false, false, {P{"paused", "boolean", true, ""}}),
        S("learn.reset", "Reinicia una leccion y retira su marca de completada.", "edit", false, false, {P{"lessonId", "string", true, ""}}),
        S("tutor.ask", "Pregunta al tutor contextual (explicar/recomendar; no modifica nada).", "read", false, false,
          {P{"question", "string", true, ""}, P{"module", "string", false, "playlist|piano|mixer|rack|automation|browser|learn"}}),
        S("tutor.apply", "Ejecuta una propuesta del tutor con tus permisos (queda en bitacora como actor tutor).", "edit", false, true,
          {P{"command", "string", true, ""}, P{"params", "object", false, ""}}),
        S("automation.list", "Lista lanes de automatización (filtrable por pista).", "read", false, false,
          {P{"trackId", "integer", false, ""}}),
        S("automation.create", "Crea una lane (gainDb|pan|fxParam|masterGainDb|sendDb|fxgridParam|fxgridMacro).", "edit", false, true,
          {P{"trackId", "integer", true, "0 si target=masterGainDb o FX Grid en Master"}, P{"target", "string", true, "gainDb|pan|fxParam|masterGainDb|sendDb|fxgridParam|fxgridMacro"},
           P{"effectId", "integer", false, "fxParam/fxgrid*: efecto (0=instrumento); sendDb: busTrackId"},
           P{"paramId", "integer", false, "fxParam: id de parametro"},
           P{"key", "string", false, "fxgridParam: nodeId/paramId; fxgridMacro: macroId"}}),
        S("automation.add_point", "Añade un punto (tick, valor, curva linear|smooth|step).", "edit", false, true,
          {P{"laneId", "integer", true, ""}, P{"tick", "integer", true, ">=0"}, P{"value", "number", true, ""}, P{"curve", "string", false, "linear|smooth|step"}}),
        S("automation.update_point", "Modifica un punto.", "edit", false, true,
          {P{"laneId", "integer", true, ""}, P{"pointId", "integer", true, ""}, P{"tick", "integer", false, ""},
           P{"value", "number", false, ""}, P{"curve", "string", false, ""}}),
        S("automation.delete_point", "Elimina un punto (permiso delete).", "delete", false, true,
          {P{"laneId", "integer", true, ""}, P{"pointId", "integer", true, ""}}),
        S("automation.delete_lane", "Elimina una lane completa (destructivo).", "delete", true, true,
          {P{"laneId", "integer", true, ""}}),
        S("mixer.create_send", "Crea un send post-fader a un bus.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"busTrackId", "integer", true, ""}, P{"gainDb", "number", false, "-60..12"}}),
        S("mixer.list_sends", "Lista los sends de una pista.", "read", false, false, {P{"trackId", "integer", true, ""}}),
        S("mixer.update_send", "Ajusta la ganancia de un send.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"busTrackId", "integer", true, ""}, P{"gainDb", "number", true, ""}}),
        S("mixer.delete_send", "Elimina un send.", "delete", false, true,
          {P{"trackId", "integer", true, ""}, P{"busTrackId", "integer", true, ""}}),
        // ---- Fase 2B.5: Routing Graph / Routing Grid ----
        S("routing.describe", "Describe el RoutingGraph autoritativo del proyecto (nodos, conexiones, puertos, capacidades), con paginacion.", "read", false, false,
          {P{"includeMetadata", "boolean", false, "defecto true"}, P{"nodeId", "string", false, "filtrar por nodo"},
           P{"nodeOffset", "integer", false, ">=0 def 0"}, P{"nodeLimit", "integer", false, "1..500 def 256"},
           P{"connectionOffset", "integer", false, ">=0 def 0"}, P{"connectionLimit", "integer", false, "1..1000 def 512"}}),
        S("routing.validate", "Valida el RoutingGraph del proyecto y devuelve errores estructurados.", "read", false, false, {}),
        S("routing.list_nodes", "Lista paginada de nodos del RoutingGraph.", "read", false, false,
          {P{"offset", "integer", false, ">=0 def 0"}, P{"limit", "integer", false, "1..500 def 256"}, P{"kind", "string", false, "track|bus|return|master"}}),
        S("routing.list_connections", "Lista paginada de conexiones del RoutingGraph.", "read", false, false,
          {P{"offset", "integer", false, ">=0 def 0"}, P{"limit", "integer", false, "1..1000 def 512"},
           P{"sourceNodeId", "string", false, ""}, P{"targetNodeId", "string", false, ""}, P{"kind", "string", false, "direct|send|sidechain"}}),
        S("routing.connect", "Crea una conexion direct/send/sidechain validando referencias, canales, sidechain y ciclos.", "edit", false, true,
          {P{"sourceNodeId", "string", true, ""}, P{"targetNodeId", "string", true, ""}, P{"connectionId", "string", false, "id estable opcional"},
           P{"kind", "string", false, "direct|send|sidechain def direct"}, P{"gainDb", "number", false, "-60..12 def 0"},
           P{"enabled", "boolean", false, "def true"}, P{"sendMode", "string", false, "post_fader|pre_fader def post_fader"},
           P{"targetEffectId", "integer", false, "sidechain: efecto compresor destino"}, P{"replaceDirect", "boolean", false, "reemplazar salida direct existente"}}),
        S("routing.disconnect", "Elimina una conexion del routing y limpia proyecciones legacy.", "edit", false, true,
          {P{"connectionId", "string", true, ""}}),
        S("routing.update_connection", "Modifica ganancia/estado/modo de una conexion existente (valida topologia resultante).", "edit", false, true,
          {P{"connectionId", "string", true, ""}, P{"gainDb", "number", false, "-60..12"}, P{"enabled", "boolean", false, ""},
           P{"sendMode", "string", false, "post_fader|pre_fader"}}),
        S("routing.set_send_gain", "Ajusta la ganancia (dB) de una conexion send.", "edit", false, true,
          {P{"connectionId", "string", true, ""}, P{"gainDb", "number", true, "-60..12"}}),
        S("routing.set_send_mode", "Cambia una conexion send entre pre_fader y post_fader.", "edit", false, true,
          {P{"connectionId", "string", true, ""}, P{"sendMode", "string", true, "post_fader|pre_fader"}}),
        S("routing.set_connection_enabled", "Activa o desactiva una conexion (recompila topologia).", "edit", false, true,
          {P{"connectionId", "string", true, ""}, P{"enabled", "boolean", true, ""}}),
        S("routing.create_bus", "Crea una pista Bus con nodo de routing y salida direct al master.", "edit", false, true,
          {P{"name", "string", false, ""}, P{"gainDb", "number", false, "-60..24"}, P{"pan", "number", false, "-1..1"}}),
        S("routing.create_return", "Crea una pista Bus especializada Return con nodo de routing y salida al master.", "edit", false, true,
          {P{"name", "string", false, ""}, P{"gainDb", "number", false, "-60..24"}, P{"pan", "number", false, "-1..1"}}),
        S("routing.update_node_metadata", "Actualiza metadatos visuales de un nodo (posicion/color/grupo) sin recompilar DSP.", "edit", false, true,
          {P{"nodeId", "string", true, ""}, P{"x", "number", false, ""}, P{"y", "number", false, ""},
           P{"color", "string", false, ""}, P{"group", "string", false, ""}, P{"collapsed", "boolean", false, ""}}),
        S("routing.inspect", "Inspecciona el plan compilado (orden, PDC, memoria, fingerprint) y el estado del motor en vivo.", "read", false, false, {}),
        S("routing.get_latency", "Latencia por nodo/arista, PDC y latencia de salida del RoutingGraph.", "read", false, false,
          {P{"sampleRate", "integer", false, "8000..384000 def project.sampleRate"}}),
        S("routing.get_levels", "Niveles reales de senal por nodo desde telemetria del motor en vivo (o available=false honesto).", "read", false, false, {}),
        // ---- Fase 2B.6: FX Grid (dispositivo modular de efectos) ----
        S("fxgrid.create", "Crea un dispositivo FX Grid insertado en una pista/bus/return (trackId>0) o Master (trackId=0).", "edit", false, true,
          {P{"trackId", "integer", true, ">0 pista; 0 = Master"}, P{"name", "string", false, ""}, P{"instanceId", "string", false, "id estable opcional fxgrid.<n>"}}),
        S("fxgrid.update", "Actualiza nombre y/o bypass de un dispositivo FX Grid.", "edit", false, true,
          {P{"instanceId", "string", true, ""}, P{"name", "string", false, ""}, P{"bypass", "boolean", false, ""}}),
        S("fxgrid.remove", "Elimina un dispositivo FX Grid y su instancia (destructivo; confirm requerido).", "delete", true, true,
          {P{"instanceId", "string", true, ""}}),
        S("fxgrid.list", "Lista paginada de dispositivos FX Grid del proyecto con adjunto, validacion y latencia.", "read", false, false,
          {P{"offset", "integer", false, ">=0 def 0"}, P{"limit", "integer", false, "1..256 def 64"}}),
        S("fxgrid.describe", "Describe un FX Grid (nodos, puertos, parametros con unidades/rangos, conexiones, macros, PDC) paginado.", "read", false, false,
          {P{"instanceId", "string", true, ""}, P{"nodeId", "string", false, "filtrar nodo"}, P{"includeMetadata", "boolean", false, "def true"},
           P{"nodeOffset", "integer", false, ">=0 def 0"}, P{"nodeLimit", "integer", false, "1..500 def 256"},
           P{"connectionOffset", "integer", false, ">=0 def 0"}, P{"connectionLimit", "integer", false, "1..1000 def 512"}}),
        S("fxgrid.list_node_types", "Catalogo paginado de tipos de nodo FX disponibles (categoria, busqueda y disponibilidad real).", "read", false, false,
          {P{"category", "string", false, ""}, P{"search", "string", false, ""},
           P{"offset", "integer", false, ">=0 def 0"}, P{"limit", "integer", false, "1..256 def 64"}}),
        S("fxgrid.describe_node_type", "Descriptor completo de un tipo de nodo FX (puertos, parametros, unidades, latencia, restricciones).", "read", false, false,
          {P{"typeId", "string", true, ""}, P{"typeVersion", "integer", false, "def 1"}}),
        S("fxgrid.add_node", "Anade un nodo al grafo FX Grid (params validados; fx.plugin carga hosts VST3/CLAP existentes).", "edit", false, true,
          {P{"instanceId", "string", true, ""}, P{"typeId", "string", true, ""}, P{"nodeId", "string", false, ""},
           P{"name", "string", false, ""}, P{"params", "object", false, "nombre->valor"}, P{"x", "number", false, ""}, P{"y", "number", false, ""},
           P{"color", "string", false, ""}, P{"pluginFormat", "string", false, "vst3|clap (solo fx.plugin)"},
           P{"pluginPath", "string", false, "ruta .vst3/.clap (solo fx.plugin)"}, P{"pluginClassId", "string", false, "hex32 VST3 opcional"}}),
        S("fxgrid.remove_node", "Elimina un nodo y sus conexiones/mapeos; valida el grafo resultante antes de confirmar.", "edit", false, true,
          {P{"instanceId", "string", true, ""}, P{"nodeId", "string", true, ""}}),
        S("fxgrid.connect", "Conecta dos puertos del FX Grid (feedback causal opcional por bloque con feedbackGain [-1,1]).", "edit", false, true,
          {P{"instanceId", "string", true, ""}, P{"fromNode", "string", true, ""}, P{"fromPort", "string", true, ""},
           P{"toNode", "string", true, ""}, P{"toPort", "string", true, ""}, P{"edgeId", "string", false, ""},
           P{"feedback", "boolean", false, "def false"}, P{"feedbackGain", "number", false, "-1..1 def 1"}}),
        S("fxgrid.disconnect", "Elimina una conexion del grafo FX Grid validando el resultado.", "edit", false, true,
          {P{"instanceId", "string", true, ""}, P{"edgeId", "string", true, ""}}),
        S("fxgrid.set_parameter", "Fija un parametro real de un nodo (valida tipo/rango; hot sin recompilar cuando es posible).", "edit", false, true,
          {P{"instanceId", "string", true, ""}, P{"nodeId", "string", true, ""}, P{"paramId", "string", true, ""}, P{"value", "any", true, "numero|booleano|texto enum"}}),
        S("fxgrid.get_parameter", "Consulta un parametro: valor real/normalizado, unidad, rango, defecto y capacidades.", "read", false, false,
          {P{"instanceId", "string", true, ""}, P{"nodeId", "string", true, ""}, P{"paramId", "string", true, ""}}),
        S("fxgrid.set_bypass", "Activa/desactiva el bypass del dispositivo FX Grid (pass-through; latencia efectiva 0).", "edit", false, true,
          {P{"instanceId", "string", true, ""}, P{"bypass", "boolean", true, ""}}),
        S("fxgrid.set_node_bypass", "Activa/desactiva el bypass de un nodo del grafo (si el tipo lo soporta).", "edit", false, true,
          {P{"instanceId", "string", true, ""}, P{"nodeId", "string", true, ""}, P{"bypass", "boolean", true, ""}}),
        S("fxgrid.validate", "Valida un FX Grid o todos los FX Grid del proyecto y devuelve errores estructurados.", "read", false, false,
          {P{"instanceId", "string", false, "vacio = todos"}}),
        S("fxgrid.inspect", "Inspecciona plan compilado (orden, PDC, memoria, fingerprint) y estado del motor en vivo.", "read", false, false,
          {P{"instanceId", "string", true, ""}}),
        S("fxgrid.create_macro", "Crea un macro real (nombre, rango, defecto) en un dispositivo FX Grid.", "edit", false, true,
          {P{"instanceId", "string", true, ""}, P{"macroId", "string", false, ""}, P{"name", "string", false, ""},
           P{"minValue", "number", false, "def 0"}, P{"maxValue", "number", false, "def 1"}, P{"defaultValue", "number", false, ""}}),
        S("fxgrid.update_macro", "Renombra un macro y/o actualiza su valor por defecto.", "edit", false, true,
          {P{"instanceId", "string", true, ""}, P{"macroId", "string", true, ""}, P{"name", "string", false, ""},
           P{"defaultValue", "number", false, ""}}),
        S("fxgrid.map_macro", "Mapea un macro a un parametro Float/Integer real con rango, inversion y curva.", "edit", false, true,
          {P{"instanceId", "string", true, ""}, P{"macroId", "string", true, ""}, P{"nodeId", "string", true, ""}, P{"paramId", "string", true, ""},
           P{"minValue", "number", false, "def min del parametro"}, P{"maxValue", "number", false, "def max del parametro"},
           P{"invert", "boolean", false, "def false"}, P{"curve", "number", false, "0.05..8 def 1"}}),
        S("fxgrid.set_macro", "Fija el valor real de un macro y aplica sus mapeos a los parametros del grafo.", "edit", false, true,
          {P{"instanceId", "string", true, ""}, P{"macroId", "string", true, ""}, P{"value", "number", true, ""}}),
        S("fxgrid.save_preset", "Guarda un FX Grid como preset JSON versionado en ruta permitida (no sobrescribe sin overwrite).", "file", false, false,
          {P{"instanceId", "string", true, ""}, P{"path", "string", true, ""}, P{"presetId", "string", false, ""},
           P{"name", "string", false, ""}, P{"description", "string", false, ""}, P{"category", "string", false, ""},
           P{"tags", "array", false, ""}, P{"overwrite", "boolean", false, "def false"}}),
        S("fxgrid.load_preset", "Carga un preset FX Grid validado: reemplaza instanceId o crea un dispositivo nuevo en trackId.", "file", false, true,
          {P{"path", "string", true, ""}, P{"instanceId", "string", false, "reemplazar grafo de instancia"}, P{"trackId", "integer", false, "crear dispositivo; 0=Master"},
           P{"name", "string", false, ""}}),
        S("fxgrid.get_levels", "Niveles reales por nodo FX Grid (peak/RMS/GR/waveform) desde telemetria del motor; available=false honesto.", "read", false, false,
          {P{"instanceId", "string", false, "filtrar instancia"}}),
        S("fxgrid.get_latency", "Latencia declarada/PDC por nodo y arista del FX Grid mas latencia efectiva de salida.", "read", false, false,
          {P{"instanceId", "string", true, ""}, P{"sampleRate", "integer", false, "8000..384000 def project.sampleRate"}}),
        S("fxgrid.update_node_metadata", "Actualiza metadatos visuales de un nodo FX Grid (posicion/color/grupo) sin recompilar DSP.", "edit", false, true,
          {P{"instanceId", "string", true, ""}, P{"nodeId", "string", true, ""}, P{"x", "number", false, ""}, P{"y", "number", false, ""},
           P{"color", "string", false, ""}, P{"group", "string", false, ""}, P{"collapsed", "boolean", false, ""}}),
        S("marker.create", "Crea un marcador musical.", "edit", false, true,
          {P{"name", "string", true, ""}, P{"tick", "integer", true, ">=0"}}),
        S("marker.list", "Lista marcadores.", "read", false, false, {}),
        S("marker.delete", "Elimina un marcador (destructivo).", "delete", true, true, {P{"markerId", "integer", true, ""}}),
        S("region.create", "Crea una región/sección musical.", "edit", false, true,
          {P{"name", "string", true, ""}, P{"startTick", "integer", true, ""}, P{"endTick", "integer", true, ""}}),
        S("region.list", "Lista regiones.", "read", false, false, {}),
        S("region.delete", "Elimina una región (destructivo).", "delete", true, true, {P{"regionId", "integer", true, ""}}),
        S("group.create", "Crea un grupo de pistas.", "edit", false, true,
          {P{"name", "string", true, ""}, P{"color", "string", false, ""}}),
        S("group.list", "Lista grupos.", "read", false, false, {}),
        S("group.assign", "Asigna (o desasigna con groupId 0) una pista a un grupo.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"groupId", "integer", true, ""}}),
        S("group.delete", "Elimina un grupo y desasigna sus pistas (destructivo).", "delete", true, true,
          {P{"groupId", "integer", true, ""}}),
        S("midi.quantize", "Cuantiza los inicios de nota a una rejilla (ticks) con fuerza %.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}, P{"gridTicks", "integer", true, ">0"},
           P{"strengthPercent", "integer", false, "0..100 def 100"}}),
        S("midi.transpose", "Transporta todas las notas del clip (semitonos).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}, P{"semitones", "integer", true, "-127..127"}}),
        S("midi.scale_velocity", "Escala velocidades (%).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}, P{"factorPercent", "integer", true, "1..400"}}),
        S("midi.duplicate_notes", "Duplica notas (ids dados o todas) desplazadas en ticks y semitonos.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""},
           P{"noteIds", "array", false, "defecto: todas"}, P{"deltaTicks", "integer", false, "defecto 0"},
           P{"deltaPitch", "integer", false, "defecto 0"}}),
        S("midi.swing_notes", "Aplica swing: retrasa las notas en pasos impares de la rejilla.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""},
           P{"gridTicks", "integer", true, ">0"}, P{"swingPercent", "integer", true, "0..75"}}),
        S("midi.generate_chords", "Genera acordes de una progresion (simbolos: C, Am, F, G7...).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""},
           P{"progression", "array", true, "simbolos de acorde"}, P{"startTick", "integer", false, "defecto 0"},
           P{"ticksPerChord", "integer", false, "defecto 3840"}, P{"rootPitch", "integer", false, "defecto 48 (C)"},
           P{"velocity", "integer", false, "defecto 90"}, P{"durationPercent", "integer", false, "defecto 90"}}),
        S("midi.generate_melody", "Genera una melodia aleatoria acotada a una tonalidad (semilla fija = reproducible).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""},
           P{"key", "string", false, "defecto C"}, P{"scale", "string", false, "major|minor|pentatonic"},
           P{"seed", "integer", false, "defecto 1"}, P{"bars", "integer", false, "defecto 2"},
           P{"stepTicks", "integer", false, "defecto 480"}, P{"densityPercent", "integer", false, "defecto 70"},
           P{"lowPitch", "integer", false, "defecto 60"}, P{"highPitch", "integer", false, "defecto 84"},
           P{"startTick", "integer", false, "defecto 0"}, P{"velocity", "integer", false, "defecto 100"}}),
        S("midi.generate_bass", "Genera un patron de bajo (root|octave|fifth|walk).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""},
           P{"rootPitch", "integer", false, "defecto 41"}, P{"pattern", "string", false, "defecto octave"},
           P{"bars", "integer", false, "defecto 2"}, P{"stepTicks", "integer", false, "defecto 480"},
           P{"velocity", "integer", false, "defecto 100"}, P{"startTick", "integer", false, "defecto 0"}}),
        S("midi.generate_drums", "Genera un patron de bateria GM (four-floor|basic|halftime).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""},
           P{"pattern", "string", false, "defecto basic"}, P{"bars", "integer", false, "defecto 2"},
           P{"velocity", "integer", false, "defecto 100"}, P{"startTick", "integer", false, "defecto 0"}}),
        S("midi.arpeggiate", "Arpegia acordes (pitches dados o el primer acorde del clip).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""},
           P{"pitches", "array", false, "defecto: primer acorde del clip"}, P{"gridTicks", "integer", false, "defecto 240"},
           P{"bars", "integer", false, "defecto 1"}, P{"pattern", "string", false, "up|down|updown"},
           P{"octaves", "integer", false, "defecto 1"}, P{"startTick", "integer", false, "defecto 0"},
           P{"velocity", "integer", false, "defecto 90"}}),
        S("midi.humanize", "Humaniza inicios y velocidades (semilla fija).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""},
           P{"timingTicks", "integer", false, "defecto 20"}, P{"velocityAmount", "integer", false, "defecto 15"},
           P{"seed", "integer", false, "defecto 1"}}),
        S("midi.groove_humanize", "Humanizacion musical por funcion ritmica: acentos por clase de tiempo, timing escalado (beat casi fijo), deriva por compas. Determinista por semilla.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""},
           P{"seed", "integer", false, "defecto 1"}, P{"amount", "number", false, "0..1 defecto 0.6"},
           P{"timingTicks", "integer", false, "defecto 24"}, P{"velocityAmount", "integer", false, "defecto 16"}}),
        S("midi.detect_key", "Detecta tonalidad probable del clip (histograma de clases).", "read", false, false,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}}),
        S("midi.detect_chords", "Detecta acordes por grupos de inicio simultaneo.", "read", false, false,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}}),
        S("clip.list", "Lista clips (MIDI y audio) de una pista.", "read", false, false, {P{"trackId", "integer", true, ""}}),
        S("clip.set_fades", "Fades de entrada/salida de un clip de audio (ticks).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}, P{"kind", "string", true, "audio"},
           P{"fadeInTicks", "integer", false, ">=0"}, P{"fadeOutTicks", "integer", false, ">=0"}}),
        S("clip.resize", "Cambia la longitud de un clip (recorte no destructivo).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}, P{"kind", "string", true, "midi|audio"},
           P{"newLengthTicks", "integer", true, ">=240"}}),
        S("clip.waveform", "Picos por bucket de un clip de audio (para previsualizar la forma de onda).", "read", false, false,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}, P{"buckets", "integer", false, "8..2048 defecto 160"}}),
        S("clip.move", "Mueve un clip a un nuevo startTick absoluto.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}, P{"kind", "string", true, "midi|audio"},
           P{"newStartTick", "integer", true, ">=0"}}),
        S("clip.duplicate", "Duplica un clip (ids nuevos; notas con ids nuevos en MIDI).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}, P{"kind", "string", true, "midi|audio"},
           P{"newStartTick", "integer", false, "defecto: fin del clip original"}}),
        S("clip.split", "Divide un clip en un tick absoluto dentro de él.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}, P{"kind", "string", true, "midi|audio"},
           P{"atTick", "integer", true, "absoluto, dentro del clip"}}),
        S("clip.delete", "Elimina un clip (destructivo).", "delete", true, true,
          {P{"trackId", "integer", true, ""}, P{"clipId", "integer", true, ""}, P{"kind", "string", true, "midi|audio"}}),
        S("render.mp3", "Exporta MP3 (Media Foundation del SO) con bitrate configurable.", "export", false, false,
          {P{"outputPath", "string", true, "Ruta .mp3 destino"}, P{"bitrateKbps", "integer", false, "64|96|128|160|192|256|320 def 192"},
           P{"sampleRate", "integer", false, ""}, P{"startTick", "integer", false, ""}, P{"endTick", "integer", false, ""},
           P{"normalize", "boolean", false, ""}}),
        S("render.stems", "Renderiza un WAV por pista (sin buses) en un directorio.", "export", false, false,
          {P{"directory", "string", true, "Ruta destino"}, P{"bitDepth", "string", false, "pcm16|pcm24|float32"},
           P{"sampleRate", "integer", false, ""}, P{"normalize", "boolean", false, ""}}),
        S("analysis.wav", "Analiza un WAV: pico/RMS/FFT/clipping/silencio/LUFS estimado.", "read", false, false,
          {P{"path", "string", true, "Ruta del WAV"}}),
        S("plugin.scan", "Escanea directorios (.clap verificado instanciando; .vst3 solo indexado).", "file", false, false,
          {P{"directories", "array", false, "Array de rutas (defecto: carpetas estándar CLAP/VST3)"}}),
        S("plugin.list", "Resultado del último plugin.scan de la sesión.", "read", false, false, {}),
        S("instrument.set_clap", "Asigna un plugin CLAP (.clap) a una pista MIDI.", "file", false, true,
          {P{"trackId", "integer", true, ""}, P{"path", "string", true, "Ruta del .clap"}}),
        S("instrument.set_synth", "Asigna el sintetizador interno (preset sine|saw|square).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"preset", "string", true, "sine|saw|square"}}),
        S("instruments.list", "Catalogo de instrumentos nativos DAWAI (params y presets).", "read", false, false, {}),
        S("instrument.set_native", "Asigna un instrumento nativo DAWAI (preset opcional; sampler pide sourcePath).", "file", false, true,
          {P{"trackId", "integer", true, ""}, P{"instrumentId", "string", true, ""},
           P{"preset", "string", false, ""}, P{"sourcePath", "string", false, "solo dawai.sampler"}}),
        S("instrument.set_params", "Fija parametros de un instrumento nativo por nombre (objeto nombre->valor).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"params", "object", true, ""}}),
        S("instrument.get_params", "Parámetros estables del instrumento (CLAP) o presets (interno).", "read", false, false,
          {P{"trackId", "integer", true, ""}}),
        S("instrument.set_param", "Fija un parámetro CLAP por id estable (se persiste en el proyecto).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"paramId", "integer", true, ""}, P{"value", "number", true, ""}}),
        S("instrument.set_vst3", "Asigna un plugin VST3 a una pista MIDI (verifica la clase).", "file", false, true,
          {P{"trackId", "integer", true, ""}, P{"path", "string", true, "Ruta del .vst3"}, P{"classId", "string", false, "hex32; defecto primera clase"}}),
        S("effects.add_plugin", "Añade un efecto plugin (vst3|clap) a la cadena de una pista/bus.", "file", false, true,
          {P{"trackId", "integer", true, ""}, P{"format", "string", true, "vst3|clap"}, P{"path", "string", true, ""},
           P{"classId", "string", false, "solo VST3"}, P{"enabled", "boolean", false, ""}}),
        S("plugin.open_editor", "Abre el editor nativo del plugin (instrumento o efecto) en el motor vivo.", "edit", false, false,
          {P{"trackId", "integer", true, ""}, P{"effectId", "integer", false, "defecto 0 = instrumento"}, P{"parentHwnd", "integer", false, "defecto 0 = ventana propia"}}),
        S("plugin.close_editor", "Cierra el editor abierto de un plugin.", "edit", false, false,
          {P{"trackId", "integer", true, ""}, P{"effectId", "integer", false, "defecto 0 = instrumento"}}),
        S("plugin.get_state", "Estado guardado en el modelo (base64) de un plugin.", "read", false, false,
          {P{"trackId", "integer", true, ""}, P{"effectId", "integer", false, "defecto 0 = instrumento"}}),
        S("plugin.save_state", "Captura el estado vivo del plugin y lo guarda en el proyecto.", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"effectId", "integer", false, "defecto 0 = instrumento"}}),
        S("plugin.load_state", "Fija el estado (base64) de un plugin en el modelo (aplica al republicar).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"effectId", "integer", false, ""}, P{"stateBase64", "string", true, ""}}),
        S("plugin.presets", "Parametros discretos tipo programa del plugin (si los expone).", "read", false, false,
          {P{"trackId", "integer", true, ""}, P{"effectId", "integer", false, "defecto 0 = instrumento"}}),
        S("library.index", "Indexa directorios (ad-hoc, sesion) con metadatos de audio.", "file", false, false,
          {P{"directories", "array", true, "Array de rutas permitidas"}}),
        S("library.search", "Busca en bibliotecas registradas (o indice de sesion) con filtros.", "read", false, false,
          {P{"query", "string", false, "defecto vacio"}, P{"libraryId", "string", false, ""},
           P{"tag", "string", false, ""}, P{"collectionId", "string", false, ""},
           P{"favorite", "boolean", false, ""}, P{"format", "string", false, "wav|aiff|flac|mp3|ogg"},
           P{"minDurationSeconds", "number", false, ""}, P{"maxDurationSeconds", "number", false, ""},
           P{"sortBy", "string", false, "name|duration|added"}, P{"limit", "integer", false, "defecto 500"}}),
        S("library.list", "Lista bibliotecas registradas y colecciones.", "read", false, false, {}),
        S("library.add", "Registra una carpeta como biblioteca y la escanea (no copia archivos).", "file", false, false,
          {P{"path", "string", true, ""}, P{"name", "string", false, ""}}),
        S("library.remove", "Elimina una biblioteca del registro (no borra archivos).", "edit", false, false,
          {P{"libraryId", "string", true, ""}}),
        S("library.scan", "Escaneo incremental de bibliotecas (detecta nuevos/modificados/eliminados/duplicados).", "file", false, false,
          {P{"libraryId", "string", false, "defecto: todas"}}),
        S("library.get_metadata", "Metadatos completos (con picos) de una entrada indexada por ruta.", "read", false, false,
          {P{"path", "string", true, ""}}),
        S("library.set_tags", "Fija las etiquetas de una entrada.", "edit", false, false,
          {P{"path", "string", true, ""}, P{"tags", "array", true, ""}}),
        S("library.set_favorite", "Marca/desmarca una entrada como favorita.", "edit", false, false,
          {P{"path", "string", true, ""}, P{"favorite", "boolean", true, ""}}),
        S("library.set_metadata", "Correccion manual de BPM/tonalidad estimados.", "edit", false, false,
          {P{"path", "string", true, ""}, P{"bpm", "number", false, "20..300"}, P{"key", "string", false, ""}}),
        S("library.preview", "Previsualiza un sample indexado (motor separado).", "file", false, false,
          {P{"path", "string", true, ""}}),
        S("library.stop_preview", "Detiene la previsualizacion.", "edit", false, false, {}),
        S("library.get_collections", "Lista colecciones de sonidos.", "read", false, false, {}),
        S("library.create_collection", "Crea una coleccion vacia.", "edit", false, false,
          {P{"name", "string", true, ""}}),
        S("library.add_to_collection", "Anade un sonido indexado a una coleccion.", "edit", false, false,
          {P{"collectionId", "string", true, ""}, P{"path", "string", true, ""}}),
        S("library.remove_from_collection", "Quita un sonido de una coleccion.", "edit", false, false,
          {P{"collectionId", "string", true, ""}, P{"path", "string", true, ""}}),
        S("library.load_sample", "Carga un sample indexado en Playlist (clip) o en un Sampler.", "edit", false, true,
          {P{"path", "string", true, ""}, P{"trackId", "integer", false, ""},
           P{"target", "string", false, "playlist|sampler"}, P{"startTick", "integer", false, "defecto: fin de la pista"}}),
        S("effects.list", "Cadena de efectos de una pista.", "read", false, false, {P{"trackId", "integer", true, ""}}),
        S("effects.add", "Añade un efecto interno de la cadena (18 tipos; ver effects.list/capabilities).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"kind", "string", true, "eq|compressor|delay"}, P{"enabled", "boolean", false, ""}}),
        S("effects.remove", "Elimina un efecto de la cadena (destructivo).", "delete", true, true,
          {P{"trackId", "integer", true, ""}, P{"effectId", "integer", true, ""}}),
        S("effects.update", "Activa/desactiva y fija parámetros (objeto nombre->valor validado).", "edit", false, true,
          {P{"trackId", "integer", true, ""}, P{"effectId", "integer", true, ""}, P{"enabled", "boolean", false, ""},
           P{"params", "object", false, ""}}),
        S("effects.response", "Curva de magnitud (dB) de un EQ en frecuencias logarítmicas.", "read", false, false,
          {P{"trackId", "integer", true, ""}, P{"effectId", "integer", true, ""}}),
        S("pdc.get", "Latencias por ruta y retardos de compensacion calculados (muestras).", "read", false, false,
          {P{"sampleRate", "integer", false, "defecto: el del proyecto"}}),
        S("pdc.set_enabled", "Activa/desactiva la compensacion de latencia del proyecto.", "edit", false, true,
          {P{"enabled", "boolean", true, ""}}),
        S("recording.list_devices", "Dispositivos de entrada disponibles.", "read", false, false, {}),
        S("recording.start", "Inicia grabacion en una pista (toma nueva, nunca sobrescribe).", "edit", false, false,
          {P{"trackId", "integer", true, ""}, P{"deviceIndex", "integer", false, "defecto -1 (por defecto)"},
           P{"channels", "integer", false, "1|2 def 2"}, P{"monitor", "boolean", false, "monitorizar en vivo"},
           P{"startTick", "integer", false, "posicion del clip al parar"}}),
        S("recording.stop", "Detiene y crea el clip de audio con la toma.", "edit", false, true,
          {P{"trackId", "integer", false, ""}, P{"name", "string", false, ""}, P{"startTick", "integer", false, ""}}),
        S("recording.cancel", "Detiene y descarta la toma en curso.", "delete", false, false, {}),
        S("recording.status", "Estado de la grabacion en curso.", "read", false, false, {}),
    };
}

} // namespace

std::vector<CommandSpec> allCommandSpecs() { return buildSpecs(); }

const CommandSpec* findCommandSpec(const std::vector<CommandSpec>& specs, const std::string& name) {
    for (const auto& s : specs) if (s.name == name) return &s;
    return nullptr;
}

bool commandIsMutating(const std::vector<CommandSpec>& specs, const std::string& command,
                       const json::Value& params) {
    if (command == "system.batch") {
        if (!params.isObject()) return false;
        const Value* cmds = params.find("commands");
        if (!cmds || !cmds->isArray()) return true; // lote malformado se rechaza; tratalo como potencial mutacion
        for (const auto& it : cmds->asArray()) {
            if (!it.isObject()) continue;
            const Value* c = it.find("command");
            if (!c || !c->isString()) continue;
            const CommandSpec* sub = findCommandSpec(specs, c->asString());
            if (!sub) continue;
            Value subParams = Value::object();
            if (const Value* pr = it.find("params"); pr && pr->isObject()) subParams = *pr;
            if (commandIsMutating(specs, c->asString(), subParams)) return true;
        }
        return false;
    }
    const CommandSpec* spec = findCommandSpec(specs, command);
    return spec ? spec->mutating : false;
}

Dispatcher::Dispatcher() : specs_(buildSpecs()) {
    // Fase 2B.1 security: the working directory is NOT an implicit universal
    // exception. Callers must grant directories explicitly via allowDir() or a
    // session PathGrants policy.
    // Fase 2B.5: todo proyecto vivo tiene RoutingGraph normalizado (master).
    normalizeRoutingGraph(project_);
}

Dispatcher::~Dispatcher() {
    std::vector<std::shared_ptr<Job>> jobs;
    {
        std::lock_guard<std::mutex> lk(jobsMutex_);
        for (auto& kv : jobs_) jobs.push_back(kv.second);
    }
    for (auto& j : jobs) {
        j->cancel->store(true);
        if (j->th.joinable()) j->th.join();
    }
}

bool Dispatcher::hasActiveJobs() const {
    std::vector<std::shared_ptr<Job>> jobs;
    {
        std::lock_guard<std::mutex> lk(jobsMutex_);
        for (const auto& kv : jobs_) jobs.push_back(kv.second);
    }
    for (const auto& j : jobs) {
        std::lock_guard<std::mutex> lk(j->mutex);
        if (j->state == "running") return true;
    }
    return false;
}

void Dispatcher::reapFinishedJobThreads() {
    std::vector<std::shared_ptr<Job>> done;
    {
        std::lock_guard<std::mutex> lk(jobsMutex_);
        for (const auto& kv : jobs_) {
            auto& j = kv.second;
            std::lock_guard<std::mutex> jl(j->mutex);
            if ((j->state == "done" || j->state == "failed" || j->state == "cancelled") && j->th.joinable())
                done.push_back(j);
        }
    }
    for (auto& j : done) {
        if (j->th.joinable()) j->th.join();
    }
}

json::Value specToInputSchema(const CommandSpec& spec) {
    Value schema = Value::object();
    schema.set("type", Value::str("object"));
    Value props = Value::object();
    Value required = Value::array();
    for (const auto& p : spec.params) {
        Value ps = Value::object();
        if (p.type != "any") ps.set("type", Value::str(p.type));
        if (!p.description.empty()) ps.set("description", Value::str(p.description));
        props.set(p.name, std::move(ps));
        if (p.required) required.push(Value::str(p.name));
    }
    schema.set("properties", std::move(props));
    if (!required.asArray().empty()) schema.set("required", std::move(required));
    schema.set("additionalProperties", Value::boolean(false));
    return schema;
}

std::string capabilitiesJson(const Dispatcher& d) {
    Value caps = Value::object();
    Value phases = Value::object();
    auto phase = [&](const char* name, bool available, const char* note) {
        Value v = Value::object();
        v.set("available", Value::boolean(available));
        v.set("note", Value::str(note));
        phases.set(name, std::move(v));
    };
    phase("phase0_specification", true, "docs/01..05");
    phase("phase1_core", true, "Project Engine + transporte + WASAPI + render WAV + API/MCP");
    phase("phase2_midi_piano_roll_gui", true, "edición MIDI completa por API + piano roll GUI base (añadir/mover/borrar notas)");
    phase("phase3_plugin_host_vst3_clap", true, "hosts CLAP y VST3 reales verificados con fixtures propios (audio, params, estado, editor, latencia/PDC); sin plugins de terceros probados todavia");
    phase("phase4_arrangement_mixer_automation", true, "arrangement + mixer (buses/sends) + automatizacion gain/pan + PDC por rutas + cadenas EQ/compresor/delay");
    phase("phase5_gui", true, "GUI Win32 base (transporte, pistas, piano roll, guardar/cargar/render); sin editores avanzados ni docking");
    phase("phase6_ai_control", true, "registro, permisos, dry-run, lotes atómicos, MCP stdio, API local JSONL, SDK = dispatcher embebido");
    phase("phase7_analysis_rendering", true, "render WAV (PCM16/24/float) + MP3 (Media Foundation) + stems + LUFS BS.1770 real verificado");
    phase("phase8_specialized_agents", true, "examples/agents.py: compositor, productor, mezcla y análisis sobre la API pública");
    phase("phase9_stability", false, "escritura atómica + backup .bak + prueba de estrés; aislamiento de plugins por proceso y journal pendientes");
    caps.set("phases", std::move(phases));
    Value tools = Value::array();
    for (const auto& s : d.specs()) {
        Value t = Value::object();
        t.set("name", Value::str(s.name));
        t.set("permission", Value::str(s.permission));
        t.set("destructive", Value::boolean(s.destructive));
        t.set("mutating", Value::boolean(s.mutating));
        tools.push(std::move(t));
    }
    caps.set("tools", std::move(tools));
    caps.set("formatVersion", Value::integer(kFormatVersion));
    caps.set("stateVersion", Value::integer(d.stateVersion()));
    return json::stringify(caps);
}

const CommandSpec* Dispatcher::findSpec(const std::string& name) const {
    for (const auto& s : specs_) if (s.name == name) return &s;
    return nullptr;
}

std::string Dispatcher::learnProgressPath() {
    if (const char* env = std::getenv("DAWAI_LEARN_PROGRESS")) return env;
    return (fs::path(currentExeDir()) / "learn-progress.json").string();
}

void Dispatcher::loadLearnProgress() {
    if (learnLoaded_) return;
    learnLoaded_ = true;
    learnProgress_ = Value::object();
    learnProgress_.set("completed", Value::array());
    learnProgress_.set("skipped", Value::array());
    learnProgress_.set("sessions", Value::object());
    std::string content, err;
    if (readTextFile(learnProgressPath(), content, err)) {
        auto parsed = json::parse(content);
        if (parsed.value && parsed.value->isObject()) learnProgress_ = *parsed.value;
    }
}

void Dispatcher::saveLearnProgress() {
    if (learnProgress_.isNull()) return;
    std::string err;
    writeTextAtomic(learnProgressPath(), json::stringify(learnProgress_, true), err);
}

std::string Dispatcher::libraryDbPath() {
    if (const char* env = std::getenv("DAWAI_LIBRARY_DB"); env && *env) return env;
    return (fs::path(currentExeDir()) / "library-db.json").string();
}

void Dispatcher::loadLibraryDb() {
    if (libraryDbLoaded_) return;
    libraryDbLoaded_ = true;
    libraryDb_ = json::Value::object();
    libraryDb_.set("version", json::Value::integer(1));
    libraryDb_.set("nextId", json::Value::integer(1000));
    libraryDb_.set("libraries", json::Value::array());
    libraryDb_.set("entries", json::Value::array());
    libraryDb_.set("collections", json::Value::array());
    std::string content, err;
    if (readTextFile(libraryDbPath(), content, err)) {
        auto parsed = json::parse(content);
        if (parsed.value && parsed.value->isObject()) {
            if (!parsed.value->find("libraries")) parsed.value->set("libraries", json::Value::array());
            if (!parsed.value->find("entries")) parsed.value->set("entries", json::Value::array());
            if (!parsed.value->find("collections")) parsed.value->set("collections", json::Value::array());
            if (!parsed.value->find("nextId")) parsed.value->set("nextId", json::Value::integer(1000));
            libraryDb_ = *parsed.value;
        }
    }
}

void Dispatcher::saveLibraryDb() {
    if (libraryDb_.isNull()) return;
    std::string err;
    writeTextAtomic(libraryDbPath(), json::stringify(libraryDb_, true), err);
}

json::Value Dispatcher::snapshot() const {
    // Snapshot interno de undo/rollback: documento v8 limpio (routing
    // canonico, sin proyecciones legacy duplicadas).
    Project copy = project_;
    if (copy.routing.nodes.empty()) {
        if (!copy.tracks.empty()) buildRoutingGraphFromLegacy(copy);
        else normalizeRoutingGraph(copy);
    } else {
        normalizeRoutingGraph(copy);
    }
    auto doc = projectDocumentToJsonVersion(copy, kFormatVersion, nullptr);
    if (doc) {
        if (const Value* pj = doc->find("project")) return *pj;
    }
    return projectToJson(copy);
}

bool Dispatcher::restore(const json::Value& snap) {
    Value doc = Value::object();
    doc.set("formatVersion", Value::integer(kFormatVersion));
    doc.set("project", snap);
    Project tmp;
    std::string path = project_.filePath;
    if (projectFromDocumentJson(doc, tmp)) return false;
    tmp.filePath = path;
    project_ = std::move(tmp);
    return true;
}

void Dispatcher::allowDir(const std::string& path) {
    CanonicalPath cp = canonicalizePath(path);
    if (!cp.ok) return;
    if (std::find(allowedDirs_.begin(), allowedDirs_.end(), cp.path) == allowedDirs_.end())
        allowedDirs_.push_back(cp.path);
}

void Dispatcher::revokeDir(const std::string& path) {
    CanonicalPath cp = canonicalizePath(path);
    if (!cp.ok) return;
    allowedDirs_.erase(std::remove_if(allowedDirs_.begin(), allowedDirs_.end(),
                                      [&](const std::string& d) { return pathWithinDirectory(d, cp.path) && pathWithinDirectory(cp.path, d); }),
                       allowedDirs_.end());
}

void Dispatcher::clearAllowedDirs() {
    allowedDirs_.clear();
}

void Dispatcher::setAllowedDirs(const std::vector<std::string>& dirs) {
    allowedDirs_.clear();
    for (const auto& d : dirs) allowDir(d);
}

std::string Dispatcher::projectDirString() const {
    if (!project_.filePath.empty()) {
        fs::path p(project_.filePath);
        if (p.has_parent_path()) return p.parent_path().string();
    }
    CanonicalPath cp = canonicalizePath(".");
    return cp.ok ? cp.path : ".";
}

bool Dispatcher::pathAllowed(const std::string& path, std::string& canonicalOut) const {
    std::string err;
    if (!pathAllowedByDirs(path, allowedDirs_, canonicalOut, err)) return false;
    return true;
}

namespace {
std::optional<Error> routingInvariantError(const Project& p) {
    RoutingValidationResult vr = validateRoutingGraph(p);
    if (vr.valid) return std::nullopt;
    const RoutingValidationIssue& issue = vr.errors.front();
    Error e = validationError(issue.code, issue.message, issue.field);
    Value det = issue.details.isObject() ? issue.details : Value::object();
    if (!det.isObject()) det = Value::object();
    if (!issue.nodeId.empty()) det.set("nodeId", Value::str(issue.nodeId));
    if (!issue.connectionId.empty()) det.set("edgeId", Value::str(issue.connectionId));
    det.set("projectChanged", Value::boolean(false));
    e.details = std::move(det);
    return e;
}

bool isVisualOnlyMutation(const std::string& command, const json::Value& params) {
    auto visualCommand = [](const std::string& c) {
        return c == "routing.update_node_metadata" || c == "fxgrid.update_node_metadata";
    };
    if (visualCommand(command)) return true;
    if (command == "system.batch") {
        const Value* cmds = params.find("commands");
        if (!cmds || !cmds->isArray() || cmds->asArray().empty()) return false;
        for (const auto& it : cmds->asArray()) {
            if (!it.isObject()) return false;
            const Value* c = it.find("command");
            if (!c || !c->isString() || !visualCommand(c->asString())) return false;
        }
        return true;
    }
    return false;
}

std::optional<Error> fxGridInvariantError(const Project& p) {
    // Fast path: proyectos sin FX Grid ni adjuntos fxgrid no pagan la
    // validacion (evita coste/allocations en Debug tras cada comando).
    bool hasFx = !p.fxGrids.empty();
    if (!hasFx) {
        for (const auto& e : p.masterEffects)
            if (e.kind == "fxgrid" || !e.fxGridId.empty()) { hasFx = true; break; }
    }
    if (!hasFx) {
        for (const auto& t : p.tracks) {
            for (const auto& e : t.effects)
                if (e.kind == "fxgrid" || !e.fxGridId.empty()) { hasFx = true; break; }
            if (hasFx) break;
        }
    }
    if (!hasFx) return std::nullopt;
    FxGridValidationResult vr = validateFxGrids(p);
    if (vr.valid) return std::nullopt;
    const FxGridValidationIssue& issue = vr.errors.front();
    Error e = validationError(issue.code, issue.message, issue.field);
    Value det = issue.details.isObject() ? issue.details : Value::object();
    if (!det.isObject()) det = Value::object();
    if (!issue.instanceId.empty()) det.set("instanceId", Value::str(issue.instanceId));
    if (!issue.nodeId.empty()) det.set("nodeId", Value::str(issue.nodeId));
    if (!issue.edgeId.empty()) det.set("edgeId", Value::str(issue.edgeId));
    if (!issue.paramId.empty()) det.set("paramId", Value::str(issue.paramId));
    det.set("projectChanged", Value::boolean(false));
    e.details = std::move(det);
    return e;
}
} // namespace

std::optional<std::string> Dispatcher::afterMutation() {
    if (transport.publish) {
        auto err = transport.publish(project_);
        if (err) return err;
    }
    return std::nullopt;
}

void Dispatcher::appendLog(LogEntry entry) {
    std::lock_guard<std::mutex> lk(logMutex_);
    entry.seq = ++logSeq_;
    log_.push_back(std::move(entry));
    while (log_.size() > 8192) log_.pop_front();
}

std::vector<LogEntry> Dispatcher::logSince(int64_t sinceSeq, size_t limit) const {
    std::lock_guard<std::mutex> lk(logMutex_);
    std::vector<LogEntry> out;
    for (const auto& e : log_) {
        if (e.seq <= sinceSeq) continue;
        out.push_back(e);
        if (out.size() >= limit) break;
    }
    return out;
}

int64_t Dispatcher::lastLogSeq() const {
    std::lock_guard<std::mutex> lk(logMutex_);
    return logSeq_;
}

json::Value Dispatcher::logEntryToJson(const LogEntry& e) const {
    Value j = Value::object();
    j.set("seq", Value::integer(e.seq));
    j.set("category", Value::str(e.category));
    j.set("command", Value::str(e.command));
    j.set("actor", Value::str(e.actor));
    j.set("ok", Value::boolean(e.ok));
    if (!e.errorCode.empty()) j.set("errorCode", Value::str(e.errorCode));
    if (e.trackId != 0) j.set("trackId", Value::integer(e.trackId));
    j.set("stateVersion", Value::integer(e.stateVersion));
    j.set("durationMs", Value::number(e.durationMs));
    if (!e.paramsSummary.empty()) j.set("paramsSummary", Value::str(e.paramsSummary));
    return j;
}

ExecResult Dispatcher::execute(const std::string& command, const json::Value& params, const CallContext& ctx) {
    auto t0 = std::chrono::steady_clock::now();
    ExecResult r = executeInternal(command, params, ctx);
    if (!r.ok) ensureErrorDetails(r.error);
    double durMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    LogEntry e;
    size_t dot = command.find('.');
    e.category = dot == std::string::npos ? command : command.substr(0, dot);
    e.command = command;
    e.actor = ctx.actor.empty() ? "local" : ctx.actor;
    e.ok = r.ok;
    e.errorCode = r.ok ? "" : r.error.code;
    if (params.isObject()) {
        if (const Value* tv = params.find("trackId"); tv && tv->type() == Value::Type::Int) e.trackId = tv->asInt();
        std::string summary;
        size_t shown = 0;
        for (const auto& kv : params.asObject()) {
            if (shown >= 8) break;
            if (!summary.empty()) summary += ",";
            summary += kv.first;
            ++shown;
        }
        e.paramsSummary = summary;
    }
    if (ctx.simulate) e.paramsSummary += (e.paramsSummary.empty() ? "" : ",") + std::string("simulate");
    e.stateVersion = stateVersion_;
    e.durationMs = durMs;
    appendLog(std::move(e));
    return r;
}

ExecResult Dispatcher::executeNested(const std::string& command, const json::Value& params, const CallContext& ctx) {
    ExecResult res;
    if (nestedDepth_ >= 8) {
        res.error = validationError("INVALID_OPERATION", "anidamiento de comandos demasiado profundo");
        return res;
    }
    if (command == "system.batch") {
        res.error = validationError("INVALID_OPERATION", "system.batch no puede anidarse");
        return res;
    }
    const CommandSpec* spec = findSpec(command);
    if (!spec) { res.error = validationError("UNSUPPORTED", "comando no disponible: " + command); return res; }
    if (!isObjectOrNull(params)) { res.error = validationError("VALIDATION_INVALID_TYPE", "params debe ser un objeto"); return res; }
    if (!ctx.hasPermission(spec->permission)) {
        res.error = validationError("PERMISSION_DENIED", "falta el permiso '" + spec->permission + "' para " + command);
        return res;
    }
    if (spec->destructive && !ctx.confirm) {
        res.error = validationError("CONFIRMATION_REQUIRED", "operaci?n destructiva: exige confirm:true");
        return res;
    }
    nestedDepth_++;
    struct DepthGuard { int& d; ~DepthGuard() { --d; } } guard{nestedDepth_};
    Outcome out = dispatchCommand(command, params, ctx);
    if (!out.ok) { res.error = out.error; res.failedIndex = out.failedIndex; return res; }
    // Fase 2B.5: mantener proyecciones legacy (sends/sidechain) coherentes
    // tambien dentro de un system.batch antes del siguiente subcomando.
    syncLegacyProjectionsFromRouting(project_);
    if (auto inv = routingInvariantError(project_)) {
        res.error = std::move(*inv);
        return res;
    }
    if (auto inv = fxGridInvariantError(project_)) {
        res.error = std::move(*inv);
        return res;
    }
    res.ok = true;
    res.result = std::move(out.result);
    return res;
}

ExecResult Dispatcher::executeInternal(const std::string& command, const json::Value& params, const CallContext& ctx) {
    ExecResult res;
    const CommandSpec* spec = findSpec(command);
    if (!spec) {
        res.error = validationError("UNSUPPORTED", "comando no disponible: " + command);
        return res;
    }
    if (!isObjectOrNull(params)) {
        res.error = validationError("VALIDATION_INVALID_TYPE", "params debe ser un objeto");
        return res;
    }
    if (!ctx.hasPermission(spec->permission)) {
        res.error = validationError("PERMISSION_DENIED", "falta el permiso '" + spec->permission + "' para " + command);
        return res;
    }
    if (spec->destructive && !ctx.confirm) {
        res.error = validationError("CONFIRMATION_REQUIRED", "operaci?n destructiva: exige confirm:true");
        return res;
    }

    bool effectiveMutating = spec->mutating;
    if (command == "system.batch") {
        effectiveMutating = false;
        if (const Value* cmds = params.find("commands"); cmds && cmds->isArray()) {
            for (const auto& it : cmds->asArray()) {
                if (!it.isObject()) continue;
                const Value* c = it.find("command");
                if (!c || !c->isString()) continue;
                const CommandSpec* sub = findSpec(c->asString());
                if (sub && sub->mutating) { effectiveMutating = true; break; }
            }
        }
    }

    const bool needSnapshot = effectiveMutating || ctx.simulate;
    // Fase 2B.2: solo undo/redo/load/create pueden modificar las pilas de
    // historial dentro de handle(); copiar todo el historial (snapshots
    // completos del proyecto) en cada mutacion era O(historial) y disparaba
    // tiempo/memoria en proyectos grandes (p.ej. 20k notas).
    const bool specialHistory = (command == "project.create" || command == "project.load" ||
                                 command == "project.load_backup" ||
                                 command == "history.undo" || command == "history.redo");
    Value preSnap;
    std::vector<std::string> preUndo, preRedo;
    int64_t preVersion = stateVersion_;
    int64_t preLogicalPos = logicalPositionTick_;
    bool preHasRender = hasLastRender_;
    Value preRenderStats = lastRenderStats_;
    auto preAllowed = allowedDirs_;
    auto preSubs = subscriptions_;
    int64_t preNextSub = nextSubscriptionId_;
    LearnSession preLearn = learnSession_;
    Value preLearnProgress = learnProgress_;
    bool preLearnLoaded = learnLoaded_;
    Value preLibraryDb = libraryDb_;
    bool preLibraryLoaded = libraryDbLoaded_;
    bool preHasLibrary = hasLibrary_;
    Value preLibrary = lastLibrary_;
    bool preHasPluginScan = hasPluginScan_;
    Value prePluginScan = lastPluginScan_;
    std::string preFilePath = project_.filePath;
    std::string prePreviewPath = lastPreviewPath_;
    auto preExtensions = extensions_;
    if (needSnapshot) {
        preSnap = snapshot();
        if (specialHistory) {
            preUndo = undoStack_;
            preRedo = redoStack_;
        }
    }

    auto rollback = [&]() {
        if (needSnapshot) {
            restore(preSnap);
            if (specialHistory) {
                undoStack_ = preUndo;
                redoStack_ = preRedo;
            }
        }
        stateVersion_ = preVersion;
        logicalPositionTick_ = preLogicalPos;
        hasLastRender_ = preHasRender;
        lastRenderStats_ = preRenderStats;
        allowedDirs_ = preAllowed;
        subscriptions_ = preSubs;
        nextSubscriptionId_ = preNextSub;
        learnSession_ = preLearn;
        learnProgress_ = preLearnProgress;
        learnLoaded_ = preLearnLoaded;
        libraryDb_ = preLibraryDb;
        libraryDbLoaded_ = preLibraryLoaded;
        hasLibrary_ = preHasLibrary;
        lastLibrary_ = preLibrary;
        hasPluginScan_ = preHasPluginScan;
        lastPluginScan_ = prePluginScan;
        project_.filePath = preFilePath;
        lastPreviewPath_ = prePreviewPath;
        extensions_ = preExtensions;
    };

    Outcome out = command == "system.batch" ? handleBatch(params, ctx) : dispatchCommand(command, params, ctx);
    if (!out.ok) {
        rollback();
        res.error = out.error;
        res.failedIndex = out.failedIndex;
        return res;
    }
    syncLegacyProjectionsFromRouting(project_);
    if (auto inv = routingInvariantError(project_)) {
        rollback();
        res.error = std::move(*inv);
        return res;
    }
    if (auto inv = fxGridInvariantError(project_)) {
        rollback();
        res.error = std::move(*inv);
        return res;
    }

    if (ctx.simulate) {
        // Simulate must never commit a revision, undo entry, publish or mutate
        // session state. External side effects are guarded by handlers.
        rollback();
        if (out.result.isObject()) out.result.set("simulated", Value::boolean(true));
    } else if (effectiveMutating) {
        stateVersion_ = preVersion + 1;
        const bool visualOnly = isVisualOnlyMutation(command, params);
        if (!visualOnly) {
            if (auto pubErr = afterMutation()) {
            // The project and engine must not silently diverge: rollback the
            // logical transaction and report the publish error. External side
            // effects already performed by handlers are documented as non-rollbackable.
                rollback();
                res.error = validationError("PUBLISH_FAILED", "no se pudo publicar el proyecto al motor: " + *pubErr);
                return res;
            }
        }
        if (!specialHistory) {
            undoStack_.push_back(json::stringify(preSnap));
            if (undoStack_.size() > 100) undoStack_.erase(undoStack_.begin());
            redoStack_.clear();
        }
    }
    res.ok = true;
    res.result = std::move(out.result);
    return res;
}

ExecResult Dispatcher::executeBatch(const std::vector<BatchItem>& items, const CallContext& ctx) {
    Value params = Value::object();
    Value arr = Value::array();
    for (const auto& it : items) {
        Value entry = Value::object();
        entry.set("command", Value::str(it.command));
        entry.set("params", it.params);
        arr.push(std::move(entry));
    }
    params.set("commands", std::move(arr));
    return execute("system.batch", params, ctx);
}

Dispatcher::Outcome Dispatcher::handleLibrary(const std::string& name, const json::Value& params, const CallContext& ctx) {
    // Extraido de handle(): el bloque library.* (indice, previews, colecciones)
    // tiene muchos locales/lambdas; aislarlo reduce la pila en Debug.
    Project& p = project_;
    Error err;
    const CommandSpec* spec = findSpec(name);
    if (!spec) return errOut("UNSUPPORTED", "comando no disponible: " + name);
    auto needTrack = [&](int64_t tid, Track*& out) -> std::optional<Outcome> {
        out = p.findTrack(tid);
        if (!out) return errOut("NOT_FOUND", "pista no encontrada", "trackId");
        return std::nullopt;
    };
    (void)err;
        loadLibraryDb();
        auto& libsArr = libraryDb_.findMut("libraries")->asArrayMut();
        auto& entriesArr = libraryDb_.findMut("entries")->asArrayMut();
        auto& colsArr = libraryDb_.findMut("collections")->asArrayMut();
        auto nowSecs = []() {
            return static_cast<int64_t>(std::chrono::duration_cast<std::chrono::seconds>(
                                            std::chrono::system_clock::now().time_since_epoch())
                                            .count());
        };
        auto findLibIdx = [&](const std::string& id) -> int {
            for (size_t i = 0; i < libsArr.size(); ++i)
                if (libsArr[i].find("id") && libsArr[i].find("id")->asString() == id) return static_cast<int>(i);
            return -1;
        };
        auto findEntryIdx = [&](const std::string& path) -> int {
            // Normaliza separadores/forma canonica: el cliente puede enviar '/' o '\'.
            std::string target = canonicalString(fs::path(path));
            for (size_t i = 0; i < entriesArr.size(); ++i) {
                if (!entriesArr[i].find("path")) continue;
                if (canonicalString(fs::path(entriesArr[i].find("path")->asString())) == target)
                    return static_cast<int>(i);
            }
            return -1;
        };
        auto contentHashOf = [](const fs::path& fp, uint64_t size) {
            std::ifstream in(fp, std::ios::binary);
            if (!in) return std::string();
            uint64_t h = 1469598103934665603ull;
            std::vector<unsigned char> buf(65536);
            size_t want = static_cast<size_t>(std::min<uint64_t>(size, 65536));
            if (want > 0) {
                in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(want));
                std::streamsize got = in.gcount();
                for (std::streamsize i = 0; i < got; ++i) {
                    h ^= buf[static_cast<size_t>(i)];
                    h *= 1099511628211ull;
                }
            }
            char hb[32];
            std::snprintf(hb, sizeof(hb), "%016llx", static_cast<unsigned long long>(h));
            return std::string(hb);
        };
        struct ScanCounts { int added = 0, updated = 0, removed = 0, unchanged = 0; bool available = true; };
        auto scanLibrary = [&](int libIdx, bool apply) -> ScanCounts {
            ScanCounts sc;
            Value& lib = libsArr[static_cast<size_t>(libIdx)];
            std::string libId = lib.find("id")->asString();
            std::string root = lib.find("path")->asString();
            std::error_code ec;
            std::map<std::string, Value> oldByPath;
            std::vector<Value> fresh;
            for (const auto& e : entriesArr)
                if (e.find("libraryId") && e.find("libraryId")->asString() == libId)
                    oldByPath[e.find("path")->asString()] = e;
            if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) {
                sc.available = false;
                sc.unchanged = static_cast<int>(oldByPath.size());
                if (apply) {
                    lib.set("available", Value::boolean(false));
                    if (!ctx.simulate) saveLibraryDb();
                }
                return sc;
            }
            std::set<std::string> seen;
            for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (!it->is_regular_file(ec)) continue;
                std::string fname = it->path().filename().string();
                std::string low = fname;
                for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                bool audioExt = low.ends_with(".wav") || low.ends_with(".aiff") || low.ends_with(".aif") ||
                                low.ends_with(".flac") || low.ends_with(".mp3") || low.ends_with(".ogg");
                if (!audioExt) continue;
                std::string pathStr = canonicalString(it->path());
                seen.insert(pathStr);
                uint64_t fsize = fs::file_size(it->path(), ec);
                int64_t mtime = static_cast<int64_t>(fs::last_write_time(it->path(), ec).time_since_epoch().count());
                auto oldIt = oldByPath.find(pathStr);
                if (oldIt != oldByPath.end() && oldIt->second.find("size") &&
                    oldIt->second.find("size")->asInt() == static_cast<int64_t>(fsize) &&
                    oldIt->second.find("mtimeTicks") && oldIt->second.find("mtimeTicks")->asInt() == mtime) {
                    fresh.push_back(oldIt->second);
                    ++sc.unchanged;
                    continue;
                }
                audio::AudioFileMeta meta = audio::probeAudioFile(pathStr, true);
                Value e = Value::object();
                e.set("path", Value::str(pathStr));
                e.set("libraryId", Value::str(libId));
                e.set("name", Value::str(fname));
                e.set("format", Value::str(meta.format.empty() ? low.substr(low.find_last_of('.') + 1) : meta.format));
                e.set("size", Value::integer(static_cast<int64_t>(fsize)));
                e.set("mtimeTicks", Value::integer(mtime));
                e.set("readable", Value::boolean(meta.decodedOk));
                if (!meta.error.empty()) e.set("error", Value::str(meta.error));
                e.set("sampleRate", Value::integer(meta.sampleRate));
                e.set("channels", Value::integer(meta.channels));
                e.set("frames", Value::integer(meta.frames));
                e.set("durationSeconds", Value::number(meta.durationSeconds));
                e.set("bitDepth", Value::integer(meta.bitDepth));
                e.set("contentHash", Value::str(contentHashOf(it->path(), fsize)));
                e.set("addedAt", Value::integer(nowSecs()));
                // BPM/tonalidad estimados solo con audio decodificado.
                double bpm = 0.0;
                std::string keyName;
                double keyConf = 0.0;
                if (meta.decodedOk) {
                    bpm = audio::estimateBpm(meta.decoded);
                    keyName = audio::estimateKey(meta.decoded, &keyConf);
                }
                e.set("bpm", Value::number(bpm));
                e.set("bpmEstimated", Value::boolean(bpm > 0));
                e.set("key", Value::str(keyName));
                e.set("keyEstimated", Value::boolean(!keyName.empty()));
                e.set("keyConfidence", Value::number(keyConf));
                if (!meta.peaks.empty()) {
                    Value pk = Value::array();
                    for (float pv : meta.peaks) pk.push(Value::number(static_cast<double>(pv)));
                    e.set("peaks", std::move(pk));
                }
                // Conservar etiquetas/favorito/manual si el archivo ya existia.
                Value tags = Value::array();
                bool fav = false;
                if (oldIt != oldByPath.end()) {
                    if (oldIt->second.find("tags") && oldIt->second.find("tags")->isArray()) tags = *oldIt->second.find("tags");
                    if (oldIt->second.find("favorite") && oldIt->second.find("favorite")->asBool()) fav = true;
                    if (oldIt->second.find("bpm") && oldIt->second.find("bpmEstimated") &&
                        !oldIt->second.find("bpmEstimated")->asBool()) {
                        e.set("bpm", *oldIt->second.find("bpm"));
                        e.set("bpmEstimated", Value::boolean(false));
                    }
                    if (oldIt->second.find("key") && oldIt->second.find("keyEstimated") &&
                        !oldIt->second.find("keyEstimated")->asBool()) {
                        e.set("key", *oldIt->second.find("key"));
                        e.set("keyEstimated", Value::boolean(false));
                    }
                    if (oldIt->second.find("addedAt")) e.set("addedAt", *oldIt->second.find("addedAt"));
                    ++sc.updated;
                } else {
                    ++sc.added;
                }
                e.set("tags", std::move(tags));
                e.set("favorite", Value::boolean(fav));
                fresh.push_back(std::move(e));
            }
            for (const auto& kv : oldByPath)
                if (!seen.count(kv.first)) ++sc.removed;
            if (apply) {
                std::vector<Value> kept;
                for (const auto& e : entriesArr)
                    if (!(e.find("libraryId") && e.find("libraryId")->asString() == libId)) kept.push_back(e);
                for (auto& e : fresh) kept.push_back(e);
                entriesArr = kept;
                lib.set("available", Value::boolean(true));
                lib.set("lastScanAt", Value::integer(nowSecs()));
                // Podar colecciones: quitar rutas que ya no estan en la BD.
                std::set<std::string> alive;
                for (const auto& e : entriesArr) alive.insert(e.find("path")->asString());
                for (auto& col : colsArr) {
                    if (!col.find("items") || !col.find("items")->isArray()) continue;
                    Value items = Value::array();
                    for (const auto& ip : col.find("items")->asArray())
                        if (alive.count(ip.asString())) items.push(ip);
                    col.set("items", std::move(items));
                }
                if (!ctx.simulate) saveLibraryDb();
            }
            return sc;
        };
        auto duplicateGroupsOf = [&]() {
            std::map<std::string, std::vector<std::string>> byHash;
            for (const auto& e : entriesArr) {
                if (!e.find("contentHash") || e.find("contentHash")->asString().empty()) continue;
                if (!e.find("size") || e.find("size")->asInt() <= 0) continue;
                byHash[e.find("contentHash")->asString() + ":" + std::to_string(e.find("size")->asInt())]
                    .push_back(e.find("path")->asString());
            }
            Value groups = Value::array();
            for (const auto& kv : byHash) {
                if (kv.second.size() < 2) continue;
                Value g = Value::array();
                for (const auto& pp : kv.second) g.push(Value::str(pp));
                groups.push(std::move(g));
            }
            return groups;
        };
        if (name == "library.list") {
            Value j = Value::object();
            Value libs = Value::array();
            for (const auto& lib : libsArr) {
                int64_t cnt = 0;
                for (const auto& e : entriesArr)
                    if (e.find("libraryId") && e.find("libraryId")->asString() == lib.find("id")->asString()) ++cnt;
                Value lj = Value::object();
                lj.set("id", *lib.find("id"));
                lj.set("name", *lib.find("name"));
                lj.set("path", *lib.find("path"));
                lj.set("available", Value::boolean(lib.find("available") ? lib.find("available")->asBool() : false));
                lj.set("lastScanAt", Value::integer(lib.find("lastScanAt") ? lib.find("lastScanAt")->asInt() : 0));
                lj.set("entryCount", Value::integer(cnt));
                libs.push(std::move(lj));
            }
            j.set("libraries", std::move(libs));
            Value cols = Value::array();
            for (const auto& col : colsArr) {
                Value cj = Value::object();
                cj.set("id", *col.find("id"));
                cj.set("name", *col.find("name"));
                cj.set("count", Value::integer(col.find("items") ? static_cast<int64_t>(col.find("items")->asArray().size()) : 0));
                cols.push(std::move(cj));
            }
            j.set("collections", std::move(cols));
            return okOut(std::move(j));
        }
        if (name == "library.add") {
            std::string path, libName;
            if (auto e = reqStr(params, "path", path)) return errOut(*e);
            optStr(params, "name", libName);
            std::string canon;
            if (!pathAllowed(path, canon))
                return errOut("PERMISSION_DENIED", "path fuera de los directorios permitidos: " + path, "path");
            std::error_code ec;
            if (!fs::is_directory(canon, ec))
                return errOut("IO_ERROR", "la ruta no es una carpeta existente: " + canon, "path");
            if (libName.empty()) libName = fs::path(canon).filename().string();
            int64_t nid = libraryDb_.find("nextId") ? libraryDb_.find("nextId")->asInt() : 1000;
            std::string id = "lib-" + std::to_string(nid);
            libraryDb_.set("nextId", Value::integer(nid + 1));
            Value lib = Value::object();
            lib.set("id", Value::str(id));
            lib.set("name", Value::str(libName));
            lib.set("path", Value::str(canon));
            lib.set("available", Value::boolean(true));
            lib.set("lastScanAt", Value::integer(0));
            libsArr.push_back(lib);
            int libIdx = static_cast<int>(libsArr.size()) - 1;
            ScanCounts sc = scanLibrary(libIdx, !ctx.simulate);
            Value j = Value::object();
            j.set("id", Value::str(id));
            j.set("name", Value::str(libName));
            j.set("path", Value::str(canon));
            j.set("available", Value::boolean(sc.available));
            j.set("added", Value::integer(sc.added));
            j.set("updated", Value::integer(sc.updated));
            j.set("removed", Value::integer(sc.removed));
            j.set("unchanged", Value::integer(sc.unchanged));
            return okOut(std::move(j));
        }
        if (name == "library.remove") {
            std::string id;
            if (auto e = reqStr(params, "libraryId", id)) return errOut(*e);
            int li = findLibIdx(id);
            if (li < 0) return errOut("NOT_FOUND", "biblioteca no encontrada: " + id, "libraryId");
            std::set<std::string> removedPaths;
            for (const auto& e : entriesArr)
                if (e.find("libraryId") && e.find("libraryId")->asString() == id) removedPaths.insert(e.find("path")->asString());
            libsArr.erase(libsArr.begin() + li);
            entriesArr.erase(std::remove_if(entriesArr.begin(), entriesArr.end(),
                                            [&](const Value& e) {
                                                return e.find("libraryId") && e.find("libraryId")->asString() == id;
                                            }),
                             entriesArr.end());
            for (auto& col : colsArr) {
                if (!col.find("items") || !col.find("items")->isArray()) continue;
                Value items = Value::array();
                for (const auto& ip : col.find("items")->asArray())
                    if (!removedPaths.count(ip.asString())) items.push(ip);
                col.set("items", std::move(items));
            }
            if (!ctx.simulate) saveLibraryDb();
            Value j = Value::object();
            j.set("removedLibraryId", Value::str(id));
            j.set("removedEntries", Value::integer(static_cast<int64_t>(removedPaths.size())));
            return okOut(std::move(j));
        }
        if (name == "library.scan") {
            std::string onlyId;
            optStr(params, "libraryId", onlyId);
            if (!ctx.simulate) loadLibraryDb();
            Value results = Value::array();
            auto runOne = [&](int li) {
                ScanCounts sc = scanLibrary(li, !ctx.simulate);
                Value rj = Value::object();
                rj.set("libraryId", *libsArr[static_cast<size_t>(li)].find("id"));
                rj.set("available", Value::boolean(sc.available));
                rj.set("added", Value::integer(sc.added));
                rj.set("updated", Value::integer(sc.updated));
                rj.set("removed", Value::integer(sc.removed));
                rj.set("unchanged", Value::integer(sc.unchanged));
                return rj;
            };
            if (!onlyId.empty()) {
                int li = findLibIdx(onlyId);
                if (li < 0) return errOut("NOT_FOUND", "biblioteca no encontrada: " + onlyId, "libraryId");
                results.push(runOne(li));
            } else {
                for (size_t i = 0; i < libsArr.size(); ++i) results.push(runOne(static_cast<int>(i)));
            }
            Value j = Value::object();
            j.set("libraries", std::move(results));
            j.set("duplicateGroups", duplicateGroupsOf());
            return okOut(std::move(j));
        }
        if (name == "library.index") {
            const Value* arr = params.find("directories");
            if (!arr || !arr->isArray()) return errOut("VALIDATION_MISSING_FIELD", "directories (array) requerido", "directories");
            Value entries = Value::array();
            int64_t count = 0;
            for (const auto& dv : arr->asArray()) {
                if (!dv.isString()) return errOut("VALIDATION_INVALID_TYPE", "directories debe contener textos", "directories");
                std::string canon;
                if (!pathAllowed(dv.asString(), canon))
                    return errOut("PERMISSION_DENIED", "directorio fuera de los permitidos: " + dv.asString(), "directories");
                std::error_code ec;
                if (!fs::exists(canon)) continue;
                for (auto it = fs::recursive_directory_iterator(canon, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                    if (count >= 5000) break;
                    if (!it->is_regular_file(ec)) continue;
                    std::string fname = it->path().filename().string();
                    std::string low = fname;
                    for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    bool audioExt = low.ends_with(".wav") || low.ends_with(".aiff") || low.ends_with(".aif") ||
                                    low.ends_with(".flac") || low.ends_with(".mp3") || low.ends_with(".ogg");
                    if (!audioExt) continue;
                    audio::AudioFileMeta meta = audio::probeAudioFile(it->path().string(), false);
                    Value entry = Value::object();
                    entry.set("path", Value::str(it->path().string()));
                    entry.set("name", Value::str(fname));
                    entry.set("format", Value::str(meta.format));
                    entry.set("readable", Value::boolean(meta.decodedOk));
                    if (!meta.error.empty()) entry.set("error", Value::str(meta.error));
                    entry.set("sampleRate", Value::integer(meta.sampleRate));
                    entry.set("channels", Value::integer(meta.channels));
                    entry.set("frames", Value::integer(meta.frames));
                    entry.set("durationSeconds", Value::number(meta.durationSeconds));
                    entry.set("bitDepth", Value::integer(meta.bitDepth));
                    entries.push(std::move(entry));
                    ++count;
                }
                if (count >= 5000) break;
            }
            Value out = Value::object();
            out.set("entries", entries);
            out.set("count", Value::integer(count));
            if (!ctx.simulate) setLibraryIndex(out.find("entries")->asArray().empty() ? Value::array() : *out.find("entries"));
            return okOut(std::move(out));
        }
        if (name == "library.search") {
            std::string query, onlyLib, tag, colId, fmt, sortBy = "name";
            optStr(params, "query", query);
            optStr(params, "libraryId", onlyLib);
            optStr(params, "tag", tag);
            optStr(params, "collectionId", colId);
            optStr(params, "format", fmt);
            optStr(params, "sortBy", sortBy);
            bool favOnly = false;
            if (params.has("favorite")) favOnly = params.find("favorite")->asBool();
            double minDur = -1, maxDur = -1;
            optNum(params, "minDurationSeconds", minDur);
            optNum(params, "maxDurationSeconds", maxDur);
            if (sortBy != "name" && sortBy != "duration" && sortBy != "added")
                return errOut("VALIDATION_OUT_OF_RANGE", "sortBy debe ser name|duration|added", "sortBy");
            int64_t limit = 500;
            if (auto e = optInt(params, "limit", limit)) return errOut(*e);
            if (limit < 1 || limit > 5000) return errOut("VALIDATION_OUT_OF_RANGE", "limit fuera de 1..5000", "limit");
            std::string q = query;
            for (char& ch : q) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            std::set<std::string> colPaths;
            if (!colId.empty()) {
                bool foundCol = false;
                for (const auto& col : colsArr) {
                    if (col.find("id") && col.find("id")->asString() == colId) {
                        foundCol = true;
                        if (col.find("items"))
                            for (const auto& ip : col.find("items")->asArray()) colPaths.insert(ip.asString());
                    }
                }
                if (!foundCol) return errOut("NOT_FOUND", "coleccion no encontrada: " + colId, "collectionId");
            }
            auto entryMatches = [&](const Value& e) {
                std::string nm = e.find("name") ? e.find("name")->asString() : "";
                std::string low = nm;
                for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (!q.empty() && low.find(q) == std::string::npos) return false;
                if (!onlyLib.empty() && !(e.find("libraryId") && e.find("libraryId")->asString() == onlyLib)) return false;
                if (!fmt.empty() && !(e.find("format") && e.find("format")->asString() == fmt)) return false;
                if (favOnly && !(e.find("favorite") && e.find("favorite")->asBool())) return false;
                double dur = e.find("durationSeconds") ? e.find("durationSeconds")->asDouble() : 0.0;
                if (minDur >= 0 && dur < minDur) return false;
                if (maxDur >= 0 && dur > maxDur) return false;
                if (!tag.empty()) {
                    bool has = false;
                    if (e.find("tags") && e.find("tags")->isArray())
                        for (const auto& tv : e.find("tags")->asArray())
                            if (tv.asString() == tag) has = true;
                    if (!has) return false;
                }
                if (!colId.empty() && !colPaths.count(e.find("path")->asString())) return false;
                return true;
            };
            auto publicEntry = [](const Value& e) {
                Value j = e;
                // Sin picos en la busqueda (ligero); get_metadata los incluye.
                auto& obj = j.asObjectMut();
                obj.erase(std::remove_if(obj.begin(), obj.end(),
                                         [](const std::pair<std::string, Value>& kv) { return kv.first == "peaks"; }),
                          obj.end());
                return j;
            };
            if (!entriesArr.empty()) {
                std::vector<Value> hits;
                for (const auto& e : entriesArr)
                    if (entryMatches(e)) hits.push_back(publicEntry(e));
                std::sort(hits.begin(), hits.end(), [&](const Value& a, const Value& b) {
                    if (sortBy == "duration") {
                        double da = a.find("durationSeconds") ? a.find("durationSeconds")->asDouble() : 0;
                        double db = b.find("durationSeconds") ? b.find("durationSeconds")->asDouble() : 0;
                        return da < db;
                    }
                    if (sortBy == "added") {
                        int64_t aa = a.find("addedAt") ? a.find("addedAt")->asInt() : 0;
                        int64_t bb = b.find("addedAt") ? b.find("addedAt")->asInt() : 0;
                        return aa < bb;
                    }
                    std::string na = a.find("name") ? a.find("name")->asString() : "";
                    std::string nb = b.find("name") ? b.find("name")->asString() : "";
                    return na < nb;
                });
                if (static_cast<int64_t>(hits.size()) > limit) hits.resize(static_cast<size_t>(limit));
                Value arr = Value::array();
                for (auto& h : hits) arr.push(std::move(h));
                return okOut(arr);
            }
            if (!hasLibraryIndex()) return errOut("INVALID_OPERATION", "aún no hay índice: ejecuta library.index primero");
            Value hits = Value::array();
            for (const auto& e : lastLibrary_.asArray()) {
                std::string nm = e.find("name")->asString();
                std::string low = nm;
                for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (q.empty() || low.find(q) != std::string::npos) hits.push(e);
            }
            return okOut(hits);
        }
        if (name == "library.get_metadata") {
            std::string path;
            if (auto e = reqStr(params, "path", path)) return errOut(*e);
            int ei = findEntryIdx(path);
            if (ei < 0) return errOut("NOT_FOUND", "entrada no indexada: " + path, "path");
            return okOut(entriesArr[static_cast<size_t>(ei)]);
        }
        if (name == "library.set_tags") {
            std::string path;
            if (auto e = reqStr(params, "path", path)) return errOut(*e);
            int ei = findEntryIdx(path);
            if (ei < 0) return errOut("NOT_FOUND", "entrada no indexada: " + path, "path");
            const Value* tags = params.find("tags");
            if (!tags || !tags->isArray()) return errOut("VALIDATION_INVALID_TYPE", "tags debe ser array", "tags");
            Value out = Value::array();
            std::set<std::string> seen;
            for (const auto& tv : tags->asArray()) {
                if (!tv.isString()) return errOut("VALIDATION_INVALID_TYPE", "tags debe contener textos", "tags");
                std::string t = tv.asString();
                if (t.size() > 64) return errOut("VALIDATION_OUT_OF_RANGE", "etiqueta demasiado larga", "tags");
                if (!t.empty() && seen.insert(t).second) out.push(Value::str(t));
            }
            if (out.asArray().size() > 32) return errOut("VALIDATION_OUT_OF_RANGE", "maximo 32 etiquetas", "tags");
            entriesArr[static_cast<size_t>(ei)].set("tags", out);
            if (!ctx.simulate) saveLibraryDb();
            return okOut(Value::object());
        }
        if (name == "library.set_favorite") {
            std::string path;
            if (auto e = reqStr(params, "path", path)) return errOut(*e);
            bool fav = false;
            if (auto e = optBool(params, "favorite", fav)) return errOut(*e);
            int ei = findEntryIdx(path);
            if (ei < 0) return errOut("NOT_FOUND", "entrada no indexada: " + path, "path");
            entriesArr[static_cast<size_t>(ei)].set("favorite", Value::boolean(fav));
            if (!ctx.simulate) saveLibraryDb();
            return okOut(Value::object());
        }
        if (name == "library.set_metadata") {
            std::string path;
            if (auto e = reqStr(params, "path", path)) return errOut(*e);
            int ei = findEntryIdx(path);
            if (ei < 0) return errOut("NOT_FOUND", "entrada no indexada: " + path, "path");
            Value& e = entriesArr[static_cast<size_t>(ei)];
            if (params.has("bpm")) {
                double bpm = 0;
                if (auto err = optNum(params, "bpm", bpm)) return errOut(*err);
                if (!(bpm >= 20.0 && bpm <= 300.0)) return errOut("VALIDATION_OUT_OF_RANGE", "bpm fuera de 20..300", "bpm");
                e.set("bpm", Value::number(bpm));
                e.set("bpmEstimated", Value::boolean(false));
            }
            if (params.has("key")) {
                std::string k;
                if (auto err2 = optStr(params, "key", k)) return errOut(*err2);
                if (k.size() > 24) return errOut("VALIDATION_OUT_OF_RANGE", "key demasiado larga", "key");
                e.set("key", Value::str(k));
                e.set("keyEstimated", Value::boolean(false));
            }
            if (!ctx.simulate) saveLibraryDb();
            return okOut(e);
        }
        if (name == "library.preview" || name == "library.stop_preview") {
            if (name == "library.stop_preview") {
                if (!ctx.simulate && transport.previewStop) transport.previewStop();
                if (!ctx.simulate) lastPreviewPath_.clear();
                return okOut(Value::object());
            }
            std::string path;
            if (auto e = reqStr(params, "path", path)) return errOut(*e);
            int ei = findEntryIdx(path);
            if (ei < 0) return errOut("NOT_FOUND", "entrada no indexada: " + path, "path");
            if (!entriesArr[static_cast<size_t>(ei)].find("readable") ||
                !entriesArr[static_cast<size_t>(ei)].find("readable")->asBool())
                return errOut("CONFLICT", "formato sin decodificacion en este motor (solo metadatos)", "path");
            Value prm = Value::object();
            prm.set("path", *entriesArr[static_cast<size_t>(ei)].find("path"));
            ExecResult inner = executeNested("audio.preview", prm, ctx);
            if (!inner.ok) return errOut(inner.error);
            return okOut(inner.result);
        }
        if (name == "library.get_collections") {
            Value arr = Value::array();
            for (const auto& col : colsArr) {
                Value cj = Value::object();
                cj.set("id", *col.find("id"));
                cj.set("name", *col.find("name"));
                Value items = Value::array();
                if (col.find("items"))
                    for (const auto& ip : col.find("items")->asArray()) items.push(ip);
                cj.set("items", std::move(items));
                arr.push(std::move(cj));
            }
            return okOut(arr);
        }
        if (name == "library.create_collection") {
            std::string cname;
            if (auto e = reqStr(params, "name", cname)) return errOut(*e);
            if (cname.empty() || cname.size() > 128) return errOut("VALIDATION_OUT_OF_RANGE", "nombre de coleccion invalido", "name");
            int64_t nid = libraryDb_.find("nextId") ? libraryDb_.find("nextId")->asInt() : 1000;
            std::string id = "col-" + std::to_string(nid);
            libraryDb_.set("nextId", Value::integer(nid + 1));
            Value col = Value::object();
            col.set("id", Value::str(id));
            col.set("name", Value::str(cname));
            col.set("items", Value::array());
            colsArr.push_back(col);
            if (!ctx.simulate) saveLibraryDb();
            Value j = Value::object();
            j.set("id", Value::str(id));
            j.set("name", Value::str(cname));
            return okOut(std::move(j));
        }
        if (name == "library.add_to_collection" || name == "library.remove_from_collection") {
            std::string colId, path;
            if (auto e = reqStr(params, "collectionId", colId)) return errOut(*e);
            if (auto e = reqStr(params, "path", path)) return errOut(*e);
            int ci = -1;
            for (size_t i = 0; i < colsArr.size(); ++i)
                if (colsArr[i].find("id") && colsArr[i].find("id")->asString() == colId) ci = static_cast<int>(i);
            if (ci < 0) return errOut("NOT_FOUND", "coleccion no encontrada: " + colId, "collectionId");
            Value& col = colsArr[static_cast<size_t>(ci)];
            if (name == "library.add_to_collection") {
                int ei = findEntryIdx(path);
                if (ei < 0) return errOut("NOT_FOUND", "entrada no indexada: " + path, "path");
                std::string storedPath = entriesArr[static_cast<size_t>(ei)].find("path")->asString();
                auto& items = col.findMut("items")->asArrayMut();
                bool exists = false;
                for (const auto& ip : items)
                    if (canonicalString(fs::path(ip.asString())) == canonicalString(fs::path(storedPath))) exists = true;
                if (!exists) items.push_back(Value::str(storedPath));
            } else {
                auto& items = col.findMut("items")->asArrayMut();
                std::string target = canonicalString(fs::path(path));
                items.erase(std::remove_if(items.begin(), items.end(),
                                           [&](const Value& v) {
                                               return canonicalString(fs::path(v.asString())) == target;
                                           }),
                            items.end());
            }
            if (!ctx.simulate) saveLibraryDb();
            return okOut(Value::object());
        }
        if (name == "library.load_sample") {
            std::string path, target = "playlist";
            if (auto e = reqStr(params, "path", path)) return errOut(*e);
            optStr(params, "target", target);
            int ei = findEntryIdx(path);
            if (ei < 0) return errOut("NOT_FOUND", "entrada no indexada: " + path, "path");
            const Value& entry = entriesArr[static_cast<size_t>(ei)];
            std::string storedPath = entry.find("path") ? entry.find("path")->asString() : path;
            if (!entry.find("readable") || !entry.find("readable")->asBool())
                return errOut("CONFLICT", "formato sin decodificacion en este motor (solo metadatos)", "path");
            int64_t startTick = -1;
            optInt(params, "startTick", startTick);
            Value j = Value::object();
            if (target == "sampler") {
                int64_t tid = 0;
                if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
                Track* t = nullptr;
                if (auto o = needTrack(tid, t)) return *o;
                if (t->kind != TrackKind::Midi) return errOut("CONFLICT", "el sampler requiere una pista MIDI", "trackId");
                const audio::NativeInstrumentDef* def = audio::findNativeInstrument("dawai.sampler");
                InstrumentRef ref;
                ref.kind = "dawai.sampler:" + storedPath;
                if (def && !def->presets.empty()) {
                    ref.preset = def->presets[0].name;
                    ref.params = def->presets[0].values;
                }
                t->instrument = ref;
                j.set("trackId", Value::integer(tid));
                j.set("target", Value::str("sampler"));
                j.set("instrumentId", Value::str("dawai.sampler"));
                return okOut(std::move(j));
            }
            if (target != "playlist")
                return errOut("VALIDATION_OUT_OF_RANGE", "target debe ser playlist|sampler (drums: voces sintetizadas, sin muestras)", "target");
            Track* t = nullptr;
            bool createdTrack = false;
            if (params.has("trackId")) {
                int64_t tid = 0;
                if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
                if (auto o = needTrack(tid, t)) return *o;
                if (t->kind != TrackKind::Audio) return errOut("CONFLICT", "el destino debe ser una pista de audio", "trackId");
            } else {
                for (auto& cand : p.tracks)
                    if (cand.kind == TrackKind::Audio) { t = &cand; break; }
                if (!t) {
                    Track nt;
                    nt.id = p.allocId();
                    nt.kind = TrackKind::Audio;
                    nt.name = fs::path(path).stem().string();
                    p.tracks.push_back(std::move(nt));
                    t = &p.tracks.back();
                    createdTrack = true;
                    {
                        RoutingNode rn;
                        rn.kind = RoutingNodeKind::Track;
                        rn.trackId = t->id;
                        rn.id = canonicalNodeId(rn.kind, t->id);
                        p.routing.nodes.push_back(rn);
                        RoutingConnection rc;
                        rc.id = "direct." + std::to_string(t->id);
                        rc.sourceNodeId = rn.id;
                        rc.targetNodeId = kRoutingMasterNodeId;
                        rc.kind = RoutingConnectionKind::Direct;
                        rc.gainDb = 0.0;
                        rc.enabled = true;
                        p.routing.connections.push_back(std::move(rc));
                    }
                }
            }
            if (startTick < 0) {
                startTick = 0;
                for (const auto& ac : t->audioClips) startTick = std::max(startTick, ac.startTick + ac.lengthTicks);
            }
            double dur = entry.find("durationSeconds") ? entry.find("durationSeconds")->asDouble() : 0.0;
            int64_t lenTicks = std::max<int64_t>(1, p.secondsToTicks(dur));
            AudioClip ac;
            ac.id = p.allocId();
            ac.name = fs::path(storedPath).filename().string();
            ac.startTick = startTick;
            ac.lengthTicks = lenTicks;
            ac.sourcePath = storedPath;
            t->audioClips.push_back(std::move(ac));
            j.set("trackId", Value::integer(t->id));
            j.set("clipId", Value::integer(t->audioClips.back().id));
            j.set("createdTrack", Value::boolean(createdTrack));
            j.set("startTick", Value::integer(startTick));
            j.set("lengthTicks", Value::integer(lenTicks));
            j.set("target", Value::str("playlist"));
            return okOut(std::move(j));
        }
        return errOut("UNSUPPORTED", "comando de biblioteca no soportado: " + name);

    return errOut("UNSUPPORTED", "comando library no disponible: " + name);
}

Dispatcher::Outcome Dispatcher::handleExtensions(const std::string& name, const json::Value& params, const CallContext& ctx) {
    Project& p = project_;
    Error err;
    (void)p; (void)err;
    // ---- Fase 4 B3/B5: extensiones (registro + ejecucion aislada)
    auto extJson = [](const Dispatcher::ExtensionInfo& e) {
        Value j = Value::object();
        j.set("id", Value::str(e.id));
        j.set("name", Value::str(e.name));
        j.set("version", Value::str(e.version));
        j.set("apiVersion", Value::integer(e.apiVersion));
        j.set("entry", Value::str(e.entryPath));
        j.set("description", Value::str(e.description));
        Value ps = Value::array();
        for (const auto& p : e.permissions) ps.push(Value::str(p));
        j.set("permissions", std::move(ps));
        return j;
    };
    if (name == "extensions.load") {
        std::string path;
        if (auto e = reqStr(params, "path", path)) return errOut(*e);
        std::string canon;
        if (!pathAllowed(path, canon))
            return errOut("PERMISSION_DENIED", "ruta fuera de los directorios permitidos: " + path, "path");
        fs::path mp(canon);
        std::error_code ec;
        if (fs::is_directory(mp, ec)) mp /= "extension.json";
        CanonicalPath manifestCp = canonicalizePath(mp.string());
        if (!manifestCp.ok) return errOut("IO_ERROR", "manifiesto invalido: " + manifestCp.error, "path");
        std::string manifestCanon;
        if (!pathAllowed(manifestCp.path, manifestCanon))
            return errOut("PERMISSION_DENIED", "manifiesto fuera de los directorios permitidos", "path");
        std::string content, rerr;
        if (!readTextFile(manifestCanon, content, rerr)) return errOut("IO_ERROR", rerr, "path");
        auto parsed = json::parse(content);
        if (!parsed.value) return errOut("PARSE_ERROR", "manifiesto JSON invalido: " + parsed.error);
        const Value& m = *parsed.value;
        auto reqField = [&](const char* k, std::string& out) -> std::optional<Error> {
            const Value* v = m.find(k);
            if (!v) return validationError("VALIDATION_MISSING_FIELD", std::string("falta campo del manifiesto: ") + k, k);
            if (!v->isString()) return validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba texto: ") + k, k);
            out = v->asString();
            return std::nullopt;
        };
        ExtensionInfo info;
        if (auto e = reqField("id", info.id)) return errOut(*e);
        if (auto e = reqField("name", info.name)) return errOut(*e);
        if (auto e = reqField("version", info.version)) return errOut(*e);
        std::string entry;
        if (auto e = reqField("entry", entry)) return errOut(*e);
        const Value* av = m.find("apiVersion");
        if (!av || av->type() != Value::Type::Int)
            return errOut("VALIDATION_MISSING_FIELD", "falta apiVersion entero", "apiVersion");
        info.apiVersion = static_cast<int>(av->asInt());
        if (info.apiVersion != 1)
            return errOut("UNSUPPORTED", "apiVersion no soportada: " + std::to_string(info.apiVersion) + " (host=1)", "apiVersion");
        if (const Value* d = m.find("description"); d && d->isString()) info.description = d->asString();
        if (const Value* ps = m.find("permissions")) {
            if (!ps->isArray()) return errOut("VALIDATION_INVALID_TYPE", "permissions debe ser array", "permissions");
            static const char* known[] = {"read", "edit", "delete", "export", "file"};
            for (const auto& pv : ps->asArray()) {
                if (!pv.isString()) return errOut("VALIDATION_INVALID_TYPE", "permissions debe contener textos", "permissions");
                bool okp = false;
                for (const char* k : known) if (pv.asString() == k) okp = true;
                if (!okp) return errOut("VALIDATION_OUT_OF_RANGE", "permiso desconocido: " + pv.asString(), "permissions");
                info.permissions.push_back(pv.asString());
            }
        }
        for (unsigned char ch : info.id) {
            const bool okc = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                             (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
            if (!okc || info.id.size() > 128)
                return errOut("VALIDATION_OUT_OF_RANGE", "id de extension invalido", "id");
        }
        if (info.id.empty()) return errOut("VALIDATION_OUT_OF_RANGE", "id de extension vacio", "id");
        CanonicalPath mdir = canonicalizePath(mp.parent_path().string());
        CanonicalPath manifestDir = canonicalizePath(fs::path(manifestCanon).parent_path().string());
        if (!mdir.ok || !manifestDir.ok)
            return errOut("IO_ERROR", "directorio de extension invalido", "path");
        mdir = manifestDir;
        std::string candidate = fs::path(entry).is_absolute() ? entry : (mdir.path + "\\" + entry);
        CanonicalPath entryCanon = canonicalizePath(candidate);
        if (!entryCanon.ok) return errOut("IO_ERROR", "entry invalido: " + entryCanon.error, "entry");
        if (!pathWithinDirectory(entryCanon.path, mdir.path))
            return errOut("PERMISSION_DENIED", "entry fuera del directorio de la extension", "entry");
        std::string allowedEntry;
        if (!pathAllowed(entryCanon.path, allowedEntry))
            return errOut("PERMISSION_DENIED", "entry fuera de los directorios permitidos", "entry");
        if (!fs::exists(fs::path(entryCanon.path), ec)) return errOut("IO_ERROR", "entry no encontrado", "entry");
        info.entryPath = entryCanon.path;
        bool replaced = extensions_.count(info.id) != 0;
        extensions_[info.id] = info;
        Value j = extJson(info);
        j.set("replaced", Value::boolean(replaced));
        return okOut(std::move(j));
    }
    if (name == "extensions.list") {
        Value arr = Value::array();
        for (const auto& kv : extensions_) arr.push(extJson(kv.second));
        return okOut(arr);
    }
    if (name == "extensions.info" || name == "extensions.unload") {
        std::string eid;
        if (auto e = reqStr(params, "extensionId", eid)) return errOut(*e);
        auto it = extensions_.find(eid);
        if (it == extensions_.end()) return errOut("NOT_FOUND", "extension no registrada", "extensionId");
        if (name == "extensions.info") return okOut(extJson(it->second));
        extensions_.erase(it);
        Value j = Value::object();
        j.set("unloaded", Value::boolean(true));
        return okOut(std::move(j));
    }
    if (name == "extensions.call") {
        if (ctx.simulate)
            return errOut("INVALID_OPERATION", "simulate no disponible para extensions.call (subproceso externo)");
        std::string eid, action;
        if (auto e = reqStr(params, "extensionId", eid)) return errOut(*e);
        if (auto e = reqStr(params, "action", action)) return errOut(*e);
        auto it = extensions_.find(eid);
        if (it == extensions_.end()) return errOut("NOT_FOUND", "extension no registrada", "extensionId");
        ExtensionInfo info = it->second; // copy: bridge callbacks cannot invalidate the map reference
        std::vector<std::string> effective;
        for (const auto& perm : info.permissions)
            if (ctx.hasPermission(perm)) effective.push_back(perm);
        if (effective.empty())
            return errOut("PERMISSION_DENIED", "la extension no tiene permisos efectivos con este llamante");
        std::string runner = findSdkFile("run_extension.py");
        if (runner.empty())
            return errOut("UNSUPPORTED", "runner del SDK no encontrado junto al ejecutable (sdk/python/run_extension.py)");
        std::string dawExe = findDawExe();
        if (dawExe.empty())
            return errOut("UNSUPPORTED", "daw.exe no encontrado junto al ejecutable actual");
        Value eparams = Value::object();
        if (const Value* ep = params.find("params"); ep && ep->isObject()) eparams = *ep;
        char tmpBuf[MAX_PATH] = {};
        GetTempPathA(MAX_PATH, tmpBuf);
        std::string tmpName = "dawai-ext-" + std::to_string(GetCurrentProcessId()) + "-" +
                              daw::ipc::generateSecureToken(6) + ".json";
        fs::path tmpFile = fs::path(tmpBuf) / tmpName;
        {
            std::string werr;
            if (!daw::ipc::writePrivateFileUtf8(tmpFile.string(), json::stringify(eparams), werr))
                return errOut("IO_ERROR", "no se pudo escribir params temporales: " + werr);
        }
        auto cleanupTmp = [&]() { std::error_code ec; fs::remove(tmpFile, ec); };
        std::string allowJoin;
        for (const auto& perm : effective) { if (!allowJoin.empty()) allowJoin += ","; allowJoin += perm; }

        auto state = std::make_shared<ExtensionCallState>();
        state->token = daw::ipc::generateSecureToken(32);
        std::string shortPipe = "dawai-ext-" + std::to_string(GetCurrentProcessId()) + "-" +
                                daw::ipc::generateSecureToken(6);
        daw::ipc::NamedPipeServer bridgeServer(daw::ipc::kMaxFrameBytes, 4);
        std::string berr;
        if (!bridgeServer.start(shortPipe, [state](std::shared_ptr<daw::ipc::IConnection> c) {
                extensionConnectionHandler(std::move(c), state);
            }, berr)) {
            cleanupTmp();
            return errOut("IO_ERROR", "no se pudo abrir el puente local de extension: " + berr);
        }
        const std::string fullPipe = daw::ipc::NamedPipeServer::normalizePipeName(shortPipe);
        std::vector<std::string> args = {findPythonExe(), runner,
                                         "--entry", info.entryPath,
                                         "--action", action,
                                         "--params", tmpFile.string(),
                                         "--exe", dawExe,
                                         "--allow", allowJoin,
                                         "--actor", "extension:" + eid,
                                         "--bridge-pipe", fullPipe,
                                         "--bridge-token", state->token};
        HANDLE hProcess = nullptr, hRead = nullptr;
        std::string spawnErr;
        if (!spawnProcessForExtension(args, hProcess, hRead, spawnErr)) {
            bridgeServer.stop();
            cleanupTmp();
            return errOut("UNSUPPORTED", spawnErr + " (python disponible?)");
        }

        auto runOnePending = [&](ExtensionCallState::Pending& req) {
            Value resp = Value::object();
            resp.set("id", req.id);
            resp.set("command", Value::str(req.command));
            ExecResult rr;
            if (req.command == "system.batch") {
                rr.error = validationError("INVALID_OPERATION", "system.batch no permitido desde extension");
            } else {
                CallContext bctx;
                bctx.permissions = effective;
                bctx.actor = "extension:" + eid;
                bctx.confirm = false; // sensitive confirmations cannot be self-asserted
                bctx.simulate = false;
                rr = executeNested(req.command, req.params, bctx);
            }
            resp.set("ok", Value::boolean(rr.ok));
            resp.set("stateVersion", Value::integer(stateVersion_));
            if (rr.ok) resp.set("result", rr.result);
            else {
                Value ev = Value::object();
                ev.set("code", Value::str(rr.error.code));
                ev.set("message", Value::str(rr.error.message));
                if (!rr.error.field.empty()) ev.set("field", Value::str(rr.error.field));
                resp.set("error", std::move(ev));
            }
            resolveExtensionSlot(req.slot, json::stringify(resp));
        };

        std::string output;
        bool timedOut = false;
        bool exited = false;
        DWORD exitCode = 0;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(30000);
        char pipeBuf[4096];
        while (true) {
            // Process bridge calls strictly on the Dispatcher thread (no concurrent Dispatcher access).
            for (;;) {
                ExtensionCallState::Pending req;
                {
                    std::lock_guard<std::mutex> lk(state->mutex);
                    if (state->pending.empty()) break;
                    req = std::move(state->pending.front());
                    state->pending.pop_front();
                }
                runOnePending(req);
            }
            // Non-blocking read of child stdout/stderr.
            for (;;) {
                DWORD avail = 0;
                if (!PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr)) break;
                if (avail == 0) break;
                DWORD got = 0;
                if (!ReadFile(hRead, pipeBuf, static_cast<DWORD>(std::min<DWORD>(avail, sizeof(pipeBuf))), &got, nullptr) || got == 0) break;
                if (output.size() < 4u * 1024u * 1024u) output.append(pipeBuf, got);
            }
            if (!exited) {
                DWORD wr = WaitForSingleObject(hProcess, 0);
                if (wr == WAIT_OBJECT_0) {
                    exited = true;
                    GetExitCodeProcess(hProcess, &exitCode);
                    // Drain final output.
                    for (;;) {
                        DWORD avail = 0;
                        if (!PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) break;
                        DWORD got = 0;
                        if (!ReadFile(hRead, pipeBuf, static_cast<DWORD>(std::min<DWORD>(avail, sizeof(pipeBuf))), &got, nullptr) || got == 0) break;
                        if (output.size() < 4u * 1024u * 1024u) output.append(pipeBuf, got);
                    }
                    break;
                }
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                timedOut = true;
                TerminateProcess(hProcess, 124);
                WaitForSingleObject(hProcess, 5000);
                break;
            }
            Sleep(2);
        }
        // Resolve any request that raced with child exit so bridge connection threads unblock.
        for (;;) {
            ExtensionCallState::Pending req;
            {
                std::lock_guard<std::mutex> lk(state->mutex);
                if (state->pending.empty()) {
                    state->stopping = true;
                    break;
                }
                req = std::move(state->pending.front());
                state->pending.pop_front();
            }
            Value resp = Value::object();
            resp.set("id", req.id);
            resp.set("ok", Value::boolean(false));
            Value ev = Value::object();
            ev.set("code", Value::str("CANCELLED"));
            ev.set("message", Value::str("extension finalizada"));
            resp.set("error", std::move(ev));
            resolveExtensionSlot(req.slot, json::stringify(resp));
        }
        bridgeServer.stop();
        CloseHandle(hRead);
        CloseHandle(hProcess);
        cleanupTmp();
        if (timedOut) return errOut("IO_ERROR", "extension timeout (30 s): " + eid + "/" + action);
        const std::string marker = "RESULT_JSON: ";
        size_t pos = output.rfind(marker);
        if (pos == std::string::npos)
            return errOut("IO_ERROR", "la extension no devolvio resultado (exit=" + std::to_string(exitCode) + "): " + output.substr(0, 300));
        std::string jsonText = output.substr(pos + marker.size());
        size_t nl = jsonText.find('\n');
        if (nl != std::string::npos) jsonText = jsonText.substr(0, nl);
        auto parsed = json::parse(jsonText);
        if (!parsed.value) return errOut("IO_ERROR", "resultado de extension ilegible");
        const Value* okv = parsed.value->find("ok");
        if (okv && okv->isBool() && !okv->asBool()) {
            std::string msg;
            if (const Value* ev = parsed.value->find("error"); ev && ev->isString()) msg = ev->asString();
            return errOut("IO_ERROR", "extension: " + msg);
        }
        if (const Value* rv = parsed.value->find("result")) return okOut(*rv);
        return okOut(Value::object());
    }
    return errOut("UNSUPPORTED", "comando extensions no disponible: " + name);
}

Dispatcher::Outcome Dispatcher::handleLearning(const std::string& name, const json::Value& params, const CallContext& ctx) {
    Project& p = project_;
    Error err;
    const CommandSpec* spec = findSpec(name);
    if (!spec) return errOut("UNSUPPORTED", "comando no disponible: " + name);
    auto needTrack = [&](int64_t tid, Track*& out) -> std::optional<Outcome> {
        out = p.findTrack(tid);
        if (!out) return errOut("NOT_FOUND", "pista no encontrada", "trackId");
        return std::nullopt;
    };
    (void)err;
    // ---- Fase 5 G1: Learning System + Tutor IA
    {
        struct LessonStepDef { const char* id; const char* instruction; const char* hint; };
        struct LessonDef { const char* id; const char* title; const char* level; std::vector<LessonStepDef> steps; };
        static const std::vector<LessonDef> kLessons = {
            {"first_production", "Tu primera produccion", "Principiante", {
                {"create_track", "Crea una pista MIDI (boton + Pista MIDI o comando track.create).", "Usa el boton '+ Pista MIDI' de la barra superior."},
                {"create_clip", "Crea un clip MIDI dentro de la pista (en Arrangement o Piano Roll).", "Selecciona la pista y crea un clip; en el Piano Roll las notas viven dentro de un clip."},
                {"add_notes", "Anade al menos 4 notas en el clip (clic en el Piano Roll).", "Cada clic en la rejilla del Piano Roll crea una nota."},
                {"play", "Reproduce tu proyecto (boton Reproducir).", "El boton Reproducir inicia el transporte: debes oir tus notas."},
                {"save_project", "Guarda el proyecto (Guardar).", "Un .daw.json guarda pistas, notas, efectos y automatizaciones."},
                {"export_project", "Exporta un WAV (Render WAV).", "El render mezcla tu proyecto a un archivo de audio real."},
            }},
            {"mixer_basics", "Mezcla basica: nivel, panorama y un efecto", "Principiante", {
                {"set_gain", "Ajusta el volumen de una pista en el Mixer (o mixer.set_gain_db).", "Arrastra el fader de un canal en la pestana Mixer."},
                {"set_pan", "Ajusta el panorama de una pista.", "Arrastra el control de pan del canal a izquierda o derecha."},
                {"add_effect", "Anade un efecto a una pista (Browser > Insertar efecto, o effects.add).", "EQ y compresor internos ya estan disponibles."},
                {"render_mix", "Renderiza la mezcla para escucharla fuera.", "Usa Render WAV y escucha el resultado."},
            }},
            {"automation_intro", "Automatizacion de volumen", "Principiante", {
                {"create_lane", "Crea una lane de automatizacion de ganancia (Automation > Nueva lane).", "La pestana Automation crea lanes gainDb/pan/fxParam."},
                {"add_points", "Anade al menos 2 puntos a la lane (clic en el editor).", "Cada clic crea un punto valor/tiempo."},
                {"move_point", "Mueve un punto arrastrandolo (o automation.update_point).", "Arrastra un punto del editor."},
            }},
            {"piano_roll_basics", "Piano Roll: acordes, cuantizar y velocidad", "Principiante", {
                {"create_clip", "Crea un clip MIDI en una pista (doble clic en la Playlist o boton + Pista MIDI).", "El Piano Roll edita las notas de un clip concreto."},
                {"add_chord", "Crea un acorde: al menos 3 notas que empiecen en el mismo tick (herramienta Dibujar).", "Coloca 3 notas en vertical sobre la misma linea de tiempo."},
                {"quantize_notes", "Pulsa Cuantizar en el Piano Roll para alinear los inicios a la rejilla.", "El boton Cuantizar usa el Snap vigente (1/32 a 1/4)."},
                {"set_velocity", "Cambia la velocidad de alguna nota desde el carril inferior VELOCIDAD.", "Arrastra la barra de una nota en el carril inferior."},
                {"play", "Reproduce el proyecto para escuchar el acorde.", "Boton Reproducir de la barra superior."},
            }},
            {"effects_and_master", "Efectos, envios y ganancia master", "Intermedio", {
                {"add_effect", "Anade un efecto a una pista (efectos internos desde el Mixer o effects.add).", "Inserta un EQ o compresor y escucha la diferencia."},
                {"set_master", "Mueve el fader MASTER del Mixer (o mixer.set_master_gain).", "El fader blanco de la derecha es la ganancia master."},
                {"create_send_any", "Crea un bus y un envio: pista bus + envio desde un canal (fila de envios del Mixer).", "La fila de envios del canal ofrece crear el envio al primer bus."},
                {"render_mix", "Renderiza la mezcla para comprobar el resultado.", "Boton Render WAV de la barra superior."},
            }},
            {"automation_master", "Automatizacion de la ganancia master", "Intermedio", {
                {"create_master_lane", "Crea la lane Master en la pestana Automation (boton Lane master).", "La lane masterGainDb controla el fader master en el tiempo."},
                {"add_master_points", "Anade al menos 2 puntos a la curva master (clic en el editor).", "Por ejemplo -12 dB al inicio y 0 dB al final: un fade-in general."},
                {"play", "Reproduce y escucha como sube el volumen general.", "El motor evalua la curva en cada bloque de audio."},
            }},
        };
        auto findLesson = [&](const std::string& id) -> const LessonDef* {
            for (const auto& l : kLessons) if (id == l.id) return &l;
            return nullptr;
        };
        auto progressListHas = [&](const char* key, const std::string& id) {
            const Value* arr = learnProgress_.find(key);
            if (!arr || !arr->isArray()) return false;
            for (const auto& v : arr->asArray()) if (v.isString() && v.asString() == id) return true;
            return false;
        };
        auto progressAddUnique = [&](const char* key, const std::string& id) {
            if (progressListHas(key, id)) return;
            Value* arr = learnProgress_.findMut(key);
            if (!arr) { learnProgress_.set(key, Value::array()); arr = learnProgress_.findMut(key); }
            arr->push(Value::str(id));
        };
        auto progressRemove = [&](const char* key, const std::string& id) {
            Value* arr = learnProgress_.findMut(key);
            if (!arr || !arr->isArray()) return;
            auto& a = arr->asArrayMut();
            a.erase(std::remove_if(a.begin(), a.end(), [&](const Value& v) { return v.isString() && v.asString() == id; }), a.end());
        };
        auto logHas = [&](const std::string& command, bool okOnly) {
            auto entries = logSince(0, 8192);
            for (const auto& e : entries)
                if (e.command == command && (!okOnly || e.ok)) return true;
            return false;
        };
        auto evalStep = [&](const std::string& stepId) -> bool {
            if (stepId == "create_track") {
                for (const auto& t : p.tracks) if (t.kind == TrackKind::Midi) return true;
                return false;
            }
            if (stepId == "create_clip") {
                for (const auto& t : p.tracks) if (!t.midiClips.empty()) return true;
                return false;
            }
            if (stepId == "add_notes") {
                int64_t n = 0;
                for (const auto& t : p.tracks) for (const auto& c : t.midiClips) n += static_cast<int64_t>(c.notes.size());
                return n >= 4;
            }
            if (stepId == "play") return logHas("transport.play", false);
            if (stepId == "save_project") return !p.filePath.empty();
            if (stepId == "export_project") return hasLastRender_ || logHas("render.offline", true) || logHas("render.mp3", true);
            if (stepId == "set_gain") return logHas("mixer.set_gain_db", true);
            if (stepId == "set_pan") return logHas("mixer.set_pan", true);
            if (stepId == "add_effect") {
                for (const auto& t : p.tracks) if (!t.effects.empty()) return true;
                return false;
            }
            if (stepId == "render_mix") return hasLastRender_ || logHas("render.offline", true);
            if (stepId == "create_lane") return !p.automationLanes.empty();
            if (stepId == "add_points") {
                int64_t n = 0;
                for (const auto& l : p.automationLanes) n += static_cast<int64_t>(l.points.size());
                return n >= 2;
            }
            if (stepId == "move_point") return logHas("automation.update_point", true);
            if (stepId == "add_chord") {
                for (const auto& t : p.tracks)
                    for (const auto& c : t.midiClips) {
                        std::map<int64_t, int> byStart;
                        for (const auto& n : c.notes)
                            if (++byStart[n.startTick] >= 3) return true;
                    }
                return false;
            }
            if (stepId == "quantize_notes") return logHas("midi.quantize", true);
            if (stepId == "set_velocity") {
                for (const auto& t : p.tracks)
                    for (const auto& c : t.midiClips)
                        for (const auto& n : c.notes)
                            if (n.velocity != 100) return true;
                return false;
            }
            if (stepId == "set_master") return p.masterGainDb != 0.0;
            if (stepId == "create_send_any") {
                for (const auto& t : p.tracks)
                    if (!t.sends.empty()) return true;
                return false;
            }
            if (stepId == "create_master_lane") {
                for (const auto& l : p.automationLanes)
                    if (l.target == "masterGainDb") return true;
                return false;
            }
            if (stepId == "add_master_points") {
                for (const auto& l : p.automationLanes)
                    if (l.target == "masterGainDb" && l.points.size() >= 2) return true;
                return false;
            }
            return false;
        };
        auto stepJson = [&](const LessonDef& lesson, size_t idx) {
            Value j = Value::object();
            if (idx >= lesson.steps.size()) return j;
            j.set("id", Value::str(lesson.steps[idx].id));
            j.set("instruction", Value::str(lesson.steps[idx].instruction));
            j.set("hint", Value::str(lesson.steps[idx].hint));
            j.set("index", Value::integer(static_cast<int64_t>(idx)));
            j.set("totalSteps", Value::integer(static_cast<int64_t>(lesson.steps.size())));
            return j;
        };
        auto learnStateJson = [&]() {
            loadLearnProgress();
            Value j = Value::object();
            j.set("active", Value::boolean(learnSession_.active));
            j.set("paused", Value::boolean(learnSession_.paused));
            Value comp = Value::array();
            if (const Value* a = learnProgress_.find("completed"); a && a->isArray()) comp = *a;
            j.set("completedLessons", std::move(comp));
            Value skip = Value::array();
            if (const Value* a = learnProgress_.find("skipped"); a && a->isArray()) skip = *a;
            j.set("skippedLessons", std::move(skip));
            if (learnSession_.active) {
                const LessonDef* lesson = findLesson(learnSession_.lessonId);
                if (lesson) {
                    j.set("lessonId", Value::str(lesson->id));
                    j.set("title", Value::str(lesson->title));
                    j.set("step", stepJson(*lesson, learnSession_.stepIndex));
                }
            }
            return j;
        };

        if (name == "learn.list") {
            loadLearnProgress();
            Value arr = Value::array();
            for (const auto& l : kLessons) {
                Value j = Value::object();
                j.set("id", Value::str(l.id));
                j.set("title", Value::str(l.title));
                j.set("level", Value::str(l.level));
                j.set("stepCount", Value::integer(static_cast<int64_t>(l.steps.size())));
                j.set("completed", Value::boolean(progressListHas("completed", l.id)));
                j.set("skipped", Value::boolean(progressListHas("skipped", l.id)));
                Value steps = Value::array();
                for (const auto& s : l.steps) {
                    Value sj = Value::object();
                    sj.set("id", Value::str(s.id));
                    sj.set("instruction", Value::str(s.instruction));
                    steps.push(std::move(sj));
                }
                j.set("steps", std::move(steps));
                arr.push(std::move(j));
            }
            return okOut(arr);
        }
        if (name == "learn.start") {
            std::string lid;
            if (auto e = reqStr(params, "lessonId", lid)) return errOut(*e);
            const LessonDef* lesson = findLesson(lid);
            if (!lesson) return errOut("NOT_FOUND", "leccion no encontrada", "lessonId");
            loadLearnProgress();
            size_t startIdx = 0;
            if (const Value* sess = learnProgress_.find("sessions")) {
                if (const Value* sv = sess->find(lid); sv && sv->type() == Value::Type::Int) {
                    int64_t v = sv->asInt();
                    if (v >= 0 && static_cast<size_t>(v) < lesson->steps.size()) startIdx = static_cast<size_t>(v);
                }
            }
            learnSession_ = LearnSession{true, false, lid, startIdx};
            return okOut(learnStateJson());
        }
        if (name == "learn.state") {
            return okOut(learnStateJson());
        }
        if (name == "learn.check") {
            loadLearnProgress();
            if (!learnSession_.active) return errOut("INVALID_OPERATION", "no hay leccion activa (learn.start primero)");
            const LessonDef* lesson = findLesson(learnSession_.lessonId);
            if (!lesson) return errOut("INVALID_OPERATION", "leccion activa desconocida");
            Value j = Value::object();
            j.set("paused", Value::boolean(learnSession_.paused));
            if (learnSession_.paused) {
                j.set("stepComplete", Value::boolean(false));
                j.set("step", stepJson(*lesson, learnSession_.stepIndex));
                return okOut(std::move(j));
            }
            bool done = evalStep(lesson->steps[learnSession_.stepIndex].id);
            j.set("stepComplete", Value::boolean(done));
            if (!done) {
                j.set("step", stepJson(*lesson, learnSession_.stepIndex));
                return okOut(std::move(j));
            }
            learnSession_.stepIndex++;
            if (learnSession_.stepIndex >= lesson->steps.size()) {
                progressAddUnique("completed", lesson->id);
                progressRemove("skipped", lesson->id);
                if (Value* sess = learnProgress_.findMut("sessions")) sess->asObjectMut().erase(
                    std::remove_if(sess->asObjectMut().begin(), sess->asObjectMut().end(),
                                   [&](const std::pair<std::string, Value>& kv) { return kv.first == lesson->id; }),
                    sess->asObjectMut().end());
                learnSession_.active = false;
                if (!ctx.simulate) saveLearnProgress();
                j.set("lessonComplete", Value::boolean(true));
                j.set("lessonId", Value::str(lesson->id));
                return okOut(std::move(j));
            }
            if (Value* sess = learnProgress_.findMut("sessions"))
                sess->set(lesson->id, Value::integer(static_cast<int64_t>(learnSession_.stepIndex)));
            if (!ctx.simulate) saveLearnProgress();
            j.set("lessonComplete", Value::boolean(false));
            j.set("step", stepJson(*lesson, learnSession_.stepIndex));
            return okOut(std::move(j));
        }
        if (name == "learn.skip") {
            loadLearnProgress();
            if (!learnSession_.active) return errOut("INVALID_OPERATION", "no hay leccion activa");
            progressAddUnique("skipped", learnSession_.lessonId);
            learnSession_.active = false;
            if (!ctx.simulate) saveLearnProgress();
            return okOut(learnStateJson());
        }
        if (name == "learn.pause") {
            bool paused = false;
            if (auto e = optBool(params, "paused", paused)) return errOut(*e);
            if (!params.has("paused")) return errOut("VALIDATION_MISSING_FIELD", "falta paused", "paused");
            learnSession_.paused = paused;
            return okOut(learnStateJson());
        }
        if (name == "learn.reset") {
            loadLearnProgress();
            std::string lid;
            if (auto e = reqStr(params, "lessonId", lid)) return errOut(*e);
            if (!findLesson(lid)) return errOut("NOT_FOUND", "leccion no encontrada", "lessonId");
            progressRemove("completed", lid);
            progressRemove("skipped", lid);
            if (Value* sess = learnProgress_.findMut("sessions")) sess->asObjectMut().erase(
                std::remove_if(sess->asObjectMut().begin(), sess->asObjectMut().end(),
                               [&](const std::pair<std::string, Value>& kv) { return kv.first == lid; }),
                sess->asObjectMut().end());
            if (learnSession_.lessonId == lid) learnSession_ = LearnSession{};
            if (!ctx.simulate) saveLearnProgress();
            return okOut(learnStateJson());
        }
        if (name == "tutor.ask") {
            std::string q;
            if (auto e = reqStr(params, "question", q)) return errOut(*e);
            std::string moduleName;
            optStr(params, "module", moduleName);
            std::string lq = q;
            for (char& c : lq) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            auto contains = [&](const char* needle) { return lq.find(needle) != std::string::npos; };
            const Track* firstMidi = nullptr;
            const Track* hottest = nullptr;
            int64_t noteCount = 0;
            for (const auto& t : p.tracks) {
                if (!firstMidi && t.kind == TrackKind::Midi) firstMidi = &t;
                if (!hottest || t.gainDb > hottest->gainDb) hottest = &t;
                for (const auto& c : t.midiClips) noteCount += static_cast<int64_t>(c.notes.size());
            }
            Value context = Value::object();
            context.set("trackCount", Value::integer(static_cast<int64_t>(p.tracks.size())));
            context.set("noteCount", Value::integer(noteCount));
            context.set("tempoBpm", Value::number(p.tempoBpm));
            context.set("hasRender", Value::boolean(hasLastRender_));
            context.set("module", Value::str(moduleName.empty() ? std::string("general") : moduleName));
            context.set("masterGainDb", Value::number(p.masterGainDb));
            {
                int64_t audioClips = 0, fxCount = 0, sendCount = 0;
                for (const auto& t : p.tracks) {
                    audioClips += static_cast<int64_t>(t.audioClips.size());
                    fxCount += static_cast<int64_t>(t.effects.size());
                    sendCount += static_cast<int64_t>(t.sends.size());
                }
                context.set("audioClipCount", Value::integer(audioClips));
                context.set("effectCount", Value::integer(fxCount));
                context.set("sendCount", Value::integer(sendCount));
                context.set("automationLaneCount", Value::integer(static_cast<int64_t>(p.automationLanes.size())));
            }
            if (hottest) context.set("hottestTrack", Value::str(hottest->name));
            if (hasLastRender_) {
                if (const Value* pk = lastRenderStats_.find("peak")) context.set("lastPeak", *pk);
                if (const Value* tp = lastRenderStats_.find("truePeakDbTp")) context.set("lastTruePeakDbTp", *tp);
            }
            Value proposals = Value::array();
            auto addProposal = [&](const std::string& label, const std::string& command, Value prm) {
                Value pj = Value::object();
                pj.set("label", Value::str(label));
                pj.set("command", Value::str(command));
                pj.set("params", std::move(prm));
                proposals.push(std::move(pj));
            };
            std::string answer;
            std::string mode = "explicar";
            if (contains("saturad") || contains("clipping") || contains("distorsion") || contains("pico")) {
                mode = "recomendar";
                double pk = 0;
                if (const Value* pv = lastRenderStats_.find("peak"); pv && pv->isNumber()) pk = pv->asDouble();
                answer = "Tu ultimo render tiene un pico de " + std::to_string(pk) +
                         ". Por encima de ~0 dBFS el audio recorta (clipping). Baja la ganancia del canal mas caliente";
                if (hottest) {
                    answer += " (" + hottest->name + ", ahora a " + std::to_string(hottest->gainDb) + " dB)";
                    Value prm = Value::object();
                    prm.set("trackId", Value::integer(hottest->id));
                    prm.set("gainDb", Value::number(hottest->gainDb - 3.0));
                    addProposal("Bajar " + hottest->name + " 3 dB", "mixer.set_gain_db", std::move(prm));
                }
                answer += " y vuelve a renderizar para comprobar el pico. Si hay un compresor, revisa su reduccion de ganancia.";
            } else if (contains("bajo")) {
                answer = "Un bajo efectivo suele vivir entre 40 y 100 Hz: crea una pista MIDI, usa el sintetizador interno con preset 'saw' "
                         "o un instrumento VST3 de graves, y dibuja notas largas en la raiz de cada acorde. Despues aplica un EQ con realce suave en 80 Hz si falta cuerpo.";
                mode = "recomendar";
                if (!firstMidi) {
                    Value prm = Value::object();
                    prm.set("kind", Value::str("midi"));
                    prm.set("name", Value::str("Bajo"));
                    addProposal("Crear pista MIDI para el bajo", "track.create", std::move(prm));
                } else {
                    Value prm = Value::object();
                    prm.set("trackId", Value::integer(firstMidi->id));
                    prm.set("preset", Value::str("saw"));
                    addProposal("Poner el sintetizador interno en 'saw' en " + firstMidi->name, "instrument.set_synth", std::move(prm));
                }
            } else if (contains("melodia") || contains("acorde") || contains("armonia")) {
                answer = "Empieza con un motivo corto de 3-4 notas dentro de una escala (por ejemplo La menor: La, Do, Mi), repitelo con variacion ritmica y deja espacios: el silencio tambien es melodia.";
                mode = "recomendar";
                if (firstMidi && !firstMidi->midiClips.empty()) {
                    Value prm = Value::object();
                    prm.set("trackId", Value::integer(firstMidi->id));
                    prm.set("clipId", Value::integer(firstMidi->midiClips[0].id));
                    prm.set("pitch", Value::integer(69));
                    prm.set("startTick", Value::integer(0));
                    prm.set("lengthTicks", Value::integer(480));
                    prm.set("velocity", Value::integer(100));
                    addProposal("Anadir una nota guia (La4) al primer clip", "midi.add_note", std::move(prm));
                }
            } else if (contains("plugin") || contains("vst") || contains("instrumento")) {
                answer = "Los plugins se descubren en el Browser (plugin.scan): cada clase muestra latencia, parametros y si tiene editor. "
                         "Inserta un instrumento con instrument.set_vst3/set_clap o un efecto con effects.add_plugin; sus parametros "
                         "se fijan con instrument.set_param/effects.update y se automatizan con lanes fxParam. Si un plugin no expone "
                         "parametros, solo su editor grafico (cuando existe) permite controlarlo.";
                mode = "recomendar";
                if (firstMidi) {
                    Value prm = Value::object();
                    prm.set("trackId", Value::integer(firstMidi->id));
                    prm.set("preset", Value::str("sine"));
                    addProposal("Asignar el sintetizador interno a " + firstMidi->name, "instrument.set_synth", std::move(prm));
                }
            } else if (contains("transicion") || contains("fade") || contains("automatiz")) {
                answer = "Una transicion suave se construye con automatizacion: una lane de ganancia que baja el canal saliente y sube el entrante "
                         "a lo largo de 1-4 compases. Crea la lane con automation.create y anade puntos con automation.add_point; la curva 'smooth' suaviza los cambios.";
                mode = "recomendar";
                if (!p.tracks.empty()) {
                    Value prm = Value::object();
                    prm.set("trackId", Value::integer(p.tracks[0].id));
                    prm.set("target", Value::str("gainDb"));
                    addProposal("Crear lane de ganancia en " + p.tracks[0].name, "automation.create", std::move(prm));
                }
            } else if (contains("export") || contains("mp3") || contains("render")) {
                answer = "Exporta con render.offline (WAV 16/24/float), render.mp3 (Media Foundation, 64-320 kbps) o render.stems (un WAV por pista). "
                         "Los jobs (jobs.start) renderizan en segundo plano con progreso y cancelacion. El analisis posterior (analysis.wav) mide LUFS BS.1770 y true peak reales.";
                mode = "recomendar";
                Value prm = Value::object();
                prm.set("outputPath", Value::str("mezcla.mp3"));
                prm.set("bitrateKbps", Value::integer(192));
                addProposal("Exportar mezcla.mp3 a 192 kbps", "render.mp3", std::move(prm));
            } else if (contains("que hace") || contains("control") || contains("para que sirve")) {
                answer = "Cada control de la interfaz ejecuta exactamente una operacion del dispatcher (la misma que usan MCP, la API y los scripts): "
                         "busca su nombre en el registro de herramientas (system.capabilities las enumera todas con esquema y permisos). "
                         "Si un control no tubiera operacion equivalente seria un fallo de paridad: reportalo.";
            } else {
                answer = "Puedo ayudarte con el proyecto actual: " + std::to_string(p.tracks.size()) + " pistas, " +
                         std::to_string(noteCount) + " notas, tempo " + std::to_string(p.tempoBpm) + " BPM. " +
                         "Preguntame por como crear un bajo, una melodia, usar un plugin, automatizar una transicion, "
                         "por que una mezcla satura o como exportar. Si solo quieres explorar, la leccion 'first_production' te guia paso a paso.";
            }
            // Deteccion de problemas reales del proyecto (sin modificar nada)
            std::vector<std::string> problems;
            {
                double pk = 0;
                if (const Value* pv = lastRenderStats_.find("peak"); pv && pv->isNumber()) pk = pv->asDouble();
                if (pk >= 0.99)
                    problems.push_back("El ultimo render recorta (pico " + std::to_string(pk) + "): baja canales o el master.");
                std::string hot;
                for (const auto& t : p.tracks)
                    if (t.gainDb > 6.0) { if (!hot.empty()) hot += ", "; hot += t.name; }
                if (!hot.empty()) problems.push_back("Canales muy calientes (>"+ std::string("6 dB") + "): " + hot + ".");
                bool anyMidiClips = false, anyMidiAudible = false;
                for (const auto& t : p.tracks)
                    if (t.kind == TrackKind::Midi && !t.midiClips.empty()) {
                        anyMidiClips = true;
                        if (!t.mute) anyMidiAudible = true;
                    }
                if (anyMidiClips && !anyMidiAudible)
                    problems.push_back("Todas las pistas MIDI con clips estan en mute: no sonara nada.");
                if (p.tracks.empty())
                    problems.push_back("El proyecto esta vacio: crea una pista para empezar.");
                if (p.masterGainDb <= -30.0)
                    problems.push_back("La ganancia master esta muy baja (" + std::to_string(p.masterGainDb) + " dB).");
            }
            if (!problems.empty()) {
                answer += "\nProblemas detectados:";
                for (const auto& pr2 : problems) answer += "\n- " + pr2;
            }
            Value problemsJson = Value::array();
            for (const auto& pr2 : problems) problemsJson.push(Value::str(pr2));
            Value j = Value::object();
            j.set("problems", std::move(problemsJson));
            j.set("mode", Value::str(mode));
            j.set("answer", Value::str(answer));
            j.set("context", std::move(context));
            j.set("proposals", std::move(proposals));
            return okOut(std::move(j));
        }
        if (name == "tutor.apply") {
            std::string command;
            if (auto e = reqStr(params, "command", command)) return errOut(*e);
            if (!findSpec(command)) return errOut("VALIDATION_OUT_OF_RANGE", "comando no registrado: " + command, "command");
            Value prm = Value::object();
            if (const Value* pv = params.find("params"); pv && pv->isObject()) prm = *pv;
            CallContext inner = ctx;
            inner.actor = "tutor";
            ExecResult r = executeNested(command, prm, inner);
            if (!r.ok) return errOut(r.error);
            Value j = Value::object();
            j.set("applied", Value::str(command));
            j.set("result", r.result);
            return okOut(std::move(j));
        }
    }
    return errOut("UNSUPPORTED", "comando learn/tutor no disponible: " + name);
}

Dispatcher::Outcome Dispatcher::dispatchCommand(const std::string& name, const json::Value& params, const CallContext& ctx) {
    const CommandSpec* spec = findSpec(name);
    if (!spec) return errOut("UNSUPPORTED", "comando no disponible: " + name);
    if (auto e = checkUnknown(params, *spec)) return errOut(*e);
    if (name.rfind("routing.", 0) == 0) return handleRouting(name, params, ctx);
    if (name.rfind("fxgrid.", 0) == 0) return handleFxGrid(name, params, ctx);
    if (name.rfind("library.", 0) == 0) return handleLibrary(name, params, ctx);
    if (name.rfind("extensions.", 0) == 0) return handleExtensions(name, params, ctx);
    if (name.rfind("learn.", 0) == 0 || name.rfind("tutor.", 0) == 0) return handleLearning(name, params, ctx);
    return handle(name, params, ctx);
}

// Fase 2B.5: system.batch en su propio frame (Debug). Evita anidar dos
// frames gigantes de handle() (que desbordaban la pila en Debug al
// ejecutar subcomandos) manteniendo identica semantica transaccional.
Dispatcher::Outcome Dispatcher::handleBatch(const json::Value& params, const CallContext& ctx) {
    Error err;
        const Value* cmds = params.find("commands");
        if (!cmds || !cmds->isArray())
            return errOut("VALIDATION_MISSING_FIELD", "falta commands (array)", "commands");
        Value results = Value::array();
        for (size_t i = 0; i < cmds->asArray().size(); ++i) {
            const auto& it = cmds->asArray()[i];
            if (!it.isObject()) return errOut("VALIDATION_INVALID_TYPE", "cada comando del lote debe ser objeto");
            const Value* c = it.find("command");
            if (!c || !c->isString())
                return errOut("VALIDATION_MISSING_FIELD", "falta command en el lote", "command");
            Value subParams = Value::object();
            if (const Value* pr = it.find("params")) subParams = *pr;
            ExecResult sub = executeNested(c->asString(), subParams, ctx);
            if (!sub.ok) {
                Outcome o;
                o.ok = false;
                o.error = sub.error;
                o.failedIndex = static_cast<int>(i);
                return o;
            }
            Value entry = Value::object();
            entry.set("command", Value::str(c->asString()));
            entry.set("result", sub.result);
            results.push(std::move(entry));
        }
        Value r = Value::object();
        r.set("results", std::move(results));
        r.set("count", Value::integer(static_cast<int64_t>(cmds->asArray().size())));
        return okOut(std::move(r));
}

Dispatcher::Outcome Dispatcher::handleRouting(const std::string& name, const json::Value& params, const CallContext& ctx) {
    // Extraido de handle(): en Debug un unico frame monolitico con cientos de
    // locales desbordaba la pila al anidar system.batch -> handle. Mantener
    // los locales de routing en su propio frame elimina el stack overflow.
    Project& p = project_;
    Error err;
        // Los comandos de lectura no normalizan ni mutan el proyecto: la
        // normalizacion se mantiene en Dispatcher/track/load/undo.
        auto issueToJson = [](const RoutingValidationIssue& i) {
            Value j = Value::object();
            j.set("code", Value::str(i.code));
            j.set("message", Value::str(i.message));
            if (!i.nodeId.empty()) j.set("nodeId", Value::str(i.nodeId));
            if (!i.connectionId.empty()) j.set("connectionId", Value::str(i.connectionId));
            if (!i.field.empty()) j.set("field", Value::str(i.field));
            if (i.details.isObject() && !i.details.asObject().empty()) j.set("details", i.details);
            return j;
        };
        auto failRouting = [&](const RoutingValidationResult& vr, const std::string& src, const std::string& dst,
                               const std::string& connId) -> Outcome {
            if (vr.errors.empty()) return errOut("ROUTING_INVALID", "routing invalido");
            const RoutingValidationIssue& issue = vr.errors.front();
            Error e = validationError(issue.code, issue.message, issue.field);
            Value det = issue.details.isObject() ? issue.details : Value::object();
            if (!det.isObject()) det = Value::object();
            if (!src.empty()) det.set("sourceNodeId", Value::str(src));
            if (!dst.empty()) det.set("targetNodeId", Value::str(dst));
            if (!connId.empty()) det.set("connectionId", Value::str(connId));
            if (!issue.connectionId.empty()) det.set("edgeId", Value::str(issue.connectionId));
            det.set("projectChanged", Value::boolean(false));
            e.details = std::move(det);
            return errOut(std::move(e));
        };
        auto nodeTypeName = [](const RoutingNode& rn, const Track* t) -> std::string {
            if (rn.kind == RoutingNodeKind::Master) return "master";
            if (rn.kind == RoutingNodeKind::Return) return "return";
            if (rn.kind == RoutingNodeKind::Bus) return "bus";
            if (t && t->kind == TrackKind::Audio) return "audio_track";
            if (t && t->kind == TrackKind::Midi) return "midi_track";
            return "track";
        };
        auto nodeApiJson = [&](const RoutingNode& rn, bool includeMetadata) {
            Value j = Value::object();
            const Track* t = rn.kind == RoutingNodeKind::Master ? nullptr : p.findTrack(rn.trackId);
            j.set("id", Value::str(rn.id));
            j.set("type", Value::str(nodeTypeName(rn, t)));
            j.set("kind", Value::str(toString(rn.kind)));
            j.set("trackId", Value::integer(rn.trackId));
            j.set("name", Value::str(rn.kind == RoutingNodeKind::Master ? "Master" : (t ? t->name : rn.id)));
            if (t) {
                j.set("trackKind", Value::str(toString(t->kind)));
                j.set("color", Value::str(t->color));
                j.set("gainDb", Value::number(t->gainDb));
                j.set("pan", Value::number(t->pan));
                j.set("mute", Value::boolean(t->mute));
                j.set("solo", Value::boolean(t->solo));
                if (t->instrument) {
                    Value ins = Value::object();
                    ins.set("kind", Value::str(t->instrument->kind));
                    ins.set("preset", Value::str(t->instrument->preset));
                    j.set("instrument", std::move(ins));
                }
                j.set("chainLatencySamples", Value::integer(audio::trackLatencySamples(*t, p.sampleRate)));
                j.set("effectCount", Value::integer(static_cast<int64_t>(t->effects.size())));
                Value effArr = Value::array();
                Value compIds = Value::array();
                int shownFx = 0;
                for (const auto& ef : t->effects) {
                    if (ef.kind == "compressor") compIds.push(Value::integer(ef.id));
                    if (shownFx < 16) {
                        Value ej = Value::object();
                        ej.set("id", Value::integer(ef.id));
                        ej.set("kind", Value::str(ef.kind));
                        ej.set("enabled", Value::boolean(ef.enabled));
                        effArr.push(std::move(ej));
                        ++shownFx;
                    }
                }
                j.set("effects", std::move(effArr));
                j.set("compressorEffectIds", std::move(compIds));
            } else {
                j.set("gainDb", Value::number(0.0));
                j.set("chainLatencySamples", Value::integer(0));
            }
            Value ins = Value::array();
            if (rn.kind == RoutingNodeKind::Bus || rn.kind == RoutingNodeKind::Return) {
                Value inPort = Value::object();
                inPort.set("id", Value::str("in"));
                inPort.set("signalType", Value::str("audio_stereo"));
                inPort.set("channels", Value::integer(2));
                inPort.set("multiConnection", Value::boolean(true));
                ins.push(std::move(inPort));
            }
            if (rn.kind != RoutingNodeKind::Master) {
                Value sc = Value::object();
                sc.set("id", Value::str("sidechain"));
                sc.set("signalType", Value::str("audio_stereo"));
                sc.set("semantic", Value::str("sidechain"));
                ins.push(std::move(sc));
            }
            j.set("inputs", std::move(ins));
            Value outs = Value::array();
            Value outPort = Value::object();
            outPort.set("id", Value::str("out"));
            outPort.set("signalType", Value::str("audio_stereo"));
            outPort.set("channels", Value::integer(2));
            outs.push(std::move(outPort));
            j.set("outputs", std::move(outs));
            if (includeMetadata) j.set("metadata", rn.metadata);
            return j;
        };
        auto connApiJson = [&](const RoutingConnection& c) {
            Value j = Value::object();
            j.set("id", Value::str(c.id));
            j.set("source", Value::str(c.sourceNodeId));
            j.set("target", Value::str(c.targetNodeId));
            j.set("type", Value::str(toString(c.kind)));
            j.set("kind", Value::str(toString(c.kind)));
            j.set("gainDb", Value::number(c.gainDb));
            j.set("enabled", Value::boolean(c.enabled));
            j.set("sendMode", Value::str(toString(c.sendMode)));
            j.set("targetEffectId", Value::integer(c.targetEffectId));
            const RoutingNode* sn = findRoutingNode(p.routing, c.sourceNodeId);
            const RoutingNode* dn = findRoutingNode(p.routing, c.targetNodeId);
            if (sn) j.set("sourceTrackId", Value::integer(sn->trackId));
            if (dn) j.set("targetTrackId", Value::integer(dn->trackId));
            if (c.metadata.isObject() && !c.metadata.asObject().empty()) j.set("metadata", c.metadata);
            return j;
        };
        auto summaryJson = [&](bool includeMetadata, int nodeOffset, int nodeLimit, int connOffset, int connLimit,
                               const std::string& nodeFilter) {
            RoutingValidationResult vr = validateRoutingGraph(p);
            Value root = Value::object();
            root.set("schemaVersion", Value::integer(1));
            root.set("projectRevision", Value::integer(stateVersion_));
            root.set("stateVersion", Value::integer(stateVersion_));
            root.set("sampleRate", Value::integer(p.sampleRate));
            Value rj = Value::object();
            rj.set("schemaVersion", Value::integer(p.routing.schemaVersion));
            rj.set("graphId", Value::str(p.routing.graphId));
            rj.set("valid", Value::boolean(vr.valid));
            rj.set("nodeCount", Value::integer(static_cast<int64_t>(p.routing.nodes.size())));
            rj.set("connectionCount", Value::integer(static_cast<int64_t>(p.routing.connections.size())));
            Value nodes = Value::array();
            int64_t emittedNodes = 0, totalNodesMatch = 0;
            for (const auto& rn : p.routing.nodes) {
                if (!nodeFilter.empty() && rn.id != nodeFilter) continue;
                if (totalNodesMatch >= nodeOffset && emittedNodes < nodeLimit) {
                    nodes.push(nodeApiJson(rn, includeMetadata));
                    ++emittedNodes;
                }
                ++totalNodesMatch;
            }
            rj.set("nodes", std::move(nodes));
            Value conns = Value::array();
            int64_t emittedConns = 0;
            for (size_t ci = 0; ci < p.routing.connections.size(); ++ci) {
                if (ci < static_cast<size_t>(std::max(0, connOffset))) continue;
                if (emittedConns >= connLimit) break;
                conns.push(connApiJson(p.routing.connections[ci]));
                ++emittedConns;
            }
            rj.set("connections", std::move(conns));
            Value caps = Value::object();
            caps.set("busToBus", Value::boolean(true));
            caps.set("returns", Value::boolean(true));
            caps.set("preFaderSends", Value::boolean(true));
            caps.set("postFaderSends", Value::boolean(true));
            caps.set("sidechainCompressor", Value::boolean(true));
            Value scTargets = Value::array(); scTargets.push(Value::str("compressor"));
            caps.set("sidechainTargets", std::move(scTargets));
            caps.set("audioFeedback", Value::boolean(false));
            caps.set("hardwareInputs", Value::boolean(false));
            caps.set("hardwareOutputs", Value::boolean(false));
            caps.set("multichannelIo", Value::boolean(false));
            caps.set("notes", Value::str("hardware/multichannel I/O no disponible en 2B.5; master usa la salida del dispositivo/WAV"));
            rj.set("capabilities", std::move(caps));
            root.set("routing", std::move(rj));
            Value pg = Value::object();
            pg.set("nodeOffset", Value::integer(nodeOffset));
            pg.set("nodeLimit", Value::integer(nodeLimit));
            pg.set("nodeTotal", Value::integer(totalNodesMatch));
            const int64_t nextNode = nodeOffset + emittedNodes;
            pg.set("nextNodeOffset", Value::integer(nextNode < totalNodesMatch ? nextNode : -1));
            pg.set("connectionOffset", Value::integer(connOffset));
            pg.set("connectionLimit", Value::integer(connLimit));
            pg.set("connectionTotal", Value::integer(static_cast<int64_t>(p.routing.connections.size())));
            const int64_t nextConn = connOffset + emittedConns;
            pg.set("nextConnectionOffset", Value::integer(nextConn < static_cast<int64_t>(p.routing.connections.size()) ? nextConn : -1));
            root.set("pagination", std::move(pg));
            if (name == "routing.describe") {
                Value errs = Value::array();
                for (const auto& i : vr.errors) errs.push(issueToJson(i));
                root.set("valid", Value::boolean(vr.valid));
                root.set("errors", std::move(errs));
            }
            return root;
        };

        if (name == "routing.validate") {
            RoutingValidationResult vr = validateRoutingGraph(p);
            Value j = Value::object();
            j.set("schemaVersion", Value::integer(1));
            j.set("projectRevision", Value::integer(stateVersion_));
            j.set("valid", Value::boolean(vr.valid));
            Value errs = Value::array();
            for (const auto& i : vr.errors) errs.push(issueToJson(i));
            j.set("errorCount", Value::integer(static_cast<int64_t>(vr.errors.size())));
            j.set("errors", std::move(errs));
            Value warns = Value::array();
            for (const auto& i : vr.warnings) warns.push(issueToJson(i));
            j.set("warnings", std::move(warns));
            return okOut(std::move(j));
        }
        if (name == "routing.describe") {
            bool includeMetadata = true;
            if (auto e = optBool(params, "includeMetadata", includeMetadata)) return errOut(*e);
            std::string nodeId;
            if (auto e = optStr(params, "nodeId", nodeId)) return errOut(*e);
            int64_t no = 0, nl = 256, co = 0, cl = 512;
            if (auto e = optInt(params, "nodeOffset", no)) return errOut(*e);
            if (auto e = optInt(params, "nodeLimit", nl)) return errOut(*e);
            if (auto e = optInt(params, "connectionOffset", co)) return errOut(*e);
            if (auto e = optInt(params, "connectionLimit", cl)) return errOut(*e);
            if (!rangeCheckInt(no, 0, kMaxRoutingNodes, "nodeOffset", err)) return errOut(err);
            if (!rangeCheckInt(nl, 1, 500, "nodeLimit", err)) return errOut(err);
            if (!rangeCheckInt(co, 0, kMaxRoutingConnections, "connectionOffset", err)) return errOut(err);
            if (!rangeCheckInt(cl, 1, 1000, "connectionLimit", err)) return errOut(err);
            return okOut(summaryJson(includeMetadata, static_cast<int>(no), static_cast<int>(nl),
                                     static_cast<int>(co), static_cast<int>(cl), nodeId));
        }
        if (name == "routing.list_nodes") {
            int64_t off = 0, lim = 256;
            if (auto e = optInt(params, "offset", off)) return errOut(*e);
            if (auto e = optInt(params, "limit", lim)) return errOut(*e);
            std::string kind;
            if (auto e = optStr(params, "kind", kind)) return errOut(*e);
            if (!rangeCheckInt(off, 0, kMaxRoutingNodes, "offset", err)) return errOut(err);
            if (!rangeCheckInt(lim, 1, 500, "limit", err)) return errOut(err);
            Value arr = Value::array();
            int64_t total = 0, emitted = 0;
            for (const auto& rn : p.routing.nodes) {
                if (!kind.empty() && toString(rn.kind) != kind) continue;
                if (total >= off && emitted < lim) { arr.push(nodeApiJson(rn, true)); ++emitted; }
                ++total;
            }
            Value j = Value::object();
            j.set("schemaVersion", Value::integer(1));
            j.set("offset", Value::integer(off));
            j.set("limit", Value::integer(lim));
            j.set("total", Value::integer(total));
            j.set("nodes", std::move(arr));
            j.set("nextOffset", Value::integer(off + emitted < total ? off + emitted : -1));
            return okOut(std::move(j));
        }
        if (name == "routing.list_connections") {
            int64_t off = 0, lim = 512;
            if (auto e = optInt(params, "offset", off)) return errOut(*e);
            if (auto e = optInt(params, "limit", lim)) return errOut(*e);
            std::string src, dst, kind;
            if (auto e = optStr(params, "sourceNodeId", src)) return errOut(*e);
            if (auto e = optStr(params, "targetNodeId", dst)) return errOut(*e);
            if (auto e = optStr(params, "kind", kind)) return errOut(*e);
            if (!rangeCheckInt(off, 0, kMaxRoutingConnections, "offset", err)) return errOut(err);
            if (!rangeCheckInt(lim, 1, 1000, "limit", err)) return errOut(err);
            Value arr = Value::array();
            int64_t total = 0, emitted = 0;
            for (const auto& c : p.routing.connections) {
                if (!src.empty() && c.sourceNodeId != src) continue;
                if (!dst.empty() && c.targetNodeId != dst) continue;
                if (!kind.empty() && toString(c.kind) != kind) continue;
                if (total >= off && emitted < lim) { arr.push(connApiJson(c)); ++emitted; }
                ++total;
            }
            Value j = Value::object();
            j.set("schemaVersion", Value::integer(1));
            j.set("offset", Value::integer(off));
            j.set("limit", Value::integer(lim));
            j.set("total", Value::integer(total));
            j.set("connections", std::move(arr));
            j.set("nextOffset", Value::integer(off + emitted < total ? off + emitted : -1));
            return okOut(std::move(j));
        }
        if (name == "routing.connect") {
            std::string src, dst, kindStr = "direct", connId, modeStr = "post_fader";
            if (auto e = reqStr(params, "sourceNodeId", src)) return errOut(*e);
            if (auto e = reqStr(params, "targetNodeId", dst)) return errOut(*e);
            if (auto e = optStr(params, "connectionId", connId)) return errOut(*e);
            if (auto e = optStr(params, "kind", kindStr)) return errOut(*e);
            auto kindOpt = parseRoutingConnectionKind(kindStr);
            if (!kindOpt) return errOut("VALIDATION_OUT_OF_RANGE", "kind debe ser direct|send|sidechain", "kind");
            double gdb = 0.0;
            if (auto e = optNum(params, "gainDb", gdb)) return errOut(*e);
            if (!std::isfinite(gdb) || !(gdb >= -60.0 && gdb <= 12.0))
                return errOut("VALIDATION_OUT_OF_RANGE", "gainDb fuera de -60..12", "gainDb");
            bool enabled = true;
            if (auto e = optBool(params, "enabled", enabled)) return errOut(*e);
            if (auto e = optStr(params, "sendMode", modeStr)) return errOut(*e);
            auto modeOpt = parseRoutingSendMode(modeStr);
            if (!modeOpt) return errOut("VALIDATION_OUT_OF_RANGE", "sendMode debe ser post_fader|pre_fader", "sendMode");
            int64_t targetEffectId = 0;
            if (auto e = optInt(params, "targetEffectId", targetEffectId)) return errOut(*e);
            if (targetEffectId < 0) return errOut("VALIDATION_OUT_OF_RANGE", "targetEffectId invalido", "targetEffectId");
            bool replaceDirect = false;
            if (auto e = optBool(params, "replaceDirect", replaceDirect)) return errOut(*e);
            RoutingGraph oldRouting = p.routing;
            if (*kindOpt == RoutingConnectionKind::Direct && replaceDirect) {
                p.routing.connections.erase(std::remove_if(p.routing.connections.begin(), p.routing.connections.end(),
                    [&](const RoutingConnection& c) { return c.sourceNodeId == src && c.kind == RoutingConnectionKind::Direct; }),
                    p.routing.connections.end());
            }
            RoutingConnection c;
            c.id = connId.empty() ? nextConnectionId(p.routing, "route") : connId;
            c.sourceNodeId = src;
            c.targetNodeId = dst;
            c.kind = *kindOpt;
            c.gainDb = gdb;
            c.enabled = enabled;
            c.sendMode = *modeOpt;
            c.targetEffectId = targetEffectId;
            if (findRoutingConnection(p.routing, c.id)) {
                p.routing = oldRouting;
                return errOut("CONFLICT", "connectionId ya existe: " + c.id, "connectionId");
            }
            p.routing.connections.push_back(c);
            RoutingValidationResult vr = validateRoutingGraph(p);
            if (!vr.valid) {
                p.routing = oldRouting;
                return failRouting(vr, src, dst, c.id);
            }
            syncLegacyProjectionsFromRouting(p);
            Value j = Value::object();
            j.set("schemaVersion", Value::integer(1));
            j.set("valid", Value::boolean(true));
            j.set("connection", connApiJson(p.routing.connections.back()));
            j.set("nodeCount", Value::integer(static_cast<int64_t>(p.routing.nodes.size())));
            j.set("connectionCount", Value::integer(static_cast<int64_t>(p.routing.connections.size())));
            return okOut(std::move(j));
        }
        if (name == "routing.disconnect") {
            std::string connId;
            if (auto e = reqStr(params, "connectionId", connId)) return errOut(*e);
            const RoutingConnection* c = findRoutingConnection(p.routing, connId);
            if (!c) return errOut("NOT_FOUND", "conexion no encontrada", "connectionId");
            const std::string src = c->sourceNodeId, dst = c->targetNodeId;
            RoutingGraph oldRouting = p.routing;
            removeRoutingConnection(p.routing, connId);
            RoutingValidationResult vr = validateRoutingGraph(p);
            if (!vr.valid) { p.routing = oldRouting; return failRouting(vr, src, dst, connId); }
            syncLegacyProjectionsFromRouting(p);
            Value j = Value::object();
            j.set("deletedConnectionId", Value::str(connId));
            j.set("valid", Value::boolean(true));
            j.set("connectionCount", Value::integer(static_cast<int64_t>(p.routing.connections.size())));
            return okOut(std::move(j));
        }
        if (name == "routing.update_connection" || name == "routing.set_send_gain" || name == "routing.set_send_mode" ||
            name == "routing.set_connection_enabled") {
            std::string connId;
            if (auto e = reqStr(params, "connectionId", connId)) return errOut(*e);
            RoutingConnection* c = findRoutingConnection(p.routing, connId);
            if (!c) return errOut("NOT_FOUND", "conexion no encontrada", "connectionId");
            const std::string src = c->sourceNodeId, dst = c->targetNodeId;
            RoutingGraph oldRouting = p.routing;
            if (name == "routing.update_connection") {
                double gdb = 0.0;
                if (params.has("gainDb")) {
                    if (auto e = optNum(params, "gainDb", gdb)) return errOut(*e);
                    if (!std::isfinite(gdb) || !(gdb >= -60.0 && gdb <= 12.0))
                        return errOut("VALIDATION_OUT_OF_RANGE", "gainDb fuera de -60..12", "gainDb");
                    c->gainDb = gdb;
                }
                if (params.has("enabled")) {
                    bool en = false;
                    if (auto e = optBool(params, "enabled", en)) return errOut(*e);
                    c->enabled = en;
                }
                if (params.has("sendMode")) {
                    std::string ms;
                    if (auto e = optStr(params, "sendMode", ms)) return errOut(*e);
                    auto mo = parseRoutingSendMode(ms);
                    if (!mo) return errOut("VALIDATION_OUT_OF_RANGE", "sendMode debe ser post_fader|pre_fader", "sendMode");
                    c->sendMode = *mo;
                }
            } else if (name == "routing.set_send_gain") {
                if (c->kind != RoutingConnectionKind::Send)
                    return errOut("ROUTING_INVALID_FIELD", "la conexion no es un send", "connectionId");
                const Value* vv = params.find("gainDb");
                if (!vv || !vv->isNumber()) return errOut("VALIDATION_MISSING_FIELD", "falta gainDb", "gainDb");
                const double gdb = vv->asDouble();
                if (!std::isfinite(gdb) || !(gdb >= -60.0 && gdb <= 12.0))
                    return errOut("VALIDATION_OUT_OF_RANGE", "gainDb fuera de -60..12", "gainDb");
                c->gainDb = gdb;
            } else if (name == "routing.set_send_mode") {
                if (c->kind != RoutingConnectionKind::Send)
                    return errOut("ROUTING_INVALID_FIELD", "la conexion no es un send", "connectionId");
                std::string ms;
                if (auto e = reqStr(params, "sendMode", ms)) return errOut(*e);
                auto mo = parseRoutingSendMode(ms);
                if (!mo) return errOut("VALIDATION_OUT_OF_RANGE", "sendMode debe ser post_fader|pre_fader", "sendMode");
                c->sendMode = *mo;
            } else {
                bool en = false;
                if (params.has("enabled")) {
                    if (auto e = optBool(params, "enabled", en)) return errOut(*e);
                } else {
                    return errOut("VALIDATION_MISSING_FIELD", "falta enabled", "enabled");
                }
                c->enabled = en;
            }
            RoutingValidationResult vr = validateRoutingGraph(p);
            if (!vr.valid) { p.routing = oldRouting; return failRouting(vr, src, dst, connId); }
            syncLegacyProjectionsFromRouting(p);
            const RoutingConnection* updated = findRoutingConnection(p.routing, connId);
            Value j = Value::object();
            j.set("schemaVersion", Value::integer(1));
            if (updated) j.set("connection", connApiJson(*updated));
            j.set("valid", Value::boolean(true));
            return okOut(std::move(j));
        }
        if (name == "routing.create_bus" || name == "routing.create_return") {
            std::string tname;
            double gainDb = 0.0, pan = 0.0;
            if (auto e = optStr(params, "name", tname)) return errOut(*e);
            if (auto e = optNum(params, "gainDb", gainDb)) return errOut(*e);
            if (auto e = optNum(params, "pan", pan)) return errOut(*e);
            if (!rangeCheckNum(gainDb, -60, 24, "gainDb", err)) return errOut(err);
            if (!rangeCheckNum(pan, -1, 1, "pan", err)) return errOut(err);
            if (tname.empty()) tname = name == "routing.create_return" ? "Return" : "Bus";
            if (tname.size() > 128) return errOut("VALIDATION_OUT_OF_RANGE", "name demasiado largo", "name");
            Track t;
            t.id = p.allocId();
            t.kind = TrackKind::Bus;
            t.name = tname;
            t.gainDb = gainDb;
            t.pan = pan;
            p.tracks.push_back(t);
            RoutingNode rn;
            rn.kind = name == "routing.create_return" ? RoutingNodeKind::Return : RoutingNodeKind::Bus;
            rn.trackId = t.id;
            rn.id = canonicalNodeId(rn.kind, t.id);
            p.routing.nodes.push_back(rn);
            RoutingConnection rc;
            rc.id = "busmaster." + std::to_string(t.id);
            rc.sourceNodeId = rn.id;
            rc.targetNodeId = kRoutingMasterNodeId;
            rc.kind = RoutingConnectionKind::Direct;
            rc.gainDb = 0.0;
            rc.enabled = true;
            p.routing.connections.push_back(rc);
            syncLegacyProjectionsFromRouting(p);
            Value j = trackSummaryJson(p.tracks.back());
            j.set("nodeId", Value::str(rn.id));
            j.set("routingType", Value::str(toString(rn.kind)));
            j.set("schemaVersion", Value::integer(1));
            return okOut(std::move(j));
        }
        if (name == "routing.update_node_metadata") {
            std::string nodeId;
            if (auto e = reqStr(params, "nodeId", nodeId)) return errOut(*e);
            RoutingNode* rn = findRoutingNode(p.routing, nodeId);
            if (!rn) return errOut("NOT_FOUND", "nodo de routing no encontrado", "nodeId");
            Value md = rn->metadata.isObject() ? rn->metadata : Value::object();
            Value ui = md.find("ui") && md.find("ui")->isObject() ? *md.find("ui") : Value::object();
            auto setNum = [&](const char* key) -> std::optional<Error> {
                double v = 0;
                if (auto e = optNum(params, key, v)) return e;
                if (params.has(key)) {
                    if (!std::isfinite(v)) return validationError("VALIDATION_OUT_OF_RANGE", "valor no finito", key);
                    ui.set(key, Value::number(v));
                }
                return std::nullopt;
            };
            if (auto e = setNum("x")) return errOut(*e);
            if (auto e = setNum("y")) return errOut(*e);
            std::string color, group;
            if (auto e = optStr(params, "color", color)) return errOut(*e);
            if (auto e = optStr(params, "group", group)) return errOut(*e);
            if (params.has("color")) ui.set("color", Value::str(color));
            if (params.has("group")) ui.set("group", Value::str(group));
            bool collapsed = false;
            if (auto e = optBool(params, "collapsed", collapsed)) return errOut(*e);
            if (params.has("collapsed")) ui.set("collapsed", Value::boolean(collapsed));
            md.set("ui", std::move(ui));
            std::string why;
            if (!daw::graph::isMetadataJsonAllowed(md, &why))
                return errOut("VALIDATION_OUT_OF_RANGE", "metadata invalida: " + why, "metadata");
            rn->metadata = std::move(md);
            Value j = Value::object();
            j.set("schemaVersion", Value::integer(1));
            j.set("node", nodeApiJson(*rn, true));
            j.set("visualOnly", Value::boolean(true));
            return okOut(std::move(j));
        }
        if (name == "routing.inspect") {
            audio::RoutingPlanResult plan = audio::compileRoutingPlan(p, p.sampleRate, 512);
            RoutingValidationResult vr = validateRoutingGraph(p);
            Value j = Value::object();
            j.set("schemaVersion", Value::integer(1));
            j.set("projectRevision", Value::integer(stateVersion_));
            j.set("stateVersion", Value::integer(stateVersion_));
            j.set("sampleRate", Value::integer(p.sampleRate));
            j.set("valid", Value::boolean(vr.valid && plan.ok));
            j.set("nodeCount", Value::integer(static_cast<int64_t>(p.routing.nodes.size())));
            j.set("connectionCount", Value::integer(static_cast<int64_t>(p.routing.connections.size())));
            Value errs = Value::array();
            for (const auto& i : vr.errors) errs.push(issueToJson(i));
            for (const auto& e : plan.compileErrors) {
                Value ej = Value::object();
                ej.set("code", Value::str(e.code));
                ej.set("message", Value::str(e.message));
                if (!e.nodeId.empty()) ej.set("nodeId", Value::str(e.nodeId));
                if (!e.edgeId.empty()) ej.set("edgeId", Value::str(e.edgeId));
                errs.push(std::move(ej));
            }
            j.set("errors", std::move(errs));
            if (plan.ok && plan.graph) {
                j.set("outputLatencySamples", Value::integer(plan.outputLatencySamples));
                j.set("outputLatencyMs", Value::number(p.sampleRate > 0 ? plan.outputLatencySamples * 1000.0 / p.sampleRate : 0.0));
                j.set("plan", daw::graph::compiledGraphDiagnosticsToJson(*plan.graph));
            }
            if (transport.routingEngineInfo) {
                std::string info = transport.routingEngineInfo();
                if (!info.empty()) {
                    auto parsed = json::parse(info);
                    if (parsed.value) j.set("engine", *parsed.value);
                    else {
                        Value en = Value::object();
                        en.set("available", Value::boolean(false));
                        j.set("engine", std::move(en));
                    }
                } else {
                    Value en = Value::object();
                    en.set("available", Value::boolean(false));
                    en.set("reason", Value::str("sin motor de audio en vivo"));
                    j.set("engine", std::move(en));
                }
            } else {
                Value en = Value::object();
                en.set("available", Value::boolean(false));
                en.set("reason", Value::str("sin motor de audio en vivo"));
                j.set("engine", std::move(en));
            }
            return okOut(std::move(j));
        }
        if (name == "routing.get_latency") {
            int64_t sr = p.sampleRate;
            if (auto e = optInt(params, "sampleRate", sr)) return errOut(*e);
            if (!rangeCheckInt(sr, 8000, 384000, "sampleRate", err)) return errOut(err);
            audio::RoutingPlanResult plan = audio::compileRoutingPlan(p, static_cast<int>(sr), 512);
            if (!plan.ok || !plan.graph) {
                if (!plan.routingErrors.empty()) {
                    RoutingValidationResult vr; vr.errors = plan.routingErrors;
                    return failRouting(vr, {}, {}, {});
                }
                Error e = validationError("GRAPH_" + (plan.compileErrors.empty() ? std::string("COMPILE_ERROR") : plan.compileErrors.front().code),
                                          plan.message.empty() ? "no se pudo compilar el routing" : plan.message);
                e.details = Value::object();
                e.details.set("projectChanged", Value::boolean(false));
                return errOut(std::move(e));
            }
            const auto& g = *plan.graph;
            Value j = Value::object();
            j.set("schemaVersion", Value::integer(1));
            j.set("sampleRate", Value::integer(sr));
            j.set("pdcEnabled", Value::boolean(g.pdcEnabled));
            j.set("outputLatencySamples", Value::integer(plan.outputLatencySamples));
            j.set("outputLatencyMs", Value::number(sr > 0 ? plan.outputLatencySamples * 1000.0 / sr : 0.0));
            Value nodes = Value::array();
            for (size_t oi = 0; oi < g.nodes.size(); ++oi) {
                const auto& cn = g.nodes[oi];
                const RoutingNode* rn = findRoutingNode(p.routing, cn.nodeId);
                Value nj = Value::object();
                nj.set("order", Value::integer(static_cast<int64_t>(oi)));
                nj.set("nodeId", Value::str(cn.nodeId));
                nj.set("typeId", Value::str(cn.typeId));
                nj.set("latencySamples", Value::integer(cn.declaredLatencySamples));
                nj.set("inputArrivalSamples", Value::integer(cn.inputArrivalSamples));
                nj.set("outputArrivalSamples", Value::integer(cn.outputArrivalSamples));
                if (rn) {
                    nj.set("kind", Value::str(toString(rn->kind)));
                    nj.set("trackId", Value::integer(rn->trackId));
                }
                nodes.push(std::move(nj));
            }
            j.set("nodes", std::move(nodes));
            Value conns = Value::array();
            for (const auto& c : g.connections) {
                Value cj = Value::object();
                cj.set("id", Value::str(c.edgeId));
                cj.set("source", Value::str(c.fromNodeId));
                cj.set("target", Value::str(c.toNodeId));
                cj.set("compensationDelaySamples", Value::integer(c.compensationDelaySamples));
                conns.push(std::move(cj));
            }
            j.set("connections", std::move(conns));
            Value notes = Value::array();
            notes.push(Value::str("PDC compensa latencia de procesamiento en aristas de audio (incluye cadenas de efectos/plugins)"));
            notes.push(Value::str("delays creativos (efectos delay) no se compensan"));
            notes.push(Value::str("latencia de monitorizacion/dispositivo WASAPI es independiente de este plan"));
            j.set("notes", std::move(notes));
            return okOut(std::move(j));
        }
        if (name == "routing.get_levels") {
            Value j = Value::object();
            j.set("schemaVersion", Value::integer(1));
            j.set("projectRevision", Value::integer(stateVersion_));
            bool got = false;
            if (transport.routingLevels) {
                std::string raw = transport.routingLevels();
                if (!raw.empty()) {
                    auto parsed = json::parse(raw);
                    if (parsed.value && parsed.value->isObject()) {
                        j = *parsed.value;
                        j.set("schemaVersion", Value::integer(1));
                        j.set("projectRevision", Value::integer(stateVersion_));
                        got = true;
                    }
                }
            }
            if (!got) {
                j.set("available", Value::boolean(false));
                j.set("playing", Value::boolean(false));
                j.set("reason", Value::str("sin motor de audio en vivo (standalone sin audio o render offline)"));
                j.set("levels", Value::array());
            }
            return okOut(std::move(j));
        }
    return errOut("UNSUPPORTED", "comando routing no disponible: " + name);
}

Dispatcher::Outcome Dispatcher::handle(const std::string& name, const json::Value& params, const CallContext& ctx) {
    const CommandSpec* spec = findSpec(name);
    if (!spec) return errOut("UNSUPPORTED", "comando no disponible: " + name);
    if (auto e = checkUnknown(params, *spec)) return errOut(*e);
    Project& p = project_;
    Error err;

    if (name == "system.batch")
        return errOut("INVALID_OPERATION", "system.batch se ejecuta en executeInternal");
    auto needTrack = [&](int64_t tid, Track*& out) -> std::optional<Outcome> {
        out = p.findTrack(tid);
        if (!out) return errOut("NOT_FOUND", "pista no encontrada", "trackId");
        return std::nullopt;
    };

    if (name == "system.info") {
        Value j = Value::object();
        j.set("app", Value::str("AI-Native DAW"));
        j.set("phase", Value::integer(1));
        j.set("stateVersion", Value::integer(stateVersion_));
        j.set("projectName", Value::str(p.name));
        j.set("trackCount", Value::integer(static_cast<int64_t>(p.tracks.size())));
        j.set("tempoBpm", Value::number(p.tempoBpm));
        j.set("undoDepth", Value::integer(static_cast<int64_t>(undoStack_.size())));
        j.set("redoDepth", Value::integer(static_cast<int64_t>(redoStack_.size())));
        std::string dev;
        if (transport.deviceName) dev = transport.deviceName();
        j.set("audioDevice", Value::str(dev));
        j.set("audioEngineAttached", Value::boolean(static_cast<bool>(transport.play)));
        j.set("formatVersion", Value::integer(kFormatVersion));
        j.set("projectPath", Value::str(p.filePath));
        return okOut(std::move(j));
    }
    if (name == "system.capabilities") {
        auto parsed = json::parse(capabilitiesJson(*this));
        return okOut(parsed.value ? *parsed.value : Value::null());
    }
    if (name == "project.get") {
        return okOut(projectToJson(p));
    }
    if (name == "project.create") {
        if (!p.tracks.empty() && !ctx.confirm)
            return errOut("CONFIRMATION_REQUIRED", "sustituir un proyecto con pistas exige confirm:true");
        std::string pname = "Untitled";
        double bpm = 120.0;
        if (auto e = optStr(params, "name", pname)) return errOut(*e);
        if (auto e = optNum(params, "tempoBpm", bpm)) return errOut(*e);
        if (!rangeCheckNum(bpm, 20, 300, "tempoBpm", err)) return errOut(err);
        Project np;
        np.id = 1; np.nextId = 2; np.name = pname; np.tempoBpm = bpm;
        normalizeRoutingGraph(np);
        p = np;
        if (!ctx.simulate) {
            projectLease_.reset();
            savedStamp_ = FileStamp{};
        }
        undoStack_.clear(); redoStack_.clear();
        logicalPositionTick_ = 0;
        hasLastRender_ = false; lastRenderStats_ = Value::null();
        Value j = Value::object();
        j.set("project", projectToJson(p));
        return okOut(std::move(j));
    }
    if (name == "project.save") {
        std::string path;
        if (auto e = reqStr(params, "path", path)) return errOut(*e);
        bool pretty = false;
        if (auto e = optBool(params, "pretty", pretty)) return errOut(*e);
        std::string canon;
        if (!pathAllowed(path, canon))
            return errOut("PERMISSION_DENIED", "ruta fuera de los directorios permitidos: " + path, "path");
        int targetVersion = projectFormatVersionFor(p);
        bool explicitVersion = false;
        if (params.has("formatVersion")) {
            int64_t rv = 0;
            if (auto e = optInt(params, "formatVersion", rv)) return errOut(*e);
            if (rv != 7 && rv != 8)
                return errOut("VALIDATION_OUT_OF_RANGE", "formatVersion debe ser 7 u 8", "formatVersion");
            targetVersion = static_cast<int>(rv);
            explicitVersion = true;
        }
        (void)explicitVersion;
        Error verr;
        auto docOpt = projectDocumentToJsonVersion(p, targetVersion, &verr);
        if (!docOpt) return errOut(verr);
        std::string content = json::stringify(*docOpt, pretty);
        const bool simulateSave = ctx.simulate;
        if (!simulateSave) {
            // Fase 2B.1: cooperative per-path lease (duplicate sessions/procs)
            // plus external-modification check before overwriting.
            const bool persistentSame = persistentProjectLock_ && projectLease_ &&
                                        sameCanonicalPath(projectLease_->canonicalPath(), canon);
            std::unique_ptr<ProjectFileLease> newLease;
            if (!persistentSame) {
                newLease = std::make_unique<ProjectFileLease>();
                bool busy = false;
                std::string lerr;
                if (!newLease->acquire(canon, busy, lerr))
                    return errOut(busy ? "PROJECT_LOCKED" : "IO_ERROR", lerr, "path");
            }
            const bool exists = projectFileExists(canon);
            if (savedStamp_.valid && sameCanonicalPath(savedStamp_.canonicalPath, canon)) {
                if (!exists)
                    return errOut("EXTERNAL_MODIFICATION", "el archivo del proyecto fue eliminado externamente", "path");
                FileStamp current;
                std::string ferr;
                if (!computeFileStamp(canon, current, ferr))
                    return errOut("EXTERNAL_MODIFICATION", "no se pudo verificar el archivo antes de guardar: " + ferr, "path");
                if (!sameFileStamp(savedStamp_, current))
                    return errOut("EXTERNAL_MODIFICATION",
                                  "el archivo fue modificado externamente desde la ultima carga/guardado", "path");
            } else if (exists) {
                return errOut("FILE_EXISTS",
                              "el archivo ya existe y no fue cargado/guardado por esta sesion; evite sobrescritura silenciosa",
                              "path");
            }
            std::string werr;
            if (!writeTextAtomic(canon, content, werr)) return errOut("IO_ERROR", werr, "path");
            FileStamp newStamp;
            std::string serr;
            if (!computeFileStamp(canon, newStamp, serr))
                return errOut("IO_ERROR", "guardado realizado pero no se pudo verificar el archivo: " + serr, "path");
            savedStamp_ = newStamp;
            if (persistentProjectLock_ && newLease) projectLease_ = std::move(newLease);
            p.filePath = canon;
        }
        Value j = Value::object();
        j.set("path", Value::str(canon));
        j.set("bytes", Value::integer(static_cast<int64_t>(content.size())));
        j.set("formatVersion", Value::integer(targetVersion));
        return okOut(std::move(j));
    }
    if (name == "project.load" || name == "project.load_backup") {
        std::string path;
        if (auto e = reqStr(params, "path", path)) return errOut(*e);
        if (name == "project.load_backup") path += ".bak";
        if (!p.tracks.empty() && !ctx.confirm)
            return errOut("CONFIRMATION_REQUIRED", "sustituir el proyecto actual exige confirm:true");
        std::string canon;
        if (!pathAllowed(path, canon))
            return errOut("PERMISSION_DENIED", "ruta fuera de los directorios permitidos: " + path, "path");
        const bool persistentSame = persistentProjectLock_ && projectLease_ &&
                                    sameCanonicalPath(projectLease_->canonicalPath(), canon);
        std::unique_ptr<ProjectFileLease> newLease;
        if (!ctx.simulate && !persistentSame) {
            newLease = std::make_unique<ProjectFileLease>();
            bool busy = false;
            std::string lerr;
            if (!newLease->acquire(canon, busy, lerr))
                return errOut(busy ? "PROJECT_LOCKED" : "IO_ERROR", lerr, "path");
        }
        std::string content;
        std::string rerr;
        if (!readTextFile(canon, content, rerr)) return errOut("IO_ERROR", rerr, "path");
        auto parsed = json::parse(content);
        if (!parsed.value) return errOut("PARSE_ERROR", "JSON inválido: " + parsed.error);
        Project loaded;
        if (auto e = projectFromDocumentJson(*parsed.value, loaded)) return errOut(*e);
        FileStamp loadedStamp;
        if (!ctx.simulate) {
            std::string ferr;
            if (!computeFileStamp(canon, loadedStamp, ferr))
                return errOut("IO_ERROR", "no se pudo verificar el archivo cargado: " + ferr, "path");
        }
        loaded.filePath = canon;
        p = std::move(loaded);
        if (!ctx.simulate) {
            savedStamp_ = loadedStamp;
            if (persistentProjectLock_ && newLease) projectLease_ = std::move(newLease);
            undoStack_.clear(); redoStack_.clear();
            logicalPositionTick_ = 0;
            // La publicacion al motor la hace Dispatcher::execute via afterMutation().
            // (Antes project.load no era mutating-effectivo y el hilo WASAPI se
            //  quedaba con el renderer vacio del arranque: transporte en silencio.)
        }
        return okOut(projectToJson(p));
    }
    if (name == "track.list") {
        Value arr = Value::array();
        for (const auto& t : p.tracks) arr.push(trackSummaryJson(t));
        return okOut(arr);
    }
    if (name == "track.get") {
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        // JSON completo de la pista (reutiliza el serializador de proyecto).
        Value pj = projectToJson(p);
        const Value* tracks = pj.find("tracks");
        for (const auto& tj : tracks->asArray()) if (tj.find("id")->asInt() == tid) return okOut(tj);
        return errOut("NOT_FOUND", "pista no encontrada", "trackId");
    }
    if (name == "track.create") {
        std::string kindStr;
        if (auto e = reqStr(params, "kind", kindStr)) return errOut(*e);
        auto kind = parseTrackKind(kindStr);
        if (!kind) return errOut("VALIDATION_OUT_OF_RANGE", "kind debe ser audio|midi|bus", "kind");
        std::string tname;
        double gainDb = 0.0, pan = 0.0;
        if (auto e = optStr(params, "name", tname)) return errOut(*e);
        if (auto e = optNum(params, "gainDb", gainDb)) return errOut(*e);
        if (auto e = optNum(params, "pan", pan)) return errOut(*e);
        if (!rangeCheckNum(gainDb, -60, 24, "gainDb", err)) return errOut(err);
        if (!rangeCheckNum(pan, -1, 1, "pan", err)) return errOut(err);
        if (tname.empty()) tname = "Track " + std::to_string(p.tracks.size() + 1);
        if (tname.size() > 128) return errOut("VALIDATION_OUT_OF_RANGE", "name demasiado largo", "name");
        Track t;
        t.id = p.allocId();
        t.kind = *kind;
        t.name = tname;
        t.gainDb = gainDb;
        t.pan = pan;
        if (*kind == TrackKind::Midi) t.instrument = InstrumentRef{};
        p.tracks.push_back(std::move(t));
        {
            Track& createdTrack = p.tracks.back();
            RoutingNode rn;
            rn.kind = createdTrack.kind == TrackKind::Bus ? RoutingNodeKind::Bus : RoutingNodeKind::Track;
            rn.trackId = createdTrack.id;
            rn.id = canonicalNodeId(rn.kind, createdTrack.id);
            p.routing.nodes.push_back(rn);
            RoutingConnection rc;
            rc.id = (createdTrack.kind == TrackKind::Bus ? "busmaster." : "direct.") + std::to_string(createdTrack.id);
            rc.sourceNodeId = rn.id;
            rc.targetNodeId = kRoutingMasterNodeId;
            rc.kind = RoutingConnectionKind::Direct;
            rc.gainDb = 0.0;
            rc.enabled = true;
            p.routing.connections.push_back(std::move(rc));
        }
        return okOut(trackSummaryJson(p.tracks.back()));
    }
    if (name == "track.update") {
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        std::string vname, vcolor;
        double vgain = 0, vpan = 0;
        bool vmute = false, vsolo = false;
        if (auto e = optStr(params, "name", vname)) return errOut(*e);
        if (!vname.empty()) {
            if (vname.size() > 128) return errOut("VALIDATION_OUT_OF_RANGE", "name demasiado largo", "name");
            t->name = vname;
        }
        if (params.has("gainDb")) {
            if (auto e = optNum(params, "gainDb", vgain)) return errOut(*e);
            if (!rangeCheckNum(vgain, -60, 24, "gainDb", err)) return errOut(err);
            t->gainDb = vgain;
        }
        if (params.has("pan")) {
            if (auto e = optNum(params, "pan", vpan)) return errOut(*e);
            if (!rangeCheckNum(vpan, -1, 1, "pan", err)) return errOut(err);
            t->pan = vpan;
        }
        if (params.has("mute")) { if (auto e = optBool(params, "mute", vmute)) return errOut(*e); t->mute = vmute; }
        if (params.has("solo")) { if (auto e = optBool(params, "solo", vsolo)) return errOut(*e); t->solo = vsolo; }
        if (auto e = optStr(params, "color", vcolor)) return errOut(*e);
        if (params.has("color")) t->color = vcolor;
        return okOut(trackSummaryJson(*t));
    }
    if (name == "track.delete") {
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        for (size_t i = 0; i < p.tracks.size(); ++i) {
            if (p.tracks[i].id == tid) {
                std::vector<std::string> removedFxIds;
                std::vector<Id> removedFxEffects;
                for (const auto& e : p.tracks[i].effects) {
                    if (e.kind == "fxgrid" && !e.fxGridId.empty()) {
                        removedFxIds.push_back(e.fxGridId);
                        removedFxEffects.push_back(e.id);
                    }
                }
                const RoutingNode* rn = findRoutingNodeByTrackId(p.routing, tid);
                const std::string nodeId = rn ? rn->id : std::string();
                p.tracks.erase(p.tracks.begin() + static_cast<long>(i));
                for (const auto& fxid : removedFxIds)
                    p.fxGrids.erase(std::remove_if(p.fxGrids.begin(), p.fxGrids.end(),
                                                   [&](const FxGridInstance& fx) { return fx.id == fxid; }),
                                    p.fxGrids.end());
                if (!removedFxEffects.empty()) {
                    p.automationLanes.erase(std::remove_if(p.automationLanes.begin(), p.automationLanes.end(),
                        [&](const AutomationLane& l) {
                            if (l.target != "fxgridParam" && l.target != "fxgridMacro") return false;
                            return std::find(removedFxEffects.begin(), removedFxEffects.end(), l.effectId) != removedFxEffects.end();
                        }), p.automationLanes.end());
                }
                if (!nodeId.empty()) {
                    p.routing.nodes.erase(std::remove_if(p.routing.nodes.begin(), p.routing.nodes.end(),
                                                         [&](const RoutingNode& n) { return n.id == nodeId; }),
                                          p.routing.nodes.end());
                    p.routing.connections.erase(std::remove_if(p.routing.connections.begin(), p.routing.connections.end(),
                        [&](const RoutingConnection& c) {
                            return c.sourceNodeId == nodeId || c.targetNodeId == nodeId;
                        }), p.routing.connections.end());
                }
                // Limpiar automatizacion que referenciaba la pista/bus eliminado.
                p.automationLanes.erase(std::remove_if(p.automationLanes.begin(), p.automationLanes.end(),
                    [&](const AutomationLane& l) {
                        if (l.trackId == tid) return true;
                        if (l.target == "sendDb" && l.effectId == tid) return true;
                        return false;
                    }), p.automationLanes.end());
                syncLegacyProjectionsFromRouting(p);
                Value j = Value::object();
                j.set("deletedTrackId", Value::integer(tid));
                return okOut(std::move(j));
            }
        }
        return errOut("NOT_FOUND", "pista no encontrada", "trackId");
    }
    if (name == "track.duplicate") {
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* src = nullptr;
        if (auto o = needTrack(tid, src)) return *o;
        Track copy = *src;
        copy.id = p.allocId();
        copy.name = src->name + " copia";
        // FX Grid: cada copia recibe su propia instancia/estado DSP independiente.
        for (auto& e : copy.effects) {
            if (e.kind == "fxgrid" && !e.fxGridId.empty()) {
                const FxGridInstance* oldFx = findFxGrid(p, e.fxGridId);
                if (oldFx) {
                    std::string nid = nextFxGridId(p);
                    FxGridInstance nf = *oldFx;
                    nf.id = nid;
                    nf.graph.graphId = nid;
                    p.fxGrids.push_back(std::move(nf));
                    e.fxGridId = nid;
                }
            }
        }
        for (auto& c : copy.midiClips) {
            c.id = p.allocId();
            for (auto& n : c.notes) n.id = p.allocId();
        }
        for (auto& c : copy.audioClips) c.id = p.allocId();
        const RoutingNode* srcNode = findRoutingNodeByTrackId(p.routing, tid);
        const std::string srcNodeId = srcNode ? srcNode->id : std::string();
        const Id newTrackId = copy.id;
        p.tracks.push_back(std::move(copy));
        {
            RoutingNode rn;
            rn.kind = p.tracks.back().kind == TrackKind::Bus ? RoutingNodeKind::Bus : RoutingNodeKind::Track;
            rn.trackId = newTrackId;
            rn.id = canonicalNodeId(rn.kind, newTrackId);
            p.routing.nodes.push_back(rn);
            std::vector<RoutingConnection> outgoing;
            if (!srcNodeId.empty()) {
                for (const auto& c : p.routing.connections)
                    if (c.sourceNodeId == srcNodeId) outgoing.push_back(c);
            }
            for (const auto& original : outgoing) {
                RoutingConnection c = original;
                c.sourceNodeId = rn.id;
                c.metadata = Value::object();
                const RoutingNode* dst = findRoutingNode(p.routing, c.targetNodeId);
                if (c.kind == RoutingConnectionKind::Direct && c.targetNodeId == kRoutingMasterNodeId) {
                    c.id = (rn.kind == RoutingNodeKind::Bus ? "busmaster." : "direct.") + std::to_string(newTrackId);
                } else if (c.kind == RoutingConnectionKind::Send && dst) {
                    c.id = "send." + std::to_string(newTrackId) + "." + std::to_string(dst->trackId);
                } else if (c.kind == RoutingConnectionKind::Sidechain && dst) {
                    c.id = "sidechain." + std::to_string(newTrackId) + "." + std::to_string(dst->trackId) + "." +
                           std::to_string(c.targetEffectId);
                } else {
                    c.id = nextConnectionId(p.routing, "route");
                }
                if (findRoutingConnection(p.routing, c.id)) c.id = nextConnectionId(p.routing, "route");
                p.routing.connections.push_back(std::move(c));
            }
            if (outgoing.empty()) {
                RoutingConnection rc;
                rc.id = (rn.kind == RoutingNodeKind::Bus ? "busmaster." : "direct.") + std::to_string(newTrackId);
                rc.sourceNodeId = rn.id;
                rc.targetNodeId = kRoutingMasterNodeId;
                rc.kind = RoutingConnectionKind::Direct;
                rc.gainDb = 0.0;
                rc.enabled = true;
                p.routing.connections.push_back(std::move(rc));
            }
        }
        syncLegacyProjectionsFromRouting(p);
        return okOut(trackSummaryJson(p.tracks.back()));
    }
    if (name == "midi.create_clip" || name == "midi.list_clips" || name == "midi.get_clip" ||
        name == "midi.add_note" || name == "midi.update_note" || name == "midi.delete_note" ||
        name == "midi.clear_clip") {
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        auto clipJson = [](const MidiClip& c) {
            Value cj = Value::object();
            cj.set("id", Value::integer(c.id));
            cj.set("name", Value::str(c.name));
            cj.set("startTick", Value::integer(c.startTick));
            cj.set("lengthTicks", Value::integer(c.lengthTicks));
            Value notes = Value::array();
            for (const auto& n : c.notes) {
                Value nj = Value::object();
                nj.set("id", Value::integer(n.id));
                nj.set("pitch", Value::integer(n.pitch));
                nj.set("startTick", Value::integer(n.startTick));
                nj.set("lengthTicks", Value::integer(n.lengthTicks));
                nj.set("velocity", Value::integer(n.velocity));
                nj.set("channel", Value::integer(n.channel));
                nj.set("probability", Value::integer(n.probability));
                notes.push(std::move(nj));
            }
            cj.set("notes", std::move(notes));
            return cj;
        };
        if (name == "midi.create_clip") {
            if (t->kind != TrackKind::Midi) return errOut("CONFLICT", "los clips MIDI requieren pista midi", "trackId");
            std::string cname = "Clip MIDI";
            int64_t start = 0, len = 3840;
            if (auto e = optStr(params, "name", cname)) return errOut(*e);
            if (auto e = optInt(params, "startTick", start)) return errOut(*e);
            if (auto e = optInt(params, "lengthTicks", len)) return errOut(*e);
            if (!rangeCheckInt(start, 0, INT64_MAX / 2, "startTick", err)) return errOut(err);
            if (!rangeCheckInt(len, 1, INT64_MAX / 2, "lengthTicks", err)) return errOut(err);
            MidiClip c;
            c.id = p.allocId(); c.name = cname; c.startTick = start; c.lengthTicks = len;
            t->midiClips.push_back(std::move(c));
            return okOut(clipJson(t->midiClips.back()));
        }
        if (name == "midi.list_clips") {
            Value arr = Value::array();
            for (const auto& mc : t->midiClips) { Value cj = clipJson(mc); cj.set("notes", Value::null()); arr.push(std::move(cj)); }
            return okOut(arr);
        }
        int64_t cid = 0;
        if (auto e = reqInt(params, "clipId", cid, *spec)) return errOut(*e);
        MidiClip* c = p.findMidiClip(*t, cid);
        if (!c) return errOut("NOT_FOUND", "clip MIDI no encontrado", "clipId");
        if (name == "midi.get_clip") return okOut(clipJson(*c));
        if (name == "midi.clear_clip") {
            c->notes.clear();
            return okOut(clipJson(*c));
        }
        if (name == "midi.delete_note") {
            int64_t nid = 0;
            if (auto e = reqInt(params, "noteId", nid, *spec)) return errOut(*e);
            for (size_t i = 0; i < c->notes.size(); ++i) {
                if (c->notes[i].id == nid) {
                    c->notes.erase(c->notes.begin() + static_cast<long>(i));
                    Value j = Value::object();
                    j.set("deletedNoteId", Value::integer(nid));
                    return okOut(std::move(j));
                }
            }
            return errOut("NOT_FOUND", "nota no encontrada", "noteId");
        }
        if (name == "midi.add_note") {
            int64_t pitch = 0, start = 0, len = 0, vel = 100, chn = 0, prob = 100;
            if (auto e = reqInt(params, "pitch", pitch, *spec)) return errOut(*e);
            if (auto e = reqInt(params, "startTick", start, *spec)) return errOut(*e);
            if (auto e = reqInt(params, "lengthTicks", len, *spec)) return errOut(*e);
            if (auto e = optInt(params, "velocity", vel)) return errOut(*e);
            if (auto e = optInt(params, "channel", chn)) return errOut(*e);
            if (auto e = optInt(params, "probability", prob)) return errOut(*e);
            MidiNote n;
            n.id = p.allocId();
            n.pitch = static_cast<int>(pitch);
            n.startTick = start;
            n.lengthTicks = len;
            n.velocity = static_cast<int>(vel);
            n.channel = static_cast<int>(chn);
            n.probability = static_cast<int>(prob);
            if (auto v = validate(n, c->lengthTicks)) return errOut(*v);
            c->notes.push_back(n);
            return okOut(clipJson(*c));
        }
        // midi.update_note
        {
            int64_t nid = 0;
            if (auto e = reqInt(params, "noteId", nid, *spec)) return errOut(*e);
            MidiNote* found = nullptr;
            for (auto& n : c->notes) if (n.id == nid) found = &n;
            if (!found) return errOut("NOT_FOUND", "nota no encontrada", "noteId");
            int64_t v = 0;
            if (params.has("pitch")) { if (auto e = optInt(params, "pitch", v)) return errOut(*e); found->pitch = static_cast<int>(v); }
            if (params.has("startTick")) { if (auto e = optInt(params, "startTick", v)) return errOut(*e); found->startTick = v; }
            if (params.has("lengthTicks")) { if (auto e = optInt(params, "lengthTicks", v)) return errOut(*e); found->lengthTicks = v; }
            if (params.has("velocity")) { if (auto e = optInt(params, "velocity", v)) return errOut(*e); found->velocity = static_cast<int>(v); }
            if (params.has("channel")) { if (auto e = optInt(params, "channel", v)) return errOut(*e); found->channel = static_cast<int>(v); }
            if (params.has("probability")) { if (auto e = optInt(params, "probability", v)) return errOut(*e); found->probability = static_cast<int>(v); }
            if (auto ve = validate(*found, c->lengthTicks)) return errOut(*ve);
            return okOut(clipJson(*c));
        }
    }
    if (name == "audio.process_stretch") {
        if (!ctx.hasPermission("file"))
            return errOut("PERMISSION_DENIED", "audio.process_stretch exige además el permiso 'file'");
        std::string src, outp;
        if (auto e = reqStr(params, "sourcePath", src)) return errOut(*e);
        if (auto e = reqStr(params, "outputPath", outp)) return errOut(*e);
        std::string canonIn, canonOut;
        if (!pathAllowed(src, canonIn))
            return errOut("PERMISSION_DENIED", "sourcePath fuera de los directorios permitidos: " + src, "sourcePath");
        if (!pathAllowed(outp, canonOut))
            return errOut("PERMISSION_DENIED", "outputPath fuera de los directorios permitidos: " + outp, "outputPath");
        double tempoFactor = 1.0;
        if (auto e = optNum(params, "tempoFactor", tempoFactor)) return errOut(*e);
        if (!(tempoFactor >= 0.1 && tempoFactor <= 8.0))
            return errOut("VALIDATION_OUT_OF_RANGE", "tempoFactor fuera de 0.1..8", "tempoFactor");
        int64_t semis = 0;
        if (auto e = optInt(params, "pitchSemitones", semis)) return errOut(*e);
        if (semis < -24 || semis > 24) return errOut("VALIDATION_OUT_OF_RANGE", "pitchSemitones fuera de -24..24", "pitchSemitones");
        std::string bd = "pcm16";
        if (auto e = optStr(params, "bitDepth", bd)) return errOut(*e);
        audio::BitDepth depth;
        if (!audio::parseBitDepth(bd, depth))
            return errOut("VALIDATION_OUT_OF_RANGE", "bitDepth debe ser pcm16|pcm24|float32", "bitDepth");
        audio::WavData wav;
        std::string werr;
        if (!audio::readWav(canonIn, wav, werr)) return errOut("IO_ERROR", werr, "sourcePath");
        audio::WavData outW;
        std::string serr;
        if (!audio::stretchWav(wav, tempoFactor, static_cast<int>(semis), outW, serr))
            return errOut("VALIDATION_OUT_OF_RANGE", serr, "tempoFactor");
        Value j = Value::object();
        j.set("outputPath", Value::str(canonOut));
        j.set("frames", Value::integer(outW.frames()));
        j.set("durationSeconds", Value::number(outW.durationSeconds()));
        j.set("tempoFactor", Value::number(tempoFactor));
        j.set("pitchSemitones", Value::integer(semis));
        if (!ctx.simulate) {
            if (!audio::writeWav(canonOut, outW.samples.data(), outW.frames(), outW.channels, outW.sampleRate, depth, werr))
                return errOut("IO_ERROR", werr, "outputPath");
        }
        return okOut(std::move(j));
    }
    if (name == "sound.analyze_samples") {
        const Value* arr = params.find("paths");
        if (!arr || !arr->isArray()) return errOut("VALIDATION_MISSING_FIELD", "paths (array) requerido", "paths");
        if (arr->asArray().size() > 500) return errOut("VALIDATION_OUT_OF_RANGE", "maximo 500 rutas", "paths");
        auto rangeScore = [](double v, double lo, double hi) {
            if (v >= lo && v <= hi) return 1.0;
            double d = v < lo ? lo - v : v - hi;
            return std::max(0.0, 1.0 - (d / std::max(hi - lo, 1e-9)) * 0.7);
        };
        auto fftMag = [](const std::vector<double>& in) {
            const size_t n = in.size();
            std::vector<std::complex<double>> a(n);
            for (size_t i = 0; i < n; ++i) a[i] = in[i];
            for (size_t i = 1, j = 0; i < n; ++i) {
                size_t bit = n >> 1;
                for (; j & bit; bit >>= 1) j ^= bit;
                j ^= bit;
                if (i < j) std::swap(a[i], a[j]);
            }
            for (size_t len = 2; len <= n; len <<= 1) {
                double ang = -2.0 * 3.14159265358979323846 / static_cast<double>(len);
                std::complex<double> wlen(std::cos(ang), std::sin(ang));
                for (size_t i = 0; i < n; i += len) {
                    std::complex<double> w(1.0, 0.0);
                    for (size_t j = 0; j < len / 2; ++j) {
                        auto u = a[i + j];
                        auto v = a[i + j + len / 2] * w;
                        a[i + j] = u + v;
                        a[i + j + len / 2] = u - v;
                        w *= wlen;
                    }
                }
            }
            std::vector<double> mag(n / 2);
            for (size_t i = 0; i < n / 2; ++i) mag[i] = std::abs(a[i]);
            return mag;
        };
        Value samples = Value::array();
        for (const auto& pv : arr->asArray()) {
            if (!pv.isString()) return errOut("VALIDATION_INVALID_TYPE", "paths debe contener textos", "paths");
            std::string path = pv.asString();
            Value j = Value::object();
            j.set("path", Value::str(path));
            std::string canon;
            if (!pathAllowed(path, canon)) {
                j.set("ok", Value::boolean(false));
                j.set("error", Value::str("ruta fuera de los directorios permitidos"));
                samples.push(std::move(j));
                continue;
            }
            audio::AudioFileMeta meta = audio::probeAudioFile(canon, true);
            j.set("format", Value::str(meta.format));
            j.set("durationSeconds", Value::number(meta.durationSeconds));
            j.set("sampleRate", Value::integer(meta.sampleRate));
            j.set("channels", Value::integer(meta.channels));
            if (!meta.decodedOk || meta.decoded.frames() <= 0) {
                j.set("ok", Value::boolean(false));
                j.set("error", Value::str(meta.error.empty() ? "sin decodificacion en este motor" : meta.error));
                samples.push(std::move(j));
                continue;
            }
            const audio::WavData& w = meta.decoded;
            const int64_t frames = w.frames();
            const int sr = std::max(1, w.sampleRate);
            std::vector<double> mono(static_cast<size_t>(frames), 0.0);
            for (int64_t i = 0; i < frames; ++i) {
                double acc = 0;
                for (int cch = 0; cch < w.channels; ++cch)
                    acc += w.samples[static_cast<size_t>(i) * static_cast<size_t>(w.channels) + static_cast<size_t>(cch)];
                mono[static_cast<size_t>(i)] = acc / std::max(1, w.channels);
            }
            double peak = 0, sumSq = 0;
            int64_t ipk = 0, crossings = 0;
            for (int64_t i = 0; i < frames; ++i) {
                double av = std::fabs(mono[static_cast<size_t>(i)]);
                if (av > peak) { peak = av; ipk = i; }
                sumSq += mono[static_cast<size_t>(i)] * mono[static_cast<size_t>(i)];
                if (i > 0 && ((mono[static_cast<size_t>(i - 1)] < 0 && mono[static_cast<size_t>(i)] >= 0) ||
                              (mono[static_cast<size_t>(i - 1)] > 0 && mono[static_cast<size_t>(i)] <= 0)))
                    ++crossings;
            }
            double rms = frames > 0 ? std::sqrt(sumSq / static_cast<double>(frames)) : 0.0;
            double crestDb = (peak > 0 && rms > 0) ? 20.0 * std::log10(peak / rms) : 0.0;
            int64_t i90 = ipk;
            for (int64_t i = 0; i < frames; ++i)
                if (std::fabs(mono[static_cast<size_t>(i)]) >= 0.9 * peak) { i90 = i; break; }
            double attackMs = 1000.0 * static_cast<double>(i90) / sr;
            double decay20Ms = 1000.0 * static_cast<double>(frames - ipk) / sr;
            {
                const int64_t win = 64;
                for (int64_t i = ipk; i < frames; ++i) {
                    double env = 0;
                    for (int64_t k = i; k < std::min(frames, i + win); ++k)
                        env = std::max(env, std::fabs(mono[static_cast<size_t>(k)]));
                    if (env < 0.1 * peak) { decay20Ms = 1000.0 * static_cast<double>(i - ipk) / sr; break; }
                }
            }
            // Transitorios por novedad de energia (ventanas 10 ms / hop 5 ms).
            int64_t transientCount = 0;
            {
                const int64_t win = std::max<int64_t>(1, sr / 100), hop = std::max<int64_t>(1, sr / 200);
                std::vector<double> en;
                for (int64_t s0 = 0; s0 + win <= frames; s0 += hop) {
                    double e = 0;
                    for (int64_t k = s0; k < s0 + win; ++k) e += mono[static_cast<size_t>(k)] * mono[static_cast<size_t>(k)];
                    en.push_back(e / static_cast<double>(win));
                }
                if (en.size() > 2) {
                    std::vector<double> nov(en.size(), 0.0);
                    for (size_t i = 1; i < en.size(); ++i) nov[i] = std::max(0.0, en[i] - en[i - 1]);
                    double mean = 0;
                    for (double e : nov) mean += e;
                    mean /= static_cast<double>(nov.size());
                    double var = 0;
                    for (double e : nov) var += (e - mean) * (e - mean);
                    double sd = std::sqrt(var / static_cast<double>(nov.size()));
                    double thr = mean + 2.5 * sd;
                    for (size_t i = 1; i < nov.size(); ++i)
                        if (nov[i] > thr) ++transientCount;
                }
            }
            // Bandas + centroide (FFT de los primeros 4096 mono con Hann).
            double lowR = 0, midR = 0, highR = 0, centroid = 0;
            {
                const size_t N = 4096;
                std::vector<double> seg(N, 0.0);
                size_t take = std::min<size_t>(N, mono.size());
                for (size_t i = 0; i < take; ++i) {
                    double winv = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979323846 * static_cast<double>(i) / static_cast<double>(N - 1));
                    seg[i] = mono[i] * winv;
                }
                auto mag = fftMag(seg);
                double tot = 0, wsum = 0, lo = 0, mid = 0, hi = 0;
                for (size_t b = 0; b < mag.size(); ++b) {
                    double f = static_cast<double>(b) * sr / static_cast<double>(N);
                    tot += mag[b];
                    wsum += f * mag[b];
                    if (f < 150) lo += mag[b];
                    else if (f < 4000) mid += mag[b];
                    else hi += mag[b];
                }
                if (tot > 0) {
                    lowR = lo / tot; midR = mid / tot; highR = hi / tot;
                    centroid = wsum / tot;
                }
            }
            double dur = meta.durationSeconds;
            double zcr = frames > 0 ? static_cast<double>(crossings) * sr / static_cast<double>(frames) : 0.0;
            j.set("ok", Value::boolean(true));
            j.set("peak", Value::number(peak));
            j.set("rms", Value::number(rms));
            j.set("crestDb", Value::number(crestDb));
            j.set("attackMs", Value::number(attackMs));
            j.set("decay20Ms", Value::number(decay20Ms));
            j.set("centroidHz", Value::number(centroid));
            j.set("lowRatio", Value::number(lowR));
            j.set("midRatio", Value::number(midR));
            j.set("highRatio", Value::number(highR));
            j.set("zeroCrossingRate", Value::number(zcr));
            j.set("transientCount", Value::integer(transientCount));
            // Rol sugerido: mandan los rasgos medidos; el nombre solo ajusta la confianza.
            struct RoleScore { const char* role; double score; };
            std::vector<RoleScore> scores = {
                {"kick", rangeScore(dur, 0.08, 0.6) * 0.3 + rangeScore(lowR, 0.25, 1.0) * 0.35 +
                            rangeScore(attackMs, 0, 60) * 0.2 + rangeScore(peak, 0.6, 1.01) * 0.15},
                {"bass", rangeScore(dur, 0.25, 3.0) * 0.3 + rangeScore(lowR, 0.5, 1.0) * 0.4 +
                            rangeScore(centroid, 0, 800) * 0.3},
                {"snare", rangeScore(dur, 0.08, 0.5) * 0.3 + rangeScore(centroid, 1800, 6000) * 0.3 +
                            rangeScore(attackMs, 0, 30) * 0.2 + rangeScore(peak, 0.55, 1.01) * 0.2},
                {"clap", rangeScore(dur, 0.15, 1.5) * 0.3 + rangeScore(centroid, 1000, 5000) * 0.3 +
                           rangeScore(decay20Ms, 80, 1500) * 0.25 + rangeScore(attackMs, 0, 60) * 0.15},
                {"chat", rangeScore(dur, 0.0, 0.25) * 0.4 + rangeScore(centroid, 4500, 16000) * 0.4 +
                           rangeScore(peak, 0.3, 1.01) * 0.2},
                {"ohat", rangeScore(dur, 0.25, 1.5) * 0.4 + rangeScore(centroid, 4000, 16000) * 0.4 +
                           rangeScore(peak, 0.25, 1.01) * 0.2},
                {"shaker", rangeScore(dur, 0.08, 0.6) * 0.3 + rangeScore(centroid, 4500, 16000) * 0.35 +
                             rangeScore(attackMs, 5, 120) * 0.2 + rangeScore(peak, 0.2, 1.01) * 0.15},
                {"perc", rangeScore(dur, 0.02, 0.3) * 0.35 + rangeScore(centroid, 600, 4500) * 0.35 +
                           rangeScore(peak, 0.35, 1.01) * 0.3},
                {"crash", rangeScore(dur, 0.8, 4.0) * 0.45 + rangeScore(centroid, 3500, 14000) * 0.35 +
                            rangeScore(peak, 0.25, 0.95) * 0.2},
            };
            const RoleScore* best = nullptr;
            for (const auto& rs : scores)
                if (!best || rs.score > best->score) best = &rs;
            std::string lowPath = path;
            for (char& ch : lowPath) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            double conf = best ? best->score : 0.0;
            if (best) {
                std::string roleName = best->role;
                bool nameMatch = lowPath.find(roleName) != std::string::npos ||
                                 (roleName == "chat" && lowPath.find("hat") != std::string::npos) ||
                                 (roleName == "kick" && lowPath.find("bom") != std::string::npos);
                if (nameMatch) conf = std::min(1.0, conf + 0.15);
                else conf = std::max(0.0, conf - 0.1);
                j.set("suggestedRole", Value::str(roleName));
            } else {
                j.set("suggestedRole", Value::str("unknown"));
            }
            j.set("roleConfidence", Value::number(conf));
            samples.push(std::move(j));
        }
        Value j = Value::object();
        j.set("samples", std::move(samples));
        return okOut(std::move(j));
    }
    if (name == "analysis.transients" || name == "analysis.stereo") {
        std::string path;
        if (auto e = reqStr(params, "path", path)) return errOut(*e);
        std::string canon;
        if (!pathAllowed(path, canon))
            return errOut("PERMISSION_DENIED", "path fuera de los directorios permitidos: " + path, "path");
        if (name == "analysis.stereo") {
            audio::StereoAnalysis sa = audio::analyzeStereo(canon);
            if (!sa.ok) return errOut("IO_ERROR", sa.error, "path");
            Value j = Value::object();
            j.set("correlation", Value::number(sa.correlation));
            j.set("midEnergyDb", Value::number(sa.midEnergyDb));
            j.set("sideEnergyDb", Value::number(sa.sideEnergyDb));
            j.set("widthRatio", Value::number(sa.widthRatio));
            j.set("frames", Value::integer(sa.frames));
            return okOut(std::move(j));
        }
        audio::WavData wav;
        std::string werr;
        if (!audio::readWav(canon, wav, werr)) return errOut("IO_ERROR", werr, "path");
        auto times = audio::detectTransients(wav);
        Value arr = Value::array();
        for (double t : times) arr.push(Value::number(t));
        Value j = Value::object();
        j.set("transients", std::move(arr));
        j.set("count", Value::integer(static_cast<int64_t>(times.size())));
        return okOut(std::move(j));
    }
    if (name == "audio.preview" || name == "audio.preview_stop" || name == "audio.preview_status") {
        if (name == "audio.preview_status") {
            Value j = Value::object();
            j.set("available", Value::boolean(static_cast<bool>(transport.previewPlay)));
            j.set("playing", Value::boolean(transport.previewIsPlaying ? transport.previewIsPlaying() : false));
            j.set("path", Value::str(lastPreviewPath_));
            return okOut(std::move(j));
        }
        if (name == "audio.preview_stop") {
            if (!ctx.simulate && transport.previewStop) transport.previewStop();
            return okOut(Value::object());
        }
        std::string src;
        if (auto e = reqStr(params, "path", src)) return errOut(*e);
        std::string canon;
        if (!pathAllowed(src, canon))
            return errOut("PERMISSION_DENIED", "path fuera de los directorios permitidos: " + src, "path");
        audio::WavData wav;
        std::string werr;
        if (!audio::readWav(canon, wav, werr)) return errOut("IO_ERROR", werr, "path");
        if (!ctx.simulate) {
            if (!transport.previewPlay) return errOut("TRANSPORT_ERROR", "sin motor de preview configurado en este proceso");
            if (auto perr = transport.previewPlay(canon)) return errOut("TRANSPORT_ERROR", *perr, "path");
            lastPreviewPath_ = canon;
        }
        Value j = Value::object();
        j.set("playing", Value::boolean(!ctx.simulate));
        j.set("path", Value::str(canon));
        j.set("durationSeconds", Value::number(wav.durationSeconds()));
        return okOut(std::move(j));
    }
    if (name == "audio.create_clip" || name == "audio.list_clips" || name == "audio.delete_clip") {
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        auto audioClipJson = [](const AudioClip& c) {
            Value cj = Value::object();
            cj.set("id", Value::integer(c.id));
            cj.set("name", Value::str(c.name));
            cj.set("startTick", Value::integer(c.startTick));
            cj.set("lengthTicks", Value::integer(c.lengthTicks));
            cj.set("sourcePath", Value::str(c.sourcePath));
            cj.set("offsetTicks", Value::integer(c.offsetTicks));
            cj.set("fadeInTicks", Value::integer(c.fadeInTicks));
            cj.set("fadeOutTicks", Value::integer(c.fadeOutTicks));
            return cj;
        };
        if (name == "audio.list_clips") {
            Value arr = Value::array();
            for (const auto& ac : t->audioClips) arr.push(audioClipJson(ac));
            return okOut(arr);
        }
        if (name == "audio.delete_clip") {
            int64_t cid = 0;
            if (auto e = reqInt(params, "clipId", cid, *spec)) return errOut(*e);
            for (size_t i = 0; i < t->audioClips.size(); ++i) {
                if (t->audioClips[i].id == cid) {
                    t->audioClips.erase(t->audioClips.begin() + static_cast<long>(i));
                    Value j = Value::object();
                    j.set("deletedClipId", Value::integer(cid));
                    return okOut(std::move(j));
                }
            }
            return errOut("NOT_FOUND", "clip de audio no encontrado", "clipId");
        }
        // audio.create_clip
        if (t->kind == TrackKind::Bus) return errOut("CONFLICT", "un bus no contiene clips", "trackId");
        std::string src;
        if (auto e = reqStr(params, "sourcePath", src)) return errOut(*e);
        std::string canon;
        if (!pathAllowed(src, canon))
            return errOut("PERMISSION_DENIED", "sourcePath fuera de los directorios permitidos: " + src, "sourcePath");
        audio::WavData wav;
        std::string werr;
        if (!audio::readWav(canon, wav, werr)) return errOut("IO_ERROR", werr, "sourcePath");
        std::string cname;
        int64_t start = 0, len = -1, off = 0;
        if (auto e = optStr(params, "name", cname)) return errOut(*e);
        if (cname.empty()) cname = fs::path(src).filename().string();
        if (auto e = optInt(params, "startTick", start)) return errOut(*e);
        if (auto e = optInt(params, "offsetTicks", off)) return errOut(*e);
        if (auto e = optInt(params, "lengthTicks", len)) return errOut(*e);
        if (len < 0) len = p.secondsToTicks(wav.durationSeconds());
        if (len <= 0) return errOut("VALIDATION_OUT_OF_RANGE", "lengthTicks debe ser > 0 (archivo vacío?)", "lengthTicks");
        AudioClip c;
        c.id = p.allocId(); c.name = cname; c.startTick = start; c.lengthTicks = len;
        // Se guarda la ruta tal cual la dio el cliente (relativa se resuelve
        // contra la carpeta del proyecto al renderizar/reproducir).
        c.sourcePath = src;
        c.offsetTicks = off;
        t->audioClips.push_back(std::move(c));
        return okOut(audioClipJson(t->audioClips.back()));
    }
    if (name == "transport.get") {
        Value j = Value::object();
        bool playing = transport.isPlaying ? transport.isPlaying() : false;
        int64_t pos = transport.positionTicks ? transport.positionTicks() : logicalPositionTick_;
        j.set("playing", Value::boolean(playing));
        j.set("positionTick", Value::integer(pos));
        j.set("tempoBpm", Value::number(p.tempoBpm));
        j.set("timeSignatureNumerator", Value::integer(p.timeSigNumerator));
        j.set("timeSignatureDenominator", Value::integer(p.timeSigDenominator));
        j.set("loopEndTick", Value::integer(p.loopEndTick));
        j.set("masterGainDb", Value::number(p.masterGainDb));
        j.set("projectEndTick", Value::integer(p.projectEndTick()));
        j.set("sampleRate", Value::integer(transport.sampleRate ? transport.sampleRate() : p.sampleRate));
        return okOut(std::move(j));
    }
    if (name == "transport.set_tempo") {
        const Value* v = params.find("bpm");
        if (!v) return errOut("VALIDATION_MISSING_FIELD", "falta bpm", "bpm");
        if (!v->isNumber()) return errOut("VALIDATION_INVALID_TYPE", "bpm debe ser número", "bpm");
        double bpm = v->asDouble();
        if (!rangeCheckNum(bpm, 20, 300, "bpm", err)) return errOut(err);
        p.tempoBpm = bpm;
        Value j = Value::object();
        j.set("tempoBpm", Value::number(bpm));
        return okOut(std::move(j));
    }
    if (name == "transport.set_position") {
        int64_t tick = 0;
        if (auto e = reqInt(params, "tick", tick, *spec)) return errOut(*e);
        if (tick < 0) return errOut("VALIDATION_OUT_OF_RANGE", "tick negativo", "tick");
        logicalPositionTick_ = tick;
        if (transport.seekTicks) transport.seekTicks(tick);
        Value j = Value::object();
        j.set("positionTick", Value::integer(tick));
        return okOut(std::move(j));
    }
    if (name == "transport.play") {
        if (!transport.play)
            return errOut("TRANSPORT_ERROR", "no hay motor de audio adjunto (sin dispositivo o en modo test)");
        if (auto e = transport.play()) return errOut("TRANSPORT_ERROR", *e);
        Value j = Value::object();
        j.set("playing", Value::boolean(true));
        return okOut(std::move(j));
    }
    if (name == "transport.stop") {
        if (transport.stop) transport.stop();
        Value j = Value::object();
        j.set("playing", Value::boolean(false));
        return okOut(std::move(j));
    }
    if (name == "mixer.get_channel") {
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        Value j = Value::object();
        j.set("trackId", Value::integer(t->id));
        j.set("name", Value::str(t->name));
        j.set("gainDb", Value::number(t->gainDb));
        j.set("gainLinear", Value::number(dbToGain(t->gainDb)));
        j.set("pan", Value::number(t->pan));
        j.set("mute", Value::boolean(t->mute));
        j.set("solo", Value::boolean(t->solo));
        return okOut(std::move(j));
    }
    if (name == "mixer.set_master_gain") {
        const Value* v = params.find("gainDb");
        if (!v || !v->isNumber()) return errOut("VALIDATION_INVALID_TYPE", "gainDb numérico requerido", "gainDb");
        if (!rangeCheckNum(v->asDouble(), -60, 12, "gainDb", err)) return errOut(err);
        p.masterGainDb = v->asDouble();
        Value j = Value::object();
        j.set("masterGainDb", Value::number(p.masterGainDb));
        return okOut(std::move(j));
    }
    if (name == "mixer.set_gain_db" || name == "mixer.set_pan" || name == "mixer.set_mute" || name == "mixer.set_solo") {
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        if (name == "mixer.set_gain_db") {
            const Value* v = params.find("gainDb");
            if (!v || !v->isNumber()) return errOut("VALIDATION_INVALID_TYPE", "gainDb numérico requerido", "gainDb");
            if (!rangeCheckNum(v->asDouble(), -60, 24, "gainDb", err)) return errOut(err);
            t->gainDb = v->asDouble();
        } else if (name == "mixer.set_pan") {
            const Value* v = params.find("pan");
            if (!v || !v->isNumber()) return errOut("VALIDATION_INVALID_TYPE", "pan numérico requerido", "pan");
            if (!rangeCheckNum(v->asDouble(), -1, 1, "pan", err)) return errOut(err);
            t->pan = v->asDouble();
        } else if (name == "mixer.set_mute") {
            bool m = false;
            if (auto e = optBool(params, "mute", m)) return errOut(*e);
            if (!params.has("mute")) return errOut("VALIDATION_MISSING_FIELD", "falta mute", "mute");
            t->mute = m;
        } else {
            bool s = false;
            if (auto e = optBool(params, "solo", s)) return errOut(*e);
            if (!params.has("solo")) return errOut("VALIDATION_MISSING_FIELD", "falta solo", "solo");
            t->solo = s;
        }
        Value j = Value::object();
        j.set("trackId", Value::integer(t->id));
        j.set("gainDb", Value::number(t->gainDb));
        j.set("pan", Value::number(t->pan));
        j.set("mute", Value::boolean(t->mute));
        j.set("solo", Value::boolean(t->solo));
        return okOut(std::move(j));
    }
    if (name == "render.offline") {
        if (!ctx.hasPermission("file"))
            return errOut("PERMISSION_DENIED", "render.offline exige además el permiso 'file' (ruta de salida)");
        std::string outPath;
        if (auto e = reqStr(params, "outputPath", outPath)) return errOut(*e);
        std::string canon;
        if (!pathAllowed(outPath, canon))
            return errOut("PERMISSION_DENIED", "outputPath fuera de los directorios permitidos: " + outPath, "outputPath");
        audio::RenderOptions opt;
        opt.sampleRate = p.sampleRate;
        opt.channels = 2;
        int64_t v64 = 0;
        if (auto e = optInt(params, "sampleRate", v64)) return errOut(*e);
        if (params.has("sampleRate")) {
            if (!rangeCheckInt(v64, 8000, 384000, "sampleRate", err)) return errOut(err);
            opt.sampleRate = static_cast<int>(v64);
        }
        int64_t startT = 0, endT = -1;
        if (auto e = optInt(params, "startTick", startT)) return errOut(*e);
        if (auto e = optInt(params, "endTick", endT)) return errOut(*e);
        opt.startTick = startT;
        opt.endTick = endT;
        bool norm = false;
        if (auto e = optBool(params, "normalize", norm)) return errOut(*e);
        opt.normalize = norm;
        std::string bd = "pcm16";
        if (auto e = optStr(params, "bitDepth", bd)) return errOut(*e);
        if (!audio::parseBitDepth(bd, opt.bitDepth))
            return errOut("VALIDATION_OUT_OF_RANGE", "bitDepth debe ser pcm16|pcm24|float32", "bitDepth");
        std::string baseDir = projectDirString();
        audio::RenderResult rr = audio::renderProject(p, opt, baseDir);
        if (!rr.ok) return errOut("IO_ERROR", "render: " + rr.error);
        Value j = Value::object();
        j.set("stats", statsToJson(rr.stats));
        j.set("bitDepth", Value::str(audio::toString(opt.bitDepth)));
        j.set("outputPath", Value::str(canon));
        if (!ctx.simulate) {
            std::string werr;
            if (!audio::writeWav(canon, rr.samples.data(), rr.stats.frames, opt.channels, opt.sampleRate, opt.bitDepth, werr))
                return errOut("IO_ERROR", werr, "outputPath");
            hasLastRender_ = true;
            lastRenderStats_ = statsToJson(rr.stats);
            lastRenderStats_.set("outputPath", Value::str(canon));
            lastRenderStats_.set("bitDepth", Value::str(audio::toString(opt.bitDepth)));
        }
        return okOut(std::move(j));
    }
    if (name == "render.master") {
        if (!ctx.hasPermission("file"))
            return errOut("PERMISSION_DENIED", "render.master exige además el permiso 'file' (ruta de salida)");
        std::string outPath;
        if (auto e = reqStr(params, "outputPath", outPath)) return errOut(*e);
        std::string canon;
        if (!pathAllowed(outPath, canon))
            return errOut("PERMISSION_DENIED", "outputPath fuera de los directorios permitidos: " + outPath, "outputPath");
        double targetLufs = -14.0, ceilingDbTp = -1.0;
        if (auto e = optNum(params, "targetLufs", targetLufs)) return errOut(*e);
        if (auto e = optNum(params, "ceilingDbTp", ceilingDbTp)) return errOut(*e);
        if (!(targetLufs >= -40.0 && targetLufs <= 0.0))
            return errOut("VALIDATION_OUT_OF_RANGE", "targetLufs fuera de -40..0", "targetLufs");
        if (!(ceilingDbTp >= -12.0 && ceilingDbTp <= 0.0))
            return errOut("VALIDATION_OUT_OF_RANGE", "ceilingDbTp fuera de -12..0", "ceilingDbTp");
        audio::RenderOptions opt;
        opt.sampleRate = p.sampleRate;
        opt.channels = 2;
        int64_t v64 = 0;
        if (auto e = optInt(params, "sampleRate", v64)) return errOut(*e);
        if (params.has("sampleRate")) {
            if (!rangeCheckInt(v64, 8000, 384000, "sampleRate", err)) return errOut(err);
            opt.sampleRate = static_cast<int>(v64);
        }
        std::string bd = "pcm16";
        if (auto e = optStr(params, "bitDepth", bd)) return errOut(*e);
        if (!audio::parseBitDepth(bd, opt.bitDepth))
            return errOut("VALIDATION_OUT_OF_RANGE", "bitDepth debe ser pcm16|pcm24|float32", "bitDepth");
        std::string baseDir = projectDirString();
        audio::RenderResult rr = audio::renderProject(p, opt, baseDir);
        if (!rr.ok) return errOut("IO_ERROR", "render: " + rr.error);
        int sr = opt.sampleRate;
        audio::LoudnessResult before = audio::measureLoudness(rr.samples.data(), rr.stats.frames, 2, sr);
        double lufsBefore = before.hasSignal ? before.integratedLufs : -70.0;
        double gainDb = 0.0;
        if (before.hasSignal && std::isfinite(before.integratedLufs))
            gainDb = std::max(-24.0, std::min(24.0, targetLufs - before.integratedLufs));
        if (gainDb != 0.0) {
            float g = static_cast<float>(dbToGain(gainDb));
            for (auto& smp : rr.samples) smp *= g;
        }
        // Limiter de techo true-peak (algoritmo compartido dawdsp).
        {
            auto limiter = daw::dsp::createEffectProcessor("limiter", sr, 2,
                {{"thresholdDb", ceilingDbTp}, {"ceilingDb", ceilingDbTp}, {"releaseMs", 30.0}, {"makeupDb", 0.0}});
            if (limiter) limiter->process(rr.samples.data(), static_cast<int>(rr.stats.frames), 2);
        }
        audio::LoudnessResult after = audio::measureLoudness(rr.samples.data(), rr.stats.frames, 2, sr);
        // Dither triangular (TPDF) antes de cuantizar, salvo float32.
        if (opt.bitDepth != audio::BitDepth::Float32) {
            double step = opt.bitDepth == audio::BitDepth::Pcm16 ? (1.0 / 32768.0) : (1.0 / 8388608.0);
            std::mt19937 rng(12345u);
            std::uniform_real_distribution<double> uni(0.0, 1.0);
            for (auto& smp : rr.samples) {
                double tri = (uni(rng) - uni(rng)) * step;
                smp = static_cast<float>(smp + tri);
            }
        }
        Value j = Value::object();
        j.set("outputPath", Value::str(canon));
        j.set("frames", Value::integer(rr.stats.frames));
        j.set("durationSeconds", Value::number(rr.stats.durationSeconds));
        j.set("gainAppliedDb", Value::number(gainDb));
        j.set("lufsBefore", Value::number(lufsBefore));
        j.set("lufsAfter", Value::number(after.hasSignal ? after.integratedLufs : -70.0));
        j.set("truePeakBeforeDbTp", Value::number(before.truePeakDbTp));
        j.set("truePeakAfterDbTp", Value::number(after.truePeakDbTp));
        j.set("targetLufs", Value::number(targetLufs));
        j.set("ceilingDbTp", Value::number(ceilingDbTp));
        if (!ctx.simulate) {
            std::string werr;
            if (!audio::writeWav(canon, rr.samples.data(), rr.stats.frames, opt.channels, opt.sampleRate, opt.bitDepth, werr))
                return errOut("IO_ERROR", werr, "outputPath");
            hasLastRender_ = true;
            lastRenderStats_ = statsToJson(rr.stats);
            lastRenderStats_.set("outputPath", Value::str(canon));
            lastRenderStats_.set("mastered", Value::boolean(true));
        }
        return okOut(std::move(j));
    }
    if (name == "analysis.project_summary") {
        int64_t noteCount = 0, midiClips = 0, audioClips = 0;
        for (const auto& t : p.tracks) {
            midiClips += static_cast<int64_t>(t.midiClips.size());
            audioClips += static_cast<int64_t>(t.audioClips.size());
            for (const auto& c : t.midiClips) noteCount += static_cast<int64_t>(c.notes.size());
        }
        double secs = p.ticksToSeconds(p.projectEndTick());
        Value j = Value::object();
        j.set("trackCount", Value::integer(static_cast<int64_t>(p.tracks.size())));
        j.set("midiClipCount", Value::integer(midiClips));
        j.set("audioClipCount", Value::integer(audioClips));
        j.set("noteCount", Value::integer(noteCount));
        j.set("durationSeconds", Value::number(secs));
        j.set("notesPerSecond", Value::number(secs > 0 ? static_cast<double>(noteCount) / secs : 0.0));
        j.set("projectEndTick", Value::integer(p.projectEndTick()));
        Value perTrack = Value::array();
        for (const auto& t : p.tracks) {
            Value pt = Value::object();
            int64_t notes = 0;
            for (const auto& c : t.midiClips) notes += static_cast<int64_t>(c.notes.size());
            pt.set("trackId", Value::integer(t.id));
            pt.set("name", Value::str(t.name));
            pt.set("noteCount", Value::integer(notes));
            pt.set("active", Value::boolean(notes > 0 || !t.audioClips.empty()));
            pt.set("mute", Value::boolean(t.mute));
            pt.set("solo", Value::boolean(t.solo));
            perTrack.push(std::move(pt));
        }
        j.set("perTrack", std::move(perTrack));
        return okOut(std::move(j));
    }
    if (name == "music.evaluate") {
        // Evaluacion musical sobre el MIDI real del proyecto (+ ultimo render si existe).
        // Umbrales: detectores de problemas groseros/repetitivos, no un veredicto artistico.
        const int64_t barTicks = 960LL * std::max(1, p.timeSigNumerator) * 4 / std::max(1, p.timeSigDenominator);
        auto lowerOf = [](std::string s) {
            for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return s;
        };
        Value issues = Value::array();
        auto addIssue = [&](const std::string& code, const std::string& severity, const std::string& msg, int64_t tid) {
            Value j = Value::object();
            j.set("code", Value::str(code));
            j.set("severity", Value::str(severity));
            j.set("message", Value::str(msg));
            j.set("trackId", Value::integer(tid));
            issues.push(std::move(j));
        };
        Value perTrack = Value::array();
        int64_t totalNotes = 0;
        std::vector<int64_t> kickOnsets;
        std::vector<std::pair<int64_t, int64_t>> bassOnsets; // (inicio, duracion)
        int64_t firstBassTrack = 0;
        int64_t projectBars = 1;
        for (const auto& t : p.tracks) {
            if (t.kind != TrackKind::Midi) continue;
            struct Ev { int64_t absStart; int pitch; };
            std::vector<Ev> evs;
            int64_t maxEnd = 0;
            for (const auto& c : t.midiClips) {
                maxEnd = std::max(maxEnd, c.startTick + c.lengthTicks);
                for (const auto& n : c.notes) {
                    int64_t absStart = c.startTick + n.startTick;
                    evs.push_back({absStart, n.pitch});
                    maxEnd = std::max(maxEnd, absStart + n.lengthTicks);
                }
            }
            totalNotes += static_cast<int64_t>(evs.size());
            int64_t bars = evs.empty() ? 0 : std::max<int64_t>(1, (maxEnd + barTicks - 1) / barTicks);
            projectBars = std::max(projectBars, bars);
            std::string lname = lowerOf(t.name);
            std::string ikind;
            if (t.instrument) ikind = lowerOf(t.instrument->kind);
            bool isSampler = ikind.rfind("dawai.sampler", 0) == 0;
            // En baterias el loop repetitivo es idiomatico (dembow): se reporta la
            // metrica, pero no se emite como problema de densidad/repeticion/monotonia.
            bool isDrum = isSampler || ikind.find("drum") != std::string::npos;
            bool isKickName = lname.find("kick") != std::string::npos || lname.find("bom") != std::string::npos;
            bool isBassName = lname.find("bass") != std::string::npos || lname.find("bajo") != std::string::npos ||
                              lname.find("sub") != std::string::npos;
            bool isBassInst = ikind.find("bass") != std::string::npos || ikind.find("sub-bass") != std::string::npos;
            if (isKickName)
                for (const auto& e : evs) kickOnsets.push_back(e.absStart);
            if ((isBassName || isBassInst) && !evs.empty()) {
                if (firstBassTrack == 0) firstBassTrack = t.id;
                for (const auto& c : t.midiClips)
                    for (const auto& n : c.notes)
                        bassOnsets.push_back({c.startTick + n.startTick, n.lengthTicks});
            }
            // Firma ritmica por compas (paso 16avo + clase de altura) y ocupacion.
            std::vector<std::set<std::pair<int64_t, int>>> sigs;
            std::vector<int64_t> barNoteCount;
            std::set<int> pitchClasses;
            if (bars > 0) {
                sigs.assign(static_cast<size_t>(bars), {});
                barNoteCount.assign(static_cast<size_t>(bars), 0);
                for (const auto& e : evs) {
                    int64_t b = std::min<int64_t>(bars - 1, e.absStart / barTicks);
                    int64_t inBar = e.absStart - b * barTicks;
                    int64_t step16 = inBar * 16 / barTicks;
                    int pc = ((e.pitch % 12) + 12) % 12;
                    sigs[static_cast<size_t>(b)].insert({step16, pc});
                    barNoteCount[static_cast<size_t>(b)]++;
                    pitchClasses.insert(pc);
                }
            }
            int64_t emptyBars = 0;
            for (int64_t cnum : barNoteCount) if (cnum == 0) ++emptyBars;
            double repetition = 0.0;
            {
                int64_t pairs = 0, same = 0;
                for (size_t b = 1; b < sigs.size(); ++b) {
                    if (!sigs[b - 1].empty() && !sigs[b].empty()) {
                        ++pairs;
                        if (sigs[b - 1] == sigs[b]) ++same;
                    }
                }
                repetition = pairs > 0 ? static_cast<double>(same) / static_cast<double>(pairs) : 0.0;
            }
            double notesPerBar = bars > 0 ? static_cast<double>(evs.size()) / static_cast<double>(bars) : 0.0;
            Value pt = Value::object();
            pt.set("trackId", Value::integer(t.id));
            pt.set("name", Value::str(t.name));
            pt.set("notes", Value::integer(static_cast<int64_t>(evs.size())));
            pt.set("bars", Value::integer(bars));
            pt.set("notesPerBar", Value::number(notesPerBar));
            pt.set("emptyBars", Value::integer(emptyBars));
            pt.set("repetitionRatio", Value::number(repetition));
            pt.set("pitchClasses", Value::integer(static_cast<int64_t>(pitchClasses.size())));
            pt.set("isSampler", Value::boolean(isSampler));
            perTrack.push(std::move(pt));
            if (!isDrum && !evs.empty() && bars >= 4 && repetition > 0.8)
                addIssue("REPETITION_EXCESSIVE", "warning",
                         "compases adyacentes casi identicos (ratio " + std::to_string(repetition) + ") en " + t.name, t.id);
            if (!isDrum && notesPerBar > 48.0)
                addIssue("DENSITY_HIGH", "high",
                         "densidad de " + std::to_string(static_cast<int64_t>(notesPerBar)) + " notas/compas en " + t.name, t.id);
            if (!isSampler && bars >= 4 && static_cast<double>(emptyBars) / static_cast<double>(bars) > 0.5)
                addIssue("EMPTY_BARS", "warning",
                         "mas de la mitad de los compases vacios en " + t.name, t.id);
            if (!isDrum && evs.size() > 16 && pitchClasses.size() <= 2)
                addIssue("MONOTONE_PITCH", "warning",
                         "solo " + std::to_string(pitchClasses.size()) + " clases de altura en " + t.name, t.id);
        }
        // Solape kick-bajo: bajo sostenido SIN hueco sobre el kick enmascara el grave.
        // (Bombo+sub alineados con hueco >= 1 semicorchea son la coordinacion
        // canonica del corpus clasico y no cuentan: duracion > ~85% del tiempo.)
        int64_t overlaps = 0;
        for (const auto& bo : bassOnsets) {
            if (bo.second <= 800) continue;
            for (int64_t ko : kickOnsets) {
                if (std::llabs(bo.first - ko) <= 60) { ++overlaps; break; }
            }
        }
        if (overlaps >= 4)
            addIssue("KICK_BASS_OVERLAP", "high",
                     std::to_string(overlaps) + " notas largas de bajo coinciden con el kick (<=60 ticks)",
                     firstBassTrack);
        if (hasLastRender_) {
            const Value* pk = lastRenderStats_.find("peak");
            if (pk && pk->asDouble() > 1.0)
                addIssue("CLIPPING_RISK", "high",
                         "el ultimo render supera 0 dBFS (pico " + std::to_string(pk->asDouble()) + ")", 0);
        }
        int64_t highCount = 0;
        for (const auto& is2 : issues.asArray())
            if (is2.find("severity") && is2.find("severity")->asString() == "high") ++highCount;
        Value j = Value::object();
        j.set("totalNotes", Value::integer(totalNotes));
        j.set("bars", Value::integer(projectBars));
        j.set("tracks", std::move(perTrack));
        j.set("issues", issues);
        j.set("highIssueCount", Value::integer(highCount));
        j.set("issueCount", Value::integer(static_cast<int64_t>(j.find("issues")->asArray().size())));
        return okOut(std::move(j));
    }
    if (name == "analysis.render_stats") {
        if (!hasLastRender_) return errOut("INVALID_OPERATION", "aún no hay render en esta sesión");
        return okOut(lastRenderStats_);
    }
    if (name == "history.list") {
        Value j = Value::object();
        j.set("undoDepth", Value::integer(static_cast<int64_t>(undoStack_.size())));
        j.set("redoDepth", Value::integer(static_cast<int64_t>(redoStack_.size())));
        j.set("stateVersion", Value::integer(stateVersion_));
        return okOut(std::move(j));
    }
    if (name == "history.undo") {
        if (undoStack_.empty()) return errOut("INVALID_OPERATION", "nada que deshacer");
        auto prevParsed = json::parse(undoStack_.back());
        if (!prevParsed.value) return errOut("INVALID_OPERATION", "snapshot de historial corrupto");
        undoStack_.pop_back();
        std::string cur = json::stringify(snapshot());
        if (!restore(*prevParsed.value)) return errOut("INVALID_OPERATION", "snapshot de historial inválido");
        redoStack_.push_back(std::move(cur));
        Value j = Value::object();
        j.set("undoDepth", Value::integer(static_cast<int64_t>(undoStack_.size())));
        j.set("redoDepth", Value::integer(static_cast<int64_t>(redoStack_.size())));
        return okOut(std::move(j));
    }
    if (name == "history.redo") {
        if (redoStack_.empty()) return errOut("INVALID_OPERATION", "nada que rehacer");
        auto nextParsed = json::parse(redoStack_.back());
        if (!nextParsed.value) return errOut("INVALID_OPERATION", "snapshot de historial corrupto");
        redoStack_.pop_back();
        std::string cur = json::stringify(snapshot());
        if (!restore(*nextParsed.value)) return errOut("INVALID_OPERATION", "snapshot de historial inválido");
        undoStack_.push_back(std::move(cur));
        Value j = Value::object();
        j.set("undoDepth", Value::integer(static_cast<int64_t>(undoStack_.size())));
        j.set("redoDepth", Value::integer(static_cast<int64_t>(redoStack_.size())));
        return okOut(std::move(j));
    }
    // ---- Fase 2/4/7: automatización, sends, marcadores, regiones, grupos, clips, stems, análisis
    auto laneJson = [](const AutomationLane& l) {
        Value j = Value::object();
        j.set("id", Value::integer(l.id));
        j.set("trackId", Value::integer(l.trackId));
        j.set("target", Value::str(l.target));
        j.set("effectId", Value::integer(l.effectId));
        j.set("paramId", Value::integer(l.paramId));
        if (!l.key.empty()) j.set("key", Value::str(l.key));
        Value pts = Value::array();
        for (const auto& pt : l.points) {
            Value pj3 = Value::object();
            pj3.set("id", Value::integer(pt.id));
            pj3.set("tick", Value::integer(pt.tick));
            pj3.set("value", Value::number(pt.value));
            pj3.set("curve", Value::str(pt.curve));
            pts.push(std::move(pj3));
        }
        j.set("points", std::move(pts));
        return j;
    };
    auto findLane = [&](int64_t laneId) -> AutomationLane* {
        for (auto& l : p.automationLanes) if (l.id == laneId) return &l;
        return nullptr;
    };
    auto checkAutoValue = [&](const std::string& target, double v) -> std::optional<Outcome> {
        if (target == "gainDb" && !(v >= -60.0 && v <= 24.0))
            return errOut("VALIDATION_OUT_OF_RANGE", "valor gainDb fuera de -60..24", "value");
        if (target == "pan" && !(v >= -1.0 && v <= 1.0))
            return errOut("VALIDATION_OUT_OF_RANGE", "valor pan fuera de -1..1", "value");
        if ((target == "fxParam" || target == "fxgridParam" || target == "fxgridMacro") && !(v >= 0.0 && v <= 1.0))
            return errOut("VALIDATION_OUT_OF_RANGE", "valor normalizado fuera de 0..1", "value");
        if ((target == "masterGainDb" || target == "sendDb") && !(v >= -60.0 && v <= 12.0))
            return errOut("VALIDATION_OUT_OF_RANGE", "valor fuera de -60..12", "value");
        return std::nullopt;
    };

    if (name == "automation.list") {
        int64_t tid = -1;
        if (auto e = optInt(params, "trackId", tid)) return errOut(*e);
        Value arr = Value::array();
        for (const auto& l : p.automationLanes) if (tid < 0 || l.trackId == tid) arr.push(laneJson(l));
        return okOut(arr);
    }
    if (name == "automation.create") {
        int64_t tid = 0;
        std::string target;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        if (auto e = reqStr(params, "target", target)) return errOut(*e);
        Track* t = nullptr;
        if (!(tid == 0 && (target == "masterGainDb" || target == "fxgridParam" || target == "fxgridMacro"))) {
            if (auto o = needTrack(tid, t)) return *o;
        }
        if (target != "gainDb" && target != "pan" && target != "fxParam" &&
            target != "masterGainDb" && target != "sendDb" &&
            target != "fxgridParam" && target != "fxgridMacro")
            return errOut("VALIDATION_OUT_OF_RANGE", "target debe ser gainDb|pan|fxParam|masterGainDb|sendDb|fxgridParam|fxgridMacro", "target");
        int64_t effId = 0, prmId = 0;
        if (auto e = optInt(params, "effectId", effId)) return errOut(*e);
        if (auto e = optInt(params, "paramId", prmId)) return errOut(*e);
        std::string key;
        if (auto e = optStr(params, "key", key)) return errOut(*e);
        if (target == "sendDb") {
            const Track* bus = p.findTrack(effId);
            if (!bus) return errOut("NOT_FOUND", "bus no encontrado", "effectId");
            if (bus->kind != TrackKind::Bus) return errOut("CONFLICT", "sendDb debe referenciar un bus", "effectId");
            bool hasSend = false;
            for (const auto& snd : t->sends)
                if (snd.busTrackId == effId) hasSend = true;
            if (!hasSend) return errOut("CONFLICT", "crea primero el envio con mixer.create_send", "effectId");
        }
        if (target == "fxParam") {
            if (effId == 0) {
                if (!t->instrument || !(t->instrument->kind.rfind("vst3:", 0) == 0 || t->instrument->kind.rfind("clap:", 0) == 0 ||
                                        t->instrument->kind.rfind("dawai.", 0) == 0))
                    return errOut("CONFLICT", "fxParam de instrumento requiere instrumento VST3/CLAP/nativo", "effectId");
            } else {
                bool exists = false;
                for (const auto& e : t->effects) if (e.id == effId) exists = true;
                if (!exists) return errOut("NOT_FOUND", "efecto no encontrado en la pista", "effectId");
            }
            if (prmId < 0) return errOut("VALIDATION_OUT_OF_RANGE", "paramId negativo", "paramId");
        }
        if (target == "fxgridParam" || target == "fxgridMacro") {
            if (effId == 0) return errOut("VALIDATION_MISSING_FIELD", "fxgrid* requiere effectId del dispositivo", "effectId");
            const EffectDef* dev = nullptr;
            if (tid == 0) {
                for (const auto& e : p.masterEffects) if (e.id == effId) dev = &e;
            } else if (t) {
                for (const auto& e : t->effects) if (e.id == effId) dev = &e;
            }
            if (!dev || dev->kind != "fxgrid")
                return errOut("CONFLICT", "effectId debe referenciar un dispositivo FX Grid", "effectId");
            if (key.empty()) return errOut("VALIDATION_MISSING_FIELD", "fxgrid* requiere key", "key");
            const FxGridInstance* fx = findFxGrid(p, dev->fxGridId);
            if (!fx) return errOut("CONFLICT", "instancia FX Grid inexistente", "effectId");
            if (target == "fxgridMacro") {
                if (!findFxMacro(*fx, key)) return errOut("NOT_FOUND", "macro no encontrado: " + key, "key");
            } else {
                const daw::graph::NodeInstance* node = nullptr;
                std::string nid = key, pid;
                const size_t slash = key.find('/');
                if (slash == std::string::npos || slash == 0 || slash + 1 >= key.size())
                    return errOut("VALIDATION_OUT_OF_RANGE", "key debe ser nodeId/paramId", "key");
                nid = key.substr(0, slash); pid = key.substr(slash + 1);
                node = daw::graph::findNode(fx->graph.graph, nid);
                if (!node) return errOut("NOT_FOUND", "nodo no encontrado: " + nid, "key");
                daw::graph::NodeRegistry registry;
                const daw::graph::NodeDescriptor* d = registry.find(node->typeId, node->typeVersion);
                if (!d || !d->findParam(pid)) return errOut("NOT_FOUND", "parametro no encontrado: " + pid, "key");
            }
        }
        for (const auto& l : p.automationLanes) {
            if (l.trackId != tid || l.target != target) continue;
            if (target == "fxParam" || target == "sendDb") {
                if (l.effectId == effId && l.paramId == static_cast<uint32_t>(prmId))
                    return errOut("CONFLICT", "ya existe una lane para ese efecto/parametro/bus");
            } else if (target == "fxgridParam" || target == "fxgridMacro") {
                if (l.effectId == effId && l.key == key)
                    return errOut("CONFLICT", "ya existe una lane para ese dispositivo/clave");
            } else {
                return errOut("CONFLICT", "ya existe una lane para esta pista/target");
            }
        }
        AutomationLane lane;
        lane.id = p.allocId(); lane.trackId = tid; lane.target = target;
        lane.effectId = effId;
        lane.paramId = static_cast<uint32_t>(prmId);
        lane.key = key;
        p.automationLanes.push_back(std::move(lane));
        return okOut(laneJson(p.automationLanes.back()));
    }
    if (name == "automation.add_point" || name == "automation.update_point" ||
        name == "automation.delete_point" || name == "automation.delete_lane") {
        int64_t laneId = 0;
        if (auto e = reqInt(params, "laneId", laneId, *spec)) return errOut(*e);
        AutomationLane* lane = findLane(laneId);
        if (!lane) return errOut("NOT_FOUND", "lane no encontrada", "laneId");
        if (name == "automation.delete_lane") {
            for (size_t i = 0; i < p.automationLanes.size(); ++i)
                if (p.automationLanes[i].id == laneId) p.automationLanes.erase(p.automationLanes.begin() + static_cast<long>(i));
            Value j = Value::object();
            j.set("deletedLaneId", Value::integer(laneId));
            return okOut(std::move(j));
        }
        if (name == "automation.add_point") {
            int64_t tick = 0;
            const Value* vv = params.find("value");
            if (!vv || !vv->isNumber()) return errOut("VALIDATION_INVALID_TYPE", "value numérico requerido", "value");
            if (auto e = reqInt(params, "tick", tick, *spec)) return errOut(*e);
            if (tick < 0) return errOut("VALIDATION_OUT_OF_RANGE", "tick negativo", "tick");
            if (auto o = checkAutoValue(lane->target, vv->asDouble())) return *o;
            std::string curve = "linear";
            if (auto e = optStr(params, "curve", curve)) return errOut(*e);
            if (curve != "linear" && curve != "smooth" && curve != "step") return errOut("VALIDATION_OUT_OF_RANGE", "curve debe ser linear|smooth|step", "curve");
            for (const auto& pt : lane->points)
                if (pt.tick == tick) return errOut("CONFLICT", "ya hay un punto en ese tick", "tick");
            AutomationPoint pt;
            pt.id = p.allocId(); pt.tick = tick; pt.value = vv->asDouble(); pt.curve = curve;
            auto it = std::lower_bound(lane->points.begin(), lane->points.end(), tick,
                                       [](const AutomationPoint& a, int64_t t) { return a.tick < t; });
            lane->points.insert(it, pt);
            return okOut(laneJson(*lane));
        }
        int64_t pointId = 0;
        if (auto e = reqInt(params, "pointId", pointId, *spec)) return errOut(*e);
        AutomationPoint* found = nullptr;
        for (auto& pt : lane->points) if (pt.id == pointId) found = &pt;
        if (!found) return errOut("NOT_FOUND", "punto no encontrado", "pointId");
        if (name == "automation.delete_point") {
            lane->points.erase(std::remove_if(lane->points.begin(), lane->points.end(),
                                              [&](const AutomationPoint& a) { return a.id == pointId; }),
                               lane->points.end());
            return okOut(laneJson(*lane));
        }
        // update_point
        int64_t tick = found->tick;
        if (auto e = optInt(params, "tick", tick)) return errOut(*e);
        if (tick < 0) return errOut("VALIDATION_OUT_OF_RANGE", "tick negativo", "tick");
        double val = found->value;
        if (params.has("value")) {
            const Value* vv = params.find("value");
            if (!vv->isNumber()) return errOut("VALIDATION_INVALID_TYPE", "value debe ser número", "value");
            val = vv->asDouble();
        }
        if (auto o = checkAutoValue(lane->target, val)) return *o;
        std::string curve = found->curve;
        if (auto e = optStr(params, "curve", curve)) return errOut(*e);
        if (curve != "linear" && curve != "smooth" && curve != "step") return errOut("VALIDATION_OUT_OF_RANGE", "curve debe ser linear|smooth|step", "curve");
        for (const auto& pt : lane->points)
            if (pt.id != pointId && pt.tick == tick) return errOut("CONFLICT", "ya hay un punto en ese tick", "tick");
        found->tick = tick; found->value = val; found->curve = curve;
        std::sort(lane->points.begin(), lane->points.end(),
                  [](const AutomationPoint& a, const AutomationPoint& b) { return a.tick < b.tick; });
        return okOut(laneJson(*lane));
    }
    if (name == "mixer.create_send" || name == "mixer.list_sends" ||
        name == "mixer.update_send" || name == "mixer.delete_send") {
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        syncLegacyProjectionsFromRouting(p);
        auto sendsJson = [&](const Track& tr) {
            Value arr = Value::array();
            for (const auto& snd : tr.sends) {
                Value sj = Value::object();
                sj.set("busTrackId", Value::integer(snd.busTrackId));
                sj.set("gainDb", Value::number(snd.gainDb));
                arr.push(std::move(sj));
            }
            return arr;
        };
        if (name == "mixer.list_sends") return okOut(sendsJson(*t));
        int64_t busId = 0;
        if (auto e = reqInt(params, "busTrackId", busId, *spec)) return errOut(*e);
        const std::string srcNodeId = trackNodeIdFor(p, tid);
        const std::string dstNodeId = trackNodeIdFor(p, busId);
        auto findSendConn = [&]() -> RoutingConnection* {
            for (auto& c : p.routing.connections) {
                if (c.kind == RoutingConnectionKind::Send && c.sourceNodeId == srcNodeId && c.targetNodeId == dstNodeId)
                    return &c;
            }
            return nullptr;
        };
        if (name == "mixer.create_send") {
            const Track* bus = p.findTrack(busId);
            if (!bus) return errOut("NOT_FOUND", "bus no encontrado", "busTrackId");
            if (bus->kind != TrackKind::Bus) return errOut("CONFLICT", "el destino de un send debe ser un bus", "busTrackId");
            if (busId == tid) return errOut("CONFLICT", "una pista no puede enviarse a si misma", "busTrackId");
            if (findSendConn()) return errOut("CONFLICT", "send duplicado a ese bus");
            double gdb = 0.0;
            if (auto e = optNum(params, "gainDb", gdb)) return errOut(*e);
            if (!rangeCheckNum(gdb, -60, 12, "gainDb", err)) return errOut(err);
            RoutingConnection c;
            c.id = "send." + std::to_string(tid) + "." + std::to_string(busId);
            if (findRoutingConnection(p.routing, c.id)) c.id = nextConnectionId(p.routing, "route");
            c.sourceNodeId = srcNodeId;
            c.targetNodeId = dstNodeId;
            c.kind = RoutingConnectionKind::Send;
            c.gainDb = gdb;
            c.enabled = true;
            c.sendMode = RoutingSendMode::PostFader;
            p.routing.connections.push_back(std::move(c));
            syncLegacyProjectionsFromRouting(p);
            return okOut(sendsJson(*t));
        }
        RoutingConnection* conn = findSendConn();
        if (!conn) return errOut("NOT_FOUND", "send no encontrado", "busTrackId");
        if (name == "mixer.update_send") {
            const Value* vv = params.find("gainDb");
            if (!vv || !vv->isNumber()) return errOut("VALIDATION_INVALID_TYPE", "gainDb numerico requerido", "gainDb");
            if (!rangeCheckNum(vv->asDouble(), -60, 12, "gainDb", err)) return errOut(err);
            conn->gainDb = vv->asDouble();
            syncLegacyProjectionsFromRouting(p);
            return okOut(sendsJson(*t));
        }
        p.routing.connections.erase(std::remove_if(p.routing.connections.begin(), p.routing.connections.end(),
            [&](const RoutingConnection& c) { return c.id == conn->id; }), p.routing.connections.end());
        syncLegacyProjectionsFromRouting(p);
        return okOut(sendsJson(*t));
    }
    // routing.* se despacha en handleRouting (fuera del frame de handle).
    if (name == "marker.create" || name == "marker.list" || name == "marker.delete") {
        if (name == "marker.list") {
            Value arr = Value::array();
            for (const auto& m : p.markers) {
                Value mj = Value::object();
                mj.set("id", Value::integer(m.id));
                mj.set("name", Value::str(m.name));
                mj.set("tick", Value::integer(m.tick));
                arr.push(std::move(mj));
            }
            return okOut(arr);
        }
        if (name == "marker.create") {
            std::string mname;
            int64_t tick = 0;
            if (auto e = reqStr(params, "name", mname)) return errOut(*e);
            if (auto e = reqInt(params, "tick", tick, *spec)) return errOut(*e);
            if (tick < 0) return errOut("VALIDATION_OUT_OF_RANGE", "tick negativo", "tick");
            Marker m; m.id = p.allocId(); m.name = mname; m.tick = tick;
            p.markers.push_back(m);
            Value j = Value::object();
            j.set("id", Value::integer(m.id));
            j.set("name", Value::str(m.name));
            j.set("tick", Value::integer(m.tick));
            return okOut(std::move(j));
        }
        int64_t mid = 0;
        if (auto e = reqInt(params, "markerId", mid, *spec)) return errOut(*e);
        for (size_t i = 0; i < p.markers.size(); ++i) {
            if (p.markers[i].id == mid) {
                p.markers.erase(p.markers.begin() + static_cast<long>(i));
                Value j = Value::object();
                j.set("deletedMarkerId", Value::integer(mid));
                return okOut(std::move(j));
            }
        }
        return errOut("NOT_FOUND", "marcador no encontrado", "markerId");
    }
    if (name == "region.create" || name == "region.list" || name == "region.delete") {
        if (name == "region.list") {
            Value arr = Value::array();
            for (const auto& r : p.regions) {
                Value rj = Value::object();
                rj.set("id", Value::integer(r.id));
                rj.set("name", Value::str(r.name));
                rj.set("startTick", Value::integer(r.startTick));
                rj.set("endTick", Value::integer(r.endTick));
                arr.push(std::move(rj));
            }
            return okOut(arr);
        }
        if (name == "region.create") {
            std::string rname;
            int64_t st = 0, en = 0;
            if (auto e = reqStr(params, "name", rname)) return errOut(*e);
            if (auto e = reqInt(params, "startTick", st, *spec)) return errOut(*e);
            if (auto e = reqInt(params, "endTick", en, *spec)) return errOut(*e);
            if (st < 0 || en <= st) return errOut("VALIDATION_OUT_OF_RANGE", "región inválida (endTick debe ser > startTick)", "endTick");
            Region r; r.id = p.allocId(); r.name = rname; r.startTick = st; r.endTick = en;
            p.regions.push_back(r);
            Value j = Value::object();
            j.set("id", Value::integer(r.id));
            j.set("name", Value::str(r.name));
            j.set("startTick", Value::integer(st));
            j.set("endTick", Value::integer(en));
            return okOut(std::move(j));
        }
        int64_t rid = 0;
        if (auto e = reqInt(params, "regionId", rid, *spec)) return errOut(*e);
        for (size_t i = 0; i < p.regions.size(); ++i) {
            if (p.regions[i].id == rid) {
                p.regions.erase(p.regions.begin() + static_cast<long>(i));
                Value j = Value::object();
                j.set("deletedRegionId", Value::integer(rid));
                return okOut(std::move(j));
            }
        }
        return errOut("NOT_FOUND", "región no encontrada", "regionId");
    }
    if (name == "group.create" || name == "group.list" || name == "group.assign" || name == "group.delete") {
        auto groupJson = [&](const TrackGroup& g) {
            Value gj = Value::object();
            gj.set("id", Value::integer(g.id));
            gj.set("name", Value::str(g.name));
            gj.set("color", Value::str(g.color));
            Value tm = Value::array();
            for (const auto& t : p.tracks) if (t.groupId == g.id) tm.push(Value::integer(t.id));
            gj.set("trackIds", std::move(tm));
            return gj;
        };
        if (name == "group.list") {
            Value arr = Value::array();
            for (const auto& g : p.groups) arr.push(groupJson(g));
            return okOut(arr);
        }
        if (name == "group.create") {
            std::string gname, color;
            if (auto e = reqStr(params, "name", gname)) return errOut(*e);
            if (auto e = optStr(params, "color", color)) return errOut(*e);
            TrackGroup g; g.id = p.allocId(); g.name = gname; g.color = color;
            p.groups.push_back(g);
            return okOut(groupJson(p.groups.back()));
        }
        int64_t gid = 0;
        if (auto e = reqInt(params, "groupId", gid, *spec)) return errOut(*e);
        if (name == "group.assign") {
            int64_t tid = 0;
            if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
            Track* t = nullptr;
            if (auto o = needTrack(tid, t)) return *o;
            if (gid != 0) {
                bool exists = false;
                for (const auto& g : p.groups) if (g.id == gid) exists = true;
                if (!exists) return errOut("NOT_FOUND", "grupo no encontrado", "groupId");
            }
            t->groupId = gid;
            return okOut(trackSummaryJson(*t));
        }
        // group.delete
        bool exists = false;
        for (const auto& g : p.groups) if (g.id == gid) exists = true;
        if (!exists) return errOut("NOT_FOUND", "grupo no encontrado", "groupId");
        for (auto& t : p.tracks) if (t.groupId == gid) t.groupId = kInvalidId;
        p.groups.erase(std::remove_if(p.groups.begin(), p.groups.end(),
                                       [&](const TrackGroup& g) { return g.id == gid; }),
                       p.groups.end());
        Value j = Value::object();
        j.set("deletedGroupId", Value::integer(gid));
        return okOut(std::move(j));
    }
    if (name == "midi.generate_chords" || name == "midi.generate_melody" || name == "midi.generate_bass" ||
        name == "midi.generate_drums" || name == "midi.arpeggiate" || name == "midi.humanize" ||
        name == "midi.groove_humanize" ||
        name == "midi.detect_key" || name == "midi.detect_chords") {
        int64_t tid = 0, cid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        if (auto e = reqInt(params, "clipId", cid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        MidiClip* c = p.findMidiClip(*t, cid);
        if (!c) return errOut("NOT_FOUND", "clip MIDI no encontrado", "clipId");
        auto rootPcOf = [](const std::string& s, int& pc) -> bool {
            if (s.empty()) return false;
            static const int base[7] = {0, 2, 4, 5, 7, 9, 11}; // C D E F G A B
            char L = s[0];
            int idx = (L >= 'A' && L <= 'G') ? (L - 'A') : -1;
            if (idx < 0) return false;
            // A=9,B=11,C=0,D=2,E=4,F=5,G=7
            static const int byLetter[7] = {9, 11, 0, 2, 4, 5, 7};
            pc = byLetter[idx];
            if (s.size() > 1 && s[1] == '#') pc += 1;
            else if (s.size() > 1 && s[1] == 'b') pc -= 1;
            pc = ((pc % 12) + 12) % 12;
            (void)base;
            return true;
        };
        auto chordIntervals = [](const std::string& quality) -> std::vector<int> {
            if (quality.empty() || quality == "maj") return {0, 4, 7};
            if (quality == "m") return {0, 3, 7};
            if (quality == "dim") return {0, 3, 6};
            if (quality == "aug") return {0, 4, 8};
            if (quality == "7") return {0, 4, 7, 10};
            if (quality == "maj7") return {0, 4, 7, 11};
            if (quality == "m7") return {0, 3, 7, 10};
            if (quality == "m7b5") return {0, 3, 6, 10};
            if (quality == "sus4") return {0, 5, 7};
            if (quality == "sus2") return {0, 2, 7};
            return {};
        };
        auto chordNameOf = [&](const std::vector<int>& pitches) -> std::string {
            bool present[12] = {};
            for (int pp : pitches) present[((pp % 12) + 12) % 12] = true;
            int distinct = 0;
            for (bool b : present) if (b) ++distinct;
            if (distinct < 3 || distinct > 4) return "";
            struct Q2 { const char* suffix; std::vector<int> iv; };
            static const Q2 quals[] = {{"", {0, 4, 7}}, {"m", {0, 3, 7}}, {"dim", {0, 3, 6}},
                                       {"aug", {0, 4, 8}}, {"maj7", {0, 4, 7, 11}}, {"m7", {0, 3, 7, 10}},
                                       {"m7b5", {0, 3, 6, 10}}, {"7", {0, 4, 7, 10}}};
            static const char* rn[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
            for (int root = 0; root < 12; ++root) {
                if (!present[root]) continue;
                for (const auto& q : quals) {
                    if (static_cast<int>(q.iv.size()) != distinct) continue;
                    bool ok = true;
                    for (int iv : q.iv)
                        if (!present[((root + iv) % 12 + 12) % 12]) ok = false;
                    if (ok) return std::string(rn[root]) + q.suffix;
                }
            }
            return "";
        };
        if (name == "midi.detect_chords") {
            std::map<int64_t, std::vector<int>> byStart;
            for (const auto& n : c->notes) byStart[n.startTick].push_back(n.pitch);
            Value arr = Value::array();
            for (const auto& kv : byStart) {
                if (kv.second.size() < 3) continue;
                Value j = Value::object();
                j.set("tick", Value::integer(kv.first));
                std::string nm = chordNameOf(kv.second);
                j.set("chord", Value::str(nm.empty() ? std::string("?") : nm));
                Value ps = Value::array();
                for (int pp : kv.second) ps.push(Value::integer(pp));
                j.set("pitches", std::move(ps));
                arr.push(std::move(j));
            }
            return okOut(arr);
        }
        if (name == "midi.detect_key") {
            double hist[12] = {};
            double total = 0;
            for (const auto& n : c->notes) {
                hist[((n.pitch % 12) + 12) % 12] += static_cast<double>(n.lengthTicks);
                total += static_cast<double>(n.lengthTicks);
            }
            if (total <= 0) return errOut("CONFLICT", "el clip no tiene notas", "clipId");
            static const int maj[7] = {0, 2, 4, 5, 7, 9, 11};
            static const int minv[7] = {0, 2, 3, 5, 7, 8, 10};
            static const char* rn[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
            double bestScore = -1e30;
            int bestRoot = 0;
            bool bestMinor = false;
            double bestIn = 0;
            for (int root = 0; root < 12; ++root) {
                for (int mode = 0; mode < 2; ++mode) {
                    const int* scale = mode == 0 ? maj : minv;
                    double in = 0;
                    for (int si = 0; si < 7; ++si) in += hist[((root + scale[si]) % 12 + 12) % 12];
                    double score = in - 0.5 * (total - in);
                    if (score > bestScore) { bestScore = score; bestRoot = root; bestMinor = mode == 1; bestIn = in; }
                }
            }
            Value j = Value::object();
            j.set("key", Value::str(rn[bestRoot]));
            j.set("scale", Value::str(bestMinor ? "minor" : "major"));
            j.set("confidence", Value::number(bestIn / total));
            return okOut(std::move(j));
        }
        if (name == "midi.humanize") {
            int64_t timing = 20, velAmt = 15, seed = 1;
            if (auto e = optInt(params, "timingTicks", timing)) return errOut(*e);
            if (auto e = optInt(params, "velocityAmount", velAmt)) return errOut(*e);
            if (auto e = optInt(params, "seed", seed)) return errOut(*e);
            if (timing < 0 || velAmt < 0) return errOut("VALIDATION_OUT_OF_RANGE", "timing/velocidad negativos", "timingTicks");
            std::mt19937 rng(static_cast<uint32_t>(seed));
            std::uniform_int_distribution<int64_t> dtDist(-timing, timing);
            std::uniform_int_distribution<int64_t> dvDist(-velAmt, velAmt);
            std::vector<MidiNote> copies = c->notes;
            for (auto& n : copies) {
                int64_t ns = n.startTick + dtDist(rng);
                ns = std::max<int64_t>(0, std::min(ns, std::max<int64_t>(0, c->lengthTicks - n.lengthTicks)));
                n.startTick = ns;
                n.velocity = static_cast<int>(std::max<int64_t>(1, std::min<int64_t>(127, n.velocity + dvDist(rng))));
            }
            for (const auto& n : copies)
                if (auto v = validate(n, c->lengthTicks)) return errOut(*v);
            c->notes = std::move(copies);
            Value j = Value::object();
            j.set("id", Value::integer(c->id));
            j.set("noteCount", Value::integer(static_cast<int64_t>(c->notes.size())));
            return okOut(std::move(j));
        }
        if (name == "midi.groove_humanize") {
            int64_t seed = 1, timing = 24, velAmt = 16;
            double amount = 0.6;
            if (auto e = optInt(params, "seed", seed)) return errOut(*e);
            if (auto e = optInt(params, "timingTicks", timing)) return errOut(*e);
            if (auto e = optInt(params, "velocityAmount", velAmt)) return errOut(*e);
            if (auto e = optNum(params, "amount", amount)) return errOut(*e);
            if (!(amount >= 0.0 && amount <= 1.0))
                return errOut("VALIDATION_OUT_OF_RANGE", "amount fuera de 0..1", "amount");
            if (timing < 0 || timing > 480 || velAmt < 0 || velAmt > 64)
                return errOut("VALIDATION_OUT_OF_RANGE", "timingTicks/velocityAmount fuera de rango", "timingTicks");
            const int64_t barTicks = 960LL * std::max(1, p.timeSigNumerator) * 4 / std::max(1, p.timeSigDenominator);
            const int64_t beatTicks = barTicks / 4, eighthTicks = barTicks / 8;
            std::mt19937 rng(static_cast<uint32_t>(seed));
            std::vector<MidiNote> copies = c->notes;
            std::sort(copies.begin(), copies.end(), [](const MidiNote& a, const MidiNote& b) {
                if (a.startTick != b.startTick) return a.startTick < b.startTick;
                return a.pitch < b.pitch;
            });
            static const double kAccentCycle[4] = {1.0, 0.78, 0.88, 0.70};
            for (auto& n : copies) {
                int64_t absTick = c->startTick + n.startTick;
                int64_t posInBar = ((absTick % barTicks) + barTicks) % barTicks;
                int64_t step16 = posInBar / std::max<int64_t>(1, barTicks / 16);
                int cls = (posInBar % beatTicks == 0) ? 0 : (posInBar % eighthTicks == 0 ? 1 : 2);
                double tScale = cls == 0 ? 0.12 : (cls == 1 ? 0.5 : 1.0);
                int64_t maxShift = static_cast<int64_t>(std::llround(static_cast<double>(timing) * amount * tScale));
                int64_t shift = 0;
                if (maxShift > 0) {
                    std::uniform_int_distribution<int64_t> d(-maxShift, maxShift);
                    shift = d(rng);
                }
                double target = cls == 0 ? 112.0 : (cls == 1 ? 96.0 : 84.0 * kAccentCycle[step16 % 4]);
                int64_t barIdx = absTick / barTicks;
                double drift = (barIdx % 4 == 3) ? 0.95 : ((barIdx % 2 == 1) ? 1.03 : 1.0);
                target *= drift;
                int jitter = 0;
                if (velAmt > 0) {
                    std::uniform_int_distribution<int> dv(-velAmt, velAmt);
                    jitter = dv(rng);
                }
                double blended = 0.5 * n.velocity + 0.5 * target + jitter * amount;
                int64_t ns = n.startTick + shift;
                ns = std::max<int64_t>(0, std::min(ns, std::max<int64_t>(0, c->lengthTicks - n.lengthTicks)));
                n.startTick = ns;
                n.velocity = static_cast<int>(std::max<int64_t>(1, std::min<int64_t>(127, static_cast<int64_t>(std::llround(blended)))));
            }
            for (const auto& n : copies)
                if (auto v = validate(n, c->lengthTicks)) return errOut(*v);
            c->notes = std::move(copies);
            Value j = Value::object();
            j.set("id", Value::integer(c->id));
            j.set("noteCount", Value::integer(static_cast<int64_t>(c->notes.size())));
            j.set("seed", Value::integer(seed));
            return okOut(std::move(j));
        }
        // Generacion: acumular en temporal y validar antes de insertar.
        std::vector<MidiNote> fresh;
        int skipped = 0;
        auto pushNote = [&](int pitch, int64_t start, int64_t len, int vel) {
            if (pitch < 0 || pitch > 127 || start < 0 || len <= 0 || start + len > c->lengthTicks) {
                ++skipped;
                return;
            }
            MidiNote n;
            n.pitch = pitch;
            n.startTick = start;
            n.lengthTicks = len;
            n.velocity = std::max(1, std::min(127, vel));
            fresh.push_back(n);
        };
        int64_t barTicks = 960LL * std::max(1, p.timeSigNumerator) * 4 / std::max(1, p.timeSigDenominator);
        if (name == "midi.generate_chords") {
            const Value* prog = params.find("progression");
            if (!prog || !prog->isArray() || prog->asArray().empty())
                return errOut("VALIDATION_MISSING_FIELD", "progression (array no vacio) requerida", "progression");
            int64_t startTick = 0, perChord = barTicks, rootPitch = 48, velocity = 90, durPct = 90;
            optInt(params, "startTick", startTick);
            optInt(params, "ticksPerChord", perChord);
            optInt(params, "rootPitch", rootPitch);
            optInt(params, "velocity", velocity);
            optInt(params, "durationPercent", durPct);
            if (perChord <= 0) return errOut("VALIDATION_OUT_OF_RANGE", "ticksPerChord debe ser >0", "ticksPerChord");
            int64_t idx = 0;
            for (const auto& sv : prog->asArray()) {
                if (!sv.isString()) return errOut("VALIDATION_INVALID_TYPE", "progression debe contener textos", "progression");
                std::string sym = sv.asString();
                int pc = 0;
                if (sym.empty() || !rootPcOf(sym, pc))
                    return errOut("VALIDATION_OUT_OF_RANGE", "simbolo de acorde invalido: " + sym, "progression");
                size_t rootLen = 1 + (sym.size() > 1 && (sym[1] == '#' || sym[1] == 'b') ? 1 : 0);
                auto ivs = chordIntervals(sym.substr(rootLen));
                if (ivs.empty()) return errOut("VALIDATION_OUT_OF_RANGE", "calidad de acorde no soportada: " + sym, "progression");
                int rootBase = static_cast<int>(rootPitch) + ((pc - (static_cast<int>(rootPitch) % 12) + 12) % 12);
                if (static_cast<int>(rootPitch) % 12 > pc) rootBase -= 12;
                int64_t len = std::max<int64_t>(60, perChord * durPct / 100);
                for (int iv : ivs) pushNote(rootBase + iv, startTick + idx * perChord, len, static_cast<int>(velocity));
                ++idx;
            }
        } else if (name == "midi.generate_melody") {
            std::string keyName = "C", scaleName = "major";
            optStr(params, "key", keyName);
            optStr(params, "scale", scaleName);
            int rootPc = 0;
            if (!rootPcOf(keyName, rootPc)) return errOut("VALIDATION_OUT_OF_RANGE", "key invalida: " + keyName, "key");
            std::vector<int> scaleIv;
            if (scaleName == "major") scaleIv = {0, 2, 4, 5, 7, 9, 11};
            else if (scaleName == "minor") scaleIv = {0, 2, 3, 5, 7, 8, 10};
            else if (scaleName == "pentatonic") scaleIv = {0, 2, 4, 7, 9};
            else return errOut("VALIDATION_OUT_OF_RANGE", "scale debe ser major|minor|pentatonic", "scale");
            int64_t seed = 1, bars = 2, stepTicks = 480, density = 70, lowP = 60, highP = 84, startTick = 0, velocity = 100;
            optInt(params, "seed", seed);
            optInt(params, "bars", bars);
            optInt(params, "stepTicks", stepTicks);
            optInt(params, "densityPercent", density);
            optInt(params, "lowPitch", lowP);
            optInt(params, "highPitch", highP);
            optInt(params, "startTick", startTick);
            optInt(params, "velocity", velocity);
            if (bars < 1 || stepTicks <= 0 || lowP > highP)
                return errOut("VALIDATION_OUT_OF_RANGE", "parametros de melodia invalidos", "bars");
            std::vector<int> options;
            for (int64_t pp = lowP; pp <= highP; ++pp) {
                int pc = static_cast<int>(((pp % 12) + 12) % 12);
                for (int iv : scaleIv)
                    if (((rootPc + iv) % 12) == pc) { options.push_back(static_cast<int>(pp)); break; }
            }
            if (options.empty()) return errOut("CONFLICT", "ninguna nota de la escala en el rango", "lowPitch");
            std::mt19937 rng(static_cast<uint32_t>(seed));
            std::uniform_int_distribution<int> stepDist(-2, 2);
            std::uniform_int_distribution<int> pctDist(0, 99);
            std::uniform_int_distribution<int> velDist(-10, 10);
            int cur = static_cast<int>(options.size() / 2);
            int64_t totalSteps = bars * barTicks / stepTicks;
            for (int64_t si = 0; si < totalSteps; ++si) {
                cur += stepDist(rng);
                if (cur < 0) cur = 0;
                if (cur >= static_cast<int>(options.size())) cur = static_cast<int>(options.size()) - 1;
                if (pctDist(rng) >= density) continue;
                pushNote(options[static_cast<size_t>(cur)], startTick + si * stepTicks,
                         std::max<int64_t>(60, stepTicks * 9 / 10),
                         static_cast<int>(velocity) + velDist(rng));
            }
        } else if (name == "midi.generate_bass") {
            int64_t rootPitch = 41, bars = 2, stepTicks = 480, velocity = 100, startTick = 0;
            std::string pattern = "octave";
            optInt(params, "rootPitch", rootPitch);
            optStr(params, "pattern", pattern);
            optInt(params, "bars", bars);
            optInt(params, "stepTicks", stepTicks);
            optInt(params, "velocity", velocity);
            optInt(params, "startTick", startTick);
            if (bars < 1 || stepTicks <= 0) return errOut("VALIDATION_OUT_OF_RANGE", "parametros de bajo invalidos", "bars");
            static const int kWalk[8] = {0, 3, 5, 7, 5, 3, 0, 2};
            static const int kFifth[8] = {0, 0, 7, 0, 0, 0, 7, 10};
            int64_t stepsPerBar = std::max<int64_t>(1, barTicks / stepTicks);
            for (int64_t b = 0; b < bars; ++b) {
                for (int64_t si = 0; si < stepsPerBar; ++si) {
                    int64_t i = si % 8;
                    int off = 0;
                    if (pattern == "root") off = 0;
                    else if (pattern == "octave") off = (si % 2) ? 12 : 0;
                    else if (pattern == "fifth") off = kFifth[i];
                    else if (pattern == "walk") off = kWalk[i];
                    else return errOut("VALIDATION_OUT_OF_RANGE", "pattern debe ser root|octave|fifth|walk", "pattern");
                    pushNote(static_cast<int>(rootPitch) + off, startTick + b * barTicks + si * stepTicks,
                             std::max<int64_t>(60, stepTicks * 9 / 10), static_cast<int>(velocity));
                }
            }
        } else if (name == "midi.generate_drums") {
            std::string pattern = "basic";
            optStr(params, "pattern", pattern);
            int64_t bars = 2, velocity = 100, startTick = 0;
            optInt(params, "bars", bars);
            optInt(params, "velocity", velocity);
            optInt(params, "startTick", startTick);
            if (bars < 1) return errOut("VALIDATION_OUT_OF_RANGE", "bars invalido", "bars");
            int64_t beat = barTicks / 4;
            for (int64_t b = 0; b < bars; ++b) {
                int64_t base = startTick + b * barTicks;
                auto hit = [&](int pitch, int64_t off, int64_t len, int vel) {
                    pushNote(pitch, base + off, len, vel);
                };
                int velI = static_cast<int>(velocity);
                if (pattern == "four-floor") {
                    for (int k = 0; k < 4; ++k) hit(36, k * beat, beat / 2, velI);
                    for (int k = 0; k < 4; ++k) hit(42, k * beat + beat / 2, 120, velI * 2 / 3);
                    hit(38, beat, 240, velI); hit(38, 3 * beat, 240, velI);
                } else if (pattern == "basic") {
                    hit(36, 0, 240, velI); hit(36, 2 * beat, 240, velI);
                    hit(38, beat, 240, velI); hit(38, 3 * beat, 240, velI);
                    for (int64_t s2 = 0; s2 < barTicks; s2 += beat / 2) hit(42, s2, 120, velI * 2 / 3);
                } else if (pattern == "halftime") {
                    hit(36, 0, 240, velI);
                    hit(38, 2 * beat, 300, velI);
                    for (int64_t s2 = 0; s2 < barTicks; s2 += beat / 2) hit(42, s2, 120, velI * 2 / 3);
                } else {
                    return errOut("VALIDATION_OUT_OF_RANGE", "pattern debe ser four-floor|basic|halftime", "pattern");
                }
            }
        } else if (name == "midi.arpeggiate") {
            std::vector<int> src;
            if (const Value* pv = params.find("pitches")) {
                if (!pv->isArray()) return errOut("VALIDATION_INVALID_TYPE", "pitches debe ser array", "pitches");
                for (const auto& v : pv->asArray()) src.push_back(static_cast<int>(v.asInt()));
            }
            if (src.empty()) {
                int64_t firstTick = -1;
                for (const auto& n : c->notes)
                    if (firstTick < 0 || n.startTick < firstTick) firstTick = n.startTick;
                if (firstTick >= 0)
                    for (const auto& n : c->notes)
                        if (n.startTick == firstTick) src.push_back(n.pitch);
                std::sort(src.begin(), src.end());
                src.erase(std::unique(src.begin(), src.end()), src.end());
            }
            if (src.empty()) return errOut("CONFLICT", "sin pitches ni notas fuente en el clip", "pitches");
            int64_t grid = 240, bars = 1, octaves = 1, startTick = 0, velocity = 90;
            std::string pattern = "up";
            optInt(params, "gridTicks", grid);
            optInt(params, "bars", bars);
            optInt(params, "octaves", octaves);
            optStr(params, "pattern", pattern);
            optInt(params, "startTick", startTick);
            optInt(params, "velocity", velocity);
            if (grid <= 0 || bars < 1 || octaves < 1 || octaves > 4)
                return errOut("VALIDATION_OUT_OF_RANGE", "parametros de arpegio invalidos", "gridTicks");
            std::vector<int> seq;
            for (int64_t o = 0; o < octaves; ++o)
                for (int pp : src) seq.push_back(pp + static_cast<int>(o * 12));
            if (pattern == "down") std::reverse(seq.begin(), seq.end());
            else if (pattern != "up" && pattern != "updown")
                return errOut("VALIDATION_OUT_OF_RANGE", "pattern debe ser up|down|updown", "pattern");
            int64_t total = bars * barTicks / grid;
            for (int64_t si = 0; si < total; ++si) {
                int64_t idx = si;
                if (pattern == "updown" && seq.size() > 1) {
                    int64_t period = 2 * static_cast<int64_t>(seq.size()) - 2;
                    int64_t m = si % period;
                    idx = m < static_cast<int64_t>(seq.size()) ? m : period - m;
                } else {
                    idx = si % static_cast<int64_t>(seq.size());
                }
                pushNote(seq[static_cast<size_t>(idx)], startTick + si * grid,
                         std::max<int64_t>(60, grid * 9 / 10), static_cast<int>(velocity));
            }
        }
        int added = 0;
        for (auto& fn : fresh) {
            fn.id = p.allocId();
            if (auto v = validate(fn, c->lengthTicks)) { ++skipped; continue; }
            c->notes.push_back(fn);
            ++added;
        }
        Value j = Value::object();
        j.set("id", Value::integer(c->id));
        j.set("added", Value::integer(added));
        j.set("skipped", Value::integer(skipped));
        j.set("noteCount", Value::integer(static_cast<int64_t>(c->notes.size())));
        return okOut(std::move(j));
    }
    if (name == "midi.quantize" || name == "midi.transpose" || name == "midi.scale_velocity" ||
        name == "midi.duplicate_notes" || name == "midi.swing_notes") {
        int64_t tid = 0, cid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        if (auto e = reqInt(params, "clipId", cid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        MidiClip* c = p.findMidiClip(*t, cid);
        if (!c) return errOut("NOT_FOUND", "clip MIDI no encontrado", "clipId");
        if (name == "midi.quantize") {
            int64_t grid = 0, strength = 100;
            if (auto e = reqInt(params, "gridTicks", grid, *spec)) return errOut(*e);
            if (auto e = optInt(params, "strengthPercent", strength)) return errOut(*e);
            if (grid <= 0) return errOut("VALIDATION_OUT_OF_RANGE", "gridTicks debe ser >0", "gridTicks");
            if (!rangeCheckInt(strength, 0, 100, "strengthPercent", err)) return errOut(err);
            for (auto& n : c->notes) {
                double st = static_cast<double>(n.startTick);
                double target = std::round(st / static_cast<double>(grid)) * static_cast<double>(grid);
                n.startTick = static_cast<int64_t>(std::llround(st + (target - st) * strength / 100.0));
            }
        } else if (name == "midi.duplicate_notes") {
            int64_t dTicks = 0, dPitch = 0;
            if (auto e = optInt(params, "deltaTicks", dTicks)) return errOut(*e);
            if (auto e = optInt(params, "deltaPitch", dPitch)) return errOut(*e);
            std::vector<int64_t> ids;
            bool filter = false;
            if (const Value* arr = params.find("noteIds")) {
                if (!arr->isArray()) return errOut("VALIDATION_INVALID_TYPE", "noteIds debe ser array", "noteIds");
                filter = true;
                for (const auto& v : arr->asArray()) ids.push_back(v.asInt());
            }
            std::vector<MidiNote> copies;
            for (const auto& n : c->notes) {
                if (filter && std::find(ids.begin(), ids.end(), n.id) == ids.end()) continue;
                MidiNote cp = n;
                cp.id = p.allocId();
                cp.startTick += dTicks;
                cp.pitch += static_cast<int>(dPitch);
                copies.push_back(cp);
            }
            if (copies.empty()) return errOut("NOT_FOUND", "ninguna nota coincide", "noteIds");
            for (const auto& cp : copies)
                if (auto v = validate(cp, c->lengthTicks)) return errOut(*v);
            Value newIds = Value::array();
            for (const auto& cp : copies) {
                newIds.push(Value::integer(cp.id));
                c->notes.push_back(cp);
            }
            Value j = Value::object();
            j.set("id", Value::integer(c->id));
            j.set("newIds", std::move(newIds));
            j.set("noteCount", Value::integer(static_cast<int64_t>(c->notes.size())));
            return okOut(std::move(j));
        } else if (name == "midi.swing_notes") {
            int64_t grid = 0, pct = 0;
            if (auto e = reqInt(params, "gridTicks", grid, *spec)) return errOut(*e);
            if (auto e = reqInt(params, "swingPercent", pct, *spec)) return errOut(*e);
            if (grid <= 0) return errOut("VALIDATION_OUT_OF_RANGE", "gridTicks debe ser >0", "gridTicks");
            if (!rangeCheckInt(pct, 0, 75, "swingPercent", err)) return errOut(err);
            int64_t off = (grid * pct + 50) / 100;
            int swung = 0;
            for (auto& n : c->notes) {
                int64_t rem = ((n.startTick % grid) + grid) % grid;
                if (off != 0 && rem == off) continue; // ya balanceada con este %
                if (rem != 0) continue;               // fuera de rejilla: no tocar
                int64_t idx = n.startTick / grid;
                if (idx % 2 != 0 && n.startTick + off + n.lengthTicks <= c->lengthTicks) {
                    n.startTick += off;
                    ++swung;
                }
            }
            for (const auto& n : c->notes)
                if (auto v = validate(n, c->lengthTicks)) return errOut(*v);
            Value j = Value::object();
            j.set("id", Value::integer(c->id));
            j.set("swungCount", Value::integer(swung));
            j.set("noteCount", Value::integer(static_cast<int64_t>(c->notes.size())));
            return okOut(std::move(j));
        } else if (name == "midi.transpose") {
            int64_t semi = 0;
            if (auto e = reqInt(params, "semitones", semi, *spec)) return errOut(*e);
            if (!rangeCheckInt(semi, -127, 127, "semitones", err)) return errOut(err);
            for (auto& n : c->notes) n.pitch += static_cast<int>(semi);
        } else {
            int64_t factor = 0;
            if (auto e = reqInt(params, "factorPercent", factor, *spec)) return errOut(*e);
            if (!rangeCheckInt(factor, 1, 400, "factorPercent", err)) return errOut(err);
            for (auto& n : c->notes) {
                long v = std::lround(static_cast<double>(n.velocity) * factor / 100.0);
                n.velocity = static_cast<int>(std::max(1L, std::min(127L, v)));
            }
        }
        for (const auto& n : c->notes)
            if (auto v = validate(n, c->lengthTicks)) return errOut(*v);
        Value j = Value::object();
        j.set("id", Value::integer(c->id));
        j.set("noteCount", Value::integer(static_cast<int64_t>(c->notes.size())));
        return okOut(std::move(j));
    }
    if (name == "clip.list" || name == "clip.move" || name == "clip.duplicate" ||
        name == "clip.split" || name == "clip.delete" || name == "clip.waveform" || name == "clip.resize" ||
        name == "clip.set_fades") {
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        if (name == "clip.list") {
            Value arr = Value::array();
            for (const auto& c : t->midiClips) {
                Value j = Value::object();
                j.set("kind", Value::str("midi"));
                j.set("id", Value::integer(c.id));
                j.set("name", Value::str(c.name));
                j.set("startTick", Value::integer(c.startTick));
                j.set("lengthTicks", Value::integer(c.lengthTicks));
                arr.push(std::move(j));
            }
            for (const auto& c : t->audioClips) {
                Value j = Value::object();
                j.set("kind", Value::str("audio"));
                j.set("id", Value::integer(c.id));
                j.set("name", Value::str(c.name));
                j.set("startTick", Value::integer(c.startTick));
                j.set("lengthTicks", Value::integer(c.lengthTicks));
                arr.push(std::move(j));
            }
            return okOut(arr);
        }
        if (name == "clip.waveform") {
            int64_t cid = 0;
            if (auto e = reqInt(params, "clipId", cid, *spec)) return errOut(*e);
            int64_t buckets = 160;
            if (auto e = optInt(params, "buckets", buckets)) return errOut(*e);
            if (buckets < 8 || buckets > 2048)
                return errOut("VALIDATION_OUT_OF_RANGE", "buckets debe estar en 8..2048", "buckets");
            const AudioClip* found = nullptr;
            for (const auto& c : t->audioClips)
                if (c.id == cid) { found = &c; break; }
            if (!found) {
                bool isMidi = false;
                for (const auto& c : t->midiClips)
                    if (c.id == cid) isMidi = true;
                if (isMidi) return errOut("CONFLICT", "clip.waveform solo aplica a clips de audio", "clipId");
                return errOut("NOT_FOUND", "clip de audio no encontrado", "clipId");
            }
            fs::path srcPath = found->sourcePath;
            if (srcPath.is_relative()) srcPath = fs::path(projectDirString()) / srcPath;
            std::string canon;
            if (!pathAllowed(srcPath.string(), canon))
                return errOut("PERMISSION_DENIED", "sourcePath fuera de los directorios permitidos: " + srcPath.string(), "clipId");
            audio::WavData wav;
            std::string werr;
            if (!audio::readWav(canon, wav, werr)) return errOut("IO_ERROR", werr, "clipId");
            int sr = wav.sampleRate;
            int64_t f0 = static_cast<int64_t>(p.ticksToSeconds(found->offsetTicks) * sr);
            int64_t f1 = static_cast<int64_t>(p.ticksToSeconds(found->offsetTicks + found->lengthTicks) * sr);
            f0 = std::max<int64_t>(0, std::min(f0, wav.frames()));
            f1 = std::max<int64_t>(f0, std::min(f1, wav.frames()));
            Value peaks = Value::array();
            int ch = std::max(1, wav.channels);
            for (int64_t b = 0; b < buckets; ++b) {
                int64_t a = f0 + (f1 - f0) * b / buckets;
                int64_t z = f0 + (f1 - f0) * (b + 1) / buckets;
                float pk = 0.0f;
                for (int64_t f = a; f < z; ++f)
                    for (int c = 0; c < ch; ++c) {
                        size_t idx = static_cast<size_t>(f * ch + c);
                        if (idx < wav.samples.size()) pk = std::max(pk, std::fabs(wav.samples[idx]));
                    }
                peaks.push(Value::number(static_cast<double>(pk)));
            }
            Value j = Value::object();
            j.set("clipId", Value::integer(found->id));
            j.set("buckets", Value::integer(buckets));
            j.set("sampleRate", Value::integer(sr));
            j.set("frames", Value::integer(wav.frames()));
            j.set("peaks", std::move(peaks));
            return okOut(j);
        }
        std::string kindStr;
        if (auto e = reqStr(params, "kind", kindStr)) return errOut(*e);
        int64_t cid = 0;
        if (auto e = reqInt(params, "clipId", cid, *spec)) return errOut(*e);
        if (name == "clip.delete") {
            if (kindStr == "midi") {
                for (size_t i = 0; i < t->midiClips.size(); ++i)
                    if (t->midiClips[i].id == cid) {
                        t->midiClips.erase(t->midiClips.begin() + static_cast<long>(i));
                        Value j = Value::object(); j.set("deletedClipId", Value::integer(cid)); return okOut(std::move(j));
                    }
            } else if (kindStr == "audio") {
                for (size_t i = 0; i < t->audioClips.size(); ++i)
                    if (t->audioClips[i].id == cid) {
                        t->audioClips.erase(t->audioClips.begin() + static_cast<long>(i));
                        Value j = Value::object(); j.set("deletedClipId", Value::integer(cid)); return okOut(std::move(j));
                    }
            } else return errOut("VALIDATION_OUT_OF_RANGE", "kind debe ser midi|audio", "kind");
            return errOut("NOT_FOUND", "clip no encontrado", "clipId");
        }
        if (kindStr == "midi") {
            MidiClip* c = p.findMidiClip(*t, cid);
            if (!c) return errOut("NOT_FOUND", "clip MIDI no encontrado", "clipId");
            if (name == "clip.move") {
                int64_t ns = 0;
                if (auto e = reqInt(params, "newStartTick", ns, *spec)) return errOut(*e);
                if (ns < 0) return errOut("VALIDATION_OUT_OF_RANGE", "newStartTick negativo", "newStartTick");
                c->startTick = ns;
                Value j = Value::object(); j.set("id", Value::integer(c->id)); j.set("startTick", Value::integer(ns)); return okOut(std::move(j));
            }
            if (name == "clip.set_fades")
                return errOut("CONFLICT", "los fades solo aplican a clips de audio", "kind");
            if (name == "clip.resize") {
                int64_t nl = 0;
                if (auto e = reqInt(params, "newLengthTicks", nl, *spec)) return errOut(*e);
                if (nl < 240) return errOut("VALIDATION_OUT_OF_RANGE", "newLengthTicks debe ser >= 240", "newLengthTicks");
                c->lengthTicks = nl;
                Value j = Value::object(); j.set("id", Value::integer(c->id)); j.set("lengthTicks", Value::integer(nl)); return okOut(std::move(j));
            }
            if (name == "clip.duplicate") {
                int64_t ns = c->endTick();
                if (auto e = optInt(params, "newStartTick", ns)) return errOut(*e);
                if (ns < 0) return errOut("VALIDATION_OUT_OF_RANGE", "newStartTick negativo", "newStartTick");
                MidiClip copy = *c;
                copy.id = p.allocId();
                copy.startTick = ns;
                for (auto& n : copy.notes) n.id = p.allocId();
                t->midiClips.push_back(std::move(copy));
                Value j = Value::object(); j.set("id", Value::integer(t->midiClips.back().id)); j.set("startTick", Value::integer(ns)); return okOut(std::move(j));
            }
            // clip.split (midi)
            int64_t at = 0;
            if (auto e = reqInt(params, "atTick", at, *spec)) return errOut(*e);
            int64_t rel = at - c->startTick;
            if (rel <= 0 || rel >= c->lengthTicks)
                return errOut("CONFLICT", "el corte debe estar dentro del clip", "atTick");
            MidiClip right;
            right.id = p.allocId();
            right.name = c->name + " (2)";
            right.startTick = at;
            right.lengthTicks = c->lengthTicks - rel;
            for (auto& n : c->notes) {
                if (n.startTick >= rel) {
                    MidiNote rn = n;
                    rn.id = p.allocId();
                    rn.startTick = n.startTick - rel;
                    right.notes.push_back(rn);
                } else if (n.startTick + n.lengthTicks > rel) {
                    n.lengthTicks = rel - n.startTick; // recorte en el corte
                }
            }
            c->notes.erase(std::remove_if(c->notes.begin(), c->notes.end(),
                                          [&](const MidiNote& n) { return n.startTick >= rel; }),
                           c->notes.end());
            c->lengthTicks = rel;
            int64_t rightId = right.id;
            t->midiClips.push_back(std::move(right));
            Value j = Value::object();
            j.set("leftId", Value::integer(cid));
            j.set("rightId", Value::integer(rightId));
            j.set("atTick", Value::integer(at));
            return okOut(std::move(j));
        }
        if (kindStr == "audio") {
            AudioClip* c = p.findAudioClip(*t, cid);
            if (!c) return errOut("NOT_FOUND", "clip de audio no encontrado", "clipId");
            if (name == "clip.move") {
                int64_t ns = 0;
                if (auto e = reqInt(params, "newStartTick", ns, *spec)) return errOut(*e);
                if (ns < 0) return errOut("VALIDATION_OUT_OF_RANGE", "newStartTick negativo", "newStartTick");
                c->startTick = ns;
                Value j = Value::object(); j.set("id", Value::integer(c->id)); j.set("startTick", Value::integer(ns)); return okOut(std::move(j));
            }
            if (name == "clip.set_fades") {
                int64_t fi = c->fadeInTicks, fo = c->fadeOutTicks;
                if (auto e = optInt(params, "fadeInTicks", fi)) return errOut(*e);
                if (auto e = optInt(params, "fadeOutTicks", fo)) return errOut(*e);
                if (fi < 0 || fo < 0 || fi + fo > c->lengthTicks)
                    return errOut("VALIDATION_OUT_OF_RANGE", "fades fuera de rango para la longitud del clip", "fadeInTicks");
                c->fadeInTicks = fi;
                c->fadeOutTicks = fo;
                Value j = Value::object();
                j.set("id", Value::integer(c->id));
                j.set("fadeInTicks", Value::integer(fi));
                j.set("fadeOutTicks", Value::integer(fo));
                return okOut(std::move(j));
            }
            if (name == "clip.resize") {
                int64_t nl = 0;
                if (auto e = reqInt(params, "newLengthTicks", nl, *spec)) return errOut(*e);
                if (nl < 240) return errOut("VALIDATION_OUT_OF_RANGE", "newLengthTicks debe ser >= 240", "newLengthTicks");
                c->lengthTicks = nl;
                Value j = Value::object(); j.set("id", Value::integer(c->id)); j.set("lengthTicks", Value::integer(nl)); return okOut(std::move(j));
            }
            if (name == "clip.duplicate") {
                int64_t ns = c->endTick();
                if (auto e = optInt(params, "newStartTick", ns)) return errOut(*e);
                if (ns < 0) return errOut("VALIDATION_OUT_OF_RANGE", "newStartTick negativo", "newStartTick");
                AudioClip copy = *c;
                copy.id = p.allocId();
                copy.startTick = ns;
                t->audioClips.push_back(std::move(copy));
                Value j = Value::object(); j.set("id", Value::integer(t->audioClips.back().id)); j.set("startTick", Value::integer(ns)); return okOut(std::move(j));
            }
            // clip.split (audio)
            int64_t at = 0;
            if (auto e = reqInt(params, "atTick", at, *spec)) return errOut(*e);
            int64_t rel = at - c->startTick;
            if (rel <= 0 || rel >= c->lengthTicks)
                return errOut("CONFLICT", "el corte debe estar dentro del clip", "atTick");
            AudioClip right = *c;
            right.id = p.allocId();
            right.name = c->name + " (2)";
            right.startTick = at;
            right.lengthTicks = c->lengthTicks - rel;
            right.offsetTicks = c->offsetTicks + rel;
            c->lengthTicks = rel;
            int64_t rightId = right.id;
            t->audioClips.push_back(std::move(right));
            Value j = Value::object();
            j.set("leftId", Value::integer(cid));
            j.set("rightId", Value::integer(rightId));
            return okOut(std::move(j));
        }
        return errOut("VALIDATION_OUT_OF_RANGE", "kind debe ser midi|audio", "kind");
    }
    if (name == "render.stems") {
        if (!ctx.hasPermission("file"))
            return errOut("PERMISSION_DENIED", "render.stems exige además el permiso 'file'");
        std::string dir;
        if (auto e = reqStr(params, "directory", dir)) return errOut(*e);
        std::string canon;
        if (!pathAllowed(dir, canon))
            return errOut("PERMISSION_DENIED", "directory fuera de los directorios permitidos: " + dir, "directory");
        std::error_code ec;
        if (!ctx.simulate) {
            fs::create_directories(canon, ec);
            if (ec) return errOut("IO_ERROR", "no se pudo crear el directorio: " + ec.message(), "directory");
        }
        audio::RenderOptions opt;
        opt.sampleRate = p.sampleRate;
        opt.channels = 2;
        int64_t v64 = 0;
        if (auto e = optInt(params, "sampleRate", v64)) return errOut(*e);
        if (params.has("sampleRate")) {
            if (!rangeCheckInt(v64, 8000, 384000, "sampleRate", err)) return errOut(err);
            opt.sampleRate = static_cast<int>(v64);
        }
        bool norm = false;
        if (auto e = optBool(params, "normalize", norm)) return errOut(*e);
        opt.normalize = norm;
        std::string bd = "pcm16";
        if (auto e = optStr(params, "bitDepth", bd)) return errOut(*e);
        if (!audio::parseBitDepth(bd, opt.bitDepth))
            return errOut("VALIDATION_OUT_OF_RANGE", "bitDepth debe ser pcm16|pcm24|float32", "bitDepth");
        auto sanitize = [](const std::string& s) {
            std::string out;
            for (char ch : s) {
                if (ch == '\\' || ch == '/' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|')
                    out.push_back('_');
                else out.push_back(ch);
            }
            return out.empty() ? std::string("track") : out;
        };
        std::string baseDir = projectDirString();
        Value files = Value::array();
        for (const auto& t : p.tracks) {
            if (t.kind == TrackKind::Bus) continue;
            audio::RenderOptions o2 = opt;
            o2.onlyTrackId = t.id;
            audio::RenderResult rr = audio::renderProject(p, o2, baseDir);
            if (!rr.ok) return errOut("IO_ERROR", "stem " + t.name + ": " + rr.error);
            fs::path fp = fs::path(canon) / (sanitize(t.name) + ".wav");
            Value entry = Value::object();
            entry.set("trackId", Value::integer(t.id));
            entry.set("path", Value::str(fp.string()));
            entry.set("stats", statsToJson(rr.stats));
            if (!ctx.simulate) {
                std::string werr;
                if (!audio::writeWav(fp.string(), rr.samples.data(), rr.stats.frames, 2, o2.sampleRate, o2.bitDepth, werr))
                    return errOut("IO_ERROR", werr);
            }
            files.push(std::move(entry));
        }
        Value j = Value::object();
        j.set("directory", Value::str(canon));
        j.set("files", std::move(files));
        return okOut(std::move(j));
    }
    if (name == "analysis.wav") {
        if (!ctx.hasPermission("file"))
            return errOut("PERMISSION_DENIED", "analysis.wav exige además el permiso 'file'");
        std::string path;
        if (auto e = reqStr(params, "path", path)) return errOut(*e);
        std::string canon;
        if (!pathAllowed(path, canon))
            return errOut("PERMISSION_DENIED", "ruta fuera de los directorios permitidos: " + path, "path");
        audio::WavAnalysis a = audio::analyzeWav(canon);
        if (!a.ok) return errOut("IO_ERROR", a.error, "path");
        Value j = Value::object();
        j.set("path", Value::str(canon));
        j.set("sampleRate", Value::integer(a.sampleRate));
        j.set("channels", Value::integer(a.channels));
        j.set("frames", Value::integer(a.frames));
        j.set("durationSeconds", Value::number(a.durationSeconds));
        j.set("peak", Value::number(a.peak));
        j.set("peakDbfs", Value::number(a.peakDbfs));
        j.set("rms", Value::number(a.rms));
        j.set("rmsDbfs", Value::number(a.rmsDbfs));
        j.set("loudnessEstimateLufs", Value::number(a.loudnessEstimateLufs));
        j.set("loudnessIntegratedLufs", Value::number(a.loudnessIntegratedLufs));
        j.set("loudnessMomentaryMaxLufs", Value::number(a.loudnessMomentaryMaxLufs));
        j.set("loudnessShortTermMaxLufs", Value::number(a.loudnessShortTermMaxLufs));
        j.set("loudnessRangeLu", Value::number(a.loudnessRangeLu));
        j.set("truePeakDbTp", Value::number(a.truePeakDbTp));
        j.set("loudnessNote", Value::str("ITU-R BS.1770 con gating absoluto/relativo; LRA segun EBU Tech 3342; true peak 4x"));
        j.set("dominantFrequencyHz", Value::number(a.dominantFrequencyHz));
        j.set("silenceRatio", Value::number(a.silenceRatio));
        j.set("clippedSamples", Value::integer(a.clippedSamples));
        return okOut(std::move(j));
    }
    // ---- Fase 3: Plugin Host (CLAP real; VST3 solo escaneo de índice)
    auto pluginInfoJson = [](const daw::plugins::PluginInfo& info) {
        Value j = Value::object();
        j.set("path", Value::str(info.path));
        j.set("format", Value::str(info.format.empty() ? "clap" : info.format));
        j.set("classId", Value::str(info.classId));
        j.set("latencySamples", Value::integer(info.latencySamples));
        j.set("hasEditor", Value::boolean(info.hasEditor));
        j.set("isInstrument", Value::boolean(info.isInstrument));
        j.set("pluginId", Value::str(info.pluginId));
        j.set("name", Value::str(info.name));
        j.set("vendor", Value::str(info.vendor));
        j.set("version", Value::str(info.version));
        j.set("description", Value::str(info.description));
        Value feats = Value::array();
        for (const auto& f : info.features) feats.push(Value::str(f));
        j.set("features", std::move(feats));
        j.set("inputPorts", Value::integer(info.inputPorts));
        j.set("outputPorts", Value::integer(info.outputPorts));
        j.set("inputChannels", Value::integer(info.inputChannels));
        j.set("outputChannels", Value::integer(info.outputChannels));
        Value ps = Value::array();
        for (const auto& pp : info.params) {
            Value pj3 = Value::object();
            pj3.set("id", Value::integer(pp.id));
            pj3.set("name", Value::str(pp.name));
            pj3.set("minValue", Value::number(pp.minValue));
            pj3.set("maxValue", Value::number(pp.maxValue));
            pj3.set("defaultValue", Value::number(pp.defaultValue));
            pj3.set("currentValue", Value::number(pp.currentValue));
            pj3.set("automatable", Value::boolean(pp.automatable));
            ps.push(std::move(pj3));
        }
        j.set("params", std::move(ps));
        j.set("loadable", Value::boolean(true));
        return j;
    };

    if (name == "plugin.scan") {
        if (ctx.simulate) return errOut("INVALID_OPERATION", "simulate no disponible para plugin.scan (ejecuta plugins externos)");
        std::vector<std::string> dirs;
        if (const Value* arr = params.find("directories")) {
            if (!arr->isArray()) return errOut("VALIDATION_INVALID_TYPE", "directories debe ser array de rutas", "directories");
            for (const auto& dv : arr->asArray()) {
                if (!dv.isString()) return errOut("VALIDATION_INVALID_TYPE", "directories debe contener textos", "directories");
                std::string canon;
                if (!pathAllowed(dv.asString(), canon))
                    return errOut("PERMISSION_DENIED", "directorio fuera de los permitidos: " + dv.asString(), "directories");
                dirs.push_back(canon);
            }
        }
        if (dirs.empty()) {
            std::vector<std::string> candidates = {
                "C:\\Program Files\\Common Files\\CLAP",
                "C:\\Program Files\\Common Files\\VST3",
                "C:\\Program Files\\VSTPlugins",
                projectDirString()};
            for (const auto& cand : candidates) {
                std::string canonDir;
                if (pathAllowed(cand, canonDir)) dirs.push_back(canonDir);
            }
        }
        Value results = Value::array();
        for (const auto& dir : dirs) {
            std::error_code ec;
            if (!fs::exists(dir)) continue;
            for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (!it->is_regular_file(ec)) continue;
                // Resolve symlinks/junctions per entry and verify containment in the allowed dir.
                CanonicalPath fileCanon = canonicalizePath(it->path().string());
                if (!fileCanon.ok || !pathWithinDirectory(fileCanon.path, dir)) continue;
                const std::string scanPath = fileCanon.path;
                std::string fname = it->path().filename().string();
                auto endsWith = [&](const char* suf) {
                    size_t n = std::strlen(suf);
                    return fname.size() > n && fname.compare(fname.size() - n, n, suf) == 0;
                };
                if (endsWith(".clap")) {
                    daw::plugins::PluginInfo info;
                    std::string serr;
                    Value entry = Value::object();
                    entry.set("path", Value::str(scanPath));
                    entry.set("format", Value::str("clap"));
                    if (daw::plugins::scanClapPlugin(scanPath, info, serr)) {
                        entry = pluginInfoJson(info);
                    } else {
                        entry.set("loadable", Value::boolean(false));
                        entry.set("error", Value::str(serr));
                    }
                    results.push(std::move(entry));
                } else if (endsWith(".vst3")) {
                    std::string serr;
                    auto classes = daw::plugins::scanVst3Classes(scanPath, serr);
                    if (classes.empty()) {
                        Value entry = Value::object();
                        entry.set("path", Value::str(it->path().string()));
                        entry.set("format", Value::str("vst3"));
                        entry.set("loadable", Value::boolean(false));
                        entry.set("error", Value::str(serr));
                        results.push(std::move(entry));
                    }
                    for (auto& ci : classes) {
                        if (!ci.loadError.empty()) {
                            Value entry = Value::object();
                            entry.set("path", Value::str(ci.path));
                            entry.set("format", Value::str("vst3"));
                            entry.set("classId", Value::str(ci.classId));
                            entry.set("name", Value::str(ci.name));
                            entry.set("loadable", Value::boolean(false));
                            entry.set("error", Value::str(ci.loadError));
                            results.push(std::move(entry));
                        } else {
                            results.push(pluginInfoJson(ci));
                        }
                    }
                }
            }
        }
        Value out = Value::object();
        out.set("plugins", results);
        out.set("count", Value::integer(static_cast<int64_t>(out.find("plugins")->asArray().size())));
        if (!ctx.simulate) setPluginScan(out.find("plugins")->asArray().empty() ? Value::array() : *out.find("plugins"));
        return okOut(std::move(out));
    }
    if (name == "plugin.list") {
        if (!hasPluginScan_) return errOut("INVALID_OPERATION", "aún no se ha ejecutado plugin.scan en esta sesión");
        return okOut(lastPluginScan_);
    }
    if (name == "instruments.list") {
        Value arr = Value::array();
        for (const auto& def : audio::nativeCatalog()) {
            Value j = Value::object();
            j.set("id", Value::str(def.id));
            j.set("name", Value::str(def.name));
            j.set("category", Value::str(def.category));
            j.set("native", Value::boolean(def.tag != audio::NS_NONE));
            Value ps = Value::array();
            for (const auto& pd : def.params) {
                Value pj = Value::object();
                pj.set("id", Value::integer(pd.id));
                pj.set("name", Value::str(pd.name));
                pj.set("min", Value::number(pd.minV));
                pj.set("max", Value::number(pd.maxV));
                pj.set("default", Value::number(pd.defV));
                ps.push(std::move(pj));
            }
            j.set("params", std::move(ps));
            Value prs = Value::array();
            for (const auto& pr : def.presets) prs.push(Value::str(pr.name));
            j.set("presets", std::move(prs));
            arr.push(std::move(j));
        }
        return okOut(arr);
    }
    if (name == "instrument.set_clap" || name == "instrument.set_vst3" || name == "instrument.set_synth" ||
        name == "instrument.get_params" || name == "instrument.set_param" ||
        name == "instrument.set_native" || name == "instrument.set_params") {
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        if (name == "instrument.set_synth") {
            std::string preset;
            if (auto e = reqStr(params, "preset", preset)) return errOut(*e);
            if (preset != "sine" && preset != "saw" && preset != "square")
                return errOut("VALIDATION_OUT_OF_RANGE", "preset debe ser sine|saw|square", "preset");
            InstrumentRef ref;
            ref.kind = "builtin.synth";
            ref.preset = preset;
            t->instrument = ref;
            Value j = Value::object();
            j.set("trackId", Value::integer(tid));
            j.set("kind", Value::str(ref.kind));
            j.set("preset", Value::str(preset));
            return okOut(std::move(j));
        }
        if (name == "instrument.set_native") {
            if (t->kind != TrackKind::Midi)
                return errOut("CONFLICT", "un instrumento requiere una pista MIDI", "trackId");
            std::string iid;
            if (auto e = reqStr(params, "instrumentId", iid)) return errOut(*e);
            const audio::NativeInstrumentDef* def = audio::findNativeInstrument(iid);
            if (!def || def->tag == audio::NS_NONE)
                return errOut("NOT_FOUND", "instrumento nativo no encontrado (builtin.synth va con instrument.set_synth)", "instrumentId");
            std::string presetName;
            optStr(params, "preset", presetName);
            const audio::NativePresetDef* presetDef = nullptr;
            if (!presetName.empty()) {
                for (const auto& pr : def->presets)
                    if (pr.name == presetName) presetDef = &pr;
                if (!presetDef) return errOut("NOT_FOUND", "preset no encontrado: " + presetName, "preset");
            } else if (!def->presets.empty()) {
                presetDef = &def->presets[0];
                presetName = presetDef->name;
            }
            InstrumentRef ref;
            if (def->tag == audio::NS_SAMPLER) {
                std::string src;
                if (auto e = reqStr(params, "sourcePath", src)) return errOut(*e);
                std::string canon;
                if (!pathAllowed(src, canon))
                    return errOut("PERMISSION_DENIED", "sourcePath fuera de los directorios permitidos: " + src, "sourcePath");
                audio::WavData wav;
                std::string werr;
                if (!audio::readWav(canon, wav, werr)) return errOut("IO_ERROR", werr, "sourcePath");
                ref.kind = "dawai.sampler:" + src;
            } else {
                ref.kind = iid;
            }
            ref.preset = presetName;
            if (presetDef) ref.params = presetDef->values;
            t->instrument = ref;
            Value j = Value::object();
            j.set("trackId", Value::integer(tid));
            j.set("instrumentId", Value::str(iid));
            j.set("kind", Value::str(ref.kind));
            j.set("preset", Value::str(presetName));
            return okOut(std::move(j));
        }
        if (name == "instrument.set_params") {
            if (!t->instrument || t->instrument->kind.rfind("dawai.", 0) != 0)
                return errOut("CONFLICT", "instrument.set_params requiere un instrumento nativo DAWAI", "trackId");
            const audio::NativeInstrumentDef* def = audio::findNativeInstrument(audio::nativeIdOfKind(t->instrument->kind));
            if (!def) return errOut("CONFLICT", "instrumento nativo desconocido", "trackId");
            const Value* prm = params.find("params");
            if (!prm || !prm->isObject()) return errOut("VALIDATION_INVALID_TYPE", "params (objeto) requerido", "params");
            std::vector<std::pair<uint32_t, double>> updates;
            for (const auto& kv : prm->asObject()) {
                const audio::NativeParamDef* pd = nullptr;
                for (const auto& cand : def->params)
                    if (std::string(cand.name) == kv.first) pd = &cand;
                if (!pd) return errOut("VALIDATION_OUT_OF_RANGE", "parametro desconocido: " + kv.first, kv.first);
                if (!kv.second.isNumber()) return errOut("VALIDATION_INVALID_TYPE", "valor numerico requerido para " + kv.first, kv.first);
                double v = kv.second.asDouble();
                if (!(v >= pd->minV && v <= pd->maxV))
                    return errOut("VALIDATION_OUT_OF_RANGE", "valor fuera de rango para " + kv.first, kv.first);
                updates.push_back({pd->id, v});
            }
            for (const auto& up : updates) {
                bool replaced = false;
                for (auto& kv : t->instrument->params)
                    if (kv.first == up.first) { kv.second = up.second; replaced = true; }
                if (!replaced) t->instrument->params.push_back(up);
            }
            Value j = Value::object();
            j.set("trackId", Value::integer(tid));
            j.set("instrumentId", Value::str(def->id));
            j.set("paramsApplied", Value::integer(static_cast<int64_t>(updates.size())));
            return okOut(std::move(j));
        }
        if (!t->instrument) {
            if (name == "instrument.set_clap" || name == "instrument.set_vst3") {
                // se crea abajo
            } else {
                return errOut("INVALID_OPERATION", "la pista no tiene instrumento asignado");
            }
        }
        auto clapPathOf = [](const Track& tr) -> std::string {
            if (tr.instrument && tr.instrument->kind.rfind("clap:", 0) == 0) return tr.instrument->kind.substr(5);
            return "";
        };
        auto vst3PathOf = [](const Track& tr) -> std::string {
            if (tr.instrument && tr.instrument->kind.rfind("vst3:", 0) == 0) return tr.instrument->kind.substr(5);
            return "";
        };
        if (name == "instrument.set_clap") {
            if (t->kind != TrackKind::Midi)
                return errOut("CONFLICT", "un instrumento requiere una pista MIDI", "trackId");
            std::string path;
            if (auto e = reqStr(params, "path", path)) return errOut(*e);
            std::string canon;
            if (!pathAllowed(path, canon))
                return errOut("PERMISSION_DENIED", "ruta fuera de los directorios permitidos: " + path, "path");
            daw::plugins::PluginInfo info;
            std::string serr;
            if (!daw::plugins::scanClapPlugin(canon, info, serr))
                return errOut("IO_ERROR", "el .clap no se pudo cargar/verificar: " + serr, "path");
            InstrumentRef ref;
            ref.kind = "clap:" + canon;
            ref.preset = "";
            t->instrument = ref;
            return okOut(pluginInfoJson(info));
        }
        if (name == "instrument.set_vst3") {
            if (t->kind != TrackKind::Midi)
                return errOut("CONFLICT", "un instrumento requiere una pista MIDI", "trackId");
            std::string path, classId;
            if (auto e = reqStr(params, "path", path)) return errOut(*e);
            if (auto e = optStr(params, "classId", classId)) return errOut(*e);
            std::string canon;
            if (!pathAllowed(path, canon))
                return errOut("PERMISSION_DENIED", "ruta fuera de los directorios permitidos: " + path, "path");
            daw::plugins::PluginInfo info;
            std::string serr;
            if (!daw::plugins::scanVst3Plugin(canon, classId, info, serr))
                return errOut("IO_ERROR", "el .vst3 no se pudo cargar/verificar: " + serr, "path");
            InstrumentRef ref;
            ref.kind = "vst3:" + canon;
            ref.preset = "";
            ref.pluginClassId = info.classId;
            t->instrument = ref;
            return okOut(pluginInfoJson(info));
        }
        std::string cpath = clapPathOf(*t);
        std::string vpath = vst3PathOf(*t);
        if (name == "instrument.get_params") {
            if (t->instrument && t->instrument->kind.rfind("dawai.", 0) == 0) {
                const audio::NativeInstrumentDef* def = audio::findNativeInstrument(audio::nativeIdOfKind(t->instrument->kind));
                if (!def) return errOut("CONFLICT", "instrumento nativo desconocido", "trackId");
                audio::NativeSynthParams resolved = audio::resolveNativeParams(*t->instrument, *def);
                Value j = Value::object();
                j.set("instrumentId", Value::str(def->id));
                j.set("kind", Value::str(t->instrument->kind));
                j.set("preset", Value::str(t->instrument->preset));
                Value ps = Value::array();
                for (const auto& pd : def->params) {
                    Value pj = Value::object();
                    pj.set("id", Value::integer(pd.id));
                    pj.set("name", Value::str(pd.name));
                    pj.set("value", Value::number(audio::nativeParamValue(resolved, pd.id)));
                    pj.set("min", Value::number(pd.minV));
                    pj.set("max", Value::number(pd.maxV));
                    pj.set("default", Value::number(pd.defV));
                    ps.push(std::move(pj));
                }
                j.set("params", std::move(ps));
                Value prs = Value::array();
                for (const auto& pr : def->presets) prs.push(Value::str(pr.name));
                j.set("presets", std::move(prs));
                return okOut(std::move(j));
            }
            if (!vpath.empty()) {
                daw::plugins::PluginInfo info;
                std::string serr;
                if (!daw::plugins::scanVst3Plugin(vpath, t->instrument->pluginClassId, info, serr))
                    return errOut("IO_ERROR", "no se pudo leer el plugin: " + serr);
                for (auto& pp : info.params) {
                    for (const auto& kv : t->instrument->params)
                        if (kv.first == pp.id) pp.currentValue = kv.second;
                }
                Value j = pluginInfoJson(info);
                j.set("valueSemantics", Value::str("normalized"));
                return okOut(std::move(j));
            }
            if (cpath.empty()) {
                Value j = Value::object();
                j.set("kind", Value::str(t->instrument ? t->instrument->kind : ""));
                Value presets = Value::array();
                for (const char* pr : {"sine", "saw", "square"}) presets.push(Value::str(pr));
                j.set("presets", std::move(presets));
                j.set("currentPreset", Value::str(t->instrument ? t->instrument->preset : ""));
                Value ps = Value::array();
                j.set("params", std::move(ps));
                return okOut(std::move(j));
            }
            daw::plugins::PluginInfo info;
            std::string serr;
            if (!daw::plugins::scanClapPlugin(cpath, info, serr))
                return errOut("IO_ERROR", "no se pudo leer el plugin: " + serr);
            // currentValue = valor guardado en el proyecto si existe.
            for (auto& pp : info.params) {
                for (const auto& kv : t->instrument->params)
                    if (kv.first == pp.id) pp.currentValue = kv.second;
            }
            return okOut(pluginInfoJson(info));
        }
        // instrument.set_param
        if (!vpath.empty()) {
            int64_t pid = 0;
            if (auto e = reqInt(params, "paramId", pid, *spec)) return errOut(*e);
            const Value* vv = params.find("value");
            if (!vv || !vv->isNumber()) return errOut("VALIDATION_INVALID_TYPE", "value numérico requerido", "value");
            if (!rangeCheckNum(vv->asDouble(), 0.0, 1.0, "value", err)) return errOut(err);
            daw::plugins::PluginInfo info;
            std::string serr;
            if (!daw::plugins::scanVst3Plugin(vpath, t->instrument->pluginClassId, info, serr))
                return errOut("IO_ERROR", "no se pudo leer el plugin: " + serr);
            bool found = false;
            for (const auto& pp : info.params) if (pp.id == static_cast<uint32_t>(pid)) found = true;
            if (!found) return errOut("NOT_FOUND", "paramId no existe en este plugin", "paramId");
            bool replaced = false;
            for (auto& kv : t->instrument->params) {
                if (kv.first == static_cast<uint32_t>(pid)) { kv.second = vv->asDouble(); replaced = true; }
            }
            if (!replaced) t->instrument->params.push_back({static_cast<uint32_t>(pid), vv->asDouble()});
            Value j = Value::object();
            j.set("trackId", Value::integer(tid));
            j.set("paramId", Value::integer(pid));
            j.set("value", Value::number(vv->asDouble()));
            j.set("valueSemantics", Value::str("normalized"));
            return okOut(std::move(j));
        }
        if (cpath.empty())
            return errOut("UNSUPPORTED", "set_param solo aplica a instrumentos CLAP/VST3 (el interno usa presets)");
        int64_t pid = 0;
        if (auto e = reqInt(params, "paramId", pid, *spec)) return errOut(*e);
        const Value* vv = params.find("value");
        if (!vv || !vv->isNumber()) return errOut("VALIDATION_INVALID_TYPE", "value numérico requerido", "value");
        daw::plugins::PluginInfo info;
        std::string serr;
        if (!daw::plugins::scanClapPlugin(cpath, info, serr))
            return errOut("IO_ERROR", "no se pudo leer el plugin: " + serr);
        bool found = false;
        double lo = 0, hi = 0;
        for (const auto& pp : info.params) {
            if (pp.id == static_cast<uint32_t>(pid)) { found = true; lo = pp.minValue; hi = pp.maxValue; }
        }
        if (!found) return errOut("NOT_FOUND", "paramId no existe en este plugin", "paramId");
        if (!rangeCheckNum(vv->asDouble(), lo, hi, "value", err)) return errOut(err);
        bool replaced = false;
        for (auto& kv : t->instrument->params) {
            if (kv.first == static_cast<uint32_t>(pid)) { kv.second = vv->asDouble(); replaced = true; }
        }
        if (!replaced) t->instrument->params.push_back({static_cast<uint32_t>(pid), vv->asDouble()});
        Value j = Value::object();
        j.set("trackId", Value::integer(tid));
        j.set("paramId", Value::integer(pid));
        j.set("value", Value::number(vv->asDouble()));
        return okOut(std::move(j));
    }
    // library.* se despacha en handleLibrary (fuera del frame de handle).
    // ---- Fase 2 Bloque 1: cadenas de efectos internos
    if (name == "effects.list" || name == "effects.add" || name == "effects.remove" ||
        name == "effects.update" || name == "effects.response") {
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        auto effectJson = [](const EffectDef& e) {
            Value j = Value::object();
            j.set("id", Value::integer(e.id));
            j.set("kind", Value::str(e.kind));
            j.set("enabled", Value::boolean(e.enabled));
            if (!e.pluginPath.empty()) j.set("pluginPath", Value::str(e.pluginPath));
            if (!e.pluginClassId.empty()) j.set("pluginClassId", Value::str(e.pluginClassId));
            if (!e.pluginParams.empty()) {
                Value pps = Value::array();
                for (const auto& kv : e.pluginParams) {
                    Value pj3 = Value::object();
                    pj3.set("id", Value::integer(kv.first));
                    pj3.set("value", Value::number(kv.second));
                    pps.push(std::move(pj3));
                }
                j.set("pluginParams", std::move(pps));
            }
            Value ps = Value::object();
            for (const auto& s : effectParamSpecs(e.kind))
                ps.set(s.name, Value::number(e.paramOr(s.name, s.defaultValue)));
            j.set("params", std::move(ps));
            return j;
        };
        if (name == "effects.list") {
            Value arr = Value::array();
            for (const auto& e : t->effects) arr.push(effectJson(e));
            return okOut(arr);
        }
        if (name == "effects.add") {
            std::string kind;
            if (auto e = reqStr(params, "kind", kind)) return errOut(*e);
            if (kind == "fxgrid")
                return errOut("INVALID_OPERATION", "usa fxgrid.create o fxgrid.load_preset para dispositivos FX Grid", "kind");
            if (kind == "vst3" || kind == "clap")
                return errOut("VALIDATION_OUT_OF_RANGE", "usa effects.add_plugin para efectos de plugin", "kind");
            if (!isKnownEffectKind(kind))
                return errOut("VALIDATION_OUT_OF_RANGE", "kind de efecto interno no soportado: " + kind, "kind");
            bool enabled = true;
            if (auto e = optBool(params, "enabled", enabled)) return errOut(*e);
            EffectDef def;
            def.id = p.allocId();
            def.kind = kind;
            def.enabled = enabled;
            for (const auto& s : effectParamSpecs(kind)) def.params.push_back({s.name, s.defaultValue});
            t->effects.push_back(std::move(def));
            return okOut(effectJson(t->effects.back()));
        }
        int64_t eid = 0;
        if (auto e = reqInt(params, "effectId", eid, *spec)) return errOut(*e);
        EffectDef* found = nullptr;
        for (auto& e : t->effects) if (e.id == eid) found = &e;
        if (!found) return errOut("NOT_FOUND", "efecto no encontrado en la pista", "effectId");
        if (found->kind == "fxgrid" && (name == "effects.update" || name == "effects.response"))
            return errOut("INVALID_OPERATION", "use los comandos fxgrid.* para editar dispositivos FX Grid", "effectId");
        if (name == "effects.remove") {
            if (found->kind == "fxgrid") {
                const std::string fxid = found->fxGridId;
                p.fxGrids.erase(std::remove_if(p.fxGrids.begin(), p.fxGrids.end(),
                                               [&](const FxGridInstance& fx) { return fx.id == fxid; }),
                                p.fxGrids.end());
                p.automationLanes.erase(std::remove_if(p.automationLanes.begin(), p.automationLanes.end(),
                    [&](const AutomationLane& l) {
                        return (l.target == "fxgridParam" || l.target == "fxgridMacro") && l.effectId == eid;
                    }), p.automationLanes.end());
            }
            t->effects.erase(std::remove_if(t->effects.begin(), t->effects.end(),
                                             [&](const EffectDef& e) { return e.id == eid; }),
                             t->effects.end());
            const std::string tnode = trackNodeIdFor(p, tid);
            p.routing.connections.erase(std::remove_if(p.routing.connections.begin(), p.routing.connections.end(),
                [&](const RoutingConnection& c) {
                    return c.kind == RoutingConnectionKind::Sidechain && c.targetNodeId == tnode && c.targetEffectId == eid;
                }), p.routing.connections.end());
            syncLegacyProjectionsFromRouting(p);
            Value j = Value::object();
            j.set("removedEffectId", Value::integer(eid));
            return okOut(std::move(j));
        }
        if (name == "effects.response") {
            if (found->kind != "eq") return errOut("INVALID_OPERATION", "effects.response solo aplica a eq");
            daw::audio::EqProcessor eq(*found, p.sampleRate, 2);
            Value freqs = Value::array();
            Value gains = Value::array();
            for (int i = 0; i < 24; ++i) {
                double f = 20.0 * std::pow(1000.0, i / 23.0); // 20..20000 log
                freqs.push(Value::number(f));
                gains.push(Value::number(eq.responseDbAt(f)));
            }
            Value j = Value::object();
            j.set("frequenciesHz", std::move(freqs));
            j.set("gainDb", std::move(gains));
            return okOut(std::move(j));
        }
        // effects.update
        if (params.has("enabled")) {
            bool en = false;
            if (auto e = optBool(params, "enabled", en)) return errOut(*e);
            found->enabled = en;
        }
        if (const Value* ps = params.find("params")) {
            if (!ps->isObject()) return errOut("VALIDATION_INVALID_TYPE", "params debe ser un objeto", "params");
            if (found->kind == "vst3" || found->kind == "clap") {
                // Claves = paramId decimal; valores normalizados 0..1.
                daw::plugins::PluginInfo pinfo;
                std::string serr;
                bool okScan = (found->kind == "vst3")
                                  ? daw::plugins::scanVst3Plugin(found->pluginPath, found->pluginClassId, pinfo, serr)
                                  : daw::plugins::scanClapPlugin(found->pluginPath, pinfo, serr);
                if (!okScan) return errOut("IO_ERROR", "no se pudo leer el plugin: " + serr);
                for (const auto& kv : ps->asObject()) {
                    uint32_t pid = 0;
                    try { size_t used = 0; long v = std::stol(kv.first, &used); if (used != kv.first.size() || v < 0) return errOut("VALIDATION_INVALID_TYPE", "clave de parametro no numerica", kv.first); pid = static_cast<uint32_t>(v); }
                    catch (...) { return errOut("VALIDATION_INVALID_TYPE", "clave de parametro no numerica", kv.first); }
                    if (!kv.second.isNumber()) return errOut("VALIDATION_INVALID_TYPE", "valor debe ser numero", kv.first);
                    if (!rangeCheckNum(kv.second.asDouble(), 0.0, 1.0, kv.first.c_str(), err)) return errOut(err);
                    bool exists = false;
                    for (const auto& pp : pinfo.params) if (pp.id == pid) exists = true;
                    if (!exists) return errOut("NOT_FOUND", "paramId no existe en este plugin", kv.first);
                    bool replaced = false;
                    for (auto& cur : found->pluginParams) {
                        if (cur.first == pid) { cur.second = kv.second.asDouble(); replaced = true; }
                    }
                    if (!replaced) found->pluginParams.push_back({pid, kv.second.asDouble()});
                }
                return okOut(effectJson(*found));
            }
            const auto& specs = effectParamSpecs(found->kind);
            for (const auto& kv : ps->asObject()) {
                const EffectParamSpec* sp = nullptr;
                for (const auto& s : specs) if (kv.first == s.name) sp = &s;
                if (kv.first == "sidechainTrackId") {
                    if (found->kind != "compressor")
                        return errOut("ROUTING_SIDECHAIN_UNSUPPORTED_TARGET", "solo compressor admite sidechain", "sidechainTrackId");
                    if (!kv.second.isNumber()) return errOut("VALIDATION_INVALID_TYPE", "sidechainTrackId numerico requerido", "sidechainTrackId");
                    const double rawSid = kv.second.asDouble();
                    if (!std::isfinite(rawSid) || rawSid < 0 || rawSid != std::floor(rawSid))
                        return errOut("VALIDATION_OUT_OF_RANGE", "sidechainTrackId invalido", "sidechainTrackId");
                    const int64_t sid = static_cast<int64_t>(std::llround(rawSid));
                    if (sid != 0 && !p.findTrack(sid))
                        return errOut("NOT_FOUND", "pista sidechain no encontrada", "sidechainTrackId");
                    const std::string tnode = trackNodeIdFor(p, tid);
                    p.routing.connections.erase(std::remove_if(p.routing.connections.begin(), p.routing.connections.end(),
                        [&](const RoutingConnection& c) {
                            return c.kind == RoutingConnectionKind::Sidechain && c.targetNodeId == tnode && c.targetEffectId == eid;
                        }), p.routing.connections.end());
                    if (sid != 0) {
                        RoutingConnection c;
                        c.id = "sidechain." + std::to_string(sid) + "." + std::to_string(tid) + "." + std::to_string(eid);
                        if (findRoutingConnection(p.routing, c.id)) c.id = nextConnectionId(p.routing, "route");
                        c.sourceNodeId = trackNodeIdFor(p, sid);
                        c.targetNodeId = tnode;
                        c.kind = RoutingConnectionKind::Sidechain;
                        c.gainDb = 0.0;
                        c.enabled = true;
                        c.sendMode = RoutingSendMode::PostFader;
                        c.targetEffectId = eid;
                        p.routing.connections.push_back(std::move(c));
                    }
                    continue;
                }
                if (!sp) return errOut("VALIDATION_UNKNOWN_FIELD", "parámetro no admitido: " + kv.first, kv.first);
                if (!kv.second.isNumber()) return errOut("VALIDATION_INVALID_TYPE", "valor debe ser número", kv.first);
                double v = kv.second.asDouble();
                if (!rangeCheckNum(v, sp->minValue, sp->maxValue, kv.first.c_str(), err)) return errOut(err);
                bool replaced = false;
                for (auto& cur : found->params) {
                    if (cur.first == kv.first) { cur.second = v; replaced = true; }
                }
                if (!replaced) found->params.push_back({kv.first, v});
            }
        }
        syncLegacyProjectionsFromRouting(p);
        return okOut(effectJson(*found));
    }
    // ---- Fase 2 Bloque 2: PDC
    if (name == "pdc.get") {
        int64_t sr = p.sampleRate;
        if (auto e = optInt(params, "sampleRate", sr)) return errOut(*e);
        if (!rangeCheckInt(sr, 8000, 384000, "sampleRate", err)) return errOut(err);
        audio::PdcInfo info = audio::computePdc(p, static_cast<int>(sr));
        Value j = Value::object();
        j.set("enabled", Value::boolean(info.enabled));
        j.set("sampleRate", Value::integer(sr));
        j.set("globalMaxLatencySamples", Value::integer(info.globalMaxLatencySamples));
        j.set("globalMaxLatencyMs", Value::number(sr > 0 ? info.globalMaxLatencySamples * 1000.0 / sr : 0));
        Value trs = Value::array();
        for (const auto& ti : info.tracks) {
            Value tj = Value::object();
            tj.set("trackId", Value::integer(ti.trackId));
            tj.set("isBus", Value::boolean(ti.isBus));
            tj.set("chainLatencySamples", Value::integer(ti.chainLatencySamples));
            tj.set("directDelaySamples", Value::integer(ti.directDelaySamples));
            trs.push(std::move(tj));
        }
        j.set("tracks", std::move(trs));
        Value bss = Value::array();
        for (const auto& bi : info.buses) {
            Value bj = Value::object();
            bj.set("trackId", Value::integer(bi.trackId));
            bj.set("busOrdinal", Value::integer(bi.busOrdinal));
            bj.set("inputMaxLatencySamples", Value::integer(bi.inputMaxLatencySamples));
            bj.set("chainLatencySamples", Value::integer(bi.chainLatencySamples));
            bj.set("outputDelaySamples", Value::integer(bi.outputDelaySamples));
            bss.push(std::move(bj));
        }
        j.set("buses", std::move(bss));
        return okOut(std::move(j));
    }
    if (name == "pdc.set_enabled") {
        bool en = false;
        if (auto e = optBool(params, "enabled", en)) return errOut(*e);
        if (!params.has("enabled")) return errOut("VALIDATION_MISSING_FIELD", "falta enabled", "enabled");
        p.pdcEnabled = en;
        Value j = Value::object();
        j.set("enabled", Value::boolean(en));
        return okOut(std::move(j));
    }
    if (name == "render.mp3") {
        if (!ctx.hasPermission("file"))
            return errOut("PERMISSION_DENIED", "render.mp3 exige ademas el permiso 'file'");
        std::string outPath;
        if (auto e = reqStr(params, "outputPath", outPath)) return errOut(*e);
        std::string canon;
        if (!pathAllowed(outPath, canon))
            return errOut("PERMISSION_DENIED", "outputPath fuera de los directorios permitidos: " + outPath, "outputPath");
        int64_t bitrate = 192;
        if (auto e = optInt(params, "bitrateKbps", bitrate)) return errOut(*e);
        bool allowed = bitrate == 64 || bitrate == 96 || bitrate == 128 || bitrate == 160 ||
                       bitrate == 192 || bitrate == 256 || bitrate == 320;
        if (!allowed)
            return errOut("VALIDATION_OUT_OF_RANGE", "bitrateKbps debe ser 64|96|128|160|192|256|320", "bitrateKbps");
        audio::RenderOptions opt;
        opt.sampleRate = p.sampleRate;
        opt.channels = 2;
        int64_t v64 = 0;
        if (auto e = optInt(params, "sampleRate", v64)) return errOut(*e);
        if (params.has("sampleRate")) {
            if (!rangeCheckInt(v64, 16000, 48000, "sampleRate", err)) return errOut(err);
            opt.sampleRate = static_cast<int>(v64);
        }
        int64_t startT = 0, endT = -1;
        if (auto e = optInt(params, "startTick", startT)) return errOut(*e);
        if (auto e = optInt(params, "endTick", endT)) return errOut(*e);
        opt.startTick = startT;
        opt.endTick = endT;
        bool norm = false;
        if (auto e = optBool(params, "normalize", norm)) return errOut(*e);
        opt.normalize = norm;
        audio::RenderResult rr = audio::renderProject(p, opt, projectDirString());
        if (!rr.ok) return errOut("IO_ERROR", "render: " + rr.error);
        Value j = Value::object();
        j.set("stats", statsToJson(rr.stats));
        j.set("bitrateKbps", Value::integer(bitrate));
        j.set("outputPath", Value::str(canon));
        j.set("encoder", Value::str("Microsoft MP3 Encoder (Media Foundation)"));
        if (!ctx.simulate) {
            std::string merr;
            if (!audio::encodeMp3File(rr.samples.data(), rr.stats.frames, 2, opt.sampleRate,
                                      static_cast<int>(bitrate), canon, merr))
                return errOut("IO_ERROR", merr, "outputPath");
            std::error_code ec;
            auto sz = fs::file_size(canon, ec);
            j.set("fileBytes", Value::integer(static_cast<int64_t>(ec ? 0 : sz)));
        }
        return okOut(std::move(j));
    }
    // ---- Fase 2 Bloque 5: Recording Engine
    if (name == "recording.list_devices") {
        auto devs = daw::audio::enumerateInputDevices();
        Value arr = Value::array();
        for (const auto& dv : devs) {
            Value j = Value::object();
            j.set("index", Value::integer(dv.index));
            j.set("name", Value::str(dv.name));
            arr.push(std::move(j));
        }
        Value j = Value::object();
        j.set("devices", std::move(arr));
        j.set("count", Value::integer(static_cast<int64_t>(devs.size())));
        return okOut(std::move(j));
    }
    if (name == "recording.status") {
        Value j = Value::object();
        j.set("active", Value::boolean(recActive_));
        if (recActive_ && recorder_) {
            j.set("trackId", Value::integer(recTrackId_));
            j.set("framesWritten", Value::integer(recorder_->framesWritten()));
            j.set("sampleRate", Value::integer(recorder_->sampleRate()));
            j.set("seconds", Value::number(recorder_->sampleRate() > 0
                                              ? static_cast<double>(recorder_->framesWritten()) / recorder_->sampleRate()
                                              : 0));
            j.set("deviceName", Value::str(recorder_->deviceName()));
            j.set("error", Value::str(recorder_->lastError()));
            if (recorder_->ring()) j.set("droppedFrames", Value::integer(recorder_->ring()->droppedFrames()));
        }
        return okOut(std::move(j));
    }
    if (name == "recording.start") {
        if (ctx.simulate) return errOut("INVALID_OPERATION", "simulate no soportado para recording.start (efecto externo)");
        if (!ctx.hasPermission("file"))
            return errOut("PERMISSION_DENIED", "recording.start exige ademas el permiso 'file'");
        if (recActive_) return errOut("CONFLICT", "ya hay una grabacion en curso");
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        if (t->kind == TrackKind::Bus) return errOut("CONFLICT", "no se puede grabar sobre un bus", "trackId");
        int64_t devIdx = -1, chans = 2, startTick = 0;
        bool monitor = false;
        if (auto e = optInt(params, "deviceIndex", devIdx)) return errOut(*e);
        if (auto e = optInt(params, "channels", chans)) return errOut(*e);
        if (auto e = optInt(params, "startTick", startTick)) return errOut(*e);
        if (auto e = optBool(params, "monitor", monitor)) return errOut(*e);
        if (chans != 1 && chans != 2) return errOut("VALIDATION_OUT_OF_RANGE", "channels debe ser 1|2", "channels");
        if (startTick < 0) return errOut("VALIDATION_OUT_OF_RANGE", "startTick negativo", "startTick");
        std::string projDir = projectDirString();
        fs::path recDir = fs::path(projDir) / "recordings";
        std::error_code ec;
        fs::create_directories(recDir, ec);
        if (ec) return errOut("IO_ERROR", "no se pudo crear recordings/: " + ec.message());
        auto sanitize = [](const std::string& s) {
            std::string out;
            for (char ch : s) out.push_back((ch == '\\' || ch == '/' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|') ? '_' : ch);
            return out.empty() ? std::string("track") : out;
        };
        fs::path finalPath;
        for (int n = 1;; ++n) {
            finalPath = recDir / (sanitize(t->name) + "-take" + std::to_string(n) + ".wav");
            if (!fs::exists(finalPath)) break;
        }
        fs::path tempPath = finalPath;
        tempPath += ".recording.wav";
        if (!recorder_) recorder_ = std::make_unique<daw::audio::RecordingEngine>();
        std::string rerr;
        if (!recorder_->start(static_cast<int>(devIdx), static_cast<int>(chans), tempPath.string(), rerr))
            return errOut("TRANSPORT_ERROR", rerr);
        recActive_ = true;
        recTrackId_ = tid;
        recStartTick_ = startTick;
        recMonitor_ = monitor;
        recTempPath_ = tempPath.string();
        recFinalPath_ = finalPath.string();
        t->monitor = monitor;
        if (monitor && transport.setMonitorRing) transport.setMonitorRing(recorder_->ring());
        Value j = Value::object();
        j.set("trackId", Value::integer(tid));
        j.set("deviceIndex", Value::integer(devIdx));
        j.set("deviceName", Value::str(recorder_->deviceName()));
        j.set("sampleRate", Value::integer(recorder_->sampleRate()));
        j.set("channels", Value::integer(chans));
        j.set("monitor", Value::boolean(monitor));
        j.set("takePath", Value::str(finalPath.string()));
        return okOut(std::move(j));
    }
    if (name == "recording.stop" || name == "recording.cancel") {
        if (ctx.simulate) return errOut("INVALID_OPERATION", "simulate no soportado para recording (efecto externo)");
        if (!recActive_) return errOut("INVALID_OPERATION", "no hay grabacion en curso");
        Track* t = p.findTrack(recTrackId_);
        if (name == "recording.stop" && params.has("trackId")) {
            int64_t tid = 0;
            if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
            if (tid != recTrackId_) return errOut("CONFLICT", "la grabacion en curso es de otra pista", "trackId");
        }
        auto cleanupSession = [&]() {
            if (transport.setMonitorRing) transport.setMonitorRing(nullptr);
            if (t) t->monitor = false;
            recActive_ = false;
            recTrackId_ = 0;
            recMonitor_ = false;
            recTempPath_.clear();
            recFinalPath_.clear();
        };
        if (name == "recording.cancel") {
            recorder_->cancel();
            cleanupSession();
            Value j = Value::object();
            j.set("cancelled", Value::boolean(true));
            return okOut(std::move(j));
        }
        int64_t frames = 0;
        std::string rerr;
        bool stopped = recorder_->stop(frames, rerr);
        std::string tempPath = recTempPath_;
        std::string finalPath = recFinalPath_;
        int64_t sessStartTick = recStartTick_;
        int64_t sessTrack = recTrackId_;
        if (!stopped) {
            std::error_code ec;
            fs::remove(tempPath, ec);
            cleanupSession();
            return errOut("TRANSPORT_ERROR", rerr);
        }
        if (frames <= 0) {
            std::error_code ec;
            fs::remove(tempPath, ec);
            cleanupSession();
            return errOut("INVALID_OPERATION", "la grabacion quedo vacia (0 frames); toma descartada");
        }
        // Nombre final único por si algo ocupó la ruta mientras grababa.
        {
            fs::path fp(finalPath);
            int n = 2;
            while (fs::exists(fp)) {
                fp = fs::path(finalPath).parent_path() /
                     (fs::path(finalPath).stem().string() + "-" + std::to_string(n++) + ".wav");
            }
            finalPath = fp.string();
        }
        std::error_code ec;
        fs::rename(tempPath, finalPath, ec);
        if (ec) {
            cleanupSession();
            return errOut("IO_ERROR", "no se pudo publicar la toma: " + ec.message());
        }
        if (!t) {
            cleanupSession();
            return errOut("NOT_FOUND", "la pista de la grabacion ya no existe (toma guardada en disco)", "trackId");
        }
        int64_t startTick = sessStartTick;
        if (auto e = optInt(params, "startTick", startTick)) return errOut(*e);
        if (startTick < 0) return errOut("VALIDATION_OUT_OF_RANGE", "startTick negativo", "startTick");
        std::string clipName;
        if (auto e = optStr(params, "name", clipName)) return errOut(*e);
        if (clipName.empty()) clipName = fs::path(finalPath).filename().string();
        int sr = recorder_->sampleRate();
        int64_t lenTicks = (sr > 0) ? p.secondsToTicks(static_cast<double>(frames) / sr) : 1;
        if (lenTicks <= 0) lenTicks = 1;
        AudioClip clip;
        clip.id = p.allocId();
        clip.name = clipName;
        clip.startTick = startTick;
        clip.lengthTicks = lenTicks;
        if (!p.filePath.empty()) {
            std::error_code ec2;
            fs::path rel = fs::relative(fs::path(finalPath), fs::path(projectDirString()), ec2);
            clip.sourcePath = ec2 ? finalPath : rel.string();
        } else {
            clip.sourcePath = finalPath;
        }
        clip.offsetTicks = 0;
        t->audioClips.push_back(std::move(clip));
        cleanupSession();
        Value j = Value::object();
        j.set("clipId", Value::integer(t->audioClips.back().id));
        j.set("trackId", Value::integer(sessTrack));
        j.set("path", Value::str(finalPath));
        j.set("frames", Value::integer(frames));
        j.set("sampleRate", Value::integer(sr));
        j.set("durationSeconds", Value::number(sr > 0 ? static_cast<double>(frames) / sr : 0));
        j.set("startTick", Value::integer(startTick));
        j.set("lengthTicks", Value::integer(lenTicks));
        return okOut(std::move(j));
    }
    // ---- Fase 3 Bloque 3: efectos plugin y editores
    if (name == "effects.add_plugin") {
        if (!ctx.hasPermission("file"))
            return errOut("PERMISSION_DENIED", "effects.add_plugin exige ademas el permiso 'file'");
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        std::string format, path, classId;
        if (auto e = reqStr(params, "format", format)) return errOut(*e);
        if (auto e = reqStr(params, "path", path)) return errOut(*e);
        if (auto e = optStr(params, "classId", classId)) return errOut(*e);
        if (format != "vst3" && format != "clap")
            return errOut("VALIDATION_OUT_OF_RANGE", "format debe ser vst3|clap", "format");
        std::string canon;
        if (!pathAllowed(path, canon))
            return errOut("PERMISSION_DENIED", "ruta fuera de los directorios permitidos: " + path, "path");
        bool enabled = true;
        if (auto e = optBool(params, "enabled", enabled)) return errOut(*e);
        daw::plugins::PluginInfo info;
        std::string serr;
        bool ok = (format == "vst3")
                      ? daw::plugins::scanVst3Plugin(canon, classId, info, serr)
                      : daw::plugins::scanClapPlugin(canon, info, serr);
        if (!ok) return errOut("IO_ERROR", "el plugin no se pudo cargar/verificar: " + serr, "path");
        EffectDef def;
        def.id = p.allocId();
        def.kind = format;
        def.enabled = enabled;
        def.pluginPath = canon;
        def.pluginClassId = info.classId;
        t->effects.push_back(std::move(def));
        Value j = pluginInfoJson(info);
        j.set("effectId", Value::integer(t->effects.back().id));
        j.set("trackId", Value::integer(tid));
        return okOut(std::move(j));
    }
    if (name == "plugin.open_editor" || name == "plugin.close_editor") {
        if (ctx.simulate) return errOut("INVALID_OPERATION", "simulate no disponible para editores de plugin (efecto externo)");
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        int64_t effId = 0;
        if (auto e = optInt(params, "effectId", effId)) return errOut(*e);
        if (name == "plugin.open_editor") {
            if (!transport.openEditor)
                return errOut("TRANSPORT_ERROR", "sin motor en vivo adjunto: el editor necesita la GUI o daw serve con audio");
            int64_t parent = 0;
            if (auto e = optInt(params, "parentHwnd", parent)) return errOut(*e);
            auto herr = transport.openEditor(tid, effId, static_cast<uint64_t>(parent));
            if (herr) return errOut("TRANSPORT_ERROR", *herr);
            Value j = Value::object();
            j.set("trackId", Value::integer(tid));
            j.set("effectId", Value::integer(effId));
            j.set("open", Value::boolean(true));
            return okOut(std::move(j));
        }
        if (!transport.closeEditor)
            return errOut("TRANSPORT_ERROR", "sin motor en vivo adjunto");
        bool closed = transport.closeEditor(tid, effId);
        Value j = Value::object();
        j.set("trackId", Value::integer(tid));
        j.set("effectId", Value::integer(effId));
        j.set("closed", Value::boolean(closed));
        return okOut(std::move(j));
    }
    // ---- Fase 4 B1: bitacora y eventos
    if (name == "activity.list") {
        int64_t since = 0, limit = 100;
        if (auto e = optInt(params, "sinceSeq", since)) return errOut(*e);
        if (auto e = optInt(params, "limit", limit)) return errOut(*e);
        if (!rangeCheckInt(limit, 1, 1000, "limit", err)) return errOut(err);
        std::string actorFilter;
        if (auto e = optStr(params, "actor", actorFilter)) return errOut(*e);
        bool okFilter = false;
        bool hasOkFilter = params.has("ok");
        if (hasOkFilter) {
            if (auto e = optBool(params, "ok", okFilter)) return errOut(*e);
        }
        Value arr = Value::array();
        int64_t lastShown = since;
        {
            std::lock_guard<std::mutex> lk(logMutex_);
            for (const auto& e : log_) {
                if (e.seq <= since) continue;
                if (!actorFilter.empty() && e.actor != actorFilter) continue;
                if (hasOkFilter && e.ok != okFilter) continue;
                arr.push(logEntryToJson(e));
                lastShown = e.seq;
                if (static_cast<int64_t>(arr.asArray().size()) >= limit) break;
            }
        }
        Value j = Value::object();
        j.set("entries", std::move(arr));
        j.set("nextSeq", Value::integer(lastShown));
        j.set("lastSeq", Value::integer(lastLogSeq()));
        return okOut(std::move(j));
    }
    if (name == "activity.summary") {
        Value byActor = Value::object();
        Value byCategory = Value::object();
        int64_t total = 0, failures = 0;
        {
            std::lock_guard<std::mutex> lk(logMutex_);
            total = static_cast<int64_t>(log_.size());
            for (const auto& e : log_) {
                if (!e.ok) ++failures;
                auto bump = [](Value& m, const std::string& k) {
                    const Value* cur = m.find(k);
                    m.set(k, Value::integer(cur ? cur->asInt() + 1 : 1));
                };
                bump(byActor, e.actor);
                bump(byCategory, e.category);
            }
        }
        Value j = Value::object();
        j.set("total", Value::integer(total));
        j.set("failures", Value::integer(failures));
        j.set("byActor", std::move(byActor));
        j.set("byCategory", std::move(byCategory));
        j.set("lastSeq", Value::integer(lastLogSeq()));
        return okOut(std::move(j));
    }
    if (name == "events.subscribe") {
        Subscription sub;
        sub.cursor = lastLogSeq();
        if (const Value* cats = params.find("categories")) {
            if (!cats->isArray()) return errOut("VALIDATION_INVALID_TYPE", "categories debe ser array de textos", "categories");
            for (const auto& cv : cats->asArray()) {
                if (!cv.isString()) return errOut("VALIDATION_INVALID_TYPE", "categories debe contener textos", "categories");
                sub.categories.push_back(cv.asString());
            }
        }
        int64_t id = nextSubscriptionId_++;
        subscriptions_[id] = std::move(sub);
        Value j = Value::object();
        j.set("subscriptionId", Value::integer(id));
        j.set("fromSeq", Value::integer(lastLogSeq()));
        return okOut(std::move(j));
    }
    if (name == "events.poll") {
        int64_t subId = 0;
        if (auto e = reqInt(params, "subscriptionId", subId, *spec)) return errOut(*e);
        auto it = subscriptions_.find(subId);
        if (it == subscriptions_.end()) return errOut("NOT_FOUND", "suscripcion no encontrada", "subscriptionId");
        int64_t limit = 100;
        if (auto e = optInt(params, "limit", limit)) return errOut(*e);
        if (!rangeCheckInt(limit, 1, 1000, "limit", err)) return errOut(err);
        Value arr = Value::array();
        int64_t cursor = it->second.cursor;
        auto cats = it->second.categories;
        int64_t lastShown = cursor;
        {
            std::lock_guard<std::mutex> lk(logMutex_);
            for (const auto& e : log_) {
                if (e.seq <= cursor) continue;
                lastShown = e.seq;
                if (!cats.empty() && std::find(cats.begin(), cats.end(), e.category) == cats.end()) continue;
                arr.push(logEntryToJson(e));
                if (static_cast<int64_t>(arr.asArray().size()) >= limit) break;
            }
        }
        it->second.cursor = lastShown;
        Value j = Value::object();
        j.set("events", std::move(arr));
        j.set("nextSeq", Value::integer(lastShown));
        return okOut(std::move(j));
    }
    if (name == "events.unsubscribe") {
        int64_t subId = 0;
        if (auto e = reqInt(params, "subscriptionId", subId, *spec)) return errOut(*e);
        auto it = subscriptions_.find(subId);
        if (it == subscriptions_.end()) return errOut("NOT_FOUND", "suscripcion no encontrada", "subscriptionId");
        subscriptions_.erase(it);
        Value j = Value::object();
        j.set("closed", Value::boolean(true));
        return okOut(std::move(j));
    }
    // ---- Fase 4 B2: operaciones largas (jobs)
    if (name == "jobs.list") {
        reapFinishedJobThreads();
        std::vector<std::pair<int64_t, std::shared_ptr<Job>>> jobs;
        {
            std::lock_guard<std::mutex> lk(jobsMutex_);
            for (const auto& kv : jobs_) jobs.push_back(kv);
        }
        Value arr = Value::array();
        for (const auto& kv : jobs) {
            std::lock_guard<std::mutex> jl(kv.second->mutex);
            Value j = Value::object();
            j.set("jobId", Value::integer(kv.first));
            j.set("kind", Value::str(kv.second->kind));
            j.set("state", Value::str(kv.second->state));
            j.set("progress", Value::number(kv.second->progress.load()));
            arr.push(std::move(j));
        }
        return okOut(std::move(arr));
    }
    if (name == "jobs.status") {
        int64_t jobId = 0;
        if (auto e = reqInt(params, "jobId", jobId, *spec)) return errOut(*e);
        std::shared_ptr<Job> job;
        {
            std::lock_guard<std::mutex> lk(jobsMutex_);
            auto it = jobs_.find(jobId);
            if (it == jobs_.end()) return errOut("NOT_FOUND", "job no encontrado", "jobId");
            job = it->second;
        }
        Value j = Value::object();
        {
            std::lock_guard<std::mutex> jl(job->mutex);
            j.set("jobId", Value::integer(job->id));
            j.set("kind", Value::str(job->kind));
            j.set("state", Value::str(job->state));
            j.set("progress", Value::number(job->progress.load()));
            if (job->state == "done") j.set("result", job->result);
            if (job->state == "failed") {
                Value ev = Value::object();
                ev.set("code", Value::str(job->error.code));
                ev.set("message", Value::str(job->error.message));
                j.set("error", std::move(ev));
            }
        }
        return okOut(std::move(j));
    }
    if (name == "jobs.cancel") {
        int64_t jobId = 0;
        if (auto e = reqInt(params, "jobId", jobId, *spec)) return errOut(*e);
        std::shared_ptr<Job> job;
        {
            std::lock_guard<std::mutex> lk(jobsMutex_);
            auto it = jobs_.find(jobId);
            if (it == jobs_.end()) return errOut("NOT_FOUND", "job no encontrado", "jobId");
            job = it->second;
        }
        bool terminal = false;
        std::string state;
        {
            std::lock_guard<std::mutex> jl(job->mutex);
            state = job->state;
            terminal = state == "done" || state == "failed" || state == "cancelled";
            if (!terminal) state = "cancelling";
        }
        if (!terminal) job->cancel->store(true);
        Value j = Value::object();
        j.set("jobId", Value::integer(jobId));
        j.set("state", Value::str(state));
        j.set("cancelling", Value::boolean(!terminal));
        return okOut(std::move(j));
    }
    if (name == "jobs.start") {
        std::string kind;
        if (auto e = reqStr(params, "kind", kind)) return errOut(*e);
        if (kind != "render.wav" && kind != "render.mp3" && kind != "analysis.wav")
            return errOut("VALIDATION_OUT_OF_RANGE", "kind debe ser render.wav|render.mp3|analysis.wav", "kind");
        const Value* jp = params.find("params");
        Value jparams = jp ? *jp : Value::object();
        if (!jparams.isObject()) return errOut("VALIDATION_INVALID_TYPE", "params debe ser un objeto", "params");

        auto parseRenderOpts = [&](const Value& pr, audio::RenderOptions& opt, std::string& canonOut) -> std::optional<Error> {
            std::string outPath;
            if (auto e = reqStr(pr, "outputPath", outPath)) return e;
            if (!pathAllowed(outPath, canonOut))
                return validationError("PERMISSION_DENIED", "outputPath fuera de los directorios permitidos: " + outPath, "outputPath");
            opt.sampleRate = p.sampleRate;
            opt.channels = 2;
            int64_t v64 = 0;
            if (auto e = optInt(pr, "sampleRate", v64)) return e;
            if (pr.has("sampleRate")) {
                Error re;
                if (!rangeCheckInt(v64, 8000, 384000, "sampleRate", re)) return re;
                opt.sampleRate = static_cast<int>(v64);
            }
            int64_t startT = 0, endT = -1;
            if (auto e = optInt(pr, "startTick", startT)) return e;
            if (auto e = optInt(pr, "endTick", endT)) return e;
            opt.startTick = startT;
            opt.endTick = endT;
            bool norm = false;
            if (auto e = optBool(pr, "normalize", norm)) return e;
            opt.normalize = norm;
            std::string bd = "pcm16";
            if (auto e = optStr(pr, "bitDepth", bd)) return e;
            if (!audio::parseBitDepth(bd, opt.bitDepth))
                return validationError("VALIDATION_OUT_OF_RANGE", "bitDepth debe ser pcm16|pcm24|float32", "bitDepth");
            return std::nullopt;
        };

        audio::RenderOptions opt;
        std::string canon;
        int64_t bitrate = 192;
        if (kind == "render.wav" || kind == "render.mp3") {
            if (!ctx.hasPermission("export") || !ctx.hasPermission("file"))
                return errOut("PERMISSION_DENIED", "jobs.start de render exige permisos export+file");
            if (kind == "render.mp3") {
                if (auto e = optInt(jparams, "bitrateKbps", bitrate)) return errOut(*e);
                bool allowed = bitrate == 64 || bitrate == 96 || bitrate == 128 || bitrate == 160 ||
                               bitrate == 192 || bitrate == 256 || bitrate == 320;
                if (!allowed) return errOut("VALIDATION_OUT_OF_RANGE", "bitrateKbps invalido", "bitrateKbps");
                if (jparams.has("sampleRate")) {
                    int64_t v64 = 0;
                    optInt(jparams, "sampleRate", v64);
                    if (!rangeCheckInt(v64, 16000, 48000, "sampleRate", err)) return errOut(err);
                }
            }
            if (auto e = parseRenderOpts(jparams, opt, canon)) return errOut(*e);
        } else { // analysis.wav
            if (!ctx.hasPermission("file"))
                return errOut("PERMISSION_DENIED", "jobs.start de analisis exige el permiso 'file'");
            std::string path;
            if (auto e = reqStr(jparams, "path", path)) return errOut(*e);
            if (!pathAllowed(path, canon))
                return errOut("PERMISSION_DENIED", "ruta fuera de los directorios permitidos: " + path, "path");
        }

        reapFinishedJobThreads();
        auto job = std::make_shared<Job>();
        {
            std::lock_guard<std::mutex> lk(jobsMutex_);
            job->id = nextJobId_++;
            job->kind = kind;
            job->state = "running";
            jobs_[job->id] = job;
        }
        Project projCopy = p;
        std::string baseDir = projectDirString();
        std::string actor = ctx.actor;
        bool simulate = ctx.simulate;
        job->th = std::thread([this, job, projCopy, jparams, opt, canon, baseDir, actor, simulate, kind, bitrate]() mutable {
            auto complete = [&](const std::string& state, Error jobErr, Value result) {
                std::string errorCode;
                {
                    std::lock_guard<std::mutex> jl(job->mutex);
                    job->state = state;
                    job->error = std::move(jobErr);
                    errorCode = job->error.code;
                    if (state == "done") {
                        job->result = std::move(result);
                        job->progress.store(1.0);
                    }
                }
                LogEntry le;
                le.category = "jobs";
                le.command = "jobs." + kind;
                le.actor = actor;
                le.ok = state == "done";
                le.errorCode = errorCode;
                appendLog(std::move(le));
            };
            if (kind == "analysis.wav") {
                job->progress.store(0.5);
                if (job->cancel->load()) { complete("cancelled", validationError("CANCELLED", "cancelado por el usuario"), Value::null()); return; }
                bool anCancelled = false;
                audio::WavAnalysis a = audio::analyzeWav(canon, job->cancel.get(), &anCancelled);
                if (anCancelled) { complete("cancelled", validationError("CANCELLED", "cancelado por el usuario"), Value::null()); return; }
                if (!a.ok) { complete("failed", validationError("IO_ERROR", a.error), Value::null()); return; }
                Value j = Value::object();
                j.set("path", Value::str(canon));
                j.set("integratedLufs", Value::number(a.loudnessIntegratedLufs));
                j.set("truePeakDbTp", Value::number(a.truePeakDbTp));
                j.set("loudnessRangeLu", Value::number(a.loudnessRangeLu));
                j.set("peak", Value::number(a.peak));
                j.set("rms", Value::number(a.rms));
                if (simulate) j.set("simulated", Value::boolean(true));
                complete("done", Error{}, std::move(j));
                return;
            }
            opt.progress = [job, kind](double p) {
                job->progress.store(kind == "render.mp3" ? p * 0.8 : p);
            };
            opt.cancelRequested = job->cancel.get();
            audio::RenderResult rr = audio::renderProject(projCopy, opt, baseDir);
            if (rr.cancelled || job->cancel->load()) {
                complete("cancelled", validationError("CANCELLED", "cancelado por el usuario"), Value::null());
                return;
            }
            if (!rr.ok) { complete("failed", validationError("IO_ERROR", rr.error), Value::null()); return; }
            Value j = Value::object();
            j.set("outputPath", Value::str(canon));
            j.set("stats", statsToJson(rr.stats));
            if (kind == "render.mp3") {
                j.set("bitrateKbps", Value::integer(bitrate));
                j.set("encoder", Value::str("Microsoft MP3 Encoder (Media Foundation)"));
                if (!simulate) {
                    std::function<void(double)> prog = [job](double p) { job->progress.store(0.8 + p * 0.2); };
                    std::string merr;
                    if (!audio::encodeMp3File(rr.samples.data(), rr.stats.frames, 2, opt.sampleRate,
                                              static_cast<int>(bitrate), canon, merr, &prog, job->cancel.get())) {
                        if (merr == "cancelled") complete("cancelled", validationError("CANCELLED", "cancelado por el usuario"), Value::null());
                        else complete("failed", validationError("IO_ERROR", merr), Value::null());
                        return;
                    }
                    std::error_code ec;
                    j.set("fileBytes", Value::integer(static_cast<int64_t>(fs::file_size(canon, ec))));
                }
            } else {
                j.set("bitDepth", Value::str(audio::toString(opt.bitDepth)));
                if (!simulate) {
                    std::string werr;
                    if (job->cancel->load()) { complete("cancelled", validationError("CANCELLED", "cancelado por el usuario"), Value::null()); return; }
                    if (!audio::writeWav(canon, rr.samples.data(), rr.stats.frames, 2, opt.sampleRate, opt.bitDepth, werr)) {
                        complete("failed", validationError("IO_ERROR", werr), Value::null());
                        return;
                    }
                }
            }
            if (simulate) j.set("simulated", Value::boolean(true));
            complete("done", Error{}, std::move(j));
        });
        Value j = Value::object();
        j.set("jobId", Value::integer(job->id));
        j.set("kind", Value::str(kind));
        j.set("state", Value::str("running"));
        return okOut(std::move(j));
    }
    // extensions.* se despacha en handleExtensions (fuera del frame de handle).
    // ---- Fase 4 B5: estado y presets de plugins via IA
    if (name == "plugin.get_state" || name == "plugin.save_state" ||
        name == "plugin.load_state" || name == "plugin.presets") {
        if (name == "plugin.save_state" && ctx.simulate)
            return errOut("INVALID_OPERATION", "simulate no disponible para plugin.save_state (captura estado vivo)");
        int64_t tid = 0;
        if (auto e = reqInt(params, "trackId", tid, *spec)) return errOut(*e);
        Track* t = nullptr;
        if (auto o = needTrack(tid, t)) return *o;
        int64_t effId = 0;
        if (auto e = optInt(params, "effectId", effId)) return errOut(*e);
        EffectDef* eff = nullptr;
        if (effId != 0) {
            for (auto& ef : t->effects) if (ef.id == effId) eff = &ef;
            if (!eff) return errOut("NOT_FOUND", "efecto no encontrado en la pista", "effectId");
            if (eff->kind != "vst3" && eff->kind != "clap")
                return errOut("INVALID_OPERATION", "el efecto no es un plugin");
        }
        auto storedState = [&]() -> std::string {
            if (eff) return eff->pluginStateBase64;
            return t->instrument ? t->instrument->pluginStateBase64 : std::string();
        };
        auto targetFormat = [&]() -> std::string {
            if (eff) return eff->kind;
            if (t->instrument && t->instrument->kind.rfind("vst3:", 0) == 0) return "vst3";
            if (t->instrument && t->instrument->kind.rfind("clap:", 0) == 0) return "clap";
            return "";
        };
        auto targetPath = [&]() -> std::string {
            if (eff) return eff->pluginPath;
            std::string k = targetFormat();
            if (k.empty() || !t->instrument) return "";
            return t->instrument->kind.substr(k.size() + 1);
        };
        if (name == "plugin.get_state") {
            if (targetFormat().empty())
                return errOut("INVALID_OPERATION", "la pista no tiene instrumento/efecto plugin en el objetivo");
            Value j = Value::object();
            j.set("trackId", Value::integer(tid));
            j.set("effectId", Value::integer(effId));
            j.set("format", Value::str(targetFormat()));
            std::string st = storedState();
            j.set("hasState", Value::boolean(!st.empty()));
            j.set("stateBase64", Value::str(st));
            return okOut(std::move(j));
        }
        if (name == "plugin.load_state") {
            if (targetFormat().empty())
                return errOut("INVALID_OPERATION", "objetivo sin plugin");
            std::string b64;
            if (auto e = reqStr(params, "stateBase64", b64)) return errOut(*e);
            std::vector<unsigned char> raw;
            if (b64.empty() || !daw::plugins::base64Decode(b64, raw) || raw.empty())
                return errOut("VALIDATION_INVALID_TYPE", "stateBase64 ilegible", "stateBase64");
            if (eff) eff->pluginStateBase64 = b64;
            else t->instrument->pluginStateBase64 = b64;
            Value j = Value::object();
            j.set("loaded", Value::boolean(true));
            j.set("bytes", Value::integer(static_cast<int64_t>(raw.size())));
            return okOut(std::move(j));
        }
        if (name == "plugin.save_state") {
            if (targetFormat().empty())
                return errOut("INVALID_OPERATION", "objetivo sin plugin");
            if (!transport.capturePluginState)
                return errOut("TRANSPORT_ERROR", "sin motor en vivo adjunto: no hay instancia viva de la que capturar");
            std::string outB64, cerr2;
            if (!transport.capturePluginState(tid, effId, outB64, cerr2))
                return errOut("TRANSPORT_ERROR", cerr2);
            if (eff) eff->pluginStateBase64 = outB64;
            else t->instrument->pluginStateBase64 = outB64;
            Value j = Value::object();
            j.set("saved", Value::boolean(true));
            j.set("stateBase64", Value::str(outB64));
            return okOut(std::move(j));
        }
        // plugin.presets
        {
            std::string fmt = targetFormat();
            if (fmt.empty()) return errOut("INVALID_OPERATION", "objetivo sin plugin");
            daw::plugins::PluginInfo info;
            std::string serr;
            bool ok = (fmt == "vst3")
                          ? daw::plugins::scanVst3Plugin(targetPath(), eff ? eff->pluginClassId : t->instrument->pluginClassId, info, serr)
                          : daw::plugins::scanClapPlugin(targetPath(), info, serr);
            if (!ok) return errOut("IO_ERROR", "no se pudo leer el plugin: " + serr);
            Value arr = Value::array();
            for (const auto& pp : info.params) {
                if (pp.stepCount <= 0) continue;
                Value pj3 = Value::object();
                pj3.set("id", Value::integer(pp.id));
                pj3.set("name", Value::str(pp.name));
                pj3.set("stepCount", Value::integer(pp.stepCount));
                pj3.set("currentValue", Value::number(pp.currentValue));
                arr.push(std::move(pj3));
            }
            Value j = Value::object();
            j.set("presets", std::move(arr));
            j.set("note", Value::str("parametros discretos expuestos por el plugin (sin enumeracion de nombres propia)"));
            return okOut(std::move(j));
        }
    }
    // learn.*/tutor.* se despachan en handleLearning (fuera del frame de handle).
    return errOut("UNSUPPORTED", "comando no disponible en esta fase: " + name);
}

} // namespace daw::core
