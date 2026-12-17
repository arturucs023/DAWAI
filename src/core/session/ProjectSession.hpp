#pragma once
// One project session owned by a single control thread (Fase 2B.1).
// Owns the Dispatcher/Project, applies sessions policy (permissions, path
// grants, revisions, idempotency) and handles initial event journaling.
#include "core/Commands.hpp"
#include "core/session/EventJournal.hpp"
#include "core/session/IdempotencyCache.hpp"
#include "core/session/PathGrants.hpp"
#include "core/session/Revision.hpp"
#include "core/session/SessionTypes.hpp"
#include "json/Json.hpp"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace daw::audio { class WasapiEngine; }

namespace daw::core::session {

struct ProjectSessionConfig {
    std::string name = "Untitled Session";
    bool audio = false;
    std::vector<std::string> initialAllowedDirs;
    size_t maxQueue = 256;
};

struct RequestInput {
    ClientIdentity identity;
    std::string command;
    json::Value params = json::Value::object();
    std::optional<int64_t> expectedRevision;
    std::string opId;
    bool simulate = false;
};

struct RequestResult {
    bool ok = false;
    json::Value result = json::Value::null();
    Error error;
    int64_t revision = 0;
    int64_t stateVersion = 0;
    int64_t eventSeq = 0;
    bool idempotentReplay = false;
    int failedIndex = -1;
};

class ProjectSession {
public:
    ProjectSession(std::string id, ProjectSessionConfig config);
    ~ProjectSession();
    ProjectSession(const ProjectSession&) = delete;
    ProjectSession& operator=(const ProjectSession&) = delete;

    bool start(std::string& error);
    // Graceful close: stops accepting new requests, drains queued requests,
    // stops the audio engine and joins the control thread. Must not be called
    // from the control thread.
    void stop();

    const std::string& id() const { return id_; }
    const std::string& name() const { return config_.name; }
    bool isClosing() const { return closing_.load(std::memory_order_acquire); }
    bool isStarted() const { return started_.load(std::memory_order_acquire); }

    // Thread-safe: enqueues a request for the control thread and waits for it.
    RequestResult submit(RequestInput input);

    // Thread-safe configuration methods (delegated to PathGrants).
    bool grantPath(const std::string& rawPath, int64_t ttlSeconds, std::string& canonicalOut,
                   std::string& grantId, std::string& error);
    bool revokePath(const std::string& grantId, std::string& error);
    std::vector<PathGrantInfo> listGrants() const;

    std::vector<EventRecord> pollEvents(int64_t afterSeq, size_t limit) const;
    int64_t revision() const { return revision_.value(); }
    int64_t eventSeq() const { return journal_.lastSeq(); }
    bool isDirty() const { return dirty_.load(std::memory_order_acquire); }
    bool isAudioPlaying() const { return audioPlaying_.load(std::memory_order_acquire); }
    bool isAudioReady() const { return audioReady_.load(std::memory_order_acquire); }
    bool hasActiveJobs() const;
    void addClient() { clientCount_.fetch_add(1, std::memory_order_acq_rel); }
    void removeClient() { clientCount_.fetch_sub(1, std::memory_order_acq_rel); }
    int clientCount() const { return clientCount_.load(std::memory_order_acquire); }
    int64_t lastActivityMs() const { return lastActivityMs_.load(std::memory_order_acquire); }
    uint64_t queueDepth() const;
    SessionInfo info() const;

private:
    struct SubmitState {
        std::mutex mutex;
        std::condition_variable cv;
        bool ready = false;
        RequestResult result;
    };
    struct QueueTask {
        std::shared_ptr<SubmitState> state;
        RequestInput input;
        bool isRequest = true;
    };

    void runLoop();
    void executeTask(const QueueTask& task);
    RequestResult handleRequest(const RequestInput& input);
    void finishState(const std::shared_ptr<SubmitState>& state, const RequestResult& result);
    void installAudioHooks();
    void stopAudio();

    std::string id_;
    ProjectSessionConfig config_;
    std::atomic<bool> closing_{false};
    std::atomic<bool> started_{false};
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> dirty_{false};
    std::atomic<bool> audioReady_{false};
    std::atomic<bool> audioPlaying_{false};
    std::atomic<int> clientCount_{0};
    std::atomic<int64_t> stateVersion_{0};
    std::atomic<int64_t> lastActivityMs_{0};
    std::atomic<size_t> queueDepth_{0};

    mutable std::mutex queueMutex_;
    std::condition_variable queueCv_;
    std::deque<QueueTask> queue_;
    std::thread thread_;

    // Control-thread owned:
    std::unique_ptr<Dispatcher> dispatcher_;
    std::unique_ptr<daw::audio::WasapiEngine> engine_;
    RevisionCounter revision_;
    IdempotencyCache idempotency_;
    EventJournal journal_;
    PathGrants grants_; // internally synchronized

    // Protects dispatcher pointer lifecycle for hasActiveJobs() from manager thread.
    mutable std::mutex lifecycleMutex_;
    std::mutex stopMutex_;
};

} // namespace daw::core::session
