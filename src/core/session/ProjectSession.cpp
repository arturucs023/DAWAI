#include "core/session/ProjectSession.hpp"
#include "audio/Wasapi.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>

namespace daw::core::session {

namespace {
int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch()).count();
}
std::string fingerprintOf(const RequestInput& in) {
    std::string params = json::stringify(in.params);
    std::string fp = in.command;
    fp.push_back('\x1e');
    fp += in.simulate ? "1" : "0";
    fp.push_back('\x1e');
    if (in.expectedRevision.has_value()) fp += std::to_string(*in.expectedRevision);
    else fp += "-";
    fp.push_back('\x1e');
    fp += params;
    return fp;
}
} // namespace

ProjectSession::ProjectSession(std::string id, ProjectSessionConfig config)
    : id_(std::move(id)), config_(std::move(config)) {
    for (const auto& d : config_.initialAllowedDirs) {
        std::string canon, gid, err;
        grants_.add(d, 0, canon, gid, err);
    }
    lastActivityMs_.store(nowMs(), std::memory_order_release);
}

ProjectSession::~ProjectSession() { stop(); }

bool ProjectSession::start(std::string& error) {
    if (started_.exchange(true)) { error = "sesion ya iniciada"; return false; }
    closing_.store(false, std::memory_order_release);
    stopRequested_.store(false, std::memory_order_release);
    try {
        thread_ = std::thread([this]() { runLoop(); });
    } catch (const std::exception& ex) {
        started_.store(false);
        error = std::string("no se pudo iniciar hilo de control: ") + ex.what();
        return false;
    }
    return true;
}

void ProjectSession::finishState(const std::shared_ptr<SubmitState>& state, const RequestResult& result) {
    {
        std::lock_guard<std::mutex> lk(state->mutex);
        state->result = result;
        state->ready = true;
    }
    state->cv.notify_all();
}

uint64_t ProjectSession::queueDepth() const { return queueDepth_.load(std::memory_order_acquire); }

RequestResult ProjectSession::submit(RequestInput input) {
    auto state = std::make_shared<SubmitState>();
    if (closing_.load(std::memory_order_acquire) || stopRequested_.load(std::memory_order_acquire)) {
        RequestResult r;
        r.error = validationError("SESSION_CLOSED", "la sesion esta cerrada");
        return r;
    }
    {
        std::lock_guard<std::mutex> lk(queueMutex_);
        if (closing_.load(std::memory_order_acquire) || stopRequested_.load(std::memory_order_acquire)) {
            RequestResult r;
            r.error = validationError("SESSION_CLOSED", "la sesion esta cerrada");
            return r;
        }
        if (queue_.size() >= config_.maxQueue) {
            RequestResult r;
            r.error = validationError("QUEUE_FULL", "la cola de la sesion esta llena");
            r.revision = revision_.value();
            r.stateVersion = stateVersion_.load(std::memory_order_acquire);
            r.eventSeq = journal_.lastSeq();
            return r;
        }
        QueueTask t;
        t.state = state;
        t.input = std::move(input);
        t.isRequest = true;
        queue_.push_back(std::move(t));
        queueDepth_.store(queue_.size(), std::memory_order_release);
    }
    queueCv_.notify_one();
    std::unique_lock<std::mutex> lk(state->mutex);
    state->cv.wait(lk, [&]() { return state->ready; });
    return state->result;
}

void ProjectSession::stop() {
    std::lock_guard<std::mutex> stopLock(stopMutex_);
    const bool wasStarted = started_.load(std::memory_order_acquire);
    closing_.store(true, std::memory_order_release);
    stopRequested_.store(true, std::memory_order_release);
    queueCv_.notify_all();
    if (wasStarted && thread_.joinable()) {
        if (std::this_thread::get_id() != thread_.get_id()) thread_.join();
    }
    started_.store(false, std::memory_order_release);
    queueDepth_.store(0, std::memory_order_release);
}

bool ProjectSession::grantPath(const std::string& rawPath, int64_t ttlSeconds, std::string& canonicalOut,
                               std::string& grantId, std::string& error) {
    const bool ok = grants_.add(rawPath, ttlSeconds, canonicalOut, grantId, error);
    if (ok) lastActivityMs_.store(nowMs(), std::memory_order_release);
    return ok;
}

