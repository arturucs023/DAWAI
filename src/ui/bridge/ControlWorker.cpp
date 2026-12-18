#include "ui/bridge/ControlWorker.hpp"

#include <QCoreApplication>
#include <QMetaObject>
#include <QThread>
#include <chrono>
#include <filesystem>

#include "audio/Render.hpp"
#include "audio/Wasapi.hpp"
#include "audio/Wav.hpp"
#include "core/Commands.hpp"
#include "json/Json.hpp"
#include "ui/bridge/PermissionPolicy.hpp"

namespace daw::ui {

QEvent::Type commandEventType() {
    static const int type = QEvent::registerEventType();
    return static_cast<QEvent::Type>(type);
}

QEvent::Type allowDirEventType() {
    static const int type = QEvent::registerEventType();
    return static_cast<QEvent::Type>(type);
}

ControlWorker::ControlWorker(Options options)
    : m_options(std::move(options)) {
    m_abortFlag = m_options.abortFlag ? m_options.abortFlag : std::make_shared<std::atomic<bool>>(false);
    m_options.abortFlag = m_abortFlag;
}

ControlWorker::~ControlWorker() {
    if (m_telemetryTimer) {
        m_telemetryTimer->stop();
        m_telemetryTimer = nullptr;
    }
    if (m_previewEngine) {
        m_previewEngine->stop();
        m_previewEngine.reset();
    }
    if (m_engine) {
        m_engine->stop();
        m_engine.reset();
    }
}

void ControlWorker::initialize() {
    if (m_initialized) return;
    m_initialized = true;
    m_shuttingDown = false;
    m_audioError.clear();
    m_deviceName.clear();

    m_dispatcher = std::make_unique<daw::core::Dispatcher>();
    for (const QString& dir : m_options.initialAllowedDirs) {
        if (!dir.trimmed().isEmpty()) applyAllowDir(dir);
    }

    if (m_options.audio) {
        m_engine = std::make_unique<daw::audio::WasapiEngine>();
        m_engine->setEditorTaskRunner([host = m_options.editorHost, abort = m_abortFlag,
                                       timeoutMs = m_options.editorTimeoutMs](std::function<void()> fn) -> bool {
            if (!host) return false;
            auto state = std::make_shared<EditorCallState>();
            QMetaObject::invokeMethod(
                host,
                [state, fn = std::move(fn)]() {
                    bool cancelled = false;
                    {
                        std::lock_guard<std::mutex> lk(state->mutex);
                        cancelled = state->cancelled;
                    }
                    if (!cancelled) {
                        try { fn(); } catch (...) {}
                    }
                    {
                        std::lock_guard<std::mutex> lk(state->mutex);
                        if (!state->done) {
                            state->ok = !cancelled;
                            state->done = true;
                            if (cancelled) state->error = "tarea de editor cancelada";
                        }
                    }
                    state->cv.notify_all();
                },
                Qt::QueuedConnection);
            std::string err;
            if (!waitForEditorCall(state, abort, timeoutMs, err)) return false;
            return state->ok;
        });
    }
    if (m_options.editorGate) {
        std::lock_guard<std::mutex> lk(m_options.editorGate->mutex);
        m_options.editorGate->engine = m_engine.get();
        m_options.editorGate->engineValid = (m_engine != nullptr);
    }

    installHooks();

    bool audioReady = false;
    if (m_engine) {
        std::string err;
        if (m_engine->start(-1, err)) {
            audioReady = true;
            m_deviceName = QString::fromStdString(m_engine->deviceName());
            std::string publishError;
            m_engine->publish(m_dispatcher->project(), ".", publishError);
        } else {
            audioReady = false;
            m_audioError = QString::fromStdString(err.empty() ? "WASAPI no pudo iniciar el dispositivo" : err);
        }
    }

    m_telemetryTimer = new QTimer(this);
    m_telemetryTimer->setTimerType(Qt::CoarseTimer);
    connect(m_telemetryTimer, &QTimer::timeout, this, &ControlWorker::emitTelemetry);
    m_telemetryTimer->start(std::max(10, m_options.telemetryIntervalMs));

    emit initialized(audioReady, m_deviceName, m_audioError);
    emitTelemetry();
}

void ControlWorker::shutdown() {
    if (m_shuttingDown) return;
    m_shuttingDown = true;
    if (m_telemetryTimer) {
        m_telemetryTimer->stop();
        m_telemetryTimer = nullptr;
    }
    // Invalida el acceso del hilo GUI al engine ANTES de destruirlo. Si una
    // llamada de editor esta en curso en el hilo GUI, sostiene el mutex de la
    // puerta y esta seccion espera a que termine.
    if (m_options.editorGate) {
        std::lock_guard<std::mutex> lk(m_options.editorGate->mutex);
        m_options.editorGate->engineValid = false;
        m_options.editorGate->engine = nullptr;
    }
    if (m_previewEngine) {
        m_previewEngine->stop();
        m_previewEngine.reset();
    }
    if (m_engine) {
        m_engine->stop();
        m_engine.reset();
    }
    m_dispatcher.reset();
    QThread::currentThread()->quit();
}

bool ControlWorker::event(QEvent* e) {
    if (e && e->type() == commandEventType()) {
        handleCommand(static_cast<CommandEvent*>(e));
        return true;
    }
    if (e && e->type() == allowDirEventType()) {
        applyAllowDir(static_cast<AllowDirEvent*>(e)->directory);
        return true;
    }
    return QObject::event(e);
}

void ControlWorker::applyAllowDir(const QString& directory) {
    if (!m_dispatcher) return;
    const QString trimmed = directory.trimmed();
    if (trimmed.isEmpty()) return;
    m_dispatcher->allowDir(trimmed.toUtf8().constData());
}

void ControlWorker::handleCommand(CommandEvent* ce) {
    BridgeReply reply;
    reply.id = ce->id;
    reply.notifyOnError = ce->notifyOnError;
    if (ce->token && ce->token->cancelled.load(std::memory_order_acquire)) {
        return; // el cliente ya resolvio esta solicitud como cancelada; no se ejecuta
    }
    if (m_shuttingDown || !m_dispatcher) {
        reply.ok = false;
        reply.errorCode = QStringLiteral("TRANSPORT_ERROR");
        reply.errorMessage = QStringLiteral("el puente de control esta cerrado");
        reply.stateVersion = m_dispatcher ? m_dispatcher->stateVersion() : 0;
        emit replyReady(reply);
        return;
    }

    const auto t0 = std::chrono::steady_clock::now();
    const std::string command = ce->commandUtf8.toStdString();
    auto parsed = daw::json::parse(std::string(ce->paramsJson.constData(), static_cast<size_t>(ce->paramsJson.size())));
    if (!parsed.value) {
        reply.ok = false;
        reply.errorCode = QStringLiteral("PARSE_ERROR");
        reply.errorMessage = QStringLiteral("params JSON invalido en el puente: ") + QString::fromStdString(parsed.error);
        reply.stateVersion = m_dispatcher->stateVersion();
        emit replyReady(reply);
        return;
    }

    if (!ce->grantDirectory.trimmed().isEmpty()) {
        applyAllowDir(ce->grantDirectory);
    }

    RequestOptions opts;
    opts.confirmedDestructive = ce->confirmedDestructive;
    opts.userConfirmed = ce->userConfirmed;
    opts.simulate = ce->simulate;
    opts.notifyOnError = ce->notifyOnError;
    PermissionDecision decision = PermissionPolicy::build(*m_dispatcher, QString::fromStdString(command), opts);

    daw::core::ExecResult result;
    try {
        result = m_dispatcher->execute(command, *parsed.value, decision.context);
    } catch (const std::exception& ex) {
        result = daw::core::ExecResult{};
        result.ok = false;
        result.error = daw::core::validationError("INTERNAL_ERROR", std::string("excepcion en el dispatcher: ") + ex.what());
    } catch (...) {
        result = daw::core::ExecResult{};
        result.ok = false;
        result.error = daw::core::validationError("INTERNAL_ERROR", "excepcion desconocida en el dispatcher");
    }

    reply.ok = result.ok;
    if (result.ok) {
        reply.resultJson = QByteArray::fromStdString(daw::json::stringify(result.result));
    } else {
        reply.errorCode = QString::fromStdString(result.error.code);
        reply.errorMessage = QString::fromStdString(result.error.message);
        reply.errorField = QString::fromStdString(result.error.field);
        if (!result.error.details.isNull())
            reply.errorDetailsJson = QString::fromStdString(daw::json::stringify(result.error.details));
    }
    reply.stateVersion = m_dispatcher->stateVersion();
    reply.durationMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    emit replyReady(reply);
}

void ControlWorker::emitTelemetry() {
    if (!m_dispatcher || m_shuttingDown) return;
    const bool ready = m_engine && m_engine->ready();
    const bool playing = ready && m_engine->isPlaying();
    const double tempo = m_dispatcher->project().tempoBpm;
    double peak = ready ? static_cast<double>(m_engine->outputPeak()) : 0.0;
    if (m_previewEngine && m_previewEngine->isPlaying()) {
        peak = std::max(peak, static_cast<double>(m_previewEngine->outputPeak()));
    }
    int sr = 0;
    int ch = 0;
    bool positionKnown = false;
    qint64 posTick = 0;
    if (m_engine) {
        sr = m_engine->sampleRate();
        ch = m_engine->channels();
        if (sr > 0) {
            posTick = static_cast<qint64>(daw::audio::samplesToTicks(m_dispatcher->project(), m_engine->positionSamples(), sr));
            positionKnown = true;
        }
    }
    const QString device = ready ? QString::fromStdString(m_engine->deviceName()) : m_deviceName;
    emit telemetryUpdated(posTick, positionKnown, playing, tempo, peak, ready, sr, ch, device, m_audioError);
}

std::optional<std::string> ControlWorker::runEditorCall(bool open, int64_t trackId, int64_t effectId,
                                                        uint64_t parentHwnd) {
    if (!m_engine || !m_engine->ready()) {
        return std::string("motor de audio no disponible para el editor del plugin");
    }
    if (!m_options.editorGate || !m_options.editorHost) {
        return std::string("sin PluginEditorBridge en el hilo GUI: editor nativo no disponible");
    }
    auto state = std::make_shared<EditorCallState>();
    auto gate = m_options.editorGate;
    QObject* host = m_options.editorHost;
    QMetaObject::invokeMethod(
        host,
        [gate, state, open, trackId, effectId, parentHwnd]() {
            {
                std::lock_guard<std::mutex> stLock(state->mutex);
                if (state->cancelled) {
                    state->done = true;
                    state->error = "peticion de editor cancelada";
                    state->cv.notify_all();
                    return;
                }
            }
            // Do not hold state->mutex while calling plugin code: otherwise a hung
            // plugin makes waitForEditorCall's timeout unable to reacquire the mutex.
            std::lock_guard<std::mutex> gateLock(gate->mutex);
            bool ok = false;
            std::string err;
            if (!gate->engineValid || !gate->engine) {
                ok = false;
                err = "motor de audio no disponible";
            } else if (open) {
                ok = gate->engine->openEditorFor(
                    trackId, effectId, reinterpret_cast<void*>(static_cast<uintptr_t>(parentHwnd)), err);
            } else {
                const bool closed = gate->engine->closeEditorFor(trackId, effectId);
                ok = closed;
                err = closed ? "" : "no se pudo cerrar el editor del plugin";
            }
            {
                std::lock_guard<std::mutex> stLock(state->mutex);
                if (state->cancelled && !state->done) {
                    state->ok = false;
                    state->error = "peticion de editor cancelada";
                } else {
                    state->ok = ok;
                    state->error = err;
                }
                state->done = true;
            }
            state->cv.notify_all();
        },
        Qt::QueuedConnection);

    std::string err;
    if (!waitForEditorCall(state, m_abortFlag, m_options.editorTimeoutMs, err)) {
        return err;
    }
    return std::nullopt;
}

void ControlWorker::installHooks() {
    auto* dispatcher = m_dispatcher.get();
    auto& hooks = dispatcher->transport;

    hooks.publish = [this](const daw::core::Project& project) -> std::optional<std::string> {
        if (!m_engine || !m_engine->ready()) return std::nullopt;
        std::string baseDir = ".";
        if (!project.filePath.empty()) {
            std::filesystem::path pp(project.filePath);
            if (pp.has_parent_path()) baseDir = pp.parent_path().string();
        }
        std::string error;
        if (!m_engine->publish(project, baseDir, error)) return error;
        return std::nullopt;
    };

    hooks.play = [this]() -> std::optional<std::string> {
        if (!m_engine) return std::string("motor de audio deshabilitado en este proceso (modo sin audio)");
        std::string error;
        if (!m_engine->play(error)) return error;
        return std::nullopt;
    };
    hooks.stop = [this]() {
        if (m_engine) m_engine->stopPlayback();
    };
    hooks.isPlaying = [this]() -> bool {
        return m_engine && m_engine->ready() && m_engine->isPlaying();
    };
    if (m_engine) {
        hooks.positionTicks = [this]() -> int64_t {
            const int sr = m_engine ? m_engine->sampleRate() : 0;
            if (sr <= 0 || !m_dispatcher) return 0;
            return daw::audio::samplesToTicks(m_dispatcher->project(), m_engine->positionSamples(), sr);
        };
        hooks.seekTicks = [this](int64_t tick) {
            if (!m_engine) return;
            const int sr = m_engine->sampleRate();
            if (sr > 0 && m_dispatcher) {
                m_engine->seekSamples(daw::audio::ticksToSamples(m_dispatcher->project(), tick, sr));
            }
        };
    }
    hooks.deviceName = [this]() -> std::string {
        if (m_engine && m_engine->ready()) return m_engine->deviceName();
        return m_audioError.toStdString();
    };
    hooks.sampleRate = [this]() -> int {
        return m_engine ? m_engine->sampleRate() : 0;
    };
    hooks.outputDevices = []() { return daw::audio::enumerateOutputDevices(); };
    hooks.setMonitorRing = [this](std::shared_ptr<daw::audio::SampleRing> ring) {
        if (m_engine) m_engine->setMonitorRing(std::move(ring));
    };

    hooks.openEditor = [this](int64_t trackId, int64_t effectId, uint64_t parentHwnd) -> std::optional<std::string> {
        return runEditorCall(true, trackId, effectId, parentHwnd);
    };
    hooks.closeEditor = [this](int64_t trackId, int64_t effectId) -> bool {
        return !runEditorCall(false, trackId, effectId, 0).has_value();
    };
    hooks.capturePluginState = [this](int64_t trackId, int64_t effectId, std::string& outBase64, std::string& error) -> bool {
        if (!m_engine || !m_engine->ready()) {
            error = "motor de audio no disponible";
            return false;
        }
        return m_engine->capturePluginStateFor(trackId, effectId, outBase64, error);
    };

    hooks.previewPlay = [this](const std::string& path) -> std::optional<std::string> {
        if (!m_options.previewAudio) return std::string("motor de preview deshabilitado en este proceso");
        daw::audio::WavData wav;
        std::string werr;
        if (!daw::audio::readWav(path, wav, werr)) return werr;
        if (!m_previewEngine) {
            m_previewEngine = std::make_unique<daw::audio::WasapiEngine>();
            std::string serr;
            if (!m_previewEngine->start(-1, serr)) {
                const std::string err = serr.empty() ? "no se pudo iniciar el motor de preview" : serr;
                m_previewEngine.reset();
                return err;
            }
        }
        daw::core::Project previewProject;
        previewProject.sampleRate = wav.sampleRate > 0 ? wav.sampleRate : 48000;
        daw::core::Track track;
        track.kind = daw::core::TrackKind::Audio;
        track.name = "Preview";
        daw::core::AudioClip clip;
        clip.id = 1000000;
        clip.name = std::filesystem::path(path).filename().string();
        clip.sourcePath = path;
        clip.lengthTicks = std::max<int64_t>(1, previewProject.secondsToTicks(wav.durationSeconds()));
        track.audioClips.push_back(clip);
        previewProject.tracks.push_back(std::move(track));
        std::string err;
        if (!m_previewEngine->publish(previewProject, ".", err)) return err;
        if (!m_previewEngine->play(err)) return err;
        return std::nullopt;
    };
    hooks.previewStop = [this]() {
        if (m_previewEngine) m_previewEngine->stopPlayback();
    };
    hooks.previewIsPlaying = [this]() -> bool {
        return m_previewEngine && m_previewEngine->isPlaying();
    };
    hooks.routingEngineInfo = [this]() -> std::string {
        return m_engine ? m_engine->routingEngineInfoJson() : std::string();
    };
    hooks.routingLevels = [this]() -> std::string {
        return m_engine ? m_engine->routingLevelsJson() : std::string();
    };
}

} // namespace daw::ui
