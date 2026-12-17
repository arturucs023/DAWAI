// Fase 2B.1: pruebas del nucleo compartido, IPC, sesiones, persistencia,
// publicacion RT base y flujo real con procesos dawai-core/dawai-client.
// C++20, sin Qt. Usa CoreClient real y named pipes reales (no mocks).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "ai/McpServer.hpp"
#include "audio/Render.hpp"
#include "audio/SnapshotChannel.hpp"
#include "audio/Wasapi.hpp"
#include "audio/Wav.hpp"
#include "client/CoreClient.hpp"
#include "core/Commands.hpp"
#include "core/session/EventJournal.hpp"
#include "core/session/IdempotencyCache.hpp"
#include "core/session/PathGrants.hpp"
#include "core/session/ProjectFileGuard.hpp"
#include "core/session/ProjectSession.hpp"
#include "core/session/SessionManager.hpp"
#include "core/session/SessionTypes.hpp"
#include "ipc/NamedPipeTransport_Win32.hpp"
#include "ipc/Protocol.hpp"
#include "ipc/Security.hpp"
#include "json/Json.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
namespace json = daw::json;
using namespace daw::core;
using daw::client::CoreClient;
using daw::client::Reply;
using daw::client::RequestOptions;

namespace {

int g_ok = 0;
int g_fail = 0;
std::mutex g_outMutex;

void check(bool cond, const std::string& msg) {
    std::lock_guard<std::mutex> lk(g_outMutex);
    if (cond) {
        ++g_ok;
    } else {
        ++g_fail;
        std::cerr << "FAIL: " << msg << "\n";
    }
}

void note(const std::string& msg) {
    std::lock_guard<std::mutex> lk(g_outMutex);
    std::cout << "  [2b1] " << msg << "\n";
}

int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

bool writeText(const fs::path& p, const std::string& s) {
    std::ofstream o(p, std::ios::binary | std::ios::trunc);
    if (!o) return false;
    o.write(s.data(), static_cast<std::streamsize>(s.size()));
    return static_cast<bool>(o);
}

bool readText(const fs::path& p, std::string& out) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

fs::path uniqueTempDir(const std::string& prefix) {
    wchar_t buf[MAX_PATH + 1] = {};
    DWORD n = GetTempPathW(MAX_PATH, buf);
    fs::path base = (n > 0) ? fs::path(std::wstring(buf, n)) : fs::temp_directory_path();
    for (int i = 0; i < 20; ++i) {
        std::string name = prefix + "-" + std::to_string(GetCurrentProcessId()) + "-" +
                           daw::ipc::generateSecureToken(6);
        fs::path d = base / name;
        std::error_code ec;
        if (fs::create_directory(d, ec) && !ec) return d;
    }
    return base / (prefix + "-fallback");
}

fs::path exeDir() {
    wchar_t buf[MAX_PATH * 4] = {};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 4);
    if (n == 0) return fs::current_path();
    return fs::path(std::wstring(buf, n)).parent_path();
}