bool ProjectSession::revokePath(const std::string& grantId, std::string& error) {
    return grants_.revoke(grantId, error);
}

std::vector<PathGrantInfo> ProjectSession::listGrants() const { return grants_.list(); }

std::vector<EventRecord> ProjectSession::pollEvents(int64_t afterSeq, size_t limit) const {
    return journal_.since(afterSeq, limit);
}

bool ProjectSession::hasActiveJobs() const {
    std::lock_guard<std::mutex> lk(lifecycleMutex_);
    if (!dispatcher_) return false;
    return dispatcher_->hasActiveJobs();
}

SessionInfo ProjectSession::info() const {
    SessionInfo s;
    s.id = id_;
    s.name = config_.name;
    s.revision = revision_.value();
    s.stateVersion = stateVersion_.load(std::memory_order_acquire);
    s.eventSeq = journal_.lastSeq();
    s.clientCount = clientCount_.load(std::memory_order_acquire);
    s.closing = closing_.load(std::memory_order_acquire);
    s.dirty = dirty_.load(std::memory_order_acquire);
    s.audioReady = audioReady_.load(std::memory_order_acquire);
    s.playing = audioPlaying_.load(std::memory_order_acquire);
    return s;
}

void ProjectSession::installAudioHooks() {
    if (!dispatcher_) return;
    auto& hooks = dispatcher_->transport;
    hooks.publish = [this](const Project& project) -> std::optional<std::string> {
        if (!engine_ || !engine_->ready()) return std::nullopt;
        std::string baseDir = ".";
        if (!project.filePath.empty()) {
            std::filesystem::path pp(project.filePath);
            if (pp.has_parent_path()) baseDir = pp.parent_path().string();
        }
        std::string err;
        if (!engine_->publish(project, baseDir, err)) return err;
        return std::nullopt;
    };
    hooks.play = [this]() -> std::optional<std::string> {
        if (!engine_) return std::string("motor de audio no disponible en esta sesion");
        std::string err;
        if (!engine_->play(err)) return err;
        audioPlaying_.store(true, std::memory_order_release);
        return std::nullopt;
    };
    hooks.stop = [this]() {
        if (engine_) engine_->stopPlayback();
        audioPlaying_.store(false, std::memory_order_release);
    };
    hooks.isPlaying = [this]() -> bool {
        return engine_ && engine_->ready() && engine_->isPlaying();
    };
    hooks.positionTicks = [this]() -> int64_t {
        if (!engine_ || !dispatcher_) return 0;
        const int sr = engine_->sampleRate();
        if (sr <= 0) return 0;
        return daw::audio::samplesToTicks(dispatcher_->project(), engine_->positionSamples(), sr);
    };
    hooks.seekTicks = [this](int64_t tick) {
        if (!engine_ || !dispatcher_) return;
        const int sr = engine_->sampleRate();
        if (sr > 0) engine_->seekSamples(daw::audio::ticksToSamples(dispatcher_->project(), tick, sr));
    };
    hooks.deviceName = [this]() -> std::string {
        return engine_ && engine_->ready() ? engine_->deviceName() : std::string("sin dispositivo");
    };
    hooks.sampleRate = [this]() -> int { return engine_ ? engine_->sampleRate() : 0; };
    hooks.outputDevices = []() { return daw::audio::enumerateOutputDevices(); };
    hooks.setMonitorRing = [this](std::shared_ptr<daw::audio::SampleRing> ring) {
        if (engine_) engine_->setMonitorRing(std::move(ring));
    };
    hooks.openEditor = [](int64_t, int64_t, uint64_t) -> std::optional<std::string> {
        return std::string("editor nativo de plugin no disponible en daemon headless (Fase 2B.1; ver 2B.6/2B.10)");
    };
    hooks.closeEditor = [](int64_t, int64_t) -> bool { return false; };
    hooks.capturePluginState = [this](int64_t tid, int64_t eid, std::string& out, std::string& err) -> bool {
        if (!engine_ || !engine_->ready()) { err = "motor de audio no disponible"; return false; }
        return engine_->capturePluginStateFor(tid, eid, out, err);
    };
    hooks.previewPlay = [](const std::string&) -> std::optional<std::string> {
        return std::string("preview de audio no disponible en daemon headless (Fase 2B.1)");
    };
    hooks.previewStop = []() {};
    hooks.previewIsPlaying = []() -> bool { return false; };
}

