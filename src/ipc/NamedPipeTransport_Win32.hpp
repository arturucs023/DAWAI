#pragma once
// Windows named-pipe transport with current-user ACL and PIPE_REJECT_REMOTE_CLIENTS.
#include "ipc/Transport.hpp"
#include <atomic>
#include <thread>
#include <vector>
#include <mutex>

namespace daw::ipc {

class NamedPipeConnection : public IConnection {
public:
    explicit NamedPipeConnection(void* handle, uint32_t maxFrameBytes = 0);
    ~NamedPipeConnection() override;

    bool readFrame(std::string& payload, std::string& error) override;
    bool writeFrame(const std::string& payload, std::string& error) override;
    bool waitReadable(uint32_t timeoutMs) override;
    void close() override;
    bool isOpen() const override;

    static std::shared_ptr<NamedPipeConnection> connect(const std::string& pipeName, uint32_t timeoutMs,
                                                        std::string& error);

private:
    bool readExact(void* buf, size_t bytes, std::string& error);
    std::atomic<void*> handle_{nullptr};
    std::atomic<bool> open_{false};
    std::mutex writeMutex_;
    uint32_t maxFrameBytes_ = 0;
};

class NamedPipeServer : public ITransportServer {
public:
    explicit NamedPipeServer(uint32_t maxFrameBytes = 0, size_t maxConnections = 32);
    ~NamedPipeServer() override;

    bool start(const std::string& address, ConnectionHandler handler, std::string& error) override;
    void stop() override;
    std::string address() const override { return address_; }
    size_t activeConnections() const override;

    // Resolves a short name or \\.\pipe\... path to the full pipe path.
    static std::string normalizePipeName(const std::string& input);

private:
    void acceptMain();
    void onClientConnected(void* pipeHandle);
    void reapFinishedConnections();
    struct ConnectionSlot {
        std::shared_ptr<NamedPipeConnection> conn;
        std::thread thread;
        std::atomic<bool> finished{false};
    };

    uint32_t maxFrameBytes_ = 0;
    size_t maxConnections_ = 32;
    std::string address_;
    std::string pipePath_;
    ConnectionHandler handler_;
    std::atomic<bool> stopping_{false};
    std::thread acceptThread_;
    void* listenPipe_ = nullptr; // guarded by acceptMutex_ for wake-up
    std::mutex acceptMutex_;
    mutable std::mutex connMutex_;
    std::vector<std::unique_ptr<ConnectionSlot>> slots_;
    std::atomic<size_t> activeCount_{0};
};

} // namespace daw::ipc
