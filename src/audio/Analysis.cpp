#include "Analysis.hpp"
#include "audio/Loudness.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <vector>

namespace daw::audio {
namespace {

void fft(std::vector<std::complex<double>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        double ang = -2.0 * std::numbers::pi / static_cast<double>(len);
        std::complex<double> wn(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0, 0.0);
            for (size_t k = 0; k < len / 2; ++k) {
                std::complex<double> u = a[i + k];
                std::complex<double> v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wn;
            }
        }
    }
}

} // namespace

WavAnalysis analyzeWav(const std::string& path, const std::atomic<bool>* cancelRequested, bool* cancelledOut) {
    WavAnalysis r;
    WavData w;
    std::string err;
    if (!readWav(path, w, err)) { r.error = err; return r; }
    r.sampleRate = w.sampleRate;
    r.channels = w.channels;
    r.frames = w.frames();
    r.durationSeconds = w.durationSeconds();
    if (r.frames == 0 || w.channels == 0) { r.ok = true; return r; }

    double sumSq = 0.0;
    int64_t clipped = 0;
    int64_t silentFrames = 0;
    std::vector<double> mono;
    mono.reserve(static_cast<size_t>(r.frames));
    for (int64_t f = 0; f < r.frames; ++f) {
        double frameAbs = 0.0;
        double mix = 0.0;
        for (int c = 0; c < w.channels; ++c) {
            double s = w.samples[static_cast<size_t>(f) * static_cast<size_t>(w.channels) + static_cast<size_t>(c)];
            double a = std::fabs(s);
            frameAbs = std::max(frameAbs, a);
            if (a > r.peak) r.peak = a;
            if (a >= 0.999) ++clipped;
            sumSq += s * s;
            mix += s / w.channels;
        }
        if (frameAbs < 0.001) ++silentFrames;
        mono.push_back(mix);
    }
    r.clippedSamples = clipped;
    r.silenceRatio = static_cast<double>(silentFrames) / static_cast<double>(r.frames);
    r.rms = std::sqrt(sumSq / static_cast<double>(w.samples.size()));
    r.peakDbfs = r.peak > 0 ? 20.0 * std::log10(r.peak) : -120.0;
    r.rmsDbfs = r.rms > 0 ? 20.0 * std::log10(r.rms) : -120.0;
    // Loudness BS.1770 real (ponderación K + gating) y true peak 4x.
    {
        LoudnessResult lr = measureLoudness(w.samples.data(), r.frames, w.channels, w.sampleRate, cancelRequested);
        if (cancelledOut) *cancelledOut = lr.cancelled;
        if (lr.cancelled) { r.error = "cancelled"; r.ok = false; return r; }
        r.loudnessIntegratedLufs = lr.integratedLufs;
        r.loudnessEstimateLufs = lr.integratedLufs; // compatibilidad de campo
        r.loudnessMomentaryMaxLufs = lr.momentaryMaxLufs;
        r.loudnessShortTermMaxLufs = lr.shortTermMaxLufs;
        r.loudnessRangeLu = lr.loudnessRangeLu;
        r.truePeakDbTp = lr.truePeakDbTp;
    }

    // Pico espectral: FFT (tamaño potencia de 2 <= 16384) con Hann sobre el inicio.
    size_t fftSize = 1024;
    while (fftSize * 2 <= mono.size() && fftSize < 16384) fftSize *= 2;
    if (mono.size() >= 64) {
        std::vector<std::complex<double>> buf(fftSize);
        for (size_t i = 0; i < fftSize && i < mono.size(); ++i) {
            double hann = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(fftSize - 1));
            buf[i] = mono[i] * hann;
        }
        fft(buf);
        double bestMag = -1;
        size_t bestBin = 0;
        for (size_t k = 1; k < fftSize / 2; ++k) {
            double mag = std::abs(buf[k]);
            double freq = static_cast<double>(k) * r.sampleRate / static_cast<double>(fftSize);
            if (freq < 20.0) continue;
            if (mag > bestMag) { bestMag = mag; bestBin = k; }
        }
        r.dominantFrequencyHz = static_cast<double>(bestBin) * r.sampleRate / static_cast<double>(fftSize);
    }
    r.ok = true;
    return r;
}

} // namespace daw::audio
