#pragma once
// Bounded in-memory event journal (Fase 2B.1 initial event infrastructure).
// Full domain ChangeSets/push subscriptions arrive in Fase 2B.2.
#include "core/session/SessionTypes.hpp"
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

namespace daw::core::session {

class EventJournal {
public:
    explicit EventJournal(size_t maxEvents = 4096) : maxEvents_(maxEvents ? maxEvents : 1) {}

    EventRecord append(const EventRecord& input); // assigns seq and timestamp
    std::vector<EventRecord> since(int64_t afterSeq, size_t limit) const;
    int64_t lastSeq() const;
    size_t size() const;
    size_t capacity() const { return maxEvents_; }

private:
    mutable std::mutex mutex_;
    std::deque<EventRecord> events_;
    int64_t nextSeq_ = 1;
    size_t maxEvents_ = 4096;
};

} // namespace daw::core::session
