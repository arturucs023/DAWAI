#include "core/session/ProjectFileGuard.hpp"
#include "core/session/PathGrants.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <vector>

namespace daw::core {
namespace fs = std::filesystem;
namespace {

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring lowerWidePath(const std::string& pathUtf8) {
    std::wstring w = utf8ToWide(pathUtf8);
    if (w.rfind(L"\\\\?\\", 0) == 0) w = w.substr(4);
    for (auto& c : w) {
        if (c == L'/') c = L'\\';
        c = static_cast<wchar_t>(towlower(c));
    }
    while (w.size() > 3 && w.back() == L'\\') w.pop_back();
    return w;
}

std::string sha256Hex(const std::string& data) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0 || !alg) return {};
    DWORD objLen = 0, hashLen = 0, cb = 0;
    BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &cb, 0);
    BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLen), sizeof(hashLen), &cb, 0);
    std::vector<unsigned char> obj(objLen), hash(hashLen);
    BCRYPT_HASH_HANDLE h = nullptr;
    bool ok = false;
    if (BCryptCreateHash(alg, &h, obj.data(), objLen, nullptr, 0, 0) == 0) {
        if (BCryptHashData(h, const_cast<PUCHAR>(reinterpret_cast<const UCHAR*>(data.data())),
                           static_cast<ULONG>(data.size()), 0) == 0 &&
            BCryptFinishHash(h, hash.data(), hashLen, 0) == 0) {
            ok = true;
        }
        BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok) return {};
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(hash.size() * 2);
    for (unsigned char b : hash) {
        out.push_back(hex[b >> 4]);
        out.push_back(hex[b & 0x0F]);
    }
    return out;
}

fs::path lockDirectory() {
    const char* base = std::getenv("LOCALAPPDATA");
    fs::path dir;
    if (base && *base) {
        dir = fs::path(utf8ToWide(std::string(base))) / L"DAWAI" / L"locks";
    } else {
        wchar_t tmp[MAX_PATH + 1] = {};
        DWORD n = GetTempPathW(MAX_PATH, tmp);
        if (n > 0 && n <= MAX_PATH) dir = fs::path(std::wstring(tmp, n)) / L"dawai-locks";
        else dir = fs::temp_directory_path() / "dawai-locks";
    }
    return dir;
}

} // namespace

bool projectFileExists(const std::string& canonicalPath) {
    std::wstring w = utf8ToWide(canonicalPath);
    if (w.empty()) return false;
    DWORD attrs = GetFileAttributesW(w.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

bool sameCanonicalPath(const std::string& a, const std::string& b) {
    if (a.empty() || b.empty()) return false;
    return lowerWidePath(a) == lowerWidePath(b);
}

bool computeFileStamp(const std::string& canonicalPath, FileStamp& out, std::string& error) {
    out = FileStamp{};
    std::wstring w = utf8ToWide(canonicalPath);
    if (w.empty()) { error = "ruta canonica invalida"; return false; }
    HANDLE h = CreateFileW(w.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        error = (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND)
                    ? "archivo no encontrado"
                    : ("no se pudo abrir archivo (error " + std::to_string(static_cast<unsigned long>(e)) + ")");
        return false;
    }
    LARGE_INTEGER sz{};
    FILETIME ft{};
    if (!GetFileSizeEx(h, &sz) || !GetFileTime(h, nullptr, nullptr, &ft)) {
        error = "no se pudo leer metadatos del archivo";
        CloseHandle(h);
        return false;
    }
    // Incremental SHA-256 via a buffered one-shot over chunks is simpler with
    // the CNG hash handle; keep memory bounded for large projects.
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hashHandle = nullptr;
    DWORD objLen = 0, hashLen = 0, cb = 0;
    std::vector<unsigned char> hash;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 && alg &&
        BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &cb, 0) == 0 &&
        BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLen), sizeof(hashLen), &cb, 0) == 0) {
        std::vector<unsigned char> obj(objLen);
        hash.resize(hashLen);
        if (BCryptCreateHash(alg, &hashHandle, obj.data(), objLen, nullptr, 0, 0) == 0) {
            std::vector<unsigned char> buf(64 * 1024);
            ok = true;
            while (true) {
                DWORD got = 0;
                if (!ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr)) { ok = false; break; }
                if (got == 0) break;
                if (BCryptHashData(hashHandle, buf.data(), got, 0) != 0) { ok = false; break; }
            }
            if (ok && BCryptFinishHash(hashHandle, hash.data(), hashLen, 0) != 0) ok = false;
            BCryptDestroyHash(hashHandle);
        }
    }
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(h);
    if (!ok) { error = "no se pudo calcular hash del archivo"; return false; }
    static const char* hex = "0123456789abcdef";
    std::string hexHash;
    hexHash.reserve(hash.size() * 2);
    for (unsigned char b : hash) {
        hexHash.push_back(hex[b >> 4]);
        hexHash.push_back(hex[b & 0x0F]);
    }
    out.valid = true;
    out.canonicalPath = canonicalPath;
    out.size = static_cast<uint64_t>(sz.QuadPart);
    out.lastWrite100ns = (static_cast<int64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    out.sha256 = std::move(hexHash);
    return true;
}

