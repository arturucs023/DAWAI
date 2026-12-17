#pragma once
// Idempotency cache for daemon requests (Fase 2B.1, in-memory per session).
// Keyed by (session, authenticated client, opId); a content fingerprint detects
// opId reuse with different payloads. Results are not persisted across daemon
// restarts (no exactly-once guarantee across a crash).
#include <chrono>
#include <mutex>
#include <string>
#include <unordered_map>

namespace daw::core::session {

struct CachedReply {
    bool ok = false;
    std::string resultJson;
    std::string errorCode;
    std::string errorMessage;
    std::string errorField;
    bool errorRetryable = false;
    int64_t revision = 0;
    int64_t stateVersion = 0;
    int64_t eventSeq = 0;
};

class IdempotencyCache {
public:
    explicit IdempotencyCache(size_t maxEntries = 1024, int64_t ttlSeconds = 300);

    enum class Lookup { Miss, Hit, Conflict };
    Lookup lookup(const std::string& sessionId, const std::string& clientId,
                  const std::string& opId, const std::string& fingerprint,
                  CachedReply& out);
    void store(const std::string& sessionId, const std::string& clientId,
               const std::string& opId, const std::string& fingerprint,
               const CachedReply& reply);
    void clear();

    size_t size() const;
    int64_t ttlSeconds() const { return ttlSeconds_; }
    size_t maxEntries() const { return maxEntries_; }

private:
    // Fase 2B.1: cache LRU acotada con TTL; nunca persiste entre reinicios.
    struct Entry {
        std::string fingerprint;
        CachedReply reply;
        std::chrono::steady_clock::time_point expires;
        uint64_t lastUse = 0;
    };
    static std::string makeKey(const std::string& sessionId, const std::string& clientId, const std::string& opId);
    void pruneLocked(std::chrono::steady_clock::time_point now) const;
    mutable std::mutex mutex_;
    mutable std::unordered_map<std::string, Entry> entries_;
    uint64_t useCounter_ = 0;
    size_t maxEntries_ = 1024;
    int64_t ttlSeconds_ = 300;
};

} // namespace daw::core::session
