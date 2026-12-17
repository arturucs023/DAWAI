#include "ipc/NamedPipeTransport_Win32.hpp"
#include "ipc/Protocol.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <sddl.h>
#include <algorithm>
#include <chrono>
#include <cstring>

#pragma comment(lib, "advapi32.lib")

namespace daw::ipc {
namespace {

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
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

// Builds a security descriptor granting full access only to the current user
// SID (plus SYSTEM for OS service access). The pipe rejects remote clients too.
bool buildUserOnlySecurityDescriptor(PSECURITY_DESCRIPTOR* outSd, std::string& error) {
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

NamedPipeConnection::NamedPipeConnection(void* handle, uint32_t maxFrameBytes)
    : open_(handle != nullptr), maxFrameBytes_(maxFrameBytes ? maxFrameBytes : kMaxFrameBytes) {
    handle_.store(handle, std::memory_order_release);
}

NamedPipeConnection::~NamedPipeConnection() { close(); }

bool NamedPipeConnection::isOpen() const { return open_.load(std::memory_order_acquire); }

void NamedPipeConnection::close() {
    open_.store(false, std::memory_order_release);
    HANDLE h = static_cast<HANDLE>(handle_.exchange(nullptr, std::memory_order_acq_rel));
    if (h && h != INVALID_HANDLE_VALUE) {
        // Cancel any blocked synchronous I/O before closing the handle.
        // Do NOT call DisconnectNamedPipe here: it discards unread outbound
        // bytes, which can drop a final response on orderly closes. Closing
        // the handle lets the peer drain buffered frames and then observe EOF.
        CancelIoEx(h, nullptr);
        CloseHandle(h);
    }
}

bool NamedPipeConnection::readExact(void* buf, size_t bytes, std::string& error) {
    char* dst = static_cast<char*>(buf);
    size_t done = 0;
    HANDLE h = static_cast<HANDLE>(handle_.load(std::memory_order_acquire));
    if (!h || h == INVALID_HANDLE_VALUE) { error = "DISCONNECTED"; return false; }
    while (done < bytes) {
        DWORD got = 0;
        if (!ReadFile(h, dst + done, static_cast<DWORD>(bytes - done), &got, nullptr)) {
            error = open_.load() ? "DISCONNECTED" : "CLOSED";
            open_.store(false, std::memory_order_release);
            return false;
        }
        if (got == 0) { error = "DISCONNECTED"; open_.store(false, std::memory_order_release); return false; }
        done += got;
    }
    return true;
}

bool NamedPipeConnection::readFrame(std::string& payload, std::string& error) {
    unsigned char header[4] = {};
    if (!readExact(header, 4, error)) return false;
    uint32_t len = 0;
    if (!decodeFrameLength(header, len, error, maxFrameBytes_ ? maxFrameBytes_ : kMaxFrameBytes)) return false;
    payload.assign(len, '\0');
    if (!readExact(payload.data(), len, error)) return false;
    return true;
}

bool NamedPipeConnection::waitReadable(uint32_t timeoutMs) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (open_.load(std::memory_order_acquire)) {
        HANDLE h = static_cast<HANDLE>(handle_.load(std::memory_order_acquire));
        if (!h || h == INVALID_HANDLE_VALUE) return false;
        DWORD avail = 0;
        if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) {
            open_.store(false, std::memory_order_release);
            return false;
        }
        if (avail > 0) return true;
        if (std::chrono::steady_clock::now() >= deadline) return false; // timeout, still open
        Sleep(5);
    }
    return false;
}

bool NamedPipeConnection::writeFrame(const std::string& payload, std::string& error) {
    std::lock_guard<std::mutex> lk(writeMutex_);
    if (!open_.load(std::memory_order_acquire)) { error = "CLOSED"; return false; }
    std::string frame;
    if (!encodeFrame(payload, frame, error, maxFrameBytes_ ? maxFrameBytes_ : kMaxFrameBytes)) return false;
    HANDLE h = static_cast<HANDLE>(handle_.load(std::memory_order_acquire));
    if (!h || h == INVALID_HANDLE_VALUE) { error = "CLOSED"; return false; }
    size_t done = 0;
    while (done < frame.size()) {
        DWORD wrote = 0;
        if (!WriteFile(h, frame.data() + done, static_cast<DWORD>(frame.size() - done), &wrote, nullptr)) {
            error = "WRITE_FAILED";
            open_.store(false, std::memory_order_release);
            return false;
        }
        if (wrote == 0) { error = "WRITE_FAILED"; open_.store(false, std::memory_order_release); return false; }
        done += wrote;
    }
    // Named pipes are memory-backed streams: WriteFile completion already
    // hands the bytes to the kernel pipe buffer. FlushFileBuffers on a pipe
    // would block the writer until the peer reads, deadlocking concurrent
    // push streams and violating the "control thread never blocks on slow
    // consumers" requirement (Fase 2B.2).
    return true;
}

std::shared_ptr<NamedPipeConnection> NamedPipeConnection::connect(const std::string& pipeName, uint32_t timeoutMs,
                                                                  std::string& error) {
    const std::string path = NamedPipeServer::normalizePipeName(pipeName);
    const std::wstring wpath = utf8ToWide(path);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    HANDLE h = INVALID_HANDLE_VALUE;
    while (true) {
        h = CreateFileW(wpath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) break;
        DWORD err = GetLastError();
        if (err == ERROR_PIPE_BUSY) {
            WaitNamedPipeW(wpath.c_str(), 50);
        } else if (err == ERROR_FILE_NOT_FOUND) {
            // daemon may still be starting
        } else {
            error = "no se pudo abrir named pipe (error " + std::to_string(static_cast<unsigned long>(err)) + ")";
            return nullptr;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            error = "timeout conectando al named pipe";
            return nullptr;
        }
        Sleep(10);
    }
    DWORD mode = PIPE_READMODE_BYTE;
    SetNamedPipeHandleState(h, &mode, nullptr, nullptr);
    return std::make_shared<NamedPipeConnection>(h);
}

NamedPipeServer::NamedPipeServer(uint32_t maxFrameBytes, size_t maxConnections)
    : maxFrameBytes_(maxFrameBytes ? maxFrameBytes : kMaxFrameBytes),
      maxConnections_(maxConnections ? maxConnections : 1) {}

NamedPipeServer::~NamedPipeServer() { stop(); }

std::string NamedPipeServer::normalizePipeName(const std::string& input) {
    if (input.empty()) return {};
    if (input.rfind("\\\\.\\pipe\\", 0) == 0) return input;
    if (input.rfind("//./pipe/", 0) == 0) return "\\\\.\\pipe\\" + input.substr(9);
    return "\\\\.\\pipe\\" + input;
}

bool NamedPipeServer::start(const std::string& address, ConnectionHandler handler, std::string& error) {
    if (acceptThread_.joinable()) { error = "servidor ya iniciado"; return false; }
    address_ = address;
    pipePath_ = normalizePipeName(address);
    if (pipePath_.empty()) { error = "pipe vacio"; return false; }
    handler_ = std::move(handler);
    stopping_.store(false, std::memory_order_release);

    // Create the first instance synchronously so start() fails clearly if the
    // pipe already exists or ACL creation fails.
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!buildUserOnlySecurityDescriptor(&sd, error)) return false;
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = sd;
    sa.bInheritHandle = FALSE;
    std::wstring wpath = utf8ToWide(pipePath_);
    HANDLE first = CreateNamedPipeW(
        wpath.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        static_cast<DWORD>(std::min<size_t>(maxConnections_, 254)),
        64 * 1024, 64 * 1024, 0, &sa);
    LocalFree(sd);
    if (first == INVALID_HANDLE_VALUE) {
        error = "no se pudo crear named pipe (error " + std::to_string(static_cast<unsigned long>(GetLastError())) + ")";
        return false;
    }
    {
        std::lock_guard<std::mutex> lk(acceptMutex_);
        listenPipe_ = first;
    }
    acceptThread_ = std::thread([this]() { acceptMain(); });
    return true;
}

