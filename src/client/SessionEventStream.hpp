#pragma once
// Dedicated event subscription stream over a second local named pipe
// (Fase 2B.2). Runs a blocking reader thread; invokes callbacks from that
// thread. Never blocks the GUI or the session control thread.
#include "ipc/NamedPipeTransport_Win32.hpp"
#include "json/Json.hpp"
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace daw::client {

struct EventStreamCallbacks {
    std::function<void(const json::Value& event)> onEvent;
    std::function<void(const json::Value& gapOrClosed)> onGap;
    std::function<void(const std::string& state, const std::string& detail)> onState;
};

class SessionEventStream {
public:
    SessionEventStream() = default;
    ~SessionEventStream();
    SessionEventStream(const SessionEventStream&) = delete;
    SessionEventStream& operator=(const SessionEventStream&) = delete;

    bool start(const std::string& pipeName, const std::string& daemonToken,
               const std::string& sessionId, const std::string& sessionToken,
               const std::string& resumeToken, const std::string& clientName,
               int64_t sinceSeq, const std::vector<std::string>& topics,
               EventStreamCallbacks callbacks, std::string& error,
               std::string* errorCodeOut = nullptr);
    void stop();
    bool running() const { return running_.load(std::memory_order_acquire); }
    std::string subscriptionId() const;
    std::string resumeToken() const;
    int64_t acknowledgedEventSeq() const { return ackEventSeq_; }

private:
    void readerLoop();
    std::shared_ptr<daw::ipc::NamedPipeConnection> conn_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> running_{false};
    EventStreamCallbacks callbacks_;
    mutable std::mutex mutex_;
    std::string subscriptionId_;
    std::string resumeToken_;
    int64_t ackEventSeq_ = 0;
};

} // namespace daw::client
