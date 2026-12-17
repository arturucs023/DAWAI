#include "core/session/PathGrants.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <vector>

namespace daw::core {
namespace fs = std::filesystem;
namespace {

// Reject NUL, extended/device prefixes and colons other than the drive colon
// (blocks NTFS alternate data streams and device/UNC-alternate forms).
bool validateRawPath(const std::string& input, std::string& error) {
    if (input.empty()) { error = "ruta vacia"; return false; }
    if (input.find('\0') != std::string::npos) { error = "ruta con NUL"; return false; }
    if (input.rfind("\\\\?\\", 0) == 0 || input.rfind("\\\\.\\", 0) == 0 ||
        input.rfind("//?/", 0) == 0 || input.rfind("//./", 0) == 0) {
        error = "rutas extendidas/dispositivo no soportadas";
        return false;
    }
    const bool drive = input.size() >= 2 && ((input[0] >= 'A' && input[0] <= 'Z') || (input[0] >= 'a' && input[0] <= 'z')) && input[1] == ':';
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] == ':' && !(drive && i == 1)) {
            error = "ruta con ':' no permitida (flujo alternativo o forma no soportada)";
            return false;
        }
    }
    if (drive && input.size() > 2 && input[2] != '\\' && input[2] != '/') {
        error = "unidad sin separador valido";
        return false;
    }
    return true;
}

bool utf8ToWide(const std::string& s, std::wstring& out) {
    if (s.empty()) { out.clear(); return true; }
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return false;
    out.resize(static_cast<size_t>(n));
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), static_cast<int>(s.size()), out.data(), n) > 0;
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring lowerNormalized(const std::string& canonicalUtf8) {
    std::wstring w;
    if (!utf8ToWide(canonicalUtf8, w)) return L"";
    // Strip \\?\ if weakly_canonical ever returned it.
    if (w.rfind(L"\\\\?\\", 0) == 0) w = w.substr(4);
    for (auto& c : w) {
        if (c == L'/') c = L'\\';
        c = static_cast<wchar_t>(towlower(c));
    }
    while (w.size() > 3 && w.back() == L'\\') w.pop_back();
    return w;
}

std::wstring normalizeDirForPrefix(const std::string& canonicalUtf8) {
    std::wstring w = lowerNormalized(canonicalUtf8);
    if (w.size() == 2 && w[1] == L':') w.push_back(L'\\');
    if (!w.empty() && w.back() != L'\\') w.push_back(L'\\');
    return w;
}

} // namespace

CanonicalPath canonicalizePath(const std::string& input) {
    CanonicalPath res;
    std::string err;
    if (!validateRawPath(input, err)) { res.error = err; return res; }
    std::wstring w;
    if (!utf8ToWide(input, w)) { res.error = "ruta UTF-8 invalida"; return res; }
    std::error_code ec;
    fs::path p(w);
    fs::path abs = fs::absolute(p, ec);
    if (ec) { res.error = "no se pudo resolver ruta: " + ec.message(); return res; }
    fs::path canon = fs::weakly_canonical(abs, ec);
    if (ec) {
        canon = abs.lexically_normal();
    }
    std::wstring cw = canon.wstring();
    if (cw.rfind(L"\\\\?\\", 0) == 0) cw = cw.substr(4);
    if (cw.empty()) { res.error = "ruta canonica vacia"; return res; }
    res.path = wideToUtf8(cw);
    res.ok = true;
    return res;
}

bool pathWithinDirectory(const std::string& canonicalPath, const std::string& canonicalDirectory) {
    std::wstring p = lowerNormalized(canonicalPath);
    std::wstring dFull = lowerNormalized(canonicalDirectory);
    if (p.empty() || dFull.empty()) return false;
    std::wstring d = normalizeDirForPrefix(canonicalDirectory);
    if (p == dFull) return true;
    return p.size() > d.size() && p.compare(0, d.size(), d) == 0;
}

bool pathAllowedByDirs(const std::string& input, const std::vector<std::string>& allowedDirs,
                       std::string& canonicalOut, std::string& error) {
    CanonicalPath cp = canonicalizePath(input);
    if (!cp.ok) { error = cp.error; return false; }
    canonicalOut = cp.path;
    for (const auto& dir : allowedDirs) {
        if (pathWithinDirectory(cp.path, dir)) return true;
    }
    error = "ruta fuera de los directorios permitidos: " + input;
    return false;
}

bool PathGrants::expired(const Grant& g) {
    if (g.expiresAtEpochMs == 0) return false;
    const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch()).count();
    return now >= g.expiresAtEpochMs;
}

bool PathGrants::add(const std::string& rawPath, int64_t ttlSeconds, std::string& canonicalOut,
                     std::string& grantId, std::string& error) {
    CanonicalPath cp = canonicalizePath(rawPath);
    if (!cp.ok) { error = cp.error; return false; }
    std::lock_guard<std::mutex> lk(mutex_);
    const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch()).count();
    for (const auto& g : grants_) {
        if (!expired(g) && lowerNormalized(g.canonicalPath) == lowerNormalized(cp.path)) {
            canonicalOut = g.canonicalPath;
            grantId = g.id;
            return true;
        }
    }
    Grant g;
    g.id = "grant-" + std::to_string(nextId_++);
    g.canonicalPath = cp.path;
    if (ttlSeconds > 0) g.expiresAtEpochMs = now + ttlSeconds * 1000;
    grants_.push_back(g);
    canonicalOut = g.canonicalPath;
    grantId = g.id;
    return true;
}

bool PathGrants::revoke(const std::string& grantId, std::string& error) {
    std::lock_guard<std::mutex> lk(mutex_);
    for (auto it = grants_.begin(); it != grants_.end(); ++it) {
        if (it->id == grantId) { grants_.erase(it); return true; }
    }
    error = "grant no encontrado";
    return false;
}

void PathGrants::clear() {
    std::lock_guard<std::mutex> lk(mutex_);
    grants_.clear();
}

std::vector<PathGrantInfo> PathGrants::list() const {
    std::lock_guard<std::mutex> lk(mutex_);
    std::vector<PathGrantInfo> out;
    for (const auto& g : grants_) {
        if (expired(g)) continue;
        out.push_back(PathGrantInfo{g.id, g.canonicalPath, g.expiresAtEpochMs});
    }
    return out;
}

std::vector<std::string> PathGrants::allowedDirs() const {
    std::lock_guard<std::mutex> lk(mutex_);
    std::vector<std::string> out;
    for (const auto& g : grants_) {
        if (!expired(g)) out.push_back(g.canonicalPath);
    }
    return out;
}

} // namespace daw::core