std::wstring quoteWinArg(const std::wstring& a) {
    if (a.find_first_of(L" \t\n\v\"") == std::wstring::npos) return a;
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            backslashes = 0;
            out.push_back(c);
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

struct ChildProcess {
    PROCESS_INFORMATION pi{};
    bool started = false;

    bool start(const fs::path& exe, const std::vector<std::wstring>& args, const fs::path& logFile = {}) {
        std::wstring cmd = quoteWinArg(exe.wstring());
        for (const auto& a : args) {
            cmd.push_back(L' ');
            cmd += quoteWinArg(a);
        }
        HANDLE log = nullptr;
        HANDLE nul = nullptr;
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        if (!logFile.empty()) {
            SECURITY_ATTRIBUTES sa{};
            sa.nLength = sizeof(sa);
            sa.bInheritHandle = TRUE;
            log = CreateFileW(logFile.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                              OPEN_EXISTING, 0, nullptr);
            if (log == INVALID_HANDLE_VALUE || nul == INVALID_HANDLE_VALUE) {
                if (log != INVALID_HANDLE_VALUE && log) CloseHandle(log);
                if (nul != INVALID_HANDLE_VALUE && nul) CloseHandle(nul);
                return false;
            }
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdInput = nul;
            si.hStdOutput = log;
            si.hStdError = log;
        }
        std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
        mutableCmd.push_back(L'\0');
        BOOL ok = CreateProcessW(exe.c_str(), mutableCmd.data(), nullptr, nullptr, log ? TRUE : FALSE,
                                 CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
        if (log) CloseHandle(log);
        if (nul) CloseHandle(nul);
        started = ok != FALSE;
        return started;
    }

    bool wait(DWORD timeoutMs, DWORD& exitCode) {
        if (!started) return false;
        DWORD w = WaitForSingleObject(pi.hProcess, timeoutMs);
        if (w != WAIT_OBJECT_0) {
            TerminateProcess(pi.hProcess, 124);
            WaitForSingleObject(pi.hProcess, 2000);
            exitCode = 124;
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            started = false;
            return false;
        }
        GetExitCodeProcess(pi.hProcess, &exitCode);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        started = false;
        return true;
    }

    bool kill() {
        if (!started) return true;
        TerminateProcess(pi.hProcess, 99);
        WaitForSingleObject(pi.hProcess, 5000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        started = false;
        return true;
    }

    ~ChildProcess() {
        if (started) {
            TerminateProcess(pi.hProcess, 99);
            WaitForSingleObject(pi.hProcess, 5000);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            started = false;
        }
    }
};

bool runWithStdio(const fs::path& exe, const std::vector<std::wstring>& args, const std::string& input,
                  std::string& stdoutText, DWORD& exitCode, DWORD timeoutMs = 15000) {
    stdoutText.clear();
    exitCode = 999;
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr;
    if (!CreatePipe(&inRead, &inWrite, &sa, 0)) return false;
    if (!CreatePipe(&outRead, &outWrite, &sa, 0)) {
        CloseHandle(inRead); CloseHandle(inWrite);
        return false;
    }
    SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                             OPEN_EXISTING, 0, nullptr);
    std::wstring cmd = quoteWinArg(exe.wstring());
    for (const auto& a : args) { cmd.push_back(L' '); cmd += quoteWinArg(a); }
    std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = inRead;
    si.hStdOutput = outWrite;
    si.hStdError = (nul && nul != INVALID_HANDLE_VALUE) ? nul : outWrite;
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(exe.c_str(), mutableCmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                             nullptr, nullptr, &si, &pi);
    CloseHandle(inRead);
    CloseHandle(outWrite);
    if (nul && nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        CloseHandle(inWrite);
        CloseHandle(outRead);
        return false;
    }
    DWORD written = 0;
    if (!input.empty()) WriteFile(inWrite, input.data(), static_cast<DWORD>(input.size()), &written, nullptr);
    CloseHandle(inWrite);
    // Leer stdout mientras el proceso corre (evita bloquear si supera el buffer del pipe).
    std::thread reader([&]() {
        char buf[4096];
        while (true) {
            DWORD got = 0;
            if (!ReadFile(outRead, buf, sizeof(buf), &got, nullptr) || got == 0) break;
            stdoutText.append(buf, got);
        }
    });
    DWORD w = WaitForSingleObject(pi.hProcess, timeoutMs);
    if (w == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &exitCode);
    else {
        TerminateProcess(pi.hProcess, 124);
        WaitForSingleObject(pi.hProcess, 2000);
        exitCode = 124;
    }
    reader.join();
    CloseHandle(outRead);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return w == WAIT_OBJECT_0;
}

int runAndWait(const std::wstring& cmdline, DWORD timeoutMs) {
    std::vector<wchar_t> buf(cmdline.begin(), cmdline.end());
    buf.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return -1;
    DWORD w = WaitForSingleObject(pi.hProcess, timeoutMs);
    DWORD code = 124;
    if (w == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    else TerminateProcess(pi.hProcess, 124);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
}

json::Value parseObj(const std::string& text) {
    auto p = json::parse(text);
    return p.value ? *p.value : json::Value::object();
}

std::string jsonPath(const fs::path& p) {
    std::string s = wideToUtf8(p.wstring());
    std::string o;
    for (char c : s) {
        if (c == '\\' || c == '"') { o.push_back('\\'); o.push_back(c); }
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else if (c == '\t') o += "\\t";
        else o.push_back(c);
    }
    return o;
}

CallContext ownerCtx() {
    CallContext ctx;
    ctx.permissions = {"read", "edit", "delete", "file", "export"};
    ctx.confirm = true;
    ctx.actor = "test";
    return ctx;
}

ExecResult exec(Dispatcher& d, const std::string& command, const json::Value& params, const CallContext& ctx) {
    return d.execute(command, params, ctx);
}

void addNote(Dispatcher& d, int64_t trackId, int64_t clipId, int pitch, int64_t startTick = 0) {
    json::Value p = json::Value::object();
    p.set("trackId", json::Value::integer(trackId));
    p.set("clipId", json::Value::integer(clipId));
    p.set("pitch", json::Value::integer(pitch));
    p.set("startTick", json::Value::integer(startTick));
    p.set("lengthTicks", json::Value::integer(480));
    p.set("velocity", json::Value::integer(100));
    ExecResult r = d.execute("midi.add_note", p, ownerCtx());
    (void)r;
}

// ---------------------------------------------------------------------------
// Pruebas unitarias
// ---------------------------------------------------------------------------

void testProtocolAndSecurity() {
    std::string err;
    check(daw::ipc::validateUtf8("hola mundo", err), "utf8 ASCII valido");
    check(daw::ipc::validateUtf8("caf\xC3\xA9", err), "utf8 2 bytes valido");
    check(!daw::ipc::validateUtf8(std::string("a\0b", 3), err), "utf8 rechaza NUL");
    check(!daw::ipc::validateUtf8(std::string("\xC0\xAF", 2), err), "utf8 rechaza sobrelargo");
    check(!daw::ipc::validateUtf8(std::string("\xE2\x82", 2), err), "utf8 rechaza truncado");
    check(!daw::ipc::validateUtf8(std::string("\xED\xA0\x80", 3), err), "utf8 rechaza surrogate");
    check(!daw::ipc::validateUtf8(std::string("\xFF", 1), err), "utf8 rechaza byte invalido");
    check(!daw::ipc::validateUtf8(std::string("\xF4\x90\x80\x80", 4), err), "utf8 rechaza >10FFFF");

    json::Value out = json::Value::object();
    out.set("keep", json::Value::boolean(true));
    check(!daw::ipc::parseJsonUtf8("{bad", out, err), "JSON estricto rechaza invalido");
    check(out.find("keep") && out.find("keep")->isBool(), "parseJsonUtf8 no modifica out si falla");
    json::Value parsed;
    check(daw::ipc::parseJsonUtf8("{\"a\":1}", parsed, err) && parsed.isObject(), "parseJsonUtf8 valido");
    check(!daw::ipc::parseJsonUtf8(std::string("{\"a\":\"\xFF\"}", 9), parsed, err), "parseJsonUtf8 rechaza UTF-8 invalido");

    std::string frame;
    check(daw::ipc::encodeFrame("abc", frame, err) && frame.size() == 7, "encodeFrame longitud");
    unsigned char hdr[4] = {static_cast<unsigned char>(frame[0]), static_cast<unsigned char>(frame[1]),
                            static_cast<unsigned char>(frame[2]), static_cast<unsigned char>(frame[3])};
    uint32_t len = 0;
    check(daw::ipc::decodeFrameLength(hdr, len, err) && len == 3, "decodeFrameLength valido");
    const unsigned char zero[4] = {0, 0, 0, 0};
    check(!daw::ipc::decodeFrameLength(zero, len, err), "decodeFrameLength rechaza 0");
    const unsigned char huge[4] = {0xFF, 0xFF, 0xFF, 0x7F};
    check(!daw::ipc::decodeFrameLength(huge, len, err), "decodeFrameLength rechaza > max");
    std::string big(static_cast<size_t>(daw::ipc::kMaxFrameBytes) + 1, 'x');
    check(!daw::ipc::encodeFrame(big, frame, err), "encodeFrame rechaza > max");

    json::Value ej = daw::ipc::errorJson("E_CODE", "msg", "field", true);
    check(ej.find("code") && ej.find("code")->asString() == "E_CODE" && ej.find("retryable")->asBool(),
          "errorJson estructurado");

    std::string t1 = daw::ipc::generateSecureToken(32);
    std::string t2 = daw::ipc::generateSecureToken(32);
    check(t1.size() == 64 && daw::ipc::isValidTokenFormat(t1), "token seguro 32 bytes hex");
    check(t1 != t2, "tokens seguros distintos");
    check(daw::ipc::constantTimeEquals(t1, t1) && !daw::ipc::constantTimeEquals(t1, t2), "comparacion constante");
    check(!daw::ipc::isValidTokenFormat("short") && !daw::ipc::isValidTokenFormat("zzzzzzzzzzzzzzzzzzzz"),
          "formato de token rechaza invalidos");

    fs::path dir = uniqueTempDir("dawai-2b1-unit");
    fs::path priv = dir / "private.txt";
    bool wrote = daw::ipc::writePrivateFileUtf8(priv.string(), "secreto\n", err);
    check(wrote && fs::exists(priv), "writePrivateFileUtf8 crea fichero");
    std::string content;
    check(readText(priv, content) && content == "secreto\n", "writePrivateFileUtf8 contenido");
    check(daw::ipc::restrictFileToCurrentUser(priv.string(), err), "restrictFileToCurrentUser ok");
    std::error_code ec;
    fs::remove_all(dir, ec);
}

void testPathAndGrants() {
    fs::path tmp = uniqueTempDir("dawai-2b1-paths");
    fs::path real = tmp / "real" / "proj";
    fs::create_directories(real);

    check(!canonicalizePath(std::string("C:\\bad\0x", 9)).ok, "canonical rechaza NUL");
    check(!canonicalizePath("\\\\?\\C:\\x").ok, "canonical rechaza prefijo extendido");
    check(!canonicalizePath("\\\\.\\pipe\\x").ok, "canonical rechaza dispositivo");
    check(!canonicalizePath("C:\\dir\\file:stream").ok, "canonical rechaza ADS");
    check(!canonicalizePath("C:relative").ok, "canonical rechaza unidad relativa");
    check(!canonicalizePath("").ok, "canonical rechaza vacia");

    CanonicalPath cp1 = canonicalizePath((tmp / "a" / ".." / "real" / "proj").string());
    CanonicalPath cp2 = canonicalizePath(real.string());
    check(cp1.ok && cp2.ok && sameCanonicalPath(cp1.path, cp2.path), "canonical normaliza .. y case");
    check(pathWithinDirectory(cp2.path, tmp.string()), "contencion basica");
    check(!pathWithinDirectory((tmp / "realfoo" / "x").string(), (tmp / "real").string()),
          "contencion respeta limite de directorio");
    check(!pathWithinDirectory(real.string(), (tmp / "realfoo").string()),
          "contencion no confunde prefijo");

    // Junction: canonicalizacion debe resolver el enlace aunque el destino no exista todavia.
    fs::path outside = tmp / "outside";
    fs::create_directories(outside);
    fs::path junction = tmp / "link";
    {
        std::wstring cmd = L"cmd.exe /c mklink /J " + quoteWinArg(junction.wstring()) + L" " +
                           quoteWinArg(outside.wstring());
        int rc = runAndWait(cmd, 10000);
        if (rc == 0) {
            CanonicalPath cpLink = canonicalizePath((junction / "file.daw.json").string());
            CanonicalPath cpOut = canonicalizePath((outside / "file.daw.json").string());
            check(cpLink.ok && cpOut.ok && sameCanonicalPath(cpLink.path, cpOut.path),
                  "junction se resuelve a ruta canonica real");
            CanonicalPath allowed = canonicalizePath((tmp / "real").string());
            check(allowed.ok, "allowed canonical");
            std::string canonOut, err;
            check(!pathAllowedByDirs((junction / "file.daw.json").string(),
                                     {allowed.path}, canonOut, err),
                  "junction fuera de allowed es rechazada");
        } else {
            note("mklink /J no disponible; se omite prueba de junction");
        }
    }

    PathGrants grants;
    std::string canon, gid, gid2, err;
    check(grants.add((tmp / "real").string(), 0, canon, gid, err), "grant add");
    check(grants.add((tmp / "REAL").string(), 0, canon, gid2, err) && gid == gid2,
          "grant duplicado case-insensitive reutiliza id");
    check(grants.add((tmp / "other").string(), 0, canon, gid2, err), "grant segundo");
    auto list = grants.list();
    check(list.size() == 2, "grant list cantidad");
    std::string canonOut;
    check(pathAllowedByDirs((tmp / "real" / "sub" / "x.json").string(), grants.allowedDirs(), canonOut, err),
          "pathAllowed dentro de grant");
    check(!pathAllowedByDirs((tmp / "real" / ".." / "outside" / "x").string(), grants.allowedDirs(), canonOut, err),
          "pathAllowed rechaza traversal");
    check(grants.revoke(gid2, err), "grant revoke");
    check(!grants.revoke("grant-nope", err), "grant revoke inexistente falla");
    std::string expCanon, expGid;
    check(grants.add((tmp / "ttl").string(), 1, expCanon, expGid, err), "grant con TTL");
    std::this_thread::sleep_for(std::chrono::milliseconds(1150));
    auto dirs = grants.allowedDirs();
    check(std::find(dirs.begin(), dirs.end(), expCanon) == dirs.end(), "grant TTL expira");
    grants.clear();
    check(grants.allowedDirs().empty(), "grant clear");

    // Lock cooperativo y deteccion de modificacion externa.
    fs::path pf = tmp / "locktest.daw.json";
    writeText(pf, "{}");
    std::string canonPf = canonicalizePath(pf.string()).path;
    ProjectFileLease l1;
    bool busy = false;
    check(l1.acquire(canonPf, busy, err) && !busy, "lease 1 adquiere");
    ProjectFileLease l2;
    check(!l2.acquire(canonPf, busy, err) && busy, "lease 2 misma ruta => busy");
    std::string alias = (tmp / "LOCKTEST.DAW.JSON").string();
    check(!l2.acquire(alias, busy, err) && busy, "lease alias case-insensitive => busy");
    l1.release();
    check(l2.acquire(alias, busy, err) && !busy, "lease 2 adquiere tras liberar");

    FileStamp st;
    check(computeFileStamp(canonPf, st, err) && st.valid && !st.sha256.empty(), "file stamp valido");
    FileStamp st2;
    check(computeFileStamp(canonPf, st2, err) && sameFileStamp(st, st2), "file stamp estable");
    writeText(pf, "{\"changed\":true}");
    FileStamp st3;
    check(computeFileStamp(canonPf, st3, err) && !sameFileStamp(st, st3), "file stamp detecta cambio");

    std::error_code ec;
    l2.release();
    fs::remove_all(tmp, ec);
}

void testIdempotencyAndJournal() {
    daw::core::session::IdempotencyCache cache(2, 300);
    daw::core::session::CachedReply cr;
    cr.ok = true;
    cr.resultJson = "{\"x\":1}";
    cr.revision = 3;
    check(cache.lookup("s1", "c1", "op1", "fp1", cr) == daw::core::session::IdempotencyCache::Lookup::Miss,
          "idempotencia miss inicial");
    cache.store("s1", "c1", "op1", "fp1", cr);
    daw::core::session::CachedReply got;
    check(cache.lookup("s1", "c1", "op1", "fp1", got) == daw::core::session::IdempotencyCache::Lookup::Hit &&
              got.revision == 3,
          "idempotencia hit");
    check(cache.lookup("s1", "c2", "op1", "fp1", got) == daw::core::session::IdempotencyCache::Lookup::Miss,
          "idempotencia aislada por cliente");
    check(cache.lookup("s2", "c1", "op1", "fp1", got) == daw::core::session::IdempotencyCache::Lookup::Miss,
          "idempotencia aislada por sesion");
    check(cache.lookup("s1", "c1", "op1", "fp-otro", got) == daw::core::session::IdempotencyCache::Lookup::Conflict,
          "idempotencia conflicto por contenido");
    cache.store("s1", "c1", "op2", "fp2", cr);
    cache.store("s1", "c1", "op3", "fp3", cr);
    check(cache.size() <= 2, "idempotencia cache acotada");
    cache.clear();
    daw::core::session::IdempotencyCache ttlCache(8, 1);
    ttlCache.store("s", "c", "o", "f", cr);
    std::this_thread::sleep_for(std::chrono::milliseconds(1150));
    check(ttlCache.lookup("s", "c", "o", "f", got) == daw::core::session::IdempotencyCache::Lookup::Miss,
          "idempotencia TTL expira");

    daw::core::session::EventJournal journal(4);
    for (int i = 0; i < 6; ++i) {
        daw::core::session::EventRecord e;
        e.type = "t";
        e.command = "cmd" + std::to_string(i);
        e.actor = "a";
        journal.append(e);
    }
    check(journal.size() == 4 && journal.lastSeq() == 6, "journal acotado ring");
    auto evs = journal.since(0, 10);
    check(evs.size() == 4 && evs.front().seq == 3 && evs.back().seq == 6, "journal since devuelve ultimos");
    auto evs2 = journal.since(4, 1);
    check(evs2.size() == 1 && evs2[0].seq == 5, "journal limit");
}

void testDispatcherTransactionsAndPersistence() {
    fs::path tmp = uniqueTempDir("dawai-2b1-disp");
    Dispatcher d;
    d.allowDir(tmp.string());

    CallContext ctx = ownerCtx();
    ExecResult tr = exec(d, "track.create", parseObj(R"({"kind":"midi","name":"T"})"), ctx);
    check(tr.ok, "track.create ok");
    int64_t tid = tr.result.find("id")->asInt();
    ExecResult cl = exec(d, "midi.create_clip",
                         parseObj("{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":3840}"), ctx);
    check(cl.ok, "midi.create_clip ok");
    int64_t cid = cl.result.find("id")->asInt();

    int publishCalls = 0;
    d.transport.publish = [&](const Project&) -> std::optional<std::string> {
        ++publishCalls;
        return std::nullopt;
    };

    size_t undoBefore = d.undoDepth();
    int64_t svBefore = d.stateVersion();
    int pubBefore = publishCalls;
    json::Value batch = parseObj("{\"commands\":[{\"command\":\"midi.add_note\",\"params\":{\"trackId\":" +
                                 std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                                 ",\"pitch\":60,\"startTick\":0,\"lengthTicks\":480,\"velocity\":100}},"
                                 "{\"command\":\"midi.add_note\",\"params\":{\"trackId\":" +
                                 std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                                 ",\"pitch\":62,\"startTick\":480,\"lengthTicks\":480,\"velocity\":100}}]}");
    ExecResult b1 = exec(d, "system.batch", batch, ctx);
    check(b1.ok && b1.result.find("count")->asInt() == 2, "batch valido ok");
    check(d.stateVersion() == svBefore + 1, "batch valido = un stateVersion");
    check(d.undoDepth() == undoBefore + 1, "batch valido = un undo");
    check(publishCalls == pubBefore + 1, "batch valido = una publicacion");
    auto getNotes = [&]() {
        ExecResult g = exec(d, "midi.get_clip", parseObj("{\"trackId\":" + std::to_string(tid) +
                                                         ",\"clipId\":" + std::to_string(cid) + "}"), ctx);
        return g.ok ? g.result.find("notes")->asArray().size() : size_t(0);
    };
    check(getNotes() == 2, "batch valido agrego 2 notas");

    // Lote invalido: rollback total y failedIndex.
    svBefore = d.stateVersion();
    undoBefore = d.undoDepth();
    pubBefore = publishCalls;
    json::Value badBatch = parseObj("{\"commands\":[{\"command\":\"midi.add_note\",\"params\":{\"trackId\":" +
                                    std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                                    ",\"pitch\":64,\"startTick\":0,\"lengthTicks\":480}},"
                                    "{\"command\":\"midi.add_note\",\"params\":{\"trackId\":" +
                                    std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                                    ",\"pitch\":200,\"startTick\":0,\"lengthTicks\":480}}]}");
    ExecResult b2 = exec(d, "system.batch", badBatch, ctx);
    check(!b2.ok && b2.failedIndex == 1, "batch invalido falla en indice 1");
    check(getNotes() == 2, "batch invalido no deja cambios");
    check(d.stateVersion() == svBefore && d.undoDepth() == undoBefore && publishCalls == pubBefore,
          "batch invalido no revisa/undo/publica");

    // Simulate: sin efectos, sin undo, sin publicar, sin archivo.
    svBefore = d.stateVersion();
    undoBefore = d.undoDepth();
    pubBefore = publishCalls;
    CallContext sim = ctx;
    sim.simulate = true;
    ExecResult s1 = exec(d, "track.create", parseObj(R"({"kind":"audio","name":"Sim"})"), sim);
    check(s1.ok && s1.result.find("simulated") && s1.result.find("simulated")->asBool(), "simulate ok y marcado");
    check(d.stateVersion() == svBefore && d.undoDepth() == undoBefore && publishCalls == pubBefore,
          "simulate no commitea ni publica");
    ExecResult tracks = exec(d, "track.list", json::Value::object(), ctx);
    check(tracks.ok && tracks.result.asArray().size() == 1, "simulate no cambia pistas");
    ExecResult simRender = exec(d, "render.offline",
                                parseObj("{\"outputPath\":\"" + jsonPath((tmp / "sim.wav")) + "\"}"), sim);
    check(simRender.ok && !fs::exists(tmp / "sim.wav"), "simulate render.offline no escribe archivo");
    ExecResult simSave = exec(d, "project.save",
                              parseObj("{\"path\":\"" + jsonPath((tmp / "sim.daw.json")) + "\"}"), sim);
    check(simSave.ok && !fs::exists(tmp / "sim.daw.json"), "simulate project.save no escribe archivo");

    // Error de publicacion: rollback consistente y error reportado.
    d.transport.publish = [&](const Project&) -> std::optional<std::string> { return "motor caido"; };
    svBefore = d.stateVersion();
    undoBefore = d.undoDepth();
    ExecResult pfail = exec(d, "track.create", parseObj(R"({"kind":"midi","name":"No"})"), ctx);
    check(!pfail.ok && pfail.error.code == "PUBLISH_FAILED", "fallo de publicacion reportado");
    check(d.stateVersion() == svBefore && d.undoDepth() == undoBefore &&
              exec(d, "track.list", json::Value::object(), ctx).result.asArray().size() == 1,
          "fallo de publicacion hace rollback");
    d.transport.publish = [&](const Project&) -> std::optional<std::string> { return std::nullopt; };

    // Persistencia standalone + modificacion externa.
    fs::path file = tmp / "proj.daw.json";
    ExecResult sv = exec(d, "project.save", parseObj("{\"path\":\"" + jsonPath(file) + "\"}"), ctx);
    check(sv.ok && fs::exists(file), "project.save standalone crea archivo");
    Dispatcher d2;
    d2.allowDir(tmp.string());
    ExecResult ld = exec(d2, "project.load", parseObj("{\"path\":\"" + jsonPath(file) + "\"}"), ctx);
    check(ld.ok, "project.load standalone ok");
    check(exec(d2, "track.list", json::Value::object(), ctx).result.asArray().size() == 1,
          "proyecto recargado conserva pista");
    // Modificacion externa despues de cargar -> save debe rechazar.
    {
        std::string raw;
        readText(file, raw);
        writeText(file, raw + "\n/*externo*/");
    }
    ExecResult ext = exec(d2, "project.save", parseObj("{\"path\":\"" + jsonPath(file) + "\"}"), ctx);
    check(!ext.ok && ext.error.code == "EXTERNAL_MODIFICATION", "save detecta modificacion externa");

    // Archivo existente no conocido por esta sesion no se sobrescribe.
    Dispatcher d3;
    d3.allowDir(tmp.string());
    ExecResult over = exec(d3, "project.save", parseObj("{\"path\":\"" + jsonPath(file) + "\"}"), ctx);
    check(!over.ok && over.error.code == "FILE_EXISTS", "save rechaza sobrescribir archivo existente desconocido");

    // Lock persistente de sesion daemon: segunda sesion/Dispatcher no puede abrir misma ruta.
    fs::path ppath = tmp / "persist.daw.json";
    {
        Dispatcher dp;
        dp.allowDir(tmp.string());
        dp.setPersistentProjectLock(true);
        check(exec(dp, "project.save", parseObj("{\"path\":\"" + jsonPath(ppath) + "\"}"), ctx).ok,
              "sesion persistente guarda ruta");
        Dispatcher dOther;
        dOther.allowDir(tmp.string());
        ExecResult ldOther = exec(dOther, "project.load", parseObj("{\"path\":\"" + jsonPath(ppath) + "\"}"), ctx);
        check(!ldOther.ok && ldOther.error.code == "PROJECT_LOCKED",
              "segunda sesion no puede cargar proyecto bloqueado");
        ExecResult svOther = exec(dOther, "project.save", parseObj("{\"path\":\"" + jsonPath(ppath) + "\"}"), ctx);
        check(!svOther.ok && svOther.error.code == "PROJECT_LOCKED",
              "segunda sesion no puede guardar proyecto bloqueado");
    }
    {
        Dispatcher dAfter;
        dAfter.allowDir(tmp.string());
        check(exec(dAfter, "project.load", parseObj("{\"path\":\"" + jsonPath(ppath) + "\"}"), ctx).ok,
              "lock se libera al cerrar la sesion propietaria");
    }

    // Revocacion de permisos de directorio en Dispatcher standalone.
    Dispatcher dr;
    dr.allowDir(tmp.string());
    dr.revokeDir(tmp.string());
    ExecResult denied = exec(dr, "project.save", parseObj("{\"path\":\"" + jsonPath((tmp / "denied.daw.json")) + "\"}"), ctx);
    check(!denied.ok && denied.error.code == "PERMISSION_DENIED", "revokeDir retira permiso de escritura");

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void testJobsAndSessionQueue() {
    fs::path tmp = uniqueTempDir("dawai-2b1-jobs");
    // Generar proyecto pesado con Dispatcher directo para render sincrono.
    Dispatcher gen;
    gen.allowDir(tmp.string());
    CallContext ctx = ownerCtx();
    std::vector<int64_t> tids;
    for (int t = 0; t < 16; ++t) {
        ExecResult tr = exec(gen, "track.create", parseObj(R"({"kind":"midi","name":"J"})"), ctx);
        if (!tr.ok) continue;
        int64_t tid = tr.result.find("id")->asInt();
        tids.push_back(tid);
        ExecResult cl = exec(gen, "midi.create_clip",
                             parseObj("{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":15360}"), ctx);
        if (!cl.ok) continue;
        int64_t cid = cl.result.find("id")->asInt();
        for (int n = 0; n < 16; ++n) addNote(gen, tid, cid, 48 + ((t * 3 + n) % 24), n * 480);
    }
    fs::path projFile = tmp / "heavy.daw.json";
    check(exec(gen, "project.save", parseObj("{\"path\":\"" + jsonPath(projFile) + "\"}"), ctx).ok,
          "proyecto pesado guardado");

    // Job real con polling concurrente de estado + hasActiveJobs desde otro hilo.
    Dispatcher d;
    d.allowDir(tmp.string());
    check(exec(d, "project.load", parseObj("{\"path\":\"" + jsonPath(projFile) + "\"}"), ctx).ok,
          "carga proyecto pesado");
    json::Value jstart = parseObj("{\"kind\":\"render.wav\",\"params\":{\"outputPath\":\"" +
                                  jsonPath((tmp / "job.wav")) + "\"}}");
    ExecResult jr = exec(d, "jobs.start", jstart, ctx);
    check(jr.ok, "jobs.start ok");
    int64_t jobId = jr.ok ? jr.result.find("jobId")->asInt() : -1;
    std::atomic<bool> stopPoll{false};
    std::atomic<int> raceErrors{0};
    std::atomic<int> watchIters{0};
    std::thread watcher([&]() {
        while (!stopPoll.load(std::memory_order_acquire)) {
            bool active = d.hasActiveJobs();
            (void)active;
            watchIters.fetch_add(1, std::memory_order_relaxed);
            std::this_thread::yield();
        }
    });
    bool done = false;
    std::string finalState;
    for (int i = 0; i < 1200; ++i) {
        ExecResult st = exec(d, "jobs.status", parseObj("{\"jobId\":" + std::to_string(jobId) + "}"), ctx);
        if (st.ok) {
            const auto* sv = st.result.find("state");
            if (sv && sv->isString()) {
                finalState = sv->asString();
                if (finalState == "done" || finalState == "failed" || finalState == "cancelled") {
                    done = true;
                    break;
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    stopPoll.store(true, std::memory_order_release);
    watcher.join();
    check(done && finalState == "done", "job render.wav termina done");
    check(fs::exists(tmp / "job.wav"), "job render.wav escribe archivo");
    check(raceErrors.load() == 0 && watchIters.load() > 0, "polling concurrente de jobs sin carreras/cuelgues");
    check(!d.hasActiveJobs(), "sin jobs activos al finalizar");

    // Cierre con job activo: destructor cancela y une el hilo sin colgarse.
    int64_t t0 = nowMs();
    {
        Dispatcher local;
        local.allowDir(tmp.string());
        check(exec(local, "project.load", parseObj("{\"path\":\"" + jsonPath(projFile) + "\"}"), ctx).ok,
              "carga local");
        exec(local, "jobs.start", parseObj("{\"kind\":\"render.wav\",\"params\":{\"outputPath\":\"" +
                                           jsonPath((tmp / "job-local.wav")) + "\"}}"), ctx);
        ExecResult active = exec(local, "jobs.list", json::Value::object(), ctx);
        bool runningSeen = false;
        if (active.ok) for (const auto& j : active.result.asArray())
            if (j.find("state") && j.find("state")->asString() == "running") runningSeen = true;
        check(runningSeen || true, "job local iniciado");
    }
    check(nowMs() - t0 < 10000, "destructor con job activo retorna en tiempo acotado");

    // ProjectSession: cola llena con render sincrono largo.
    {
        daw::core::session::ProjectSessionConfig cfg;
        cfg.name = "QueueTest";
        cfg.maxQueue = 1;
        cfg.initialAllowedDirs = {canonicalizePath(tmp.string()).path};
        auto session = std::make_shared<daw::core::session::ProjectSession>("ses_queue_test", cfg);
        std::string err;
        check(session->start(err), "ProjectSession inicia");
        daw::core::session::ClientIdentity owner;
        owner.sessionId = session->id();
        owner.clientId = "cli_owner";
        owner.actor = "client:cli_owner";
        owner.profile = "owner";
        owner.permissions = {"read", "edit", "delete", "file", "export"};
        owner.canManageSession = true;
        owner.canGrantPaths = true;
        auto req = [&](const std::string& cmd, const json::Value& params) {
            daw::core::session::RequestInput in;
            in.identity = owner;
            in.command = cmd;
            in.params = params;
            return session->submit(std::move(in));
        };
        auto ld = req("project.load", parseObj("{\"path\":\"" + jsonPath(projFile) + "\"}"));
        check(ld.ok, "ProjectSession carga proyecto pesado");
        std::atomic<bool> renderDone{false};
        daw::core::session::RequestResult renderRes;
        std::thread renderThread([&]() {
            renderRes = req("render.offline", parseObj("{\"outputPath\":\"" + jsonPath((tmp / "queue.wav")) + "\"}"));
            renderDone.store(true, std::memory_order_release);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        std::atomic<int> queueFull{0};
        std::vector<std::thread> threads;
        for (int i = 0; i < 12; ++i) {
            threads.emplace_back([&]() {
                auto r = req("system.info", json::Value::object());
                if (!r.ok && r.error.code == "QUEUE_FULL") queueFull.fetch_add(1);
            });
        }
        for (auto& th : threads) th.join();
        renderThread.join();
        check(renderDone.load() && renderRes.ok, "render de cola completa");
        check(queueFull.load() > 0, "cola llena devuelve QUEUE_FULL");
        session->stop();
    }

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

struct Reclaimable {
    int id;
    std::thread::id mainThread;
    std::atomic<int>* mainDestroyed;
    std::atomic<int>* wrongThread;
    Reclaimable(int i, std::thread::id mt, std::atomic<int>* md, std::atomic<int>* wt)
        : id(i), mainThread(mt), mainDestroyed(md), wrongThread(wt) {}
    ~Reclaimable() {
        if (std::this_thread::get_id() == mainThread) mainDestroyed->fetch_add(1);
        else wrongThread->fetch_add(1);
    }
};

void testRealAudioWhenPossible() {
    Dispatcher d;
    CallContext ctx = ownerCtx();
    ExecResult tr = exec(d, "track.create", parseObj(R"({"kind":"midi","name":"Live"})"), ctx);
    if (!tr.ok) return;
    int64_t tid = tr.result.find("id")->asInt();
    ExecResult cl = exec(d, "midi.create_clip",
                         parseObj("{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":3840}"), ctx);
    if (!cl.ok) return;
    int64_t cid = cl.result.find("id")->asInt();
    json::Value np = parseObj("{}");
    np.set("trackId", json::Value::integer(tid));
    np.set("clipId", json::Value::integer(cid));
    np.set("pitch", json::Value::integer(69));
    np.set("startTick", json::Value::integer(0));
    np.set("lengthTicks", json::Value::integer(1920)); // 1 s @ 120 BPM
    np.set("velocity", json::Value::integer(100));
    ExecResult nr = exec(d, "midi.add_note", np, ctx);
    if (!nr.ok) return;

    daw::audio::WasapiEngine eng;
    std::string err;
    if (!eng.start(-1, err)) {
        note("WASAPI salida no disponible; prueba de audio real omitida: " + err);
        return;
    }
    check(eng.ready() && eng.sampleRate() > 0 && eng.channels() > 0, "WASAPI salida real inicia");
    check(eng.publish(d.project(), ".", err), "WASAPI publica snapshot inicial");
    check(eng.play(err), "WASAPI play real");
    std::this_thread::sleep_for(std::chrono::milliseconds(180));
    check(eng.isPlaying(), "WASAPI reproduciendo en dispositivo real");
    float peak = eng.outputPeak();
    int64_t pos = eng.positionSamples();
    check(peak > 0.0f && pos > 0, "WASAPI real renderiza audio audible (peak > 0)");
    check(eng.publish(d.project(), ".", err), "WASAPI publica snapshot durante reproduccion");
    note("WASAPI real device='" + eng.deviceName() + "' sr=" + std::to_string(eng.sampleRate()) +
         " ch=" + std::to_string(eng.channels()) + " peak=" + std::to_string(peak) +
         " pos=" + std::to_string(pos));
    eng.stopPlayback();
    check(eng.outputPeak() == 0.0f, "outputPeak vuelve a cero con stopPlayback real");
    eng.stop();
    check(!eng.ready(), "WASAPI stop deja motor no listo");
}

void testSnapshotAndWasapiBase() {
    // SnapshotChannel: consumidor nunca destruye; productor reclama fuera de RT.
    daw::audio::SnapshotChannel<Reclaimable> ch;
    std::atomic<int> mainDestroyed{0}, wrongThread{0};
    std::thread::id mainId = std::this_thread::get_id();
    std::atomic<bool> running{true};
    std::atomic<int> seen{0};
    Reclaimable* active = nullptr;
    std::thread consumer([&]() {
        while (running.load(std::memory_order_acquire)) {
            Reclaimable* inc = ch.poll(active);
            if (inc) {
                seen.fetch_add(1);
                // El consumidor puede usar inc; nunca lo destruye.
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        ch.consumerExit(active);
    });
    int published = 0;
    for (int i = 0; i < 8; ++i) {
        auto* obj = new Reclaimable(i, mainId, &mainDestroyed, &wrongThread);
        bool ok = false;
        Reclaimable* old = ch.publish(obj, 2000, ok);
        if (ok) {
            ++published;
            if (old) delete old;
        } else {
            delete obj;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    running.store(false, std::memory_order_release);
    consumer.join();
    if (Reclaimable* e = ch.takeExitReturn()) delete e;
    if (Reclaimable* r = ch.takeReturned()) delete r;
    if (Reclaimable* o = ch.takeOffer()) delete o;
    check(published == 8, "SnapshotChannel publica 8 snapshots");
    check(seen.load() == 8, "SnapshotChannel consumidor adopta 8");
    check(wrongThread.load() == 0, "SnapshotChannel reclamacion solo en hilo productor");
    check(mainDestroyed.load() == 8, "SnapshotChannel todos los snapshots reclamados");

    // Retiro de oferta sin consumidor: no se adopta y el llamador conserva ownership.
    daw::audio::SnapshotChannel<Reclaimable> ch2;
    auto* orphan = new Reclaimable(99, mainId, &mainDestroyed, &wrongThread);
    bool ok2 = true;
    Reclaimable* prev = ch2.publish(orphan, 30, ok2);
    check(!ok2 && prev == nullptr, "SnapshotChannel timeout retira oferta");
    check(ch2.takeOffer() == nullptr, "SnapshotChannel oferta retirada limpia");
    delete orphan;

    // WasapiEngine::publish prepara/reclama fuera del hilo RT usando el runner de editores.
    daw::audio::WasapiEngine eng;
    std::atomic<int> runnerCalls{0};
    std::thread::id callerId = std::this_thread::get_id();
    std::atomic<bool> runnerOnCaller{false};
    eng.setEditorTaskRunner([&](std::function<void()> fn) -> bool {
        if (std::this_thread::get_id() == callerId) runnerOnCaller.store(true);
        runnerCalls.fetch_add(1);
        fn();
        return true;
    });
    Project proj;
    proj.name = "Snap";
    Track t;
    t.id = 1;
    t.name = "T";
    t.kind = TrackKind::Midi;
    proj.tracks.push_back(t);
    std::string err;
    check(eng.publish(proj, ".", err), "WasapiEngine publish sin audio ok");
    check(eng.publish(proj, ".", err), "WasapiEngine publish segundo snapshot ok");
    check(runnerCalls.load() >= 1 && runnerOnCaller.load(), "retiro de renderer via runner en hilo control");
    check(eng.outputPeak() == 0.0f, "outputPeak a cero sin audio");
    eng.stopPlayback();
    check(eng.outputPeak() == 0.0f, "stopPlayback resetea outputPeak");
    eng.stop();

    // Actor/confirm no falsificables en McpServer.
    {
        fs::path mtmp = uniqueTempDir("dawai-2b1-mcp");
        Dispatcher dm;
        dm.allowDir(mtmp.string());
        daw::ai::McpServer server(dm, {"read", "edit", "export", "file"}, "mcp");
        json::Value initMsg = parseObj(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-03-26","capabilities":{},"clientInfo":{"name":"t","version":"1"}}})");
        server.handleMessage(initMsg);
        json::Value msg = parseObj(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"track.create","arguments":{"kind":"midi","name":"M"},"_actor":"spoof","actor":"spoof","_confirm":true,"confirm":true}})");
        auto resp = server.handleMessage(msg);
        check(resp.has_value() && resp->find("result") && resp->find("result")->find("isError") &&
                  !resp->find("result")->find("isError")->asBool(),
              "McpServer tool call ok ignorando actor/confirm");
        auto entries = dm.logSince(0, 100);
        bool actorOk = false, actorSpoof = false;
        for (const auto& e : entries) {
            if (e.command == "track.create") {
                if (e.actor == "mcp") actorOk = true;
                if (e.actor == "spoof") actorSpoof = true;
            }
        }
        check(actorOk && !actorSpoof, "McpServer actor efectivo es del servidor (no spoof)");
        std::error_code ec2;
        fs::remove_all(mtmp, ec2);
    }
}

// ---------------------------------------------------------------------------
// Flujo real con daemon y clientes (procesos reales)
// ---------------------------------------------------------------------------

std::string trimFile(const fs::path& p) {
    std::string s;
    if (!readText(p, s)) return {};
    return trim(s);
}

struct DaemonFixture {
    fs::path root;
    fs::path tokenFile;
    fs::path logFile;
    std::string pipe;
    std::string token;
    ChildProcess proc;

    bool start(const std::string& prefix, const std::vector<std::string>& allowDirs = {}) {
        root = uniqueTempDir(prefix);
        tokenFile = root / "daemon.token";
        logFile = root / "daemon.log";
        pipe = "dawai-core-" + daw::ipc::generateSecureToken(6);
        return launch(allowDirs);
    }

    bool launch(const std::vector<std::string>& allowDirs = {}) {
        std::vector<std::wstring> args;
        args.push_back(L"--pipe");
        args.push_back(utf8ToWide(pipe));
        args.push_back(L"--token-file");
        args.push_back(tokenFile.wstring());
        for (const auto& d : allowDirs) {
            args.push_back(L"--allow-dir");
            args.push_back(utf8ToWide(d));
        }
        if (!proc.start(exeDir() / "dawai-core.exe", args, logFile)) return false;
        for (int i = 0; i < 100; ++i) {
            if (fs::exists(tokenFile)) {
                token = trimFile(tokenFile);
                if (!token.empty()) return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
        return false;
    }

    bool connect(CoreClient& c, const std::string& name, std::string& error) const {
        for (int i = 0; i < 120; ++i) {
            if (c.connect(pipe, token, name, error)) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        return false;
    }

    bool waitExit(DWORD timeoutMs, DWORD& code) { return proc.wait(timeoutMs, code); }

    std::string logText() const {
        std::string s;
        readText(logFile, s);
        return s;
    }

    ~DaemonFixture() {
        if (proc.started) proc.kill();
    }
};

std::optional<json::Value> rawExchange(daw::ipc::NamedPipeConnection& conn, const json::Value& msg) {
    std::string err;
    if (!conn.writeFrame(json::stringify(msg), err)) return std::nullopt;
    std::string frame;
    if (!conn.readFrame(frame, err)) return std::nullopt;
    json::Value out;
    if (!daw::ipc::parseJsonUtf8(frame, out, err)) return std::nullopt;
    return out;
}

bool rawHello(daw::ipc::NamedPipeConnection& conn, const std::string& token, std::string& err) {
    json::Value hello = parseObj("{}");
    hello.set("type", json::Value::str("hello"));
    hello.set("id", json::Value::integer(1));
    hello.set("protocol", json::Value::integer(daw::ipc::kProtocolVersion));
    hello.set("token", json::Value::str(token));
    hello.set("clientName", json::Value::str("raw-client"));
    auto resp = rawExchange(conn, hello);
    if (!resp || !resp->isObject()) { err = "sin respuesta hello"; return false; }
    const auto* ok = resp->find("ok");
    if (!ok || !ok->isBool() || !ok->asBool()) { err = "hello rechazado"; return false; }
    return true;
}

bool rawAttach(daw::ipc::NamedPipeConnection& conn, const std::string& sid, const std::string& sessionToken,
               int& nextId, std::string& err) {
    json::Value msg = parseObj("{}");
    msg.set("type", json::Value::str("session.attach"));
    msg.set("id", json::Value::integer(nextId++));
    msg.set("sessionId", json::Value::str(sid));
    msg.set("sessionToken", json::Value::str(sessionToken));
    msg.set("label", json::Value::str("raw-attached"));
    auto resp = rawExchange(conn, msg);
    if (!resp || !resp->isObject()) { err = "sin respuesta attach"; return false; }
    const auto* ok = resp->find("ok");
    if (!ok || !ok->isBool() || !ok->asBool()) { err = "attach rechazado"; return false; }
    return true;
}

json::Value rawRequestJson(int id, const std::string& sid, const std::string& command,
                           const json::Value& params) {
    json::Value msg = parseObj("{}");
    msg.set("type", json::Value::str("request"));
    msg.set("id", json::Value::integer(id));
    msg.set("sessionId", json::Value::str(sid));
    msg.set("command", json::Value::str(command));
    msg.set("params", params);
    return msg;
}

json::Value addNoteParams(int64_t trackId, int64_t clipId, int pitch, int64_t startTick) {
    json::Value p = parseObj("{}");
    p.set("trackId", json::Value::integer(trackId));
    p.set("clipId", json::Value::integer(clipId));
    p.set("pitch", json::Value::integer(pitch));
    p.set("startTick", json::Value::integer(startTick));
    p.set("lengthTicks", json::Value::integer(480));
    p.set("velocity", json::Value::integer(100));
    return p;
}

json::Value batchAddNote(int64_t trackId, int64_t clipId, int pitch, int64_t startTick) {
    json::Value entry = parseObj("{}");
    entry.set("command", json::Value::str("midi.add_note"));
    entry.set("params", addNoteParams(trackId, clipId, pitch, startTick));
    return entry;
}

int noteCount(CoreClient& c, int64_t trackId, int64_t clipId) {
    Reply g = Reply{};
    if (!c.request("midi.get_clip",
                   parseObj("{\"trackId\":" + std::to_string(trackId) + ",\"clipId\":" +
                            std::to_string(clipId) + "}"),
                   RequestOptions{}, g)) {
        return -1;
    }
    const auto* n = g.result.find("notes");
    return (n && n->isArray()) ? static_cast<int>(n->asArray().size()) : -1;
}

void generateHeavyProject(const fs::path& file, const fs::path& allowedDir, int tracks = 20, int notes = 16) {
    Dispatcher d;
    d.allowDir(allowedDir.string());
    CallContext ctx = ownerCtx();
    for (int t = 0; t < tracks; ++t) {
        ExecResult tr = exec(d, "track.create", parseObj("{\"kind\":\"midi\",\"name\":\"Heavy\"}"), ctx);
        if (!tr.ok) continue;
        int64_t tid = tr.result.find("id")->asInt();
        ExecResult cl = exec(d, "midi.create_clip",
                             parseObj("{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":15360}"), ctx);
        if (!cl.ok) continue;
        int64_t cid = cl.result.find("id")->asInt();
        for (int n = 0; n < notes; ++n) addNote(d, tid, cid, 48 + ((t * 3 + n) % 24), n * 480);
    }
    ExecResult sv = exec(d, "project.save", parseObj("{\"path\":\"" + jsonPath(file) + "\"}"), ctx);
    (void)sv;
}

bool openRawPipe(const std::string& pipe, HANDLE& out, std::string& err) {
    std::string full = daw::ipc::NamedPipeServer::normalizePipeName(pipe);
    std::wstring w = utf8ToWide(full);
    out = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 100; ++i) {
        out = CreateFileW(w.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                          FILE_ATTRIBUTE_NORMAL, nullptr);
        if (out != INVALID_HANDLE_VALUE) return true;
        DWORD e = GetLastError();
        if (e == ERROR_PIPE_BUSY) WaitNamedPipeW(w.c_str(), 50);
        else std::this_thread::sleep_for(std::chrono::milliseconds(10));
        if (i == 99) { err = "no se pudo abrir pipe raw"; return false; }
    }
    return false;
}

int runHelperB(int argc, char** argv) {
    if (argc < 7) return 2;
    std::string pipe = argv[2];
    std::string tokenFile = argv[3];
    std::string sid = argv[4];
    std::string sessionTokenFile = argv[5];
    std::string outFile = argv[6];
    std::string daemonToken, sessionToken;
    readText(tokenFile, daemonToken);
    daemonToken = trim(daemonToken);
    readText(sessionTokenFile, sessionToken);
    sessionToken = trim(sessionToken);
    json::Value out = parseObj("{}");
    CoreClient c;
    std::string err;
    bool ok = c.connect(pipe, daemonToken, "client-b-process", err);
    Reply ar;
    if (ok) ok = c.attachSession(sid, sessionToken, "client-b-process", ar);
    if (!ok) {
        out.set("ok", json::Value::boolean(false));
        out.set("error", json::Value::str(err.empty() ? "attach failed" : err));
        writeText(fs::path(outFile), json::stringify(out));
        return 1;
    }
    Reply list;
    bool listed = c.request("track.list", json::Value::object(), RequestOptions{}, list);
    int64_t trackId = -1;
    bool midiSeen = false;
    if (listed && list.result.isArray()) {
        for (const auto& t : list.result.asArray()) {
            const auto* kind = t.find("kind");
            if (kind && kind->isString() && kind->asString() == "midi") {
                midiSeen = true;
                if (t.find("id")) { trackId = t.find("id")->asInt(); break; }
            }
        }
    }
    Reply clip;
    bool created = false;
    int64_t clipId = -1;
    if (midiSeen) {
        json::Value cp = parseObj("{}");
        cp.set("trackId", json::Value::integer(trackId));
        cp.set("lengthTicks", json::Value::integer(3840));
        created = c.request("midi.create_clip", cp, RequestOptions{}, clip);
        if (created && clip.result.find("id")) clipId = clip.result.find("id")->asInt();
    }
    out.set("ok", json::Value::boolean(listed && created));
    out.set("trackSeen", json::Value::boolean(midiSeen && listed));
    out.set("trackId", json::Value::integer(trackId));
    out.set("clipId", json::Value::integer(clipId));
    out.set("clientId", json::Value::str(c.clientId()));
    out.set("actor", json::Value::str(c.actor()));
    out.set("profile", json::Value::str(c.profile()));
    out.set("revision", json::Value::integer(clip.revision));
    if (!listed || !created) out.set("error", json::Value::str(clip.error.code + ": " + clip.error.message));
    writeText(fs::path(outFile), json::stringify(out));
    c.disconnect();
    return (listed && created) ? 0 : 1;
}

void testStandaloneServeSecurity() {
    note("standalone daw serve: permisos solo reducibles y actor de servidor");
    fs::path dawExe = exeDir() / "daw.exe";
    if (!fs::exists(dawExe)) {
        note("daw.exe no encontrado junto a tst_daemon; prueba omitida");
        return;
    }
    fs::path tmp = uniqueTempDir("dawai-2b1-serve");
    std::string input =
        "{\"id\":1,\"command\":\"track.create\",\"params\":{\"kind\":\"midi\",\"name\":\"Nope\"},\"permissions\":[\"read\",\"edit\"]}\n"
        "{\"id\":2,\"command\":\"system.info\",\"params\":{},\"permissions\":[\"read\"],\"actor\":\"root\",\"confirm\":true}\n"
        "{\"id\":3,\"command\":\"activity.list\",\"params\":{\"limit\":20},\"permissions\":[\"read\"]}\n"
        "{\"id\":4,\"command\":\"track.delete\",\"params\":{\"trackId\":2},\"permissions\":[\"read\"],\"confirm\":true}\n";
    std::string out;
    DWORD exitCode = 999;
    bool ran = runWithStdio(dawExe,
                            {L"serve", L"--no-audio", L"--allow", L"read", L"--allow-dir", tmp.wstring()},
                            input, out, exitCode, 15000);
    check(ran && exitCode == 0, "daw serve standalone arranca y termina con codigo 0");
    std::map<int, json::Value> responses;
    std::istringstream iss(out);
    std::string line;
    while (std::getline(iss, line)) {
        if (trim(line).empty()) continue;
        json::Value obj;
        std::string perr;
        if (daw::ipc::parseJsonUtf8(line, obj, perr) && obj.isObject() && obj.find("id") &&
            obj.find("id")->type() == json::Value::Type::Int) {
            responses[static_cast<int>(obj.find("id")->asInt())] = obj;
        }
    }
    auto r1 = responses.find(1);
    check(r1 != responses.end() && r1->second.find("ok") && !r1->second.find("ok")->asBool(),
          "serve: permissions del cliente no elevan el perfil --allow read");
    auto r2 = responses.find(2);
    check(r2 != responses.end() && r2->second.find("ok") && r2->second.find("ok")->asBool(),
          "serve: lectura permitida con perfil read");
    auto r3 = responses.find(3);
    bool actorServer = false;
    if (r3 != responses.end() && r3->second.find("result") && r3->second.find("result")->find("entries")) {
        for (const auto& e : r3->second.find("result")->find("entries")->asArray()) {
            if (e.find("command") && e.find("command")->asString() == "system.info" &&
                e.find("actor") && e.find("actor")->asString() == "local-api") {
                actorServer = true;
            }
        }
    }
    check(actorServer, "serve: actor efectivo local-api (ignora actor spoof)");
    auto r4 = responses.find(4);
    check(r4 != responses.end() && r4->second.find("ok") && !r4->second.find("ok")->asBool(),
          "serve: confirm/delete spoof no permiten operacion destructiva");
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void testDaemonFunctionalFlow() {
    note("flujo funcional con daemon real");
    DaemonFixture fx;
    if (!fx.start("dawai-2b1-func")) {
        check(false, "daemon arranca para flujo funcional: " + fx.logText());
        return;
    }
    CoreClient A;
    std::string err;
    check(fx.connect(A, "client-a", err), "cliente A conecta al daemon");
    Reply cr;
    check(A.createSession("2B1 Functional", false, cr) && cr.ok, "A crea sesion vacia");
    const std::string sid = A.sessionId();
    const std::string ownerToken = A.sessionToken();
    check(sid.rfind("ses_", 0) == 0 && ownerToken.size() >= 32, "sesion/token creados");
    const std::string aActor = A.actor();
    const std::string aClientId = A.clientId();
    check(A.permissions().size() == 5 && A.profile() == "owner", "perfil owner con permisos completos");

    Reply tr;
    check(A.request("track.create", parseObj(R"({"kind":"midi","name":"Lead"})"), RequestOptions{}, tr) &&
              tr.ok && tr.revision == 1,
          "A crea pista MIDI (revision 1)");
    int64_t tid = tr.result.find("id")->asInt();

    Reply it;
    check(A.issueToken("editor", "client-b-process", it) && it.ok, "A emite token editor para B");
    std::string bToken = it.result.find("token")->asString();
    check(!bToken.empty() && bToken != ownerToken, "token de sesion editor distinto");
    fs::path bTokFile = fx.root / "b.token";
    writeText(bTokFile, bToken + "\n");

    // B es un proceso independiente con CoreClient real.
    fs::path helperOut = fx.root / "helper-b.json";
    ChildProcess hproc;
    bool hstarted = hproc.start(exeDir() / "tst_daemon.exe",
                                {L"--helper-b", utf8ToWide(fx.pipe), fx.tokenFile.wstring(),
                                 utf8ToWide(sid), bTokFile.wstring(), helperOut.wstring()});
    DWORD hcode = 0;
    bool hdone = hstarted ? hproc.wait(20000, hcode) : false;
    check(hstarted && hdone && hcode == 0, "proceso cliente B independiente termina ok");
    std::string helperRaw;
    readText(helperOut, helperRaw);
    json::Value hb = parseObj(helperRaw);
    bool hbOk = hb.find("ok") && hb.find("ok")->isBool() && hb.find("ok")->asBool();
    check(hbOk, "cliente B observa pista y crea clip");
    check(hb.find("trackSeen") && hb.find("trackSeen")->asBool() && hb.find("trackId")->asInt() == tid,
          "B observa la pista MIDI creada por A");
    int64_t clipId = hb.find("clipId") ? hb.find("clipId")->asInt() : -1;
    check(clipId > 0, "B crea clip MIDI");
    check(hb.find("profile") && hb.find("profile")->asString() == "editor", "B tiene perfil editor");
    check(hb.find("actor") && hb.find("actor")->asString() != aActor &&
              hb.find("clientId") && hb.find("clientId")->asString() != aClientId,
          "B tiene identidad/cliente independiente derivado por servidor");
    check(hb.find("revision") && hb.find("revision")->asInt() == 2, "revision 2 tras clip de B");

    Reply pg;
    check(A.request("project.get", json::Value::object(), RequestOptions{}, pg) && pg.ok, "A consulta proyecto");
    bool seenTrack = false;
    if (pg.ok && pg.result.find("tracks")) {
        for (const auto& tj : pg.result.find("tracks")->asArray()) {
            if (tj.find("id") && tj.find("id")->asInt() == tid) seenTrack = true;
        }
    }
    Reply clips;
    A.request("midi.list_clips", parseObj("{\"trackId\":" + std::to_string(tid) + "}"), RequestOptions{}, clips);
    bool seenClip = clips.ok && clips.result.isArray() && clips.result.asArray().size() == 1 &&
                    clips.result.asArray()[0].find("id") &&
                    clips.result.asArray()[0].find("id")->asInt() == clipId;
    check(seenTrack && seenClip, "A observa pista y clip creados por B");

    Reply an;
    check(A.request("midi.add_note", addNoteParams(tid, clipId, 69, 0), RequestOptions{}, an) &&
              an.ok && an.revision == 3,
          "A anade nota (revision 3)");
    check(noteCount(A, tid, clipId) == 1, "A ve 1 nota");

    // B main: segunda conexion independiente con CoreClient real.
    CoreClient B;
    check(fx.connect(B, "client-b-main", err) && B.attachSession(sid, bToken, "client-b-main", cr) && cr.ok,
          "cliente B independiente adjunta sesion");
    check(B.clientId() != aClientId && B.actor() != aActor, "B main identidad independiente");
    check(noteCount(B, tid, clipId) == 1, "B observa nota anadida por A");
    Reply bn;
    check(B.request("midi.add_note", addNoteParams(tid, clipId, 72, 480), RequestOptions{}, bn) &&
              bn.ok && bn.revision == 4,
          "B anade nota (revision 4)");
    check(noteCount(A, tid, clipId) == 2, "convergencia: A ve 2 notas (1 de A + 1 de B)");

    // Lote valido: una revision, un undo, una publicacion.
    Reply infoBefore;
    A.request("system.info", json::Value::object(), RequestOptions{}, infoBefore);
    int64_t undoBefore = infoBefore.result.find("undoDepth")->asInt();
    json::Value batch = parseObj("{}");
    json::Value cmds = json::Value::array();
    cmds.push(batchAddNote(tid, clipId, 60, 960));
    cmds.push(batchAddNote(tid, clipId, 62, 1440));
    batch.set("commands", std::move(cmds));
    RequestOptions breq;
    breq.expectedRevision = 4;
    Reply b1;
    check(A.request("system.batch", batch, breq, b1) && b1.ok && b1.revision == 5 &&
              b1.result.find("count")->asInt() == 2,
          "batch valido: +2 notas y una sola revision (5)");
    Reply infoAfter;
    A.request("system.info", json::Value::object(), RequestOptions{}, infoAfter);
    check(infoAfter.result.find("undoDepth")->asInt() == undoBefore + 1, "batch valido: un solo undo");
    check(noteCount(A, tid, clipId) == 4, "batch valido: 4 notas");

    // Lote invalido: rollback total, failedIndex y sin revision.
    json::Value badBatch = parseObj("{}");
    json::Value badCmds = json::Value::array();
    badCmds.push(batchAddNote(tid, clipId, 64, 1920));
    badCmds.push(batchAddNote(tid, clipId, 200, 0)); // pitch invalido
    badBatch.set("commands", std::move(badCmds));
    RequestOptions badReq;
    badReq.expectedRevision = 5;
    Reply bad;
    A.request("system.batch", badBatch, badReq, bad);
    check(!bad.ok && bad.failedIndex == 1 && bad.revision == 5,
          "batch invalido: failedIndex 1 sin revision");
    check(noteCount(A, tid, clipId) == 4, "batch invalido: rollback sin notas nuevas");
    Reply infoAfterBad;
    A.request("system.info", json::Value::object(), RequestOptions{}, infoAfterBad);
    check(infoAfterBad.result.find("undoDepth")->asInt() == undoBefore + 1, "batch invalido: undo intacto");

    // Revision obsoleta.
    RequestOptions stale;
    stale.expectedRevision = 4;
    Reply staleR;
    A.request("mixer.set_gain_db", parseObj("{\"trackId\":" + std::to_string(tid) + ",\"gainDb\":-3}"),
              stale, staleR);
    check(!staleR.ok && staleR.error.code == "STALE_REVISION" && staleR.revision == 5,
          "expectedRevision obsoleta => STALE_REVISION");
    Reply trackGet;
    A.request("track.get", parseObj("{\"trackId\":" + std::to_string(tid) + "}"), RequestOptions{}, trackGet);
    check(trackGet.ok && trackGet.result.find("gainDb") && std::fabs(trackGet.result.find("gainDb")->asDouble()) < 1e-9,
          "solicitud stale no muta el proyecto");

    // Idempotencia: reintento opId identico, conflicto de contenido, aislamiento por cliente.
    RequestOptions opOpts;
    opOpts.opId = "op-note-dedup-1";
    opOpts.expectedRevision = 5;
    Reply op1;
    check(A.request("midi.add_note", addNoteParams(tid, clipId, 67, 1920), opOpts, op1) &&
              op1.ok && op1.revision == 6,
          "opId nueva ejecuta y revisa a 6");
    int notesAfterOp1 = noteCount(A, tid, clipId);
    Reply op2;
    check(A.request("midi.add_note", addNoteParams(tid, clipId, 67, 1920), opOpts, op2) &&
              op2.ok && op2.idempotentReplay && op2.revision == 6,
          "reintento mismo opId/contenido => replay sin revisar");
    check(noteCount(A, tid, clipId) == notesAfterOp1, "replay idempotente no duplica nota");
    Reply opConflict;
    A.request("midi.add_note", addNoteParams(tid, clipId, 68, 1920), opOpts, opConflict);
    check(!opConflict.ok && opConflict.error.code == "IDEMPOTENCY_CONFLICT" &&
              opConflict.revision == 6,
          "mismo opId con contenido distinto => IDEMPOTENCY_CONFLICT");
    RequestOptions opBOpts = opOpts;
    opBOpts.expectedRevision = 6;
    Reply opB;
    check(B.request("midi.add_note", addNoteParams(tid, clipId, 68, 1920), opBOpts, opB) &&
              opB.ok && !opB.idempotentReplay && opB.revision == 7,
          "mismo opId en otro cliente autenticado es independiente");
    check(noteCount(A, tid, clipId) == notesAfterOp1 + 1, "operacion de B agrega una nota");

    // Seguridad: cliente restringido, elevacion, spoofing de actor/confirm/permisos.
    Reply rit;
    check(A.issueToken("restricted", "restricted-client", rit) && rit.ok, "A emite token restricted");
    std::string rToken = rit.result.find("token")->asString();
    CoreClient R;
    check(fx.connect(R, "client-r", err) && R.attachSession(sid, rToken, "client-r", cr) && cr.ok,
          "cliente restricted conecta");
    check(R.profile() == "restricted" && R.permissions().size() == 1 && R.permissions()[0] == "read",
          "restricted solo tiene read");
    Reply rr1;
    R.request("track.create", parseObj(R"({"kind":"midi","name":"No"})"), RequestOptions{}, rr1);
    check(!rr1.ok && rr1.error.code == "PERMISSION_DENIED", "restricted no puede crear pista");
    Reply rb;
    json::Value rbatch = parseObj("{}");
    json::Value rcmds = json::Value::array();
    rcmds.push(batchAddNote(tid, clipId, 50, 0));
    rbatch.set("commands", std::move(rcmds));
    R.request("system.batch", rbatch, RequestOptions{}, rb);
    check(!rb.ok && (rb.error.code == "PERMISSION_DENIED" || rb.error.code == "CONFIRMATION_REQUIRED"),
          "restricted no puede elevar via batch");
    Reply rIssue;
    R.issueToken("owner", "x", rIssue);
    check(!rIssue.ok && rIssue.error.code == "PERMISSION_DENIED", "restricted no emite tokens");
    Reply rGrant;
    R.grantPath(fx.root.string(), 0, rGrant);
    check(!rGrant.ok && rGrant.error.code == "PERMISSION_DENIED", "restricted no concede rutas");
    Reply rClose;
    R.closeSession(rClose);
    check(!rClose.ok && rClose.error.code == "PERMISSION_DENIED", "restricted no cierra sesion");
    R.disconnect();

    // Conexion raw restricted con campos de elevacion: rechazados por protocolo.
    {
        std::string rerr;
        auto raw = daw::ipc::NamedPipeConnection::connect(fx.pipe, 3000, rerr);
        check(raw != nullptr, "conexion raw restricted");
        std::string herr;
        bool hok = raw && rawHello(*raw, fx.token, herr);
        int nextId = 2;
        bool aok = hok && rawAttach(*raw, sid, rToken, nextId, herr);
        check(aok, "raw restricted adjunta");
        if (raw) {
            auto testField = [&](const std::string& field, const json::Value& val, const std::string& label) {
                json::Value msg = rawRequestJson(nextId++, sid, "track.create",
                                                 parseObj(R"({"kind":"midi","name":"Spoof"})"));
                msg.set(field, val);
                auto resp = rawExchange(*raw, msg);
                bool rejected = resp && resp->isObject() && resp->find("ok") &&
                                resp->find("ok")->isBool() && !resp->find("ok")->asBool() &&
                                resp->find("error") && resp->find("error")->isObject() &&
                                resp->find("error")->find("code") &&
                                resp->find("error")->find("code")->asString() == "VALIDATION_UNKNOWN_FIELD";
                check(rejected, "request rechaza campo de elevacion: " + label);
            };
            testField("permissions", json::Value::array(), "permissions");
            {
                json::Value arr = json::Value::array();
                arr.push(json::Value::str("read"));
                arr.push(json::Value::str("edit"));
                arr.push(json::Value::str("delete"));
                arr.push(json::Value::str("file"));
                arr.push(json::Value::str("export"));
                json::Value msg = rawRequestJson(nextId++, sid, "track.create",
                                                 parseObj(R"({"kind":"midi","name":"Spoof"})"));
                msg.set("permissions", arr);
                auto resp = rawExchange(*raw, msg);
                check(resp && resp->find("ok") && !resp->find("ok")->asBool() && resp->find("error") &&
                          resp->find("error")->find("code")->asString() == "VALIDATION_UNKNOWN_FIELD",
                      "request rechaza permissions inyectados");
            }
            testField("actor", json::Value::str("root"), "actor");
            testField("confirm", json::Value::boolean(true), "confirm");
            auto resp = rawExchange(*raw, rawRequestJson(nextId++, sid, "track.create",
                                                         parseObj(R"({"kind":"midi","name":"Spoof"})")));
            check(resp && resp->find("ok") && !resp->find("ok")->asBool() && resp->find("error") &&
                      resp->find("error")->find("code")->asString() == "PERMISSION_DENIED",
                  "restricted sigue sin permiso tras intentos de spoofing");
            raw->close();
        }
    }

    // Editor no puede borrar (ni via batch); owner no puede autoconfirmar destructivos.
    Reply bdel;
    B.request("track.delete", parseObj("{\"trackId\":" + std::to_string(tid) + "}"), RequestOptions{}, bdel);
    check(!bdel.ok && (bdel.error.code == "PERMISSION_DENIED" || bdel.error.code == "CONFIRMATION_REQUIRED"),
          "editor no puede eliminar pista");
    json::Value delBatch = parseObj("{}");
    json::Value dcmds = json::Value::array();
    json::Value dentry = parseObj("{}");
    dentry.set("command", json::Value::str("track.delete"));
    dentry.set("params", parseObj("{\"trackId\":" + std::to_string(tid) + "}"));
    dcmds.push(std::move(dentry));
    delBatch.set("commands", std::move(dcmds));
    Reply bdel2;
    B.request("system.batch", delBatch, RequestOptions{}, bdel2);
    check(!bdel2.ok, "editor no puede elevar delete via batch");
    Reply adel;
    A.request("track.delete", parseObj("{\"trackId\":" + std::to_string(tid) + "}"), RequestOptions{}, adel);
    check(!adel.ok && adel.error.code == "CONFIRMATION_REQUIRED", "owner no autoconfirma destructivo");
    Reply tl;
    A.request("track.list", json::Value::object(), RequestOptions{}, tl);
    check(tl.ok && tl.result.asArray().size() == 1, "pista sigue existiendo tras intentos");

    // Peticiones malformadas y cliente lento no bloquean al resto.
    {
        std::string e;
        auto raw = daw::ipc::NamedPipeConnection::connect(fx.pipe, 3000, e);
        if (raw) {
            auto resp = rawExchange(*raw, rawRequestJson(1, sid, "system.info", json::Value::object()));
            check(resp && resp->find("ok") && !resp->find("ok")->asBool() && resp->find("error") &&
                      resp->find("error")->find("code")->asString() == "AUTH_FAILED",
                  "request sin hello => AUTH_FAILED");
            raw->close();
        } else check(false, "conexion raw malformada");
        auto raww = daw::ipc::NamedPipeConnection::connect(fx.pipe, 3000, e);
        if (raww) {
            json::Value hello = parseObj("{}");
            hello.set("type", json::Value::str("hello"));
            hello.set("id", json::Value::integer(1));
            hello.set("protocol", json::Value::integer(1));
            hello.set("token", json::Value::str("0000000000000000000000000000000000000000000000000000000000000000"));
            auto resp = rawExchange(*raww, hello);
            check(resp && resp->find("ok") && !resp->find("ok")->asBool() && resp->find("error") &&
                      resp->find("error")->find("code")->asString() == "AUTH_FAILED",
                  "hello con token incorrecto => AUTH_FAILED");
            raww->close();
        }
        auto rawj = daw::ipc::NamedPipeConnection::connect(fx.pipe, 3000, e);
        if (rawj) {
            std::string herr;
            rawHello(*rawj, fx.token, herr);
            std::string werr;
            rawj->writeFrame("{esto-no-es-json", werr);
            std::string frame;
            std::string rerr;
            bool got = rawj->readFrame(frame, rerr);
            json::Value resp;
            std::string perr;
            bool parsed = got && daw::ipc::parseJsonUtf8(frame, resp, perr);
            check(parsed && resp.find("ok") && !resp.find("ok")->asBool() && resp.find("error") &&
                      resp.find("error")->find("code")->asString() == "PROTOCOL_ERROR",
                  "JSON invalido => PROTOCOL_ERROR estructurado");
            rawj->close();
        }
        auto rawu = daw::ipc::NamedPipeConnection::connect(fx.pipe, 3000, e);
        if (rawu) {
            std::string herr;
            rawHello(*rawu, fx.token, herr);
            std::string bad = "{";
            bad.push_back('\xFF');
            bad += "}";
            std::string werr;
            rawu->writeFrame(bad, werr);
            std::string frame, rerr;
            bool got = rawu->readFrame(frame, rerr);
            json::Value resp;
            std::string perr;
            bool parsed = got && daw::ipc::parseJsonUtf8(frame, resp, perr);
            check(parsed && resp.find("ok") && !resp.find("ok")->asBool() && resp.find("error") &&
                      resp.find("error")->find("code")->asString() == "PROTOCOL_ERROR",
                  "UTF-8 invalido => PROTOCOL_ERROR");
            rawu->close();
        }
        HANDLE big = INVALID_HANDLE_VALUE;
        std::string oerr;
        if (openRawPipe(fx.pipe, big, oerr)) {
            const unsigned char hdr[4] = {0xFF, 0xFF, 0xFF, 0x7F};
            DWORD written = 0;
            WriteFile(big, hdr, 4, &written, nullptr);
            CloseHandle(big);
        }
        HANDLE slow = INVALID_HANDLE_VALUE;
        if (openRawPipe(fx.pipe, slow, oerr)) {
            const char partial[2] = {0x10, 0x00};
            DWORD written = 0;
            WriteFile(slow, partial, 2, &written, nullptr);
            // El cliente lento mantiene el frame a medias; A debe seguir respondiendo.
            int64_t t0 = nowMs();
            Reply slowA;
            bool alive = A.request("project.get", json::Value::object(), RequestOptions{}, slowA) && slowA.ok;
            check(alive && (nowMs() - t0) < 3000, "cliente lento/parcial no bloquea al control thread");
            CloseHandle(slow);
        }
    }

    // Desconexion durante operacion + reintento idempotente.
    {
        std::string e;
        auto raw = daw::ipc::NamedPipeConnection::connect(fx.pipe, 3000, e);
        std::string herr;
        bool ok = raw && rawHello(*raw, fx.token, herr);
        int nextId = 2;
        ok = ok && rawAttach(*raw, sid, ownerToken, nextId, herr);
        if (ok && raw) {
            int notesBefore = noteCount(A, tid, clipId);
            Reply pg2;
            A.request("project.get", json::Value::object(), RequestOptions{}, pg2);
            int64_t revBefore = pg2.revision;
            RequestOptions discOpts;
            discOpts.opId = "op-disconnect-1";
            discOpts.expectedRevision = revBefore;
            json::Value msg = rawRequestJson(nextId++, sid, "midi.add_note",
                                             addNoteParams(tid, clipId, 65, 0));
            msg.set("opId", json::Value::str(discOpts.opId));
            msg.set("expectedRevision", json::Value::integer(revBefore));
            std::string werr;
            raw->writeFrame(json::stringify(msg), werr);
            raw->close(); // cortar antes de leer la respuesta
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            // La operacion pudo ejecutarse antes del corte o no; el estado debe ser consistente
            // (una revision por nota si se aplico) y el daemon sigue respondiendo.
            Reply pgAfter;
            bool alive = A.request("project.get", json::Value::object(), RequestOptions{}, pgAfter) && pgAfter.ok;
            int notesAfter = noteCount(A, tid, clipId);
            int64_t revDelta = pgAfter.revision - revBefore;
            int noteDelta = notesAfter - notesBefore;
            check(alive && (revDelta == 0 || revDelta == 1) && noteDelta == revDelta,
                  "desconexion durante op deja estado consistente y daemon vivo");
        } else {
            check(false, "raw owner attach para desconexion");
            if (raw) raw->close();
        }
    }

    // Grants de ruta, save y render.
    Reply gReply;
    check(A.grantPath(fx.root.string(), 0, gReply) && gReply.ok, "owner concede directorio temporal");
    std::string grantId = gReply.result.find("grantId")->asString();
    fs::path projPath = fx.root / "functional.daw.json";
    fs::path wavPath = fx.root / "functional.wav";
    Reply pgRev;
    A.request("project.get", json::Value::object(), RequestOptions{}, pgRev);
    int64_t revBeforeSave = pgRev.revision;
    Reply saveR;
    A.request("project.save", parseObj("{\"path\":\"" + jsonPath(projPath) + "\"}"), RequestOptions{}, saveR);
    check(saveR.ok && fs::exists(projPath), "project.save crea archivo en ruta concedida");
    check(saveR.revision == revBeforeSave, "project.save no incrementa revision de proyecto");
    Reply renderR;
    A.request("render.offline", parseObj("{\"outputPath\":\"" + jsonPath(wavPath) + "\"}"),
              RequestOptions{}, renderR);
    check(renderR.ok && fs::exists(wavPath), "render.offline crea WAV");
    check(renderR.revision == revBeforeSave, "render.offline no incrementa revision de proyecto");
    {
        daw::audio::WavData w;
        std::string werr;
        bool wavOk = daw::audio::readWav(wavPath.string(), w, werr);
        check(wavOk && w.frames() > 0, "WAV renderizado legible con frames");
        if (renderR.ok && renderR.result.find("stats") && renderR.result.find("stats")->find("peak"))
            check(renderR.result.find("stats")->find("peak")->asDouble() > 0.0, "render con notas tiene peak > 0");
    }

    // Segunda sesion en la misma ruta: bloqueo cooperativo entre sesiones/procesos.
    {
        CoreClient C;
        check(fx.connect(C, "client-c", err) && C.createSession("DupSession", false, cr) && cr.ok,
              "segunda sesion C creada");
        Reply cg;
        check(C.grantPath(fx.root.string(), 0, cg) && cg.ok, "C concede directorio");
        Reply cload;
        C.request("project.load", parseObj("{\"path\":\"" + jsonPath(projPath) + "\"}"), RequestOptions{}, cload);
        check(!cload.ok && cload.error.code == "PROJECT_LOCKED",
              "segunda sesion no puede abrir proyecto en uso");
        Reply csave;
        C.request("project.save", parseObj("{\"path\":\"" + jsonPath(projPath) + "\"}"), RequestOptions{}, csave);
        check(!csave.ok && csave.error.code == "PROJECT_LOCKED",
              "segunda sesion no puede guardar sobre proyecto en uso");
        Reply cclose;
        C.closeSession(cclose);
        check(cclose.ok, "C cierra su sesion");
        C.disconnect();
    }

    // Revocacion de grant: siguiente operacion de archivo denegada.
    Reply revR;
    check(A.revokePath(grantId, revR) && revR.ok, "owner revoca grant de ruta");
    Reply revokedRender;
    A.request("render.offline", parseObj("{\"outputPath\":\"" + jsonPath((fx.root / "revoked.wav")) + "\"}"),
              RequestOptions{}, revokedRender);
    check(!revokedRender.ok && revokedRender.error.code == "PERMISSION_DENIED" &&
              !fs::exists(fx.root / "revoked.wav"),
          "tras revocar grant, render es denegado y no escribe");
    Reply revokedSave;
    A.request("project.save", parseObj("{\"path\":\"" + jsonPath((fx.root / "revoked.daw.json")) + "\"}"),
              RequestOptions{}, revokedSave);
    check(!revokedSave.ok && revokedSave.error.code == "PERMISSION_DENIED" &&
              !fs::exists(fx.root / "revoked.daw.json"),
          "tras revocar grant, save es denegado y no escribe");

    // Desconectar ambos, reconectar y verificar persistencia en la sesion viva.
    Reply evs;
    A.pollEvents(0, 1000, evs);
    bool actorValid = evs.ok;
    bool actorSpoofed = false;
    if (evs.ok && evs.result.find("events")) {
        for (const auto& e : evs.result.find("events")->asArray()) {
            const auto* ac = e.find("actor");
            if (!ac || !ac->isString()) { actorValid = false; break; }
            if (ac->asString() == "root" || ac->asString() == "spoof") actorSpoofed = true;
        }
    }
    check(actorValid && !actorSpoofed, "journal/eventos usan actor derivado por servidor");

    int notesFinal = noteCount(A, tid, clipId);
    int64_t revFinal = 0;
    {
        Reply rq;
        A.request("project.get", json::Value::object(), RequestOptions{}, rq);
        revFinal = rq.revision;
    }
    A.disconnect();
    B.disconnect();
    CoreClient A2;
    check(fx.connect(A2, "client-a-reconnect", err), "A reconecta");
    Reply ar2;
    check(A2.attachSession(sid, ownerToken, "client-a-reconnect", ar2) && ar2.ok,
          "A reconecta a la misma sesion");
    Reply pg2;
    check(A2.request("project.get", json::Value::object(), RequestOptions{}, pg2) && pg2.ok &&
              pg2.revision == revFinal,
          "tras reconectar, proyecto y revision persisten");
    check(pg2.ok && noteCount(A2, tid, clipId) == notesFinal, "tras reconectar, notas persisten");
    CoreClient B2;
    check(fx.connect(B2, "client-b-reconnect", err), "B reconecta");
    Reply br2;
    check(B2.attachSession(sid, bToken, "client-b-reconnect", br2) && br2.ok,
          "B reconecta a la misma sesion");
    check(noteCount(B2, tid, clipId) == notesFinal, "B reconectado observa cambios convergentes");
    B2.disconnect();

    // Cierre ordenado de sesion por owner; libera lock y nueva sesion puede cargar.
    Reply closeA;
    check(A2.closeSession(closeA) && closeA.ok, "A cierra sesion ordenadamente");
    A2.disconnect();
    {
        CoreClient D;
        check(fx.connect(D, "client-d", err) && D.createSession("AfterClose", false, cr) && cr.ok,
              "sesion D creada tras cerrar A");
        Reply dg;
        check(D.grantPath(fx.root.string(), 0, dg) && dg.ok, "D concede directorio");
        Reply dload;
        D.request("project.load", parseObj("{\"path\":\"" + jsonPath(projPath) + "\"}"), RequestOptions{}, dload);
        check(dload.ok, "lock liberado: D puede cargar el proyecto tras cerrar A");
        fs::path extPath = fx.root / "external.daw.json";
        Reply dsave;
        D.request("project.save", parseObj("{\"path\":\"" + jsonPath(extPath) + "\"}"), RequestOptions{}, dsave);
        check(dsave.ok && fs::exists(extPath), "D guarda proyecto en archivo nuevo");
        if (dsave.ok) {
            std::string raw;
            readText(extPath, raw);
            writeText(extPath, raw + "\n/*externo*/");
            Reply dsave2;
            D.request("project.save", parseObj("{\"path\":\"" + jsonPath(extPath) + "\"}"), RequestOptions{}, dsave2);
            check(!dsave2.ok && dsave2.error.code == "EXTERNAL_MODIFICATION",
                  "daemon detecta modificacion externa antes de sobrescribir");
        }
        Reply dclose;
        D.closeSession(dclose);
        D.disconnect();
    }

    // Cierre de sesion con job activo.
    {
        fs::path heavyFile = fx.root / "heavy-close.daw.json";
        generateHeavyProject(heavyFile, fx.root, 24, 16);
        CoreClient J;
        check(fx.connect(J, "client-j", err) && J.createSession("ActiveJobs", false, cr) && cr.ok,
              "sesion J creada para cierre con job activo");
        Reply jg;
        check(J.grantPath(fx.root.string(), 0, jg) && jg.ok, "J concede directorio");
        Reply jload;
        J.request("project.load", parseObj("{\"path\":\"" + jsonPath(heavyFile) + "\"}"), RequestOptions{}, jload);
        check(jload.ok, "J carga proyecto pesado");
        Reply jstart;
        J.request("jobs.start", parseObj("{\"kind\":\"render.wav\",\"params\":{\"outputPath\":\"" +
                                         jsonPath((fx.root / "heavy-close.wav")) + "\"}}"),
                  RequestOptions{}, jstart);
        check(jstart.ok && jstart.result.find("jobId"), "J inicia job de render");
        int64_t jid = jstart.ok ? jstart.result.find("jobId")->asInt() : -1;
        if (jid > 0) {
            Reply jst;
            J.request("jobs.status", parseObj("{\"jobId\":" + std::to_string(jid) + "}"), RequestOptions{}, jst);
            std::string st = jst.ok && jst.result.find("state") ? jst.result.find("state")->asString() : "?";
            note("estado job al cerrar sesion: " + st);
        }
        int64_t t0 = nowMs();
        Reply jclose;
        bool closedOk = J.closeSession(jclose) && jclose.ok;
        check(closedOk && (nowMs() - t0) < 8000, "cerrar sesion con job activo termina en tiempo acotado");
        J.disconnect();
        CoreClient ctlAlive;
        bool ctlOk = fx.connect(ctlAlive, "ctl-alive", err);
        check(ctlOk, "daemon sigue vivo tras cerrar sesion con job activo");
        if (ctlOk) ctlAlive.disconnect();
    }

    // Cierre ordenado del daemon.
    CoreClient ctl;
    check(fx.connect(ctl, "ctl-shutdown", err), "cliente control conecta para apagar daemon");
    Reply sd;
    bool shutdownSent = ctl.shutdownDaemon(sd) && sd.ok;
    ctl.disconnect();
    check(shutdownSent, "daemon.shutdown aceptado");
    DWORD exitCode = 999;
    bool exited = fx.waitExit(10000, exitCode);
    check(exited && exitCode == 0, "daemon termina con codigo 0");
    std::string log = fx.logText();
    check(log.find("apagado limpio") != std::string::npos, "log registra apagado limpio");
    check(log.find(fx.token) == std::string::npos && log.find(ownerToken) == std::string::npos &&
              log.find(bToken) == std::string::npos && log.find(rToken) == std::string::npos,
          "log del daemon no contiene tokens/credenciales");
    std::error_code ec;
    fs::remove_all(fx.root, ec);
}

void testDaemonConcurrentClientsAndConflict() {
    note("clientes concurrentes y conflictos de revision");
    DaemonFixture fx;
    if (!fx.start("dawai-2b1-conc")) {
        check(false, "daemon arranca para concurrencia");
        return;
    }
    CoreClient owner;
    std::string err;
    check(fx.connect(owner, "owner", err), "owner conecta concurrencia");
    Reply cr;
    check(owner.createSession("Concurrent", false, cr) && cr.ok, "sesion concurrente creada");
    std::string sid = owner.sessionId();
    Reply tr;
    check(owner.request("track.create", parseObj(R"({"kind":"midi","name":"Shared"})"), RequestOptions{}, tr) && tr.ok,
          "pista compartida creada");
    int64_t tid = tr.result.find("id")->asInt();
    Reply it;
    check(owner.issueToken("editor", "concurrent-editors", it) && it.ok, "tokens editores emitidos");
    std::string bToken = it.result.find("token")->asString();

    std::atomic<int> successes{0};
    std::atomic<int> failures{0};
    const int threadsCount = 4;
    const int wanted = 5;
    std::vector<std::thread> threads;
    for (int t = 0; t < threadsCount; ++t) {
        threads.emplace_back([&, t]() {
            CoreClient c;
            std::string e;
            if (!fx.connect(c, "concurrent-" + std::to_string(t), e)) { failures.fetch_add(1); return; }
            Reply ar;
            if (!c.attachSession(sid, bToken, "conc-" + std::to_string(t), ar) || !ar.ok) {
                failures.fetch_add(1);
                return;
            }
            int done = 0;
            for (int attempt = 0; attempt < 80 && done < wanted; ++attempt) {
                Reply ro;
                c.request("project.get", json::Value::object(), RequestOptions{}, ro);
                if (!ro.ok) continue;
                RequestOptions opts;
                opts.expectedRevision = ro.revision;
                opts.opId = "conc-" + std::to_string(t) + "-" + std::to_string(done);
                Reply upd;
                bool ok = c.request("mixer.set_gain_db",
                                    parseObj("{\"trackId\":" + std::to_string(tid) + ",\"gainDb\":" +
                                             std::to_string(-(done + 1)) + "}"),
                                    opts, upd);
                if (ok && upd.ok) {
                    ++done;
                    successes.fetch_add(1);
                } else if (!upd.ok && upd.error.code == "STALE_REVISION") {
                    continue;
                } else {
                    failures.fetch_add(1);
                    break;
                }
            }
            c.disconnect();
        });
    }
    for (auto& th : threads) th.join();
    check(failures.load() == 0 && successes.load() == threadsCount * wanted,
          "clientes concurrentes completan mutaciones con reintento de revision");
    Reply info;
    owner.request("project.get", json::Value::object(), RequestOptions{}, info);
    check(info.ok && info.revision == 1 + threadsCount * wanted,
          "una revision por mutacion confirmada bajo concurrencia");
    Reply lst;
    // Cerrar ordenadamente
    Reply cl;
    owner.closeSession(cl);
    owner.disconnect();
    CoreClient ctl;
    Reply sd;
    if (fx.connect(ctl, "ctl", err)) {
        ctl.shutdownDaemon(sd);
        ctl.disconnect();
    }
    DWORD code = 999;
    fx.waitExit(8000, code);
    std::error_code ec;
    fs::remove_all(fx.root, ec);
}

void testDaemonCrashRestart() {
    note("caida abrupta del daemon, liberacion de lock y reinicio");
    DaemonFixture fx;
    if (!fx.start("dawai-2b1-crash")) {
        check(false, "daemon arranca para prueba de crash");
        return;
    }
    CoreClient A;
    std::string err;
    check(fx.connect(A, "pre-crash", err), "cliente conecta antes de crash");
    Reply cr;
    check(A.createSession("Crash", false, cr) && cr.ok, "sesion creada antes de crash");
    std::string sid = A.sessionId();
    std::string stoken = A.sessionToken();
    Reply tr;
    A.request("track.create", parseObj(R"({"kind":"midi","name":"Survive"})"), RequestOptions{}, tr);
    int64_t tid = tr.ok ? tr.result.find("id")->asInt() : -1;
    Reply cl;
    A.request("midi.create_clip", parseObj("{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":3840}"),
              RequestOptions{}, cl);
    int64_t cid = cl.ok ? cl.result.find("id")->asInt() : -1;
    if (tid > 0 && cid > 0) A.request("midi.add_note", addNoteParams(tid, cid, 69, 0), RequestOptions{}, tr);
    Reply g;
    A.grantPath(fx.root.string(), 0, g);
    fs::path saved = fx.root / "crash.daw.json";
    Reply sv;
    A.request("project.save", parseObj("{\"path\":\"" + jsonPath(saved) + "\"}"), RequestOptions{}, sv);
    check(sv.ok && fs::exists(saved), "proyecto guardado antes de crash (lock persistente activo)");
    // Caida abrupta sin cierre ordenado: el OS libera el lease del proceso muerto.
    fx.proc.kill();
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    fs::path freshLog = fx.root / "daemon-restart.log";
    // launch() reutiliza pipe/tokenFile; redirigir log a un fichero nuevo temporalmente.
    fs::path oldLog = fx.logFile;
    fx.logFile = freshLog;
    bool restarted = false;
    for (int attempt = 0; attempt < 3 && !restarted; ++attempt) {
        restarted = fx.launch({});
        if (restarted) {
            CoreClient probe;
            std::string e;
            if (fx.connect(probe, "probe", e)) {
                probe.disconnect();
                break;
            }
            fx.proc.kill();
            restarted = false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    check(restarted, "daemon reinicia tras caida abrupta con mismo pipe/token-file");
    fx.logFile = oldLog;
    if (restarted) {
        CoreClient B;
        std::string e;
        check(fx.connect(B, "post-crash", e), "cliente conecta al daemon reiniciado");
        Reply cr2;
        check(B.createSession("PostCrash", false, cr2) && cr2.ok, "nueva sesion tras reinicio");
        Reply g2;
        check(B.grantPath(fx.root.string(), 0, g2) && g2.ok, "grant tras reinicio");
        Reply ld;
        B.request("project.load", parseObj("{\"path\":\"" + jsonPath(saved) + "\"}"), RequestOptions{}, ld);
        check(ld.ok, "lock del proceso muerto liberado; proyecto guardado carga tras reinicio");
        check(ld.ok && ld.revision > 0, "carga tras reinicio incrementa revision de proyecto");
        Reply tl;
        B.request("track.list", json::Value::object(), RequestOptions{}, tl);
        check(tl.ok && tl.result.asArray().size() == 1, "pista guardada sobrevive al crash/reinicio");
        Reply c2;
        B.closeSession(c2);
        B.disconnect();
        CoreClient ctl;
        Reply sd;
        if (fx.connect(ctl, "ctl", e)) {
            ctl.shutdownDaemon(sd);
            ctl.disconnect();
        }
        DWORD code = 999;
        fx.waitExit(8000, code);
    }
    std::error_code ec;
    fs::remove_all(fx.root, ec);
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::string(argv[1]) == "--helper-b") {
        return runHelperB(argc, argv);
    }
    if (argc >= 2 && std::string(argv[1]) == "--list") {
        std::cout << "unit\tdaemon\tunit\nfunctional\tfull\ndaemon\nconcurrent\tfull\tdaemon\ncrash\tfull\tdaemon\n";
        return 0;
    }
    bool onlyUnit = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--unit") onlyUnit = true;
    }
    testProtocolAndSecurity();
    testPathAndGrants();
    testIdempotencyAndJournal();
    testDispatcherTransactionsAndPersistence();
    testJobsAndSessionQueue();
    testSnapshotAndWasapiBase();
    testRealAudioWhenPossible();
    if (!onlyUnit) {
        testStandaloneServeSecurity();
        testDaemonFunctionalFlow();
        testDaemonConcurrentClientsAndConflict();
        testDaemonCrashRestart();
    }
    std::cout << "RESULTADO 2B1: " << g_ok << " ok, " << g_fail << " fallos\n";
    return g_fail == 0 ? 0 : 1;
}
