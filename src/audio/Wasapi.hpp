#pragma once
// Motor de reproducción en vivo vía WASAPI (modo compartido, event-driven).
// El hilo de audio solo renderiza bloques desde un BlockRenderer inmutable
// publicado por el hilo de control; no abre archivos, no parsea JSON ni pide IA.
#include "audio/Render.hpp"
#include "core/Project.hpp"
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace daw::audio {

std::vector<std::string> enumerateOutputDevices();

class WasapiEngine {
public:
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

    // Publica un snapshot nuevo del proyecto (reconstruye eventos en el hilo llamante).
    bool publish(const daw::core::Project& project, const std::string& baseDir, std::string& error);
    void setMonitorRing(std::shared_ptr<daw::audio::SampleRing> ring);
    bool openEditorFor(int64_t trackId, int64_t effectId, void* parentHwnd, std::string& error);
    bool capturePluginStateFor(int64_t trackId, int64_t effectId, std::string& outBase64, std::string& error);
    std::vector<float> trackPeaksSnapshot();
    // Pico REAL del stream entregado a WASAPI en el ultimo bloque (para el
    // medidor de salida de la GUI: no se calcula del snapshot del proyecto).
    float outputPeak() const { return outputPeak_.load(std::memory_order_relaxed); }
    bool closeEditorFor(int64_t trackId, int64_t effectId);
    bool ready() const { return ready_.load(std::memory_order_acquire); }
    std::string deviceName() const { std::lock_guard<std::mutex> lk(mutex_); return deviceName_; }
    int sampleRate() const { return sampleRate_.load(std::memory_order_acquire); }
    int channels() const { return channels_.load(std::memory_order_acquire); }
    std::string lastError() const { std::lock_guard<std::mutex> lk(mutex_); return lastError_; }

private:
    void threadMain(int deviceIndex);
    std::shared_ptr<BlockRenderer> currentRenderer(const daw::core::Project* fallback);
    daw::core::Project fallbackProject_;
    std::string fallbackBaseDir_;

    mutable std::mutex mutex_;
    std::shared_ptr<BlockRenderer> published_;
    bool rendererDirty_ = true;
    std::shared_ptr<SampleRing> monitorRing_;
    bool monitorDirty_ = false;
    std::string deviceName_;
    std::string lastError_;
    std::string baseDirForPublish_;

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
