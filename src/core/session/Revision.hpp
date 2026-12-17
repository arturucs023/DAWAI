#pragma once
// Monotonic session/project revision counter (Fase 2B.1). The logical writer
// is the session control thread; reads from connection/manager threads are
// lock-free atomic loads so SessionInfo never races with mutations.
#include <atomic>
#include <cstdint>

namespace daw::core::session {

class RevisionCounter {
public:
    RevisionCounter() = default;
    int64_t value() const { return value_.load(std::memory_order_acquire); }
    int64_t increment() { return value_.fetch_add(1, std::memory_order_acq_rel) + 1; }
    void reset(int64_t v = 0) { value_.store(v, std::memory_order_release); }

private:
    std::atomic<int64_t> value_{0};
};

} // namespace daw::core::session