bool sameFileStamp(const FileStamp& a, const FileStamp& b) {
    if (!a.valid || !b.valid) return false;
    if (!sameCanonicalPath(a.canonicalPath, b.canonicalPath)) return false;
    return a.size == b.size && a.lastWrite100ns == b.lastWrite100ns && a.sha256 == b.sha256;
}

ProjectFileLease::ProjectFileLease() = default;
ProjectFileLease::~ProjectFileLease() { release(); }
ProjectFileLease::ProjectFileLease(ProjectFileLease&& other) noexcept
    : handle_(other.handle_), canonicalPath_(std::move(other.canonicalPath_)), lockPath_(std::move(other.lockPath_)) {
    other.handle_ = nullptr;
}
ProjectFileLease& ProjectFileLease::operator=(ProjectFileLease&& other) noexcept {
    if (this != &other) {
        release();
        handle_ = other.handle_;
        canonicalPath_ = std::move(other.canonicalPath_);
        lockPath_ = std::move(other.lockPath_);
        other.handle_ = nullptr;
    }
    return *this;
}

void ProjectFileLease::release() {
    if (handle_) {
        CloseHandle(static_cast<HANDLE>(handle_));
        handle_ = nullptr;
    }
    canonicalPath_.clear();
    lockPath_.clear();
}

bool ProjectFileLease::acquire(const std::string& canonicalPath, bool& busy, std::string& error) {
    busy = false;
    if (canonicalPath.empty()) { error = "ruta de proyecto vacia"; return false; }
    if (handle_) {
        if (sameCanonicalPath(canonicalPath_, canonicalPath)) return true;
        error = "lease ya activo para otra ruta";
        return false;
    }
    // Canonicalize again so aliases/case/junctions converge to the same key.
    CanonicalPath cp = canonicalizePath(canonicalPath);
    std::string canon = cp.ok ? cp.path : canonicalPath;
    std::wstring lower = lowerWidePath(canon);
    std::string lowerUtf8 = wideToUtf8(lower);
    // Hash UTF-16LE form so the key is independent of UTF-8 spelling issues.
    std::string keyBytes;
    keyBytes.resize(lower.size() * 2);
    std::memcpy(keyBytes.data(), lower.data(), lower.size() * 2);
    std::string hex = sha256Hex(keyBytes);
    if (hex.empty()) { error = "no se pudo derivar clave de bloqueo"; return false; }

    std::error_code ec;
    fs::path dir = lockDirectory();
    // Create directory chain without relying on environment encoding quirks.
    fs::create_directories(dir, ec);
    if (ec) { error = "no se pudo crear directorio de bloqueos: " + ec.message(); return false; }
    fs::path lockPath = dir / ("project-" + hex + ".lock");
    std::wstring wlock = lockPath.wstring();
    HANDLE h = CreateFileW(wlock.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION) {
            busy = true;
            error = "proyecto abierto por otra sesion o proceso";
        } else {
            error = "no se pudo adquirir bloqueo de proyecto (error " +
                    std::to_string(static_cast<unsigned long>(e)) + ")";
        }
        return false;
    }
    // Diagnostic metadata only (never credentials).
    std::string info = "pid=" + std::to_string(GetCurrentProcessId()) + "\npath=" + canon + "\n";
    DWORD written = 0;
    SetFilePointer(h, 0, nullptr, FILE_BEGIN);
    WriteFile(h, info.data(), static_cast<DWORD>(info.size()), &written, nullptr);
    SetEndOfFile(h);
    FlushFileBuffers(h);
    handle_ = h;
    canonicalPath_ = canon;
    lockPath_ = wideToUtf8(wlock);
    return true;
}

} // namespace daw::core