void ProjectSession::stopAudio() {
    if (engine_) {
        engine_->stop();
        engine_.reset();
    }
    audioReady_.store(false, std::memory_order_release);
    audioPlaying_.store(false, std::memory_order_release);
}

void ProjectSession::runLoop() {
    {
        std::lock_guard<std::mutex> lk(lifecycleMutex_);
        dispatcher_ = std::make_unique<Dispatcher>();
        dispatcher_->setPersistentProjectLock(true);
    }
    if (config_.audio) {
        engine_ = std::make_unique<daw::audio::WasapiEngine>();
        installAudioHooks();
        std::string err;
        if (engine_->start(-1, err)) {
            audioReady_.store(true, std::memory_order_release);
            std::string pubErr;
            engine_->publish(dispatcher_->project(), ".", pubErr);
        } else {
            engine_.reset();
            audioReady_.store(false, std::memory_order_release);
        }
    } else {
        installAudioHooks();
    }

    while (true) {
        QueueTask task;
        bool hasTask = false;
        {
            std::unique_lock<std::mutex> lk(queueMutex_);
            queueCv_.wait(lk, [&]() { return !queue_.empty() || stopRequested_.load(std::memory_order_acquire); });
            if (!queue_.empty()) {
                task = std::move(queue_.front());
                queue_.pop_front();
                hasTask = true;
                queueDepth_.store(queue_.size(), std::memory_order_release);
            } else if (stopRequested_.load(std::memory_order_acquire)) {
                break;
            }
        }
        if (!hasTask) continue;
        executeTask(task);
        // If stop was requested, drain pending requests before exiting.
        if (stopRequested_.load(std::memory_order_acquire)) {
            // Continue loop to drain queued tasks; when empty the loop exits above.
        }
    }
    // Fail any requests that raced with shutdown.
    while (true) {
        QueueTask task;
        {
            std::lock_guard<std::mutex> lk(queueMutex_);
            if (queue_.empty()) break;
            task = std::move(queue_.front());
            queue_.pop_front();
        }
        RequestResult r;
        r.error = validationError("SESSION_CLOSED", "la sesion se esta cerrando");
        r.revision = revision_.value();
        r.stateVersion = stateVersion_.load(std::memory_order_acquire);
        r.eventSeq = journal_.lastSeq();
        if (task.state) finishState(task.state, r);
    }
    queueDepth_.store(0, std::memory_order_release);
    stopAudio();
    {
        std::lock_guard<std::mutex> lk(lifecycleMutex_);
        // Dispatcher destructor joins jobs cleanly on this control thread.
        dispatcher_.reset();
    }
    started_.store(false, std::memory_order_release);
}

void ProjectSession::executeTask(const QueueTask& task) {
    if (!task.isRequest) {
        RequestResult r;
        r.error = validationError("INVALID_OPERATION", "tarea no soportada");
        finishState(task.state, r);
        return;
    }
    RequestResult r = handleRequest(task.input);
    finishState(task.state, r);
}

