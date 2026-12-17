#include "ipc/Security.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <aclapi.h>
#include <bcrypt.h>
#include <sddl.h>
#include <vector>

#pragma comment(lib, "bcrypt.lib")

namespace daw::ipc {

std::string generateSecureToken(size_t bytes) {
    if (bytes == 0) bytes = 32;
    std::vector<unsigned char> buf(bytes);
    NTSTATUS st = BCryptGenRandom(nullptr, buf.data(), static_cast<ULONG>(buf.size()),
                                  BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (st != 0) return {};
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(bytes * 2);
    for (unsigned char b : buf) {
        out.push_back(hex[b >> 4]);
        out.push_back(hex[b & 0x0F]);
    }
    return out;
}

bool constantTimeEquals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]);
    }
    return diff == 0;
}

bool isValidTokenFormat(const std::string& token) {
    if (token.size() < 16 || token.size() > 256) return false;
    for (unsigned char c : token) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                        (c >= 'A' && c <= 'F') || c == '-' || c == '_';
        if (!ok) return false;
    }
    return true;
}

namespace {
std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

bool buildUserOnlySd(PSECURITY_DESCRIPTOR* outSd, std::string& error) {
    *outSd = nullptr;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        error = "OpenProcessToken fallo";
        return false;
    }
    DWORD needed = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    if (needed == 0) { CloseHandle(token); error = "TokenUser tamano invalido"; return false; }
    std::vector<BYTE> buf(needed);
    if (!GetTokenInformation(token, TokenUser, buf.data(), needed, &needed)) {
        CloseHandle(token);
        error = "GetTokenInformation(TokenUser) fallo";
        return false;
    }
    CloseHandle(token);
    auto* user = reinterpret_cast<TOKEN_USER*>(buf.data());
    LPWSTR sidStr = nullptr;
    if (!ConvertSidToStringSidW(user->User.Sid, &sidStr) || !sidStr) {
        error = "ConvertSidToStringSidW fallo";
        return false;
    }
    std::wstring sddl = L"D:P(A;;GA;;;";
    sddl += sidStr;
    sddl += L")(A;;GA;;;SY)";
    LocalFree(sidStr);
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, outSd, nullptr)) {
        error = "ConvertStringSecurityDescriptorToSecurityDescriptorW fallo";
        return false;
    }
    return true;
}
} // namespace

bool writePrivateFileUtf8(const std::string& path, const std::string& content, std::string& error) {
    std::wstring w = utf8ToWide(path);
    if (w.empty()) { error = "ruta invalida"; return false; }
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!buildUserOnlySd(&sd, error)) return false;
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = sd;
    sa.bInheritHandle = FALSE;
    HANDLE h = CreateFileW(w.c_str(), GENERIC_WRITE, 0, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    LocalFree(sd);
    if (h == INVALID_HANDLE_VALUE) {
        error = "no se pudo escribir fichero privado (error " +
                std::to_string(static_cast<unsigned long>(GetLastError())) + ")";
        return false;
    }
    DWORD written = 0;
    const BOOL ok = WriteFile(h, content.data(), static_cast<DWORD>(content.size()), &written, nullptr);
    FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok || written != content.size()) { error = "escritura incompleta en fichero privado"; return false; }
    return true;
}

bool restrictFileToCurrentUser(const std::string& path, std::string& error) {
    std::wstring w = utf8ToWide(path);
    if (w.empty()) { error = "ruta invalida"; return false; }
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!buildUserOnlySd(&sd, error)) return false;
    BOOL present = FALSE, defaulted = FALSE;
    PACL dacl = nullptr;
    if (!GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted) || !present) {
        LocalFree(sd);
        error = "DACL invalida";
        return false;
    }
    DWORD rc = SetNamedSecurityInfoW(w.data(), SE_FILE_OBJECT,
                                     DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                     nullptr, nullptr, dacl, nullptr);
    LocalFree(sd);
    if (rc != ERROR_SUCCESS) {
        error = "no se pudo restringir ACL (error " + std::to_string(static_cast<unsigned long>(rc)) + ")";
        return false;
    }
    return true;
}

} // namespace daw::ipc