void NamedPipeServer::acceptMain() {
    HANDLE pipe = nullptr;
    {
        std::lock_guard<std::mutex> lk(acceptMutex_);
        pipe = static_cast<HANDLE>(listenPipe_);
        listenPipe_ = nullptr;
    }
    if (!pipe) return;
    if (stopping_.load(std::memory_order_acquire)) {
        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
        return;
    }
    PSECURITY_DESCRIPTOR sd = nullptr;
    std::string serr;
    buildUserOnlySecurityDescriptor(&sd, serr);
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = sd;
    sa.bInheritHandle = FALSE;
    std::wstring wpath = utf8ToWide(pipePath_);

    HANDLE listenPipe = pipe;
    while (!stopping_.load(std::memory_order_acquire)) {
        {
            std::lock_guard<std::mutex> lk(acceptMutex_);
            listenPipe_ = listenPipe;
        }
        BOOL ok = ConnectNamedPipe(listenPipe, nullptr);
        DWORD err = ok ? 0 : GetLastError();
        bool connected = ok || err == ERROR_PIPE_CONNECTED;
        {
            std::lock_guard<std::mutex> lk(acceptMutex_);
            listenPipe_ = nullptr;
        }
        if (stopping_.load(std::memory_order_acquire)) {
            DisconnectNamedPipe(listenPipe);
            CloseHandle(listenPipe);
            listenPipe = nullptr;
            break;
        }
        if (!connected) {
            CloseHandle(listenPipe);
            listenPipe = CreateNamedPipeW(
                wpath.c_str(), PIPE_ACCESS_DUPLEX,
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                static_cast<DWORD>(std::min<size_t>(maxConnections_, 254)),
                64 * 1024, 64 * 1024, 0, &sa);
            if (listenPipe == INVALID_HANDLE_VALUE) { listenPipe = nullptr; break; }
            continue;
        }
        // Hand the connected handle to the per-connection thread (it owns it).
        onClientConnected(listenPipe);
        listenPipe = nullptr;
        reapFinishedConnections();
        if (stopping_.load(std::memory_order_acquire)) break;
        listenPipe = CreateNamedPipeW(
            wpath.c_str(), PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            static_cast<DWORD>(std::min<size_t>(maxConnections_, 254)),
            64 * 1024, 64 * 1024, 0, &sa);
        if (listenPipe == INVALID_HANDLE_VALUE) { listenPipe = nullptr; break; }
    }
    if (listenPipe) {
        DisconnectNamedPipe(listenPipe);
        CloseHandle(listenPipe);
    }
    if (sd) LocalFree(sd);
}

