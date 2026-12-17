#pragma once
// Transport abstraction for the shared-core daemon. Windows named pipes are the
// default implementation in Fase 2B.1; future Unix domain sockets can implement
// the same interfaces without touching the protocol/session layers.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace daw::ipc {

class IConnection {
public:
    virtual ~IConnection() = default;
    // Reads one length-prefixed frame. Returns false on disconnect/error.
    virtual bool readFrame(std::string& payload, std::string& error) = 0;
    // Writes one length-prefixed frame; thread-safe per connection.
    virtual bool writeFrame(const std::string& payload, std::string& error) = 0;
    // Waits up to timeoutMs for at least one byte to become readable without
    // issuing a blocking read (needed on synchronous pipe handles so another
    // thread can write push events concurrently). Returns false on timeout or
    // closed connection.
    virtual bool waitReadable(uint32_t timeoutMs) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
};

class ITransportServer {
public:
    using ConnectionHandler = std::function<void(std::shared_ptr<IConnection>)>;
    virtual ~ITransportServer() = default;
    virtual bool start(const std::string& address, ConnectionHandler handler, std::string& error) = 0;
    // Must be called from the owner/manager thread, never from a connection handler.
    virtual void stop() = 0;
    virtual std::string address() const = 0;
    virtual size_t activeConnections() const = 0;
};

} // namespace daw::ipc
