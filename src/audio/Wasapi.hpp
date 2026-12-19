#pragma once
// Motor de reproducción en vivo vía WASAPI (modo compartido, event-driven).
// El hilo de audio solo renderiza bloques desde el snapshot activo; la
// publicacion usa SnapshotChannel (intercambio lock-free y reclamacion
// diferida): el hilo RT nunca destruye renderers/plugins ni toma locks
// bloqueantes (solo try_lock para el monitor ring). Los snapshots retirados y
// los editores se limpian en el hilo de control / hilo propietario del editor.
#include "audio/Render.hpp"
#include "audio/SnapshotChannel.hpp"
#include "core/Project.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace daw::audio {

std::vector<std::string> enumerateOutputDevices();

class WasapiEngine {
public:
    using EditorTaskRunner = std::function<bool(std::function<void()>)>;

    WasapiEngine();
    ~WasapiEngine();

    WasapiEngine(const WasapiEngine&) = delete;
    WasapiEngine& operator=(const WasapiEngine&) = delete;

    // Arranca el hilo de audio. deviceIndex -1 = dispositivo por defecto.
    bool start(int deviceIndex, std::string& error);
    void stop();

    bool play(std::string& error);
    void stopPlayback();
    bool isPlaying() const { return playing_.load(std::memory_order_acquire); }
    int64_t positionSamples() const { return positionSamples_.load(std::memory_order_acquire); }
    void seekSamples(int64_t sampleAbs);
    int64_t seekRequest() const { return seekRequest_.load(std::memory_order_acquire); }

    // Publica un snapshot nuevo del proyecto (preparacion/reclamacion fuera del hilo RT).
    bool publish(const daw::core::Project& project, const std::string& baseDir, std::string& error);
    void setMonitorRing(std::shared_ptr<daw::audio::SampleRing> ring);
    bool openEditorFor(int64_t trackId, int64_t effectId, void* parentHwnd, std::string& error);
    bool capturePluginStateFor(int64_t trackId, int64_t effectId, std::string& outBase64, std::string& error);
    std::vector<float> trackPeaksSnapshot();
    // Fase 2B.5: niveles reales por nodo de routing y estado del motor.
    std::vector<RoutingLevelSnapshot> routingLevelsSnapshot();
    std::string routingEngineInfoJson() const;
    std::string routingLevelsJson();
    // Fase 2B.6: telemetria real de FX Grid.
    std::string fxGridEngineInfoJson() const;
    std::string fxGridLevelsJson();
    void resetMeters();
    // Pico REAL del stream entregado a WASAPI en el ultimo bloque; solo muestras
    // realmente renderizadas (sin cola obsoleta) y a cero en stopPlayback().
    float outputPeak() const { return outputPeak_.load(std::memory_order_relaxed); }
    bool closeEditorFor(int64_t trackId, int64_t effectId);
    bool ready() const { return ready_.load(std::memory_order_acquire); }
    std::string deviceName() const { std::lock_guard<std::mutex> lk(mutex_); return deviceName_; }
    int sampleRate() const { return sampleRate_.load(std::memory_order_acquire); }
    int channels() const { return channels_.load(std::memory_order_acquire); }
    std::string lastError() const { std::lock_guard<std::mutex> lk(mutex_); return lastError_; }

    // Optional editor-thread runner (e.g. Qt GUI thread) used to close/delete
    // retired renderers and their native plugin windows on the creating thread.
    void setEditorTaskRunner(EditorTaskRunner runner);

private:
    void threadMain(int deviceIndex);
    void retireRenderer(BlockRenderer* renderer, bool waitForRunner);
    void flushPendingCleanup();
    void cleanupAllRenderersAfterStop();
    bool pushFadeReclaimed(BlockRenderer* renderer) noexcept;
    BlockRenderer* popFadeReclaimed() noexcept;
    void drainCompletedFades();
    bool publishHotParameters(const daw::core::Project& project);

    mutable std::mutex mutex_;
    std::shared_ptr<SampleRing> monitorRing_;
    bool monitorDirty_ = false;
    std::string deviceName_;
    std::string lastError_;
    mutable std::mutex apiMutex_;
    std::mutex publishMutex_; // serializes publish on the control thread
    BlockRenderer* apiRenderer_ = nullptr; // latest published renderer (API/editor access)
    SnapshotChannel<BlockRenderer> channel_;
    std::mutex runnerMutex_;
    EditorTaskRunner editorRunner_;
    std::vector<BlockRenderer*> pendingCleanup_; // control thread only
    // Fase 2B.5: transiciones de topologia con crossfade acotado y reclamacion.
    daw::core::Project apiProject_;
    bool hasApiProject_ = false;
    std::vector<BlockRenderer*> pendingCrossfade_; // control: retirados esperando fin de fade
    static constexpr uint32_t kFadeQueueCapacity = 256;
    std::array<std::atomic<BlockRenderer*>, kFadeQueueCapacity> fadeQueue_{};
    std::atomic<uint32_t> fadeQueueHead_{0};
    std::atomic<uint32_t> fadeQueueTail_{0};
    std::atomic<uint64_t> fullPublications_{0};
    std::atomic<uint64_t> hotParameterUpdates_{0};
    std::atomic<uint64_t> topologyTransitions_{0};
    std::atomic<uint64_t> retiredAfterFade_{0};
    std::atomic<uint64_t> callbacks_{0};
    std::atomic<uint64_t> callbackOverruns_{0};
    std::atomic<double> lastCallbackUs_{0.0};
    std::atomic<double> maxCallbackUs_{0.0};
    std::atomic<double> callbackBudgetUs_{0.0};
    std::atomic<int64_t> lastOutputLatencySamples_{0};
    std::atomic<int> activeFadeFrames_{0};

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> ready_{false};
    std::atomic<bool> failed_{false};
    std::atomic<bool> playing_{false};
    std::atomic<int64_t> positionSamples_{0};
    std::atomic<int64_t> seekRequest_{-1};
    std::atomic<int> sampleRate_{0};
    std::atomic<int> channels_{0};
    std::atomic<float> outputPeak_{0.0f};
    std::atomic<bool> stopRequested_{false};
};

} // namespace daw::audio
