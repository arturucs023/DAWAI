#pragma once
// Single-producer / single-consumer snapshot handoff with deferred reclamation
// (Fase 2B.1 realtime publication base). The consumer/audio thread never
// deletes snapshots; the producer waits for adoption and receives the previous
// active pointer for cleanup on a non-RT thread.
#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

namespace daw::audio {

template <typename T>
class SnapshotChannel {
public:
    SnapshotChannel() = default;

    // Producer/control thread: offer `next` and wait until the consumer adopts
    // it at a block boundary. On success returns the previous snapshot pointer
    // (possibly nullptr) for cleanup outside the consumer thread. If the offer
    // is withdrawn before the consumer sees it, returns nullptr and ok=false;
    // the caller keeps ownership of `next`.
    T* publish(T* next, int timeoutMs, bool& ok) {
        ok = false;
        if (!next) return nullptr;
        // Single producer: if a previous offer is still pending, refuse rather
        // than overwrite ownership (callers never call publish concurrently).
        T* pending = offer_.load(std::memory_order_acquire);
        if (pending) return nullptr; // previous offer still in flight (misuse)
        const uint64_t target = adopted_.load(std::memory_order_acquire) + 1;
        offer_.store(next, std::memory_order_release);
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(timeoutMs > 0 ? timeoutMs : 1);
        while (adopted_.load(std::memory_order_acquire) < target) {
            if (std::chrono::steady_clock::now() >= deadline) {
                T* expected = next;
                if (offer_.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel,
                                                   std::memory_order_acquire)) {
                    ok = false;
                    return nullptr; // withdrawn before consumer saw it
                }
                // Consumer exchanged the offer: ownership transferred; wait for
                // its ack without returning (caller must not delete live memory).
                while (adopted_.load(std::memory_order_acquire) < target) {
                    std::this_thread::yield();
                }
            } else {
                std::this_thread::yield();
            }
        }
        ok = true;
        return returned_.exchange(nullptr, std::memory_order_acq_rel);
    }

    // Consumer/audio thread: adopt a pending snapshot at a block boundary.
    // Returns the new active pointer, or nullptr if nothing changed. Never
    // blocks and never deletes the previous snapshot.
    T* poll(T*& active) {
        T* incoming = offer_.exchange(nullptr, std::memory_order_acq_rel);
        if (!incoming) return nullptr;
        if (active) returned_.store(active, std::memory_order_release);
        active = incoming;
        adopted_.fetch_add(1, std::memory_order_release);
        return incoming;
    }

    // Consumer exit: hand the active pointer back for cleanup outside RT.
    // Must only be called after the consumer loop has stopped.
    void consumerExit(T* active) {
        if (active) exitReturn_.store(active, std::memory_order_release);
    }

    // Producer/cleanup side only (after consumer exit/join):
    T* takeReturned() { return returned_.exchange(nullptr, std::memory_order_acq_rel); }
    T* takeOffer() { return offer_.exchange(nullptr, std::memory_order_acq_rel); }
    T* takeExitReturn() { return exitReturn_.exchange(nullptr, std::memory_order_acq_rel); }
    uint64_t adoptedCount() const { return adopted_.load(std::memory_order_acquire); }

private:
    std::atomic<T*> offer_{nullptr};
    std::atomic<T*> returned_{nullptr};
    std::atomic<T*> exitReturn_{nullptr};
    std::atomic<uint64_t> adopted_{0};
};

} // namespace daw::audio
