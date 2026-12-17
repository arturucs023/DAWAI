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
    if (e.changeSet.isObject()) {
        e.changeSet.set("eventSeq", json::Value::integer(e.seq));
        e.changeSet.set("timestampMs", json::Value::integer(e.timestampMs));
    }
    events_.push_back(e);
    while (events_.size() > maxEvents_) events_.pop_front();
    cv_.notify_all();
    return e;
}

std::vector<EventRecord> EventJournal::collectLocked(int64_t afterSeq, size_t limit) const {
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

std::vector<EventRecord> EventJournal::since(int64_t afterSeq, size_t limit) const {
    std::lock_guard<std::mutex> lk(mutex_);
    return collectLocked(afterSeq, limit);
}

bool EventJournal::gapLocked(int64_t afterSeq) const {
    const int64_t last = nextSeq_ - 1;
    if (afterSeq >= last) return false;
    if (events_.empty()) return true;
    return afterSeq + 1 < events_.front().seq;
}

bool EventJournal::hasGapSince(int64_t afterSeq) const {
    std::lock_guard<std::mutex> lk(mutex_);
    return gapLocked(afterSeq);
}

std::vector<EventRecord> EventJournal::waitSince(int64_t afterSeq, size_t limit, int timeoutMs, bool& gap) const {
    gap = false;
    std::unique_lock<std::mutex> lk(mutex_);
    if (gapLocked(afterSeq)) { gap = true; return {}; }
    const int64_t last = nextSeq_ - 1;
    if (last <= afterSeq) {
        if (timeoutMs > 0) {
            cv_.wait_for(lk, std::chrono::milliseconds(timeoutMs),
                         [&]() { return nextSeq_ - 1 > afterSeq || gapLocked(afterSeq); });
        }
        if (gapLocked(afterSeq)) { gap = true; return {}; }
    }
    return collectLocked(afterSeq, limit);
}

int64_t EventJournal::firstAvailableSeq() const {
    std::lock_guard<std::mutex> lk(mutex_);
    if (events_.empty()) return nextSeq_;
    return events_.front().seq;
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