RequestResult ProjectSession::handleRequest(const RequestInput& input) {
    RequestResult out;
    out.revision = revision_.value();
    out.stateVersion = stateVersion_.load(std::memory_order_acquire);
    out.eventSeq = journal_.lastSeq();
    lastActivityMs_.store(nowMs(), std::memory_order_release);

    auto appendEvent = [&](const std::string& type, const std::string& command, bool ok,
                           const std::string& errorCode, bool replay) {
        EventRecord e;
        e.type = type;
        e.command = command;
        e.actor = input.identity.actor;
        e.clientId = input.identity.clientId;
        e.ok = ok;
        e.errorCode = errorCode;
        e.idempotentReplay = replay;
        e.revision = revision_.value();
        e.stateVersion = stateVersion_.load(std::memory_order_acquire);
        EventRecord stored = journal_.append(e);
        out.eventSeq = stored.seq;
    };

    if (!dispatcher_) {
        out.error = validationError("SESSION_CLOSED", "la sesion no esta inicializada");
        appendEvent("command", input.command, false, out.error.code, false);
        return out;
    }

    const std::string fp = fingerprintOf(input);
    if (!input.opId.empty()) {
        CachedReply cached;
        auto lk = idempotency_.lookup(id_, input.identity.clientId, input.opId, fp, cached);
        if (lk == IdempotencyCache::Lookup::Conflict) {
            out.error = validationError("IDEMPOTENCY_CONFLICT", "opId reutilizado con contenido distinto", "opId");
            appendEvent("command", input.command, false, out.error.code, false);
            return out;
        }
        if (lk == IdempotencyCache::Lookup::Hit) {
            out.ok = cached.ok;
            if (cached.ok && !cached.resultJson.empty()) {
                auto parsed = json::parse(cached.resultJson);
                out.result = parsed.value ? *parsed.value : json::Value::null();
            }
            if (!cached.ok) {
                out.error.code = cached.errorCode;
                out.error.message = cached.errorMessage;
                out.error.field = cached.errorField;
                out.error.retryable = cached.errorRetryable;
            }
            // Replay does not mutate state; report current revisions so a
            // client's optimistic-concurrency baseline never moves backwards.
            out.revision = revision_.value();
            out.stateVersion = stateVersion_.load(std::memory_order_acquire);
            out.idempotentReplay = true;
            appendEvent("command", input.command, out.ok, out.error.code, true);
            return out;
        }
    }

    if (input.expectedRevision.has_value() && *input.expectedRevision != revision_.value()) {
        out.error = validationError("STALE_REVISION",
                                    "revision obsoleta: esperada " + std::to_string(*input.expectedRevision) +
                                        ", actual " + std::to_string(revision_.value()),
                                    "expectedRevision");
        out.revision = revision_.value();
        out.stateVersion = revision_.value();
        appendEvent("command", input.command, false, out.error.code, false);
        return out;
    }

    // Sync explicit revocable grants to the Dispatcher before execution.
    dispatcher_->setAllowedDirs(grants_.allowedDirs());

    CallContext ctx;
    ctx.permissions = input.identity.permissions;
    // Sensitive confirmations cannot be self-asserted by clients in 2B.1;
    // server-side approvals arrive in 2B.9.
    ctx.confirm = false;
    ctx.simulate = input.simulate;
    ctx.actor = input.identity.actor;

    const int64_t beforeVersion = dispatcher_->stateVersion();
    if (input.simulate) {
        ExecResult res = dispatcher_->execute(input.command, input.params, ctx);
        out.ok = res.ok;
        out.revision = revision_.value();
        out.stateVersion = dispatcher_->stateVersion();
        stateVersion_.store(out.stateVersion, std::memory_order_release);
        if (res.ok) out.result = res.result;
        else { out.error = res.error; out.failedIndex = res.failedIndex; }
        appendEvent("command", input.command, out.ok, out.error.code, false);
        return out;
    }

    ExecResult res = dispatcher_->execute(input.command, input.params, ctx);
    const int64_t afterVersion = dispatcher_->stateVersion();
    if (res.ok && afterVersion > beforeVersion) {
        revision_.increment();
        dirty_.store(true, std::memory_order_release);
        if (input.command == "project.load" || input.command == "project.load_backup" ||
            input.command == "project.create") {
            dirty_.store(false, std::memory_order_release);
        }
    } else if (res.ok && (input.command == "project.save")) {
        dirty_.store(false, std::memory_order_release);
    }
    out.ok = res.ok;
    out.revision = revision_.value();
    out.stateVersion = afterVersion;
    stateVersion_.store(afterVersion, std::memory_order_release);
    if (res.ok) out.result = std::move(res.result);
    else { out.error = res.error; out.failedIndex = res.failedIndex; }
    appendEvent("command", input.command, out.ok, out.error.code, false);

    if (out.ok && !input.opId.empty()) {
        CachedReply cached;
        cached.ok = true;
        cached.resultJson = json::stringify(out.result);
        cached.revision = out.revision;
        cached.stateVersion = out.stateVersion;
        cached.eventSeq = out.eventSeq;
        idempotency_.store(id_, input.identity.clientId, input.opId, fp, cached);
    }
    return out;
}

} // namespace daw::core::session
