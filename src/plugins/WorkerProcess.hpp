#pragma once
// Lanzamiento de procesos worker de escaneo aislados (Fase 4 B5).
// El escaneo instancia código de terceros: se hace en un proceso daw.exe
// hijo para que un crash del plugin no tumbe el anfitrión. Solo-header a
// propósito (lo usan el host VST3 y el CLAP).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "json/Json.hpp"
#include "plugins/ClapHost.hpp"
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

namespace daw::plugins::worker {

struct RunResult {
    bool spawned = false;
    bool timedOut = false;
    unsigned long exitCode = 0;
    std::string output;
};

inline std::string siblingDawExe() {
    char buf[MAX_PATH] = {};
    DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (n == 0) return "";
    std::filesystem::path p(std::string(buf, n));
    std::filesystem::path cand = p.parent_path() / "daw.exe";
    std::error_code ec;
    if (std::filesystem::exists(cand, ec)) return cand.string();
    // Si el propio ejecutable es daw.exe, cand es él mismo (existe).
    return "";
}

inline std::string quoteArg(const std::string& a) {
    if (a.find_first_of(" \t\"") == std::string::npos) return a;
    std::string out = "\"";
    for (char c : a) {
        if (c == '"') out += "\\\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

inline RunResult runCapture(const std::vector<std::string>& args, int timeoutMs) {
    RunResult res;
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
        DWORD avail = 0;
        if (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD n = 0;
            if (ReadFile(hRead, buf, static_cast<DWORD>(std::min<size_t>(sizeof(buf), avail)), &n, nullptr) && n > 0)
                res.output.append(buf, n);
            continue;
        }
        if (WaitForSingleObject(pi.hProcess, 50) == WAIT_OBJECT_0) {
            DWORD avail2 = 0;
            while (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail2, nullptr) && avail2 > 0) {
                DWORD n = 0;
                if (!ReadFile(hRead, buf, static_cast<DWORD>(std::min<size_t>(sizeof(buf), avail2)), &n, nullptr) || n == 0) break;
                res.output.append(buf, n);
            }
            break;
        }
        if (std::chrono::steady_clock::now() > deadline) {
            res.timedOut = true;
            TerminateProcess(pi.hProcess, 124);
            WaitForSingleObject(pi.hProcess, 5000);
            break;
        }
    }
    GetExitCodeProcess(pi.hProcess, &res.exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(hRead);
    return res;
}

inline json::Value pluginInfoToJson(const PluginInfo& info) {
    using namespace daw::json;
    Value j = Value::object();
    j.set("path", Value::str(info.path));
    j.set("format", Value::str(info.format));
    j.set("classId", Value::str(info.classId));
    j.set("pluginId", Value::str(info.pluginId));
    j.set("name", Value::str(info.name));
    j.set("vendor", Value::str(info.vendor));
    j.set("version", Value::str(info.version));
    j.set("description", Value::str(info.description));
    j.set("latencySamples", Value::integer(info.latencySamples));
    j.set("hasEditor", Value::boolean(info.hasEditor));
    j.set("isInstrument", Value::boolean(info.isInstrument));
    j.set("inputPorts", Value::integer(info.inputPorts));
    j.set("outputPorts", Value::integer(info.outputPorts));
    j.set("inputChannels", Value::integer(info.inputChannels));
    j.set("outputChannels", Value::integer(info.outputChannels));
    if (!info.loadError.empty()) j.set("loadError", Value::str(info.loadError));
    Value ps = Value::array();
    for (const auto& pp : info.params) {
        Value pj = Value::object();
        pj.set("id", Value::integer(pp.id));
        pj.set("name", Value::str(pp.name));
        pj.set("minValue", Value::number(pp.minValue));
        pj.set("maxValue", Value::number(pp.maxValue));
        pj.set("defaultValue", Value::number(pp.defaultValue));
        pj.set("currentValue", Value::number(pp.currentValue));
        pj.set("automatable", Value::boolean(pp.automatable));
        pj.set("stepCount", Value::integer(pp.stepCount));
        ps.push(std::move(pj));
    }
    j.set("params", std::move(ps));
    return j;
}

inline bool pluginInfoFromJson(const daw::json::Value& j, PluginInfo& out) {
    using namespace daw::json;
    if (!j.isObject()) return false;
    auto getStr = [&](const char* k, std::string& dst) {
        if (const Value* v = j.find(k); v && v->isString()) dst = v->asString();
    };
    auto getInt = [&](const char* k, int64_t& dst) {
        if (const Value* v = j.find(k); v && v->type() == Value::Type::Int) dst = v->asInt();
    };
    getStr("path", out.path);
    getStr("format", out.format);
    getStr("classId", out.classId);
    getStr("pluginId", out.pluginId);
    getStr("name", out.name);
    getStr("vendor", out.vendor);
    getStr("version", out.version);
    getStr("description", out.description);
    getStr("loadError", out.loadError);
    int64_t v = 0;
    getInt("latencySamples", v); out.latencySamples = v;
    if (const Value* b = j.find("hasEditor")) out.hasEditor = b->asBool();
    if (const Value* b = j.find("isInstrument")) out.isInstrument = b->asBool();
    getInt("inputPorts", v); out.inputPorts = static_cast<int>(v);
    getInt("outputPorts", v); out.outputPorts = static_cast<int>(v);
    getInt("inputChannels", v); out.inputChannels = static_cast<int>(v);
    getInt("outputChannels", v); out.outputChannels = static_cast<int>(v);
    if (const Value* ps = j.find("params"); ps && ps->isArray()) {
        for (const auto& pj : ps->asArray()) {
            PluginParamInfo pp;
            if (const Value* x = pj.find("id")) pp.id = static_cast<uint32_t>(x->asInt());
            if (const Value* x = pj.find("name")) pp.name = x->asString();
            if (const Value* x = pj.find("minValue")) pp.minValue = x->asDouble();
            if (const Value* x = pj.find("maxValue")) pp.maxValue = x->asDouble();
            if (const Value* x = pj.find("defaultValue")) pp.defaultValue = x->asDouble();
            if (const Value* x = pj.find("currentValue")) pp.currentValue = x->asDouble();
            if (const Value* x = pj.find("automatable")) pp.automatable = x->asBool();
            if (const Value* x = pj.find("stepCount")) pp.stepCount = static_cast<int32_t>(x->asInt());
            out.params.push_back(pp);
        }
    }
    return true;
}

} // namespace daw::plugins::worker
