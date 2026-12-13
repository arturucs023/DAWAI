#pragma once
// Análisis objetivo de un WAV (Fase 7 base). Sin dependencias.
#include "audio/Wav.hpp"
#include <atomic>
#include <cstdint>
#include <string>

namespace daw::audio {

struct WavAnalysis {
    bool ok = false;
    std::string error;
    int sampleRate = 0;
    int channels = 0;
    int64_t frames = 0;
    double durationSeconds = 0.0;
    double peak = 0.0;              // lineal
    double peakDbfs = 0.0;
    double rms = 0.0;
    double rmsDbfs = 0.0;
    double loudnessEstimateLufs = 0.0; // = integrado BS.1770 (compatibilidad)
    double loudnessIntegratedLufs = 0.0;
    double loudnessMomentaryMaxLufs = 0.0;
    double loudnessShortTermMaxLufs = 0.0;
    double loudnessRangeLu = 0.0;
    double truePeakDbTp = 0.0;
    double dominantFrequencyHz = 0.0;  // pico espectral (FFT Hann, mono mix)
    double silenceRatio = 0.0;         // fracción de frames < -60 dBFS
    int64_t clippedSamples = 0;        // |x| >= 0.999
};

WavAnalysis analyzeWav(const std::string& path, const std::atomic<bool>* cancelRequested = nullptr, bool* cancelledOut = nullptr);

} // namespace daw::audio
