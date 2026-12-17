#pragma once
// C++ client for the shared-core daemon protocol (Fase 2B.1).
#include "core/Project.hpp"
#include "ipc/Transport.hpp"
#include "json/Json.hpp"
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace daw::client {

struct RequestOptions {
    std::optional<int64_t> expectedRevision;
    std::string opId;
    bool simulate = false;
};

struct Reply {
    bool ok = false;
    json::Value result = json::Value::null();
    daw::core::Error error;
    int64_t revision = 0;
    int64_t stateVersion = 0;
    int64_t eventSeq = 0;
    bool idempotentReplay = false;
    int failedIndex = -1;
};

class CoreClient {
public:
    CoreClient();
    ~CoreClient();
    CoreClient(const CoreClient&) = delete;
    CoreClient& operator=(const CoreClient&) = delete;

    bool connect(const std::string& pipeName, const std::string& daemonToken,
                 const std::string& clientName, std::string& error);
    void disconnect();
    bool isConnected() const;

    bool createSession(const std::string& name, bool audio, Reply& reply);
    bool attachSession(const std::string& sessionId, const std::string& sessionToken,
                       const std::string& label, Reply& reply);
    bool issueToken(const std::string& profile, const std::string& label, Reply& reply);
    bool grantPath(const std::string& path, int64_t ttlSeconds, Reply& reply);
    bool revokePath(const std::string& grantId, Reply& reply);
    bool listGrants(Reply& reply);
    bool request(const std::string& command, const json::Value& params,
                 const RequestOptions& opts, Reply& reply);
    bool pollEvents(int64_t sinceSeq, size_t limit, Reply& reply);
    bool closeSession(Reply& reply);
    bool shutdownDaemon(Reply& reply);

    std::string sessionId() const { std::lock_guard<std::mutex> lk(mutex_); return sessionId_; }
    std::string sessionToken() const { std::lock_guard<std::mutex> lk(mutex_); return sessionToken_; }
    std::string clientId() const { std::lock_guard<std::mutex> lk(mutex_); return clientId_; }
    std::string actor() const { std::lock_guard<std::mutex> lk(mutex_); return actor_; }
    std::string profile() const { std::lock_guard<std::mutex> lk(mutex_); return profile_; }
    std::vector<std::string> permissions() const {
        std::lock_guard<std::mutex> lk(mutex_);
        return permissions_;
    }
    int64_t revision() const { std::lock_guard<std::mutex> lk(mutex_); return revision_; }
    int64_t eventSeq() const { std::lock_guard<std::mutex> lk(mutex_); return eventSeq_; }
    std::string lastErrorCode() const { std::lock_guard<std::mutex> lk(mutex_); return lastErrorCode_; }
    std::string lastErrorMessage() const { std::lock_guard<std::mutex> lk(mutex_); return lastErrorMessage_; }

private:
    bool sendControl(const std::string& type, json::Value msg, Reply& reply);
    bool sendAndReceive(json::Value& msg, Reply& reply);
    void applySessionResultLocked(const json::Value& result);

    mutable std::mutex mutex_;
    std::shared_ptr<daw::ipc::IConnection> conn_;
    uint64_t nextId_ = 1;
    std::string sessionId_;
    std::string sessionToken_;
    std::string clientId_;
    std::string actor_;
    std::string profile_;
    std::vector<std::string> permissions_;
    int64_t revision_ = 0;
    int64_t eventSeq_ = 0;
    std::string lastErrorCode_;
    std::string lastErrorMessage_;
};

} // namespace daw::client
