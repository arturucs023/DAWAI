#pragma once
// One project session owned by a single control thread (Fase 2B.1/2B.2).
// Owns the Dispatcher/Project, applies session policy (permissions, path
// grants, revisions, idempotency, ChangeSets, snapshots, telemetry/events).
#include "core/Commands.hpp"
#include "core/session/ChangeSet.hpp"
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

struct SnapshotResult {
    bool ok = false;
    Error error;
    int64_t revision = 0;
    int64_t stateVersion = 0;
    int64_t eventSeq = 0;
    json::Value result = json::Value::null();
};

class ProjectSession {
public:
    ProjectSession(std::string id, ProjectSessionConfig config);
    ~ProjectSession();
    ProjectSession(const ProjectSession&) = delete;
    ProjectSession& operator=(const ProjectSession&) = delete;

    bool start(std::string& error);
    void stop();

    const std::string& id() const { return id_; }
    const std::string& name() const { return config_.name; }
    bool isClosing() const { return closing_.load(std::memory_order_acquire); }
    bool isStarted() const { return started_.load(std::memory_order_acquire); }

    // Thread-safe: enqueues a request for the control thread and waits.
    RequestResult submit(RequestInput input);
    // Thread-safe: coherent project snapshot built on the control thread.
    SnapshotResult submitSnapshot(int64_t trackOffset, int64_t trackLimit,
                                  size_t maxBytes = 6u * 1024u * 1024u);

    bool grantPath(const std::string& rawPath, int64_t ttlSeconds, std::string& canonicalOut,
                   std::string& grantId, std::string& error);
    bool revokePath(const std::string& grantId, std::string& error);
    std::vector<PathGrantInfo> listGrants() const;

    std::vector<EventRecord> pollEvents(int64_t afterSeq, size_t limit) const;
    std::vector<EventRecord> waitEvents(int64_t afterSeq, size_t limit, int timeoutMs, bool& gap) const;
    bool hasEventGapSince(int64_t afterSeq) const;
    int64_t firstAvailableEventSeq() const;
    void appendSessionEvent(const std::string& type, const std::string& topic,
                            const std::string& actor, const std::string& clientId,
                            const std::string& opId = std::string(),
                            const json::Value& details = json::Value::null());

    json::Value telemetryJson() const;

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
    struct SnapshotState {
        std::mutex mutex;
        std::condition_variable cv;
        bool ready = false;
        SnapshotResult result;
    };
    struct QueueTask {
        enum class Kind { Request, Snapshot };
        Kind kind = Kind::Request;
        std::shared_ptr<SubmitState> state;
        std::shared_ptr<SnapshotState> snapshotState;
        RequestInput input;
        int64_t snapshotOffset = 0;
        int64_t snapshotLimit = 0;
        size_t snapshotMaxBytes = 6u * 1024u * 1024u;
    };

    void runLoop();
    void executeTask(const QueueTask& task);
    RequestResult handleRequest(const RequestInput& input);
    SnapshotResult handleSnapshot(const QueueTask& task);
    void finishState(const std::shared_ptr<SubmitState>& state, const RequestResult& result);
    void finishSnapshotState(const std::shared_ptr<SnapshotState>& state, const SnapshotResult& result);
    void installAudioHooks();
    void stopAudio();
    void updateCachedProjectInfo();
    EventRecord appendEventRecord(EventRecord e, int64_t previousRevision);
    static std::vector<std::string> commandTopics(const std::string& command, bool ok);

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
    std::atomic<double> cachedTempoBpm_{120.0};
    std::atomic<int> cachedSampleRate_{48000};

    mutable std::mutex queueMutex_;
    std::condition_variable queueCv_;
    std::deque<QueueTask> queue_;
    std::thread thread_;

    // Control-thread owned:
    std::unique_ptr<Dispatcher> dispatcher_;
    mutable std::mutex engineMutex_;
    std::unique_ptr<daw::audio::WasapiEngine> engine_;
    RevisionCounter revision_;
    IdempotencyCache idempotency_;
    EventJournal journal_;
    PathGrants grants_;

    mutable std::mutex lifecycleMutex_;
    std::mutex stopMutex_;
};

} // namespace daw::core::session
