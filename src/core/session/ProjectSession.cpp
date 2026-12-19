#include "core/session/ProjectSession.hpp"
#include "audio/Wasapi.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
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
bool isResetCommand(const std::string& command) {
    return command == "project.load" || command == "project.load_backup" || command == "project.create";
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

void ProjectSession::finishSnapshotState(const std::shared_ptr<SnapshotState>& state, const SnapshotResult& result) {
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
        r.revision = revision_.value();
        r.stateVersion = stateVersion_.load(std::memory_order_acquire);
        return r;
    }
    {
        std::lock_guard<std::mutex> lk(queueMutex_);
        if (closing_.load(std::memory_order_acquire) || stopRequested_.load(std::memory_order_acquire)) {
            RequestResult r;
            r.error = validationError("SESSION_CLOSED", "la sesion esta cerrada");
            r.revision = revision_.value();
            r.stateVersion = stateVersion_.load(std::memory_order_acquire);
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
        t.kind = QueueTask::Kind::Request;
        t.state = state;
        t.input = std::move(input);
        queue_.push_back(std::move(t));
        queueDepth_.store(queue_.size(), std::memory_order_release);
    }
    queueCv_.notify_one();
    std::unique_lock<std::mutex> lk(state->mutex);
    state->cv.wait(lk, [&]() { return state->ready; });
    return state->result;
}

SnapshotResult ProjectSession::submitSnapshot(int64_t trackOffset, int64_t trackLimit, size_t maxBytes) {
    auto state = std::make_shared<SnapshotState>();
    SnapshotResult early;
    if (closing_.load(std::memory_order_acquire) || stopRequested_.load(std::memory_order_acquire)) {
        early.error = validationError("SESSION_CLOSED", "la sesion esta cerrada");
        early.revision = revision_.value();
        early.stateVersion = stateVersion_.load(std::memory_order_acquire);
        early.eventSeq = journal_.lastSeq();
        return early;
    }
    {
        std::lock_guard<std::mutex> lk(queueMutex_);
        if (closing_.load(std::memory_order_acquire) || stopRequested_.load(std::memory_order_acquire)) {
            early.error = validationError("SESSION_CLOSED", "la sesion esta cerrada");
            early.revision = revision_.value();
            early.stateVersion = stateVersion_.load(std::memory_order_acquire);
            early.eventSeq = journal_.lastSeq();
            return early;
        }
        if (queue_.size() >= config_.maxQueue) {
            early.error = validationError("QUEUE_FULL", "la cola de la sesion esta llena");
            early.revision = revision_.value();
            early.stateVersion = stateVersion_.load(std::memory_order_acquire);
            early.eventSeq = journal_.lastSeq();
            return early;
        }
        QueueTask t;
        t.kind = QueueTask::Kind::Snapshot;
        t.snapshotState = state;
        t.snapshotOffset = std::max<int64_t>(0, trackOffset);
        t.snapshotLimit = std::max<int64_t>(0, trackLimit);
        t.snapshotMaxBytes = maxBytes ? maxBytes : (6u * 1024u * 1024u);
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

std::vector<EventRecord> ProjectSession::waitEvents(int64_t afterSeq, size_t limit, int timeoutMs, bool& gap) const {
    return journal_.waitSince(afterSeq, limit, timeoutMs, gap);
}

bool ProjectSession::hasEventGapSince(int64_t afterSeq) const {
    return journal_.hasGapSince(afterSeq);
}

int64_t ProjectSession::firstAvailableEventSeq() const {
    return journal_.firstAvailableSeq();
}

void ProjectSession::appendSessionEvent(const std::string& type, const std::string& topic,
                                        const std::string& actor, const std::string& clientId,
                                        const std::string& opId, const json::Value& details) {
    EventRecord e;
    e.type = type;
    e.topics.push_back(topic);
    e.actor = actor;
    e.clientId = clientId;
    e.opId = opId;
    e.ok = true;
    e.revision = revision_.value();
    e.previousRevision = revision_.value();
    e.stateVersion = stateVersion_.load(std::memory_order_acquire);
    e.details = details;
    journal_.append(e);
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

void ProjectSession::updateCachedProjectInfo() {
    if (!dispatcher_) return;
    cachedTempoBpm_.store(dispatcher_->project().tempoBpm, std::memory_order_release);
    cachedSampleRate_.store(dispatcher_->project().sampleRate, std::memory_order_release);
}

json::Value ProjectSession::telemetryJson() const {
    json::Value j = json::Value::object();
    j.set("sessionId", json::Value::str(id_));
    j.set("revision", json::Value::integer(revision_.value()));
    j.set("stateVersion", json::Value::integer(stateVersion_.load(std::memory_order_acquire)));
    j.set("eventSeq", json::Value::integer(journal_.lastSeq()));
    j.set("tempoBpm", json::Value::number(cachedTempoBpm_.load(std::memory_order_acquire)));
    j.set("sampleRate", json::Value::integer(cachedSampleRate_.load(std::memory_order_acquire)));
    j.set("dirty", json::Value::boolean(dirty_.load(std::memory_order_acquire)));
    j.set("clientCount", json::Value::integer(clientCount_.load(std::memory_order_acquire)));
    j.set("jobsActive", json::Value::boolean(hasActiveJobs()));
    bool ready = false, playing = false;
    int sr = 0, ch = 0;
    float peak = 0.0f;
    int64_t posSamples = 0;
    std::string device, audioError;
    {
        std::lock_guard<std::mutex> lk(engineMutex_);
        if (engine_) {
            ready = engine_->ready();
            playing = ready && engine_->isPlaying();
            sr = engine_->sampleRate();
            ch = engine_->channels();
            peak = ready ? engine_->outputPeak() : 0.0f;
            posSamples = engine_->positionSamples();
            if (ready) device = engine_->deviceName();
            audioError = engine_->lastError();
        }
    }
    double tempo = cachedTempoBpm_.load(std::memory_order_acquire);
    int projSr = cachedSampleRate_.load(std::memory_order_acquire);
    double posTicks = 0.0;
    if (sr > 0 && projSr > 0) {
        posTicks = static_cast<double>(posSamples) * tempo * static_cast<double>(kPpq) /
                   (60.0 * static_cast<double>(projSr));
    }
    j.set("audioReady", json::Value::boolean(ready));
    j.set("playing", json::Value::boolean(playing));
    j.set("positionTick", json::Value::integer(std::max<int64_t>(0, static_cast<int64_t>(std::llround(posTicks)))));
    j.set("positionSamples", json::Value::integer(posSamples));
    j.set("outputPeak", json::Value::number(static_cast<double>(peak)));
    j.set("engineSampleRate", json::Value::integer(sr));
    j.set("channels", json::Value::integer(ch));
    j.set("deviceName", json::Value::str(device));
    j.set("audioError", json::Value::str(audioError));
    return j;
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
        return std::string("editor nativo de plugin no disponible en daemon headless (Fase 2B.1/2B.2; ver 2B.6/2B.10)");
    };
    hooks.closeEditor = [](int64_t, int64_t) -> bool { return false; };
    hooks.capturePluginState = [this](int64_t tid, int64_t eid, std::string& out, std::string& err) -> bool {
        if (!engine_ || !engine_->ready()) { err = "motor de audio no disponible"; return false; }
        return engine_->capturePluginStateFor(tid, eid, out, err);
    };
    hooks.previewPlay = [](const std::string&) -> std::optional<std::string> {
        return std::string("preview de audio no disponible en daemon headless (Fase 2B.1/2B.2)");
    };
    hooks.previewStop = []() {};
    hooks.previewIsPlaying = []() -> bool { return false; };
    hooks.routingEngineInfo = [this]() -> std::string {
        std::lock_guard<std::mutex> lk(engineMutex_);
        return engine_ ? engine_->routingEngineInfoJson() : std::string();
    };
    hooks.routingLevels = [this]() -> std::string {
        std::lock_guard<std::mutex> lk(engineMutex_);
        return engine_ ? engine_->routingLevelsJson() : std::string();
    };
    hooks.fxGridEngineInfo = [this]() -> std::string {
        std::lock_guard<std::mutex> lk(engineMutex_);
        return engine_ ? engine_->fxGridEngineInfoJson() : std::string();
    };
    hooks.fxGridLevels = [this]() -> std::string {
        std::lock_guard<std::mutex> lk(engineMutex_);
        return engine_ ? engine_->fxGridLevelsJson() : std::string();
    };
}

void ProjectSession::stopAudio() {
    std::lock_guard<std::mutex> lk(engineMutex_);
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
        updateCachedProjectInfo();
    }
    if (config_.audio) {
        {
            std::lock_guard<std::mutex> lk(engineMutex_);
            engine_ = std::make_unique<daw::audio::WasapiEngine>();
        }
        installAudioHooks();
        std::string err;
        bool startedOk = false;
        {
            std::lock_guard<std::mutex> lk(engineMutex_);
            startedOk = engine_ && engine_->start(-1, err);
        }
        if (startedOk) {
            audioReady_.store(true, std::memory_order_release);
            std::string pubErr;
            std::lock_guard<std::mutex> lk(engineMutex_);
            if (engine_) engine_->publish(dispatcher_->project(), ".", pubErr);
        } else {
            std::lock_guard<std::mutex> lk(engineMutex_);
            if (engine_) engine_->stop();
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
    }
    while (true) {
        QueueTask task;
        {
            std::lock_guard<std::mutex> lk(queueMutex_);
            if (queue_.empty()) break;
            task = std::move(queue_.front());
            queue_.pop_front();
        }
        if (task.kind == QueueTask::Kind::Request && task.state) {
            RequestResult r;
            r.error = validationError("SESSION_CLOSED", "la sesion se esta cerrando");
            r.revision = revision_.value();
            r.stateVersion = stateVersion_.load(std::memory_order_acquire);
            r.eventSeq = journal_.lastSeq();
            finishState(task.state, r);
        } else if (task.kind == QueueTask::Kind::Snapshot && task.snapshotState) {
            SnapshotResult r;
            r.error = validationError("SESSION_CLOSED", "la sesion se esta cerrando");
            r.revision = revision_.value();
            r.stateVersion = stateVersion_.load(std::memory_order_acquire);
            r.eventSeq = journal_.lastSeq();
            finishSnapshotState(task.snapshotState, r);
        }
    }
    queueDepth_.store(0, std::memory_order_release);
    stopAudio();
    {
        std::lock_guard<std::mutex> lk(lifecycleMutex_);
        dispatcher_.reset();
    }
    started_.store(false, std::memory_order_release);
}

void ProjectSession::executeTask(const QueueTask& task) {
    if (task.kind == QueueTask::Kind::Snapshot) {
        SnapshotResult r = handleSnapshot(task);
        finishSnapshotState(task.snapshotState, r);
        return;
    }
    RequestResult r = handleRequest(task.input);
    finishState(task.state, r);
}

std::vector<std::string> ProjectSession::commandTopics(const std::string& command, bool ok) {
    std::vector<std::string> topics;
    topics.push_back("activity");
    const size_t dot = command.find('.');
    const std::string prefix = dot == std::string::npos ? command : command.substr(0, dot);
    if (prefix == "transport") topics.push_back("transport");
    else if (prefix == "jobs") topics.push_back("jobs");
    else if (prefix == "session") topics.push_back("session");
    else if (prefix == "library") topics.push_back("library");
    else if (prefix == "plugin" || prefix == "plugins" || prefix == "effects" || prefix == "instrument") topics.push_back("plugins");
    else if (prefix == "extensions") topics.push_back("extensions");
    if (!ok) topics.push_back("errors");
    return topics;
}

EventRecord ProjectSession::appendEventRecord(EventRecord e, int64_t previousRevision) {
    e.revision = revision_.value();
    e.previousRevision = previousRevision;
    e.stateVersion = stateVersion_.load(std::memory_order_acquire);
    if (e.topics.empty()) e.topics.push_back("activity");
    return journal_.append(e);
}

RequestResult ProjectSession::handleRequest(const RequestInput& input) {
    RequestResult out;
    out.revision = revision_.value();
    out.stateVersion = stateVersion_.load(std::memory_order_acquire);
    out.eventSeq = journal_.lastSeq();
    lastActivityMs_.store(nowMs(), std::memory_order_release);

    auto appendCommandEvent = [&](bool ok, const std::string& errorCode, bool replay) {
        EventRecord e;
        e.type = "command";
        e.command = input.command;
        e.actor = input.identity.actor;
        e.clientId = input.identity.clientId;
        e.opId = input.opId;
        e.ok = ok;
        e.errorCode = errorCode;
        e.idempotentReplay = replay;
        e.topics = commandTopics(input.command, ok);
        json::Value det = json::Value::object();
        det.set("simulate", json::Value::boolean(input.simulate));
        if (out.failedIndex >= 0) det.set("failedIndex", json::Value::integer(out.failedIndex));
        if (input.expectedRevision.has_value()) det.set("expectedRevision", json::Value::integer(*input.expectedRevision));
        e.details = std::move(det);
        EventRecord stored = appendEventRecord(std::move(e), out.revision);
        out.eventSeq = stored.seq;
    };

    if (!dispatcher_) {
        out.error = validationError("SESSION_CLOSED", "la sesion no esta inicializada");
        appendCommandEvent(false, out.error.code, false);
        return out;
    }

    const std::string fp = fingerprintOf(input);
    if (!input.opId.empty()) {
        CachedReply cached;
        auto lk = idempotency_.lookup(id_, input.identity.clientId, input.opId, fp, cached);
        if (lk == IdempotencyCache::Lookup::Conflict) {
            out.error = validationError("IDEMPOTENCY_CONFLICT", "opId reutilizado con contenido distinto", "opId");
            appendCommandEvent(false, out.error.code, false);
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
            out.revision = revision_.value();
            out.stateVersion = stateVersion_.load(std::memory_order_acquire);
            out.idempotentReplay = true;
            appendCommandEvent(out.ok, out.error.code, true);
            return out;
        }
    }

    if (input.expectedRevision.has_value() && *input.expectedRevision != revision_.value()) {
        out.error = validationError("STALE_REVISION",
                                    "revision obsoleta: esperada " + std::to_string(*input.expectedRevision) +
                                        ", actual " + std::to_string(revision_.value()),
                                    "expectedRevision");
        out.revision = revision_.value();
        out.stateVersion = stateVersion_.load(std::memory_order_acquire);
        appendCommandEvent(false, out.error.code, false);
        return out;
    }

    dispatcher_->setAllowedDirs(grants_.allowedDirs());

    CallContext ctx;
    ctx.permissions = input.identity.permissions;
    ctx.confirm = false;
    ctx.simulate = input.simulate;
    ctx.actor = input.identity.actor;

    const int64_t beforeVersion = dispatcher_->stateVersion();
    const int64_t beforeRevision = revision_.value();
    const bool mutating = commandIsMutating(dispatcher_->specs(), input.command, input.params);

    if (input.simulate) {
        ExecResult res = dispatcher_->execute(input.command, input.params, ctx);
        out.ok = res.ok;
        out.revision = revision_.value();
        out.stateVersion = dispatcher_->stateVersion();
        stateVersion_.store(out.stateVersion, std::memory_order_release);
        updateCachedProjectInfo();
        if (res.ok) out.result = res.result;
        else { out.error = res.error; out.failedIndex = res.failedIndex; }
        appendCommandEvent(out.ok, out.error.code, false);
        return out;
    }

    Project beforeProject;
    const bool needDiff = mutating && !isResetCommand(input.command);
    if (needDiff) beforeProject = dispatcher_->project();

    ExecResult res = dispatcher_->execute(input.command, input.params, ctx);
    const int64_t afterVersion = dispatcher_->stateVersion();
    const bool confirmedMutation = res.ok && afterVersion > beforeVersion;
    if (confirmedMutation) {
        revision_.increment();
        dirty_.store(true, std::memory_order_release);
        if (isResetCommand(input.command)) dirty_.store(false, std::memory_order_release);
    } else if (res.ok && input.command == "project.save") {
        dirty_.store(false, std::memory_order_release);
    }
    stateVersion_.store(afterVersion, std::memory_order_release);
    updateCachedProjectInfo();
    out.ok = res.ok;
    out.revision = revision_.value();
    out.stateVersion = afterVersion;
    if (res.ok) out.result = std::move(res.result);
    else { out.error = res.error; out.failedIndex = res.failedIndex; }

    if (out.ok && confirmedMutation) {
        ProjectDiffResult diff;
        if (isResetCommand(input.command)) {
            diff = projectResetDiff(dispatcher_->project());
        } else {
            diff = diffProjects(beforeProject, dispatcher_->project());
        }
        if (diff.requiresRefresh) {
            // Asegura que el cliente sepa que debe resincronizar; se conservan
            // los cambios estructurales disponibles y no se envian notas parciales.
            if (std::find(diff.topics.begin(), diff.topics.end(), "project") == diff.topics.end())
                diff.topics.push_back("project");
        }
        ChangeSetMeta meta;
        meta.sessionId = id_;
        meta.previousRevision = beforeRevision;
        meta.revision = out.revision;
        meta.actor = input.identity.actor;
        meta.clientId = input.identity.clientId;
        meta.opId = input.opId;
        meta.command = input.command;
        if (input.command == "system.batch") {
            meta.batch = true;
            if (const json::Value* cmds = input.params.find("commands"); cmds && cmds->isArray())
                meta.batchItems = static_cast<int64_t>(cmds->asArray().size());
            meta.batchIndex = 0;
        }
        EventRecord e;
        e.type = "changeset";
        e.command = input.command;
        e.actor = input.identity.actor;
        e.clientId = input.identity.clientId;
        e.opId = input.opId;
        e.ok = true;
        e.topics = diff.topics;
        e.changeSet = buildChangeSetJson(diff, meta);
        EventRecord stored = appendEventRecord(std::move(e), beforeRevision);
        out.eventSeq = stored.seq;
    } else {
        appendCommandEvent(out.ok, out.error.code, false);
    }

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

SnapshotResult ProjectSession::handleSnapshot(const QueueTask& task) {
    SnapshotResult out;
    out.revision = revision_.value();
    out.stateVersion = stateVersion_.load(std::memory_order_acquire);
    out.eventSeq = journal_.lastSeq();
    if (!dispatcher_) {
        out.error = validationError("SESSION_CLOSED", "la sesion no esta inicializada");
        return out;
    }
    json::Value full = projectToJson(dispatcher_->project());
    json::Value tracks = json::Value::array();
    if (const json::Value* t = full.find("tracks"); t && t->isArray()) tracks = *t;
    const int64_t total = static_cast<int64_t>(tracks.asArray().size());
    const int64_t offset = std::min<int64_t>(std::max<int64_t>(0, task.snapshotOffset), total);
    int64_t include = task.snapshotLimit > 0 ? std::min<int64_t>(task.snapshotLimit, total - offset)
                                             : (total - offset);
    if (include < 0) include = 0;

    auto makeResult = [&](int64_t count) {
        json::Value projectOut = json::Value::object();
        for (const auto& kv : full.asObject()) {
            if (kv.first == "tracks") continue;
            // La metadata canonica (incluido routing v8) viaja en la primera
            // pagina para no invalidar el presupuesto de paginas pequenas;
            // los clientes paginados fusionan metadata de la pagina 0.
            if ((kv.first == "routing" || kv.first == "fxGrids" || kv.first == "masterEffects") && offset != 0) continue;
            projectOut.set(kv.first, kv.second);
        }
        json::Value slice = json::Value::array();
        for (int64_t i = 0; i < count; ++i)
            slice.push(tracks.asArray()[static_cast<size_t>(offset + i)]);
        projectOut.set("tracks", std::move(slice));
        json::Value result = json::Value::object();
        result.set("sessionId", json::Value::str(id_));
        result.set("revision", json::Value::integer(out.revision));
        result.set("stateVersion", json::Value::integer(out.stateVersion));
        result.set("eventSeq", json::Value::integer(out.eventSeq));
        result.set("trackOffset", json::Value::integer(offset));
        result.set("trackLimit", json::Value::integer(count));
        result.set("trackCount", json::Value::integer(total));
        const bool complete = (offset + count >= total);
        result.set("complete", json::Value::boolean(complete));
        result.set("nextTrackOffset", json::Value::integer(complete ? 0 : offset + count));
        result.set("project", std::move(projectOut));
        return result;
    };

    json::Value result = makeResult(include);
    while (json::stringify(result).size() > task.snapshotMaxBytes && include > 1) {
        include = std::max<int64_t>(1, include / 2);
        result = makeResult(include);
    }
    if (json::stringify(result).size() > task.snapshotMaxBytes) {
        // La metadata obligatoria (p. ej. routing v8) puede superar un
        // presupuesto de pagina muy pequeno; se permite esa primera pagina
        // minima (1 pista + metadata) sin perder datos.
        const size_t metaSize = json::stringify(makeResult(0)).size();
        const bool metadataDominates = offset == 0 && include == 1 && metaSize * 2 > task.snapshotMaxBytes;
        if (!metadataDominates) {
            out.error = validationError("FRAME_TOO_LARGE",
                                        "el snapshot de una pista excede el limite de frame; use midi.get_clip/consultas selectivas");
            return out;
        }
    }
    out.ok = true;
    out.result = std::move(result);
    return out;
}

} // namespace daw::core::session
