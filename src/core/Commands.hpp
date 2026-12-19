#pragma once
// AI Control Layer (Fase 1): registro de herramientas + dispatcher único.
// GUI, CLI, API local JSONL y MCP ejecutan exactamente estas operaciones.
#include "audio/Recording.hpp"
#include "audio/Render.hpp"
#include "core/Project.hpp"
#include "core/session/ProjectFileGuard.hpp"
#include "json/Json.hpp"
#include <cstdint>
#include <atomic>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace daw::core {

struct ParamSpec {
    std::string name;
    std::string type; // string|integer|number|boolean|array|object
    bool required = false;
    std::string description;
};

struct CommandSpec {
    std::string name;
    std::string description;
    std::string permission; // read|edit|delete|export|file
    bool destructive = false;
    bool mutating = true;
    std::vector<ParamSpec> params;
};

struct CallContext {
    std::vector<std::string> permissions;
    bool confirm = false;
    bool simulate = false;
    std::string actor = "local";
    bool hasPermission(const std::string& p) const {
        for (const auto& x : permissions) if (x == p) return true;
        return false;
    }
};

struct ExecResult {
    bool ok = false;
    json::Value result = json::Value::null();
    Error error;
    int failedIndex = -1; // para lotes
};

struct BatchItem {
    std::string command;
    json::Value params = json::Value::object();
};

// Hooks hacia el motor de audio en vivo (los instala la aplicación; en tests
// pueden quedar vacíos y transport.play devolverá TRANSPORT_ERROR honesto).
struct TransportHooks {
    std::function<std::optional<std::string>(const Project&)> publish; // error si falla
    std::function<std::optional<std::string>()> play;
    std::function<void()> stop;
    std::function<bool()> isPlaying;
    std::function<int64_t()> positionTicks;
    std::function<void(int64_t)> seekTicks;
    std::function<std::string()> deviceName;
    std::function<int()> sampleRate;
    std::function<std::vector<std::string>()> outputDevices;
    std::function<void(std::shared_ptr<daw::audio::SampleRing>)> setMonitorRing;
    std::function<std::optional<std::string>(int64_t trackId, int64_t effectId, uint64_t parentHwnd)> openEditor;
    std::function<bool(int64_t trackId, int64_t effectId)> closeEditor;
    std::function<bool(int64_t trackId, int64_t effectId, std::string& outBase64, std::string& error)> capturePluginState;
    // Preview de audio en un motor separado (no toca el transporte principal).
    std::function<std::optional<std::string>(const std::string& path)> previewPlay;
    std::function<void()> previewStop;
    std::function<bool()> previewIsPlaying;
    // Fase 2B.5: introspeccion del motor de routing en vivo (JSON) y niveles
    // reales por nodo. Vacios en modo offline/headless sin motor en vivo.
    std::function<std::string()> routingEngineInfo;
    std::function<std::string()> routingLevels;
    // Fase 2B.6: telemetria real FX Grid.
    std::function<std::string()> fxGridEngineInfo;
    std::function<std::string()> fxGridLevels;
};

struct CommandOutcome {
    bool ok = false;
    json::Value result = json::Value::null();
    Error error;
    int failedIndex = -1;
};

// Entrada de bitácora/evento (Fase 4): una sola fuente para auditoría y suscripciones.
struct LogEntry {
    int64_t seq = 0;
    std::string category;
    std::string command;
    std::string actor;
    bool ok = false;
    std::string errorCode;
    int64_t trackId = 0;
    int64_t stateVersion = 0;
    double durationMs = 0.0;
    std::string paramsSummary;
};

class Dispatcher {
public:
    Dispatcher();
    ~Dispatcher();

    ExecResult execute(const std::string& command, const json::Value& params, const CallContext& ctx);
    ExecResult executeBatch(const std::vector<BatchItem>& items, const CallContext& ctx);

    const std::vector<CommandSpec>& specs() const { return specs_; }
    const CommandSpec* findSpec(const std::string& name) const;

    Project& project() { return project_; }
    const Project& project() const { return project_; }
    int64_t stateVersion() const { return stateVersion_; }
    size_t undoDepth() const { return undoStack_.size(); }
    size_t redoDepth() const { return redoStack_.size(); }

    void allowDir(const std::string& path);
    void revokeDir(const std::string& path);
    void clearAllowedDirs();
    void setAllowedDirs(const std::vector<std::string>& dirs);
    std::vector<std::string> allowedDirs() const { return allowedDirs_; }
    // Daemon sessions enable a persistent cooperative lease per project path
    // (one session per project); standalone Dispatchers use transient locks
    // per load/save and rely on the content stamp for external edits.
    void setPersistentProjectLock(bool enabled) { persistentProjectLock_ = enabled; }
    bool hasPersistentProjectLock() const { return persistentProjectLock_; }

    // True while any background job is still running (guarded by Job::mutex).
    bool hasActiveJobs() const;

