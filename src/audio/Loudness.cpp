#include "audio/Loudness.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace daw::audio {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kNegInf = -std::numeric_limits<double>::infinity();

struct Biquad {
    double b0, b1, b2, a1, a2;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    double process(double x) {
        double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        return y;
    }
};

// Coeficientes K-weighting para una frecuencia de muestreo dada.
// Parámetros de la parametrización inversa (libebur128/FFmpeg ebur128):
//  pre-filtro (estantería): f0=1681.974450955533 Hz, G=3.999843853973347 dB, Q=0.7071752369554196
//  RLB (paso-alto):         f0=38.13547087602444 Hz, Q=0.5003270373238773
Biquad makePreFilter(int sr) {
    const double f0 = 1681.974450955533;
    const double G = 3.999843853973347;
    const double Q = 0.7071752369554196;
    double K = std::tan(kPi * f0 / sr);
    double Vh = std::pow(10.0, G / 20.0);
    double Vb = std::pow(Vh, 0.4996667741545416);
    double a0 = 1.0 + K / Q + K * K;
    return Biquad{(Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0,
                  (Vh - Vb * K / Q + K * K) / a0, 2.0 * (K * K - 1.0) / a0,
                  (1.0 - K / Q + K * K) / a0, 0, 0, 0, 0};
}
Biquad makeRlbFilter(int sr) {
    const double f0 = 38.13547087602444;
    const double Q = 0.5003270373238773;
    double K = std::tan(kPi * f0 / sr);
    double a0 = 1.0 + K / Q + K * K;
    return Biquad{1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0, 0, 0, 0, 0};
}

double channelWeight(int ch) {
    // ITU-R BS.1770: L/R/C = 1; surrounds (Ls/Rs) = 1.41; resto = 1.
    if (ch == 3 || ch == 4) return 1.41;
    return 1.0;
}

double loudnessFromMeanSquare(double ms) {
    if (!(ms > 0)) return kNegInf;
    return -0.691 + 10.0 * std::log10(ms);
}

// Valores de loudness por bloque para una ventana dada; si la señal es más
// corta que la ventana se devuelve un único bloque con toda la señal.
std::vector<double> blockLoudnesses(const std::vector<double>& prefix, int64_t frames,
                                    int64_t winSamples, int64_t hopSamples) {
    std::vector<double> out;
    if (frames <= 0) return out;
    if (frames < winSamples) {
        out.push_back(loudnessFromMeanSquare(prefix[static_cast<size_t>(frames)] / static_cast<double>(frames)));
        return out;
    }
    for (int64_t start = 0; start + winSamples <= frames; start += hopSamples) {
        double sum = prefix[static_cast<size_t>(start + winSamples)] - prefix[static_cast<size_t>(start)];
        out.push_back(loudnessFromMeanSquare(sum / static_cast<double>(winSamples)));
    }
    return out;
}

double gatedIntegrated(const std::vector<double>& blocks400) {
    // Puerta absoluta: -70 LUFS.
    std::vector<double> kept;
    double sum = 0;
    for (double b : blocks400) {
        if (b > -70.0 && std::isfinite(b)) { kept.push_back(b); sum += std::pow(10.0, (b + 0.691) / 10.0); }
    }
    if (kept.empty() || sum <= 0) return kNegInf;
    double ungated = loudnessFromMeanSquare(sum / static_cast<double>(kept.size()));
    // Puerta relativa: -10 LU bajo la media no-gateada.
    double relThresh = ungated - 10.0;
    double sum2 = 0;
    size_t n2 = 0;
    for (double b : blocks400) {
        if (b > -70.0 && b > relThresh && std::isfinite(b)) {
            sum2 += std::pow(10.0, (b + 0.691) / 10.0);
            ++n2;
        }
    }
    if (n2 == 0) return ungated;
    return loudnessFromMeanSquare(sum2 / static_cast<double>(n2));
}

double percentile(std::vector<double> values, double p) {
    if (values.empty()) return 0;
    std::sort(values.begin(), values.end());
    double idx = p * static_cast<double>(values.size() - 1);
    size_t lo = static_cast<size_t>(idx);
    size_t hi = std::min(values.size() - 1, lo + 1);
    double frac = idx - static_cast<double>(lo);
    return values[lo] + (values[hi] - values[lo]) * frac;
}

double sinc(double x) {
    if (std::fabs(x) < 1e-12) return 1.0;
    return std::sin(kPi * x) / (kPi * x);
}

} // namespace

