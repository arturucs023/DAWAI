#pragma once
// Recording Engine (Fase 2): captura WASAPI en hilo propio -> anillo lock-free
// -> hilo escritor a WAV temporal. Al parar, la toma se publica con rename
// (nunca sobrescribe una toma anterior). El anillo alimenta también la
// monitorización en el BlockRenderer de reproducción.
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace daw::audio {

// Anillo SPSC de frames interleaved (un productor, un consumidor).
class SampleRing {
public:
    SampleRing(int64_t capacityFrames, int channels)
        : capacityFrames_(capacityFrames), channels_(channels),
          buf_(static_cast<size_t>(std::max<int64_t>(1, capacityFrames)) * static_cast<size_t>(std::max(1, channels)), 0.0f) {}
    int channels() const { return channels_; }
    int64_t capacityFrames() const { return capacityFrames_; }
    int64_t availableFrames() const {
        int64_t h = head_.load(std::memory_order_acquire);
        int64_t t = tail_.load(std::memory_order_acquire);
        return h - t;
    }
    int64_t droppedFrames() const { return dropped_.load(std::memory_order_relaxed); }
    // Productor (hilo de captura). Devuelve frames descartados por lleno.
    int64_t push(const float* interleaved, int64_t frames);
    // Consumidor (hilo escritor o audio): lee hasta `frames` y rellena el
    // resto con ceros si está vacío. Convierte a 2 canales (o 1 si destCh=1).
    int64_t read(float* dst, int64_t frames, int dstChannels);
    void clear() {
        head_.store(0, std::memory_order_relaxed);
        tail_.store(0, std::memory_order_relaxed);
        dropped_.store(0, std::memory_order_relaxed);
        std::fill(buf_.begin(), buf_.end(), 0.0f);
    }
private:
    int64_t capacityFrames_;
    int channels_;
    std::vector<float> buf_;
    std::atomic<int64_t> head_{0};
    std::atomic<int64_t> tail_{0};
    std::atomic<int64_t> dropped_{0};
};

struct InputDeviceInfo {
    int index = -1;
    std::string name;
};

std::vector<InputDeviceInfo> enumerateInputDevices(const std::string& errorOut = "");

class RecordingEngine {
public:
    RecordingEngine();
    ~RecordingEngine();
    RecordingEngine(const RecordingEngine&) = delete;
    RecordingEngine& operator=(const RecordingEngine&) = delete;

    // deviceIndex -1 = entrada por defecto. channelsOut 1|2 (mezcla del resto).
    bool start(int deviceIndex, int channelsOut, const std::string& tempWavPath, std::string& error);
    // Para y publica el WAV temporal (patch de cabecera). Devuelve frames escritos.
    bool stop(int64_t& framesWritten, std::string& error);
    void cancel(); // para y borra el temporal

    bool running() const { return running_.load(std::memory_order_acquire); }
    int64_t framesWritten() const { return framesWritten_.load(std::memory_order_acquire); }
    int sampleRate() const { return sampleRate_.load(std::memory_order_acquire); }
    std::string deviceName() const { std::lock_guard<std::mutex> lk(mutex_); return deviceName_; }
    std::string lastError() const { std::lock_guard<std::mutex> lk(mutex_); return lastError_; }
    std::shared_ptr<SampleRing> ring() const { return ring_; }

private:
    void captureThreadMain(int deviceIndex);
    void writerThreadMain();
    void setError(const std::string& e) { std::lock_guard<std::mutex> lk(mutex_); lastError_ = e; }

    std::shared_ptr<SampleRing> ring_;
    std::thread captureThread_;
    std::thread writerThread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};
    std::atomic<int64_t> framesWritten_{0};
    std::atomic<int> sampleRate_{0};
    std::atomic<int> channelsOut_{2};
    std::string tempPath_;
    std::string deviceName_;
    std::string inputDeviceId_;
    mutable std::mutex mutex_;
    std::string lastError_;
    void* captureEventHandle_ = nullptr; // HANDLE opaco para despertar el hilo
};

} // namespace daw::audio