    TransportHooks transport;
    bool hasLastRender() const { return hasLastRender_; }
    const json::Value& lastRenderStats() const { return lastRenderStats_; }
    bool hasPluginScan() const { return hasPluginScan_; }
    const json::Value& lastPluginScan() const { return lastPluginScan_; }
    void setPluginScan(json::Value v) { lastPluginScan_ = std::move(v); hasPluginScan_ = true; }
    bool hasLibraryIndex() const { return hasLibrary_; }
    // Bitácora / eventos (Fase 4)
    std::vector<LogEntry> logSince(int64_t sinceSeq, size_t limit) const;
    int64_t lastLogSeq() const;
    void appendLog(LogEntry entry); // thread-safe (jobs)
    json::Value logEntryToJson(const LogEntry& e) const;
    const json::Value& libraryIndex() const { return lastLibrary_; }
    void setLibraryIndex(json::Value v) { lastLibrary_ = std::move(v); hasLibrary_ = true; }

private:
    ExecResult executeInternal(const std::string& command, const json::Value& params, const CallContext& ctx);
    // Executes a command inside an already-open transaction (no snapshot/log/
    // history/revision/publish). Used by system.batch, tutor.apply, library.preview.
    ExecResult executeNested(const std::string& command, const json::Value& params, const CallContext& ctx);
    using Outcome = CommandOutcome;

    json::Value snapshot() const;
    bool restore(const json::Value& snap);
    std::string projectDirString() const;
    bool pathAllowed(const std::string& path, std::string& canonicalOut) const;
    std::optional<std::string> afterMutation();

    Outcome handle(const std::string& name, const json::Value& params, const CallContext& ctx);
    Outcome handleBatch(const json::Value& params, const CallContext& ctx);
    Outcome handleRouting(const std::string& name, const json::Value& params, const CallContext& ctx);
    Outcome handleFxGrid(const std::string& name, const json::Value& params, const CallContext& ctx);
    Outcome handleLibrary(const std::string& name, const json::Value& params, const CallContext& ctx);
    Outcome handleExtensions(const std::string& name, const json::Value& params, const CallContext& ctx);
    Outcome handleLearning(const std::string& name, const json::Value& params, const CallContext& ctx);
    Outcome dispatchCommand(const std::string& name, const json::Value& params, const CallContext& ctx);

    Project project_;
    int nestedDepth_ = 0;
    int64_t stateVersion_ = 0;
    int64_t logicalPositionTick_ = 0;
    // Fase 2B.2: historial como JSON serializado (no arboles Value): reduce
    // drasticamente la memoria en proyectos grandes (20k notas ~2 MB/snapshot
    // en vez de ~30 MB por arbol) manteniendo undo/redo exactos.
    std::vector<std::string> undoStack_;
    std::vector<std::string> redoStack_;
    bool hasLastRender_ = false;
    json::Value lastRenderStats_ = json::Value::null();
    std::string lastPreviewPath_;
    bool hasPluginScan_ = false;
    json::Value lastPluginScan_ = json::Value::null();
    bool hasLibrary_ = false;
    json::Value lastLibrary_ = json::Value::null();
    json::Value libraryDb_ = json::Value::null();
    bool libraryDbLoaded_ = false;
    std::string libraryDbPath();
    void loadLibraryDb();
    void saveLibraryDb();
    // Jobs de larga duración (Fase 4 B2)
    struct Job {
        int64_t id = 0;
        std::string kind;
        std::atomic<double> progress{0.0};
        mutable std::mutex mutex; // protects state/error/result
        std::string state = "running"; // running|done|failed|cancelled
        Error error;
        json::Value result = json::Value::null();
        std::shared_ptr<std::atomic<bool>> cancel = std::make_shared<std::atomic<bool>>(false);
        std::thread th;
    };
    void reapFinishedJobThreads();
    mutable std::mutex jobsMutex_;
    std::map<int64_t, std::shared_ptr<Job>> jobs_;
    int64_t nextJobId_ = 1;
    // Registro de extensiones (Fase 4 B3)
    struct ExtensionInfo {
        std::string id;
        std::string name;
        std::string version;
        int apiVersion = 0;
        std::string entryPath;
        std::string description;
        std::vector<std::string> permissions;
    };
    std::map<std::string, ExtensionInfo> extensions_;
    // Learning System (Fase 5 G1)
    struct LearnSession {
        bool active = false;
        bool paused = false;
        std::string lessonId;
        size_t stepIndex = 0;
    };
    LearnSession learnSession_;
    json::Value learnProgress_ = json::Value::null();
    bool learnLoaded_ = false;
    std::string learnProgressPath();
    void loadLearnProgress();
    void saveLearnProgress();
    mutable std::mutex logMutex_;
    std::deque<LogEntry> log_;
    int64_t logSeq_ = 0;
    struct Subscription {
        std::vector<std::string> categories; // vacío = todas
        int64_t cursor = 0;
    };
    std::map<int64_t, Subscription> subscriptions_;
    int64_t nextSubscriptionId_ = 1;
    // Sesión de grabación activa (Fase 2)
    std::unique_ptr<daw::audio::RecordingEngine> recorder_;
    bool recActive_ = false;
    int64_t recTrackId_ = 0;
    int64_t recStartTick_ = 0;
    bool recMonitor_ = false;
    std::string recTempPath_;
    std::string recFinalPath_;
    std::vector<std::string> allowedDirs_;
    std::vector<CommandSpec> specs_;
    // Fase 2B.1: duplicate-path lease and external-modification stamp.
    std::unique_ptr<ProjectFileLease> projectLease_;
    FileStamp savedStamp_;
    bool persistentProjectLock_ = false;
};

std::vector<CommandSpec> allCommandSpecs();
const CommandSpec* findCommandSpec(const std::vector<CommandSpec>& specs, const std::string& name);
// True si el comando (o algun subcomando de system.batch) muta el proyecto.
bool commandIsMutating(const std::vector<CommandSpec>& specs, const std::string& command,
                       const json::Value& params);
json::Value specToInputSchema(const CommandSpec& spec);
std::string capabilitiesJson(const Dispatcher& d);

} // namespace daw::core