LoudnessResult measureLoudness(const float* samples, int64_t frames, int channels, int sampleRate,
                               const std::atomic<bool>* cancelRequested) {
    LoudnessResult r;
    if (frames <= 0 || channels <= 0 || sampleRate <= 0 || samples == nullptr) return r;

    // 1) Ponderación K por canal y energía instantánea ponderada por muestra.
    std::vector<Biquad> pre, rlb;
    for (int c = 0; c < channels; ++c) { pre.push_back(makePreFilter(sampleRate)); rlb.push_back(makeRlbFilter(sampleRate)); }
    std::vector<double> power(static_cast<size_t>(frames) + 1, 0.0); // prefijo
    double samplePeak = 0;
    for (int64_t f = 0; f < frames; ++f) {
        if (cancelRequested && (f % 48000 == 0) && cancelRequested->load(std::memory_order_relaxed)) {
            r.cancelled = true;
            return r;
        }
        double acc = 0;
        for (int c = 0; c < channels; ++c) {
            double x = samples[static_cast<size_t>(f) * static_cast<size_t>(channels) + static_cast<size_t>(c)];
            samplePeak = std::max(samplePeak, std::fabs(x));
            double y = rlb[static_cast<size_t>(c)].process(pre[static_cast<size_t>(c)].process(x));
            acc += channelWeight(c) * y * y;
        }
        power[static_cast<size_t>(f) + 1] = power[static_cast<size_t>(f)] + acc;
    }

    const int64_t hop = std::max<int64_t>(1, sampleRate / 10);
    const int64_t win400 = std::max<int64_t>(1, static_cast<int64_t>(std::llround(0.400 * sampleRate)));
    const int64_t win3000 = std::max<int64_t>(win400, static_cast<int64_t>(std::llround(3.0 * sampleRate)));

    std::vector<double> b400 = blockLoudnesses(power, frames, win400, hop);
    std::vector<double> b3000 = blockLoudnesses(power, frames, win3000, hop);

    r.integratedLufs = gatedIntegrated(b400);
    r.hasSignal = std::isfinite(r.integratedLufs);

    auto finiteMax = [](const std::vector<double>& v) {
        double m = kNegInf;
        for (double x : v) if (std::isfinite(x)) m = std::max(m, x);
        return m;
    };
    r.momentaryMaxLufs = finiteMax(b400);
    r.shortTermMaxLufs = finiteMax(b3000);

    // 2) Loudness Range (EBU Tech 3342): gating absoluto + relativo a
    //    integrado-20 sobre los valores de corto plazo; P95-P10.
    if (r.hasSignal && !b3000.empty()) {
        double rel = r.integratedLufs - 20.0;
        std::vector<double> kept;
        for (double b : b3000)
            if (std::isfinite(b) && b > -70.0 && b > rel) kept.push_back(b);
        if (kept.size() >= 2) r.loudnessRangeLu = percentile(kept, 0.95) - percentile(kept, 0.10);
    }

    // 3) True peak: sobremuestreo 4x con sinc ventaneado (Blackman), por canal.
    // Interpolación fraccionaria estándar: y(t) = Σ x[j]·sinc(t-j)·w(t-j),
    // con soporte |t-j| < 16 muestras de entrada.
    double tp = samplePeak;
    const int halfTaps = 16;
    for (int c = 0; c < channels; ++c) {
        if (cancelRequested && cancelRequested->load(std::memory_order_relaxed)) {
            r.cancelled = true;
            return r;
        }
        auto sampleAt = [&](int64_t i) -> double {
            if (i < 0 || i >= frames) return 0.0;
            return samples[static_cast<size_t>(i) * static_cast<size_t>(channels) + static_cast<size_t>(c)];
        };
        for (int64_t f = 0; f < frames; ++f) {
            if (cancelRequested && (f % 48000 == 0) && cancelRequested->load(std::memory_order_relaxed)) {
                r.cancelled = true;
                return r;
            }
            for (int ph = 1; ph <= 3; ++ph) {
                double t = static_cast<double>(f) + ph * 0.25;
                double acc = 0;
                int64_t center = static_cast<int64_t>(std::floor(t));
                for (int64_t j = center - halfTaps + 1; j <= center + halfTaps; ++j) {
                    double d = t - static_cast<double>(j);
                    if (std::fabs(d) >= halfTaps) continue;
                    double w = 0.42 + 0.5 * std::cos(kPi * d / halfTaps) + 0.08 * std::cos(2 * kPi * d / halfTaps);
                    acc += sampleAt(j) * sinc(d) * w;
                }
                tp = std::max(tp, std::fabs(acc));
            }
        }
    }
    r.truePeakLinear = tp;
    r.truePeakDbTp = tp > 0 ? 20.0 * std::log10(tp) : kNegInf;
    return r;
}

} // namespace daw::audio
