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

StereoAnalysis analyzeStereo(const std::string& path) {
    StereoAnalysis r;
    WavData w;
    std::string err;
    if (!readWav(path, w, err)) { r.error = err; return r; }
    if (w.channels < 2 || w.frames() == 0) { r.error = "se requiere audio estereo"; return r; }
    double sumL = 0, sumR = 0, sumLL = 0, sumRR = 0, sumLR = 0, eMid = 0, eSide = 0;
    int64_t n = w.frames();
    for (int64_t i = 0; i < n; ++i) {
        double l = w.samples[static_cast<size_t>(i) * 2];
        double rr = w.samples[static_cast<size_t>(i) * 2 + 1];
        sumL += l; sumR += rr;
        sumLL += l * l; sumRR += rr * rr; sumLR += l * rr;
        double mid = (l + rr) * 0.5, side = (l - rr) * 0.5;
        eMid += mid * mid;
        eSide += side * side;
    }
    double meanL = sumL / static_cast<double>(n), meanR = sumR / static_cast<double>(n);
    double cov = sumLR / static_cast<double>(n) - meanL * meanR;
    double varL = sumLL / static_cast<double>(n) - meanL * meanL;
    double varR = sumRR / static_cast<double>(n) - meanR * meanR;
    double denom = std::sqrt(std::max(0.0, varL) * std::max(0.0, varR));
    r.correlation = denom > 1e-12 ? cov / denom : 0.0;
    r.midEnergyDb = eMid > 0 ? 10.0 * std::log10(eMid / static_cast<double>(n)) : -120.0;
    r.sideEnergyDb = eSide > 0 ? 10.0 * std::log10(eSide / static_cast<double>(n)) : -120.0;
    r.widthRatio = eMid > 0 ? eSide / eMid : 0.0;
    r.frames = n;
    r.ok = true;
    return r;
}

std::vector<double> detectTransients(const WavData& w, double thresholdRatio) {
    std::vector<double> times;
    if (w.sampleRate <= 0 || w.frames() < 1024) return times;
    const int win = 1024, hop = 256;
    int64_t frames = w.frames();
    std::vector<double> nov;
    std::vector<double> energies;
    double prevE = 0;
    for (int64_t start = 0; start + win <= frames; start += hop) {
        double e = 0;
        for (int i = 0; i < win; ++i) {
            double acc = 0;
            for (int c = 0; c < w.channels; ++c)
                acc += w.samples[static_cast<size_t>(start + i) * static_cast<size_t>(w.channels) + static_cast<size_t>(c)];
            double m = acc / std::max(1, w.channels);
            e += m * m;
        }
        e /= win;
        energies.push_back(e);
        nov.push_back(std::max(0.0, e - prevE));
        prevE = e;
    }
    if (nov.empty()) return times;
    double mean = 0;
    for (double v : nov) mean += v;
    mean /= static_cast<double>(nov.size());
    double thr = std::max(1e-12, mean * thresholdRatio);
    int64_t minGap = w.sampleRate / 50; // 20 ms
    double lastTime = -1.0;
    for (size_t i = 1; i + 1 < nov.size(); ++i) {
        if (nov[i] > thr && nov[i] >= nov[i - 1] && nov[i] >= nov[i + 1]) {
            double t = (static_cast<double>(i) * hop + win / 2.0) / w.sampleRate;
            if (t - lastTime >= static_cast<double>(minGap) / w.sampleRate) {
                times.push_back(t);
                lastTime = t;
            }
        }
    }
    return times;
}

} // namespace daw::audio
