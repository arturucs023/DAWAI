#include "core/session/EventJournal.hpp"
#include <algorithm>
#include <chrono>

namespace daw::core::session {

EventRecord EventJournal::append(const EventRecord& input) {
    std::lock_guard<std::mutex> lk(mutex_);
    EventRecord e = input;
    e.seq = nextSeq_++;
    e.timestampMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::system_clock::now().time_since_epoch()).count();
    events_.push_back(e);
    while (events_.size() > maxEvents_) events_.pop_front();
    return e;
}

std::vector<EventRecord> EventJournal::since(int64_t afterSeq, size_t limit) const {
    std::lock_guard<std::mutex> lk(mutex_);
    std::vector<EventRecord> out;
    if (limit == 0) limit = 100;
    if (limit > 1000) limit = 1000;
    for (const auto& e : events_) {
        if (e.seq <= afterSeq) continue;
        out.push_back(e);
        if (out.size() >= limit) break;
    }
    return out;
}

int64_t EventJournal::lastSeq() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return nextSeq_ - 1;
}

size_t EventJournal::size() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return events_.size();
}

} // namespace daw::core::session
