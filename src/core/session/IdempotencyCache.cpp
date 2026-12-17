#include "core/session/IdempotencyCache.hpp"
#include <algorithm>
#include <vector>

namespace daw::core::session {

IdempotencyCache::IdempotencyCache(size_t maxEntries, int64_t ttlSeconds)
    : maxEntries_(maxEntries ? maxEntries : 1), ttlSeconds_(ttlSeconds > 0 ? ttlSeconds : 1) {}

std::string IdempotencyCache::makeKey(const std::string& sessionId, const std::string& clientId,
                                      const std::string& opId) {
    // Length-prefixed components prevent delimiter confusion.
    return std::to_string(sessionId.size()) + ":" + sessionId + "|" +
           std::to_string(clientId.size()) + ":" + clientId + "|" +
           std::to_string(opId.size()) + ":" + opId;
}

void IdempotencyCache::pruneLocked(std::chrono::steady_clock::time_point now) const {
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->second.expires <= now) it = entries_.erase(it);
        else ++it;
    }
}

IdempotencyCache::Lookup IdempotencyCache::lookup(const std::string& sessionId, const std::string& clientId,
                                                  const std::string& opId, const std::string& fingerprint,
                                                  CachedReply& out) {
    if (opId.empty()) return Lookup::Miss;
    std::lock_guard<std::mutex> lk(mutex_);
    const auto now = std::chrono::steady_clock::now();
    pruneLocked(now);
    const std::string key = makeKey(sessionId, clientId, opId);
    auto it = entries_.find(key);
    if (it == entries_.end()) return Lookup::Miss;
    if (it->second.fingerprint != fingerprint) return Lookup::Conflict;
    it->second.lastUse = ++useCounter_;
    out = it->second.reply;
    return Lookup::Hit;
}

void IdempotencyCache::store(const std::string& sessionId, const std::string& clientId,
                             const std::string& opId, const std::string& fingerprint,
                             const CachedReply& reply) {
    if (opId.empty()) return;
    std::lock_guard<std::mutex> lk(mutex_);
    const auto now = std::chrono::steady_clock::now();
    pruneLocked(now);
    const std::string key = makeKey(sessionId, clientId, opId);
    Entry e;
    e.fingerprint = fingerprint;
    e.reply = reply;
    e.expires = now + std::chrono::seconds(ttlSeconds_);
    e.lastUse = ++useCounter_;
    entries_[key] = std::move(e);
    if (entries_.size() > maxEntries_) {
        auto victim = entries_.begin();
        for (auto it = entries_.begin(); it != entries_.end(); ++it)
            if (it->second.lastUse < victim->second.lastUse) victim = it;
        if (victim != entries_.end()) entries_.erase(victim);
    }
}

void IdempotencyCache::clear() {
    std::lock_guard<std::mutex> lk(mutex_);
    entries_.clear();
}

size_t IdempotencyCache::size() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return entries_.size();
}

} // namespace daw::core::session