void NamedPipeServer::reapFinishedConnections() {
    std::vector<std::unique_ptr<ConnectionSlot>> done;
    {
        std::lock_guard<std::mutex> lk(connMutex_);
        for (auto it = slots_.begin(); it != slots_.end();) {
            if ((*it)->finished.load(std::memory_order_acquire)) {
                done.push_back(std::move(*it));
                it = slots_.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (auto& s : done) {
        if (s->thread.joinable()) s->thread.join();
    }
}

void NamedPipeServer::onClientConnected(void* pipeHandle) {
    if (activeCount_.load() >= maxConnections_) {
        // Reject excess clients immediately.
        DisconnectNamedPipe(static_cast<HANDLE>(pipeHandle));
        CloseHandle(static_cast<HANDLE>(pipeHandle));
        return;
    }
    auto conn = std::make_shared<NamedPipeConnection>(pipeHandle, maxFrameBytes_);
    auto slot = std::make_unique<ConnectionSlot>();
    slot->conn = conn;
    activeCount_.fetch_add(1);
    ConnectionSlot* rawSlot = slot.get();
    {
        std::lock_guard<std::mutex> lk(connMutex_);
        slots_.push_back(std::move(slot));
    }
    try {
        rawSlot->thread = std::thread([this, conn, rawSlot]() {
            if (handler_) handler_(conn);
            conn->close();
            activeCount_.fetch_sub(1);
            rawSlot->finished.store(true, std::memory_order_release);
        });
    } catch (...) {
        conn->close();
        activeCount_.fetch_sub(1);
        rawSlot->finished.store(true, std::memory_order_release);
    }
}

void NamedPipeServer::stop() {
    if (!acceptThread_.joinable() && !listenPipe_) return;
    stopping_.store(true, std::memory_order_release);
    // Wake ConnectNamedPipe by connecting a dummy client if needed.
    {
        std::lock_guard<std::mutex> lk(acceptMutex_);
        if (listenPipe_) {
            std::wstring wpath = utf8ToWide(pipePath_);
            HANDLE dummy = CreateFileW(wpath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (dummy != INVALID_HANDLE_VALUE) CloseHandle(dummy);
        }
    }
    if (acceptThread_.joinable()) acceptThread_.join();
    reapFinishedConnections();
    std::vector<std::unique_ptr<ConnectionSlot>> slots;
    {
        std::lock_guard<std::mutex> lk(connMutex_);
        slots.swap(slots_);
    }
    for (auto& s : slots) {
        if (s->conn) s->conn->close();
    }
    for (auto& s : slots) {
        if (s->thread.joinable()) s->thread.join();
    }
    activeCount_.store(0);
}

size_t NamedPipeServer::activeConnections() const {
    return activeCount_.load();
}

} // namespace daw::ipc
