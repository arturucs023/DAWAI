#pragma once
// Bounded in-memory event journal with subscription wait/gap detection (2B.2).
#include "core/session/SessionTypes.hpp"
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

namespace daw::core::session {

class EventJournal {
public:
    explicit EventJournal(size_t maxEvents = 4096) : maxEvents_(maxEvents ? maxEvents : 1) {}

    EventRecord append(const EventRecord& input); // assigns seq/timestamp, stamps changeSet.eventSeq
    std::vector<EventRecord> since(int64_t afterSeq, size_t limit) const;
    // Waits up to timeoutMs for events after afterSeq. If the ring no longer
    // contains all events after afterSeq, sets gap=true and returns empty.
    std::vector<EventRecord> waitSince(int64_t afterSeq, size_t limit, int timeoutMs, bool& gap) const;
    bool hasGapSince(int64_t afterSeq) const;
    int64_t firstAvailableSeq() const;
    int64_t lastSeq() const;
    size_t size() const;
    size_t capacity() const { return maxEvents_; }

private:
    std::vector<EventRecord> collectLocked(int64_t afterSeq, size_t limit) const;
    bool gapLocked(int64_t afterSeq) const;
    mutable std::mutex mutex_;
    mutable std::condition_variable cv_;
    std::deque<EventRecord> events_;
    int64_t nextSeq_ = 1;
    size_t maxEvents_ = 4096;
};

} // namespace daw::core::session
