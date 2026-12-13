#include "audio/TimeStretch.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace daw::audio {
namespace {

using Cplx = std::complex<double>;
constexpr double kPi = 3.14159265358979323846;

void fft(std::vector<Cplx>& a, bool inverse) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        double ang = 2.0 * kPi / static_cast<double>(len) * (inverse ? 1.0 : -1.0);
        Cplx wlen(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            Cplx w(1.0, 0.0);
            for (size_t j = 0; j < len / 2; ++j) {
                Cplx u = a[i + j];
                Cplx v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }
    if (inverse)
        for (auto& x : a) x /= static_cast<double>(n);
}

std::vector<float> stretchChannel(const std::vector<float>& in, double factor) {
    const int N = 2048;
    const int Ha = N / 4;
    if (factor == 1.0 || in.empty()) return in;
    std::vector<double> win(static_cast<size_t>(N));
    for (int i = 0; i < N; ++i) win[static_cast<size_t>(i)] = 0.5 - 0.5 * std::cos(2.0 * kPi * i / (N - 1));
    size_t padded = in.size() < static_cast<size_t>(N) ? static_cast<size_t>(N) : in.size();
    padded += Ha;
    std::vector<double> sig(padded, 0.0);
    std::copy(in.begin(), in.end(), sig.begin());
    size_t inFrames = 1 + (padded - static_cast<size_t>(N)) / static_cast<size_t>(Ha);
    std::vector<std::vector<double>> mag(inFrames, std::vector<double>(static_cast<size_t>(N / 2 + 1)));
    std::vector<std::vector<double>> phase(inFrames, std::vector<double>(static_cast<size_t>(N / 2 + 1)));
    std::vector<Cplx> buf(static_cast<size_t>(N));
    for (size_t f = 0; f < inFrames; ++f) {
        for (int i = 0; i < N; ++i)
            buf[static_cast<size_t>(i)] = std::complex<double>(sig[f * static_cast<size_t>(Ha) + static_cast<size_t>(i)] * win[static_cast<size_t>(i)], 0.0);
        fft(buf, false);
        for (int b = 0; b <= N / 2; ++b) {
            const Cplx& c = buf[static_cast<size_t>(b)];
            mag[f][static_cast<size_t>(b)] = std::abs(c);
            phase[f][static_cast<size_t>(b)] = std::arg(c);
        }
    }
    size_t outFrames = static_cast<size_t>(std::ceil(static_cast<double>(inFrames) * factor));
    if (outFrames == 0) return {};
    double expected = 2.0 * kPi * static_cast<double>(Ha) / static_cast<double>(N);
    std::vector<double> outPhase(static_cast<size_t>(N / 2 + 1), 0.0);
    std::vector<double> acc(outFrames * static_cast<size_t>(Ha) + static_cast<size_t>(N), 0.0);
    std::vector<double> wsum(acc.size(), 0.0);
    std::vector<Cplx> obuf(static_cast<size_t>(N));
    // Hop de sintesis = Ha: los frames de salida se colocan cada Ha muestras;
    // la duracion crece porque hay inFrames*factor frames (inPos avanza 1/factor).
    double Hs = static_cast<double>(Ha);
    for (size_t outF = 0; outF < outFrames; ++outF) {
        double inPos = static_cast<double>(outF) / factor;
        size_t inF = static_cast<size_t>(std::floor(inPos));
        double frac = inPos - static_cast<double>(inF);
        size_t inF2 = std::min(inFrames - 1, inF + 1);
        for (int b = 0; b <= N / 2; ++b) {
            size_t bb = static_cast<size_t>(b);
            double m = mag[inF][bb] * (1.0 - frac) + mag[inF2][bb] * frac;
            double dphi;
            if (outF == 0) {
                dphi = 0.0;
                outPhase[bb] = phase[inF][bb];
            } else {
                double dp = phase[inF2][bb] - phase[inF][bb] - expected;
                dp = dp - 2.0 * kPi * std::round(dp / (2.0 * kPi));
                // Avance de fase completo por frame de sintesis (separados Ha
                // muestras): conserva la frecuencia original.
                dphi = expected + dp;
                outPhase[bb] += dphi;
            }
            double ang = outPhase[bb];
            obuf[bb] = std::complex<double>(m * std::cos(ang), m * std::sin(ang));
            if (b > 0 && b < N / 2) obuf[static_cast<size_t>(N - b)] = std::conj(obuf[bb]);
        }
        fft(obuf, true);
        size_t base = static_cast<size_t>(std::llround(static_cast<double>(outF) * Hs));
        for (int i = 0; i < N; ++i) {
            size_t pos = base + static_cast<size_t>(i);
            if (pos >= acc.size()) break;
            double wsample = obuf[static_cast<size_t>(i)].real() * win[static_cast<size_t>(i)];
            acc[pos] += wsample;
            wsum[pos] += win[static_cast<size_t>(i)] * win[static_cast<size_t>(i)];
        }
    }
    size_t want = static_cast<size_t>(std::llround(static_cast<double>(in.size()) * factor));
    std::vector<float> out(want);
    for (size_t i = 0; i < want && i < acc.size(); ++i) {
        double denom = wsum[i] > 1e-9 ? wsum[i] : 1.0;
        // La ventana Hann solapada al 75% suma ~1.5 en el interior; normalizamos por su envolvente.
        out[i] = static_cast<float>(acc[i] / denom * 1.0);
    }
    return out;
}

std::vector<float> resampleLinear(const std::vector<float>& in, double ratio) {
    // ratio>1: mas larga (pitch baja); ratio<1: mas corta (pitch sube).
    if (in.empty() || ratio == 1.0) return in;
    size_t outN = static_cast<size_t>(std::llround(static_cast<double>(in.size()) * ratio));
    std::vector<float> out(outN);
    for (size_t i = 0; i < outN; ++i) {
        double pos = static_cast<double>(i) / ratio;
        size_t i0 = static_cast<size_t>(std::floor(pos));
        if (i0 + 1 >= in.size()) {
            out[i] = in.back();
        } else {
            double fr = pos - static_cast<double>(i0);
            out[i] = static_cast<float>(in[i0] * (1.0 - fr) + in[i0 + 1] * fr);
        }
    }
    return out;
}

} // namespace

bool stretchWav(const WavData& in, double tempoFactor, int pitchSemitones, WavData& out, std::string& error) {
    if (in.sampleRate <= 0 || in.channels <= 0 || in.samples.empty()) {
        error = "entrada invalida";
        return false;
    }
    if (!(tempoFactor >= 0.1 && tempoFactor <= 8.0)) {
        error = "tempoFactor fuera de 0.1..8";
        return false;
    }
    if (pitchSemitones < -24 || pitchSemitones > 24) {
        error = "pitchSemitones fuera de -24..24";
        return false;
    }
    int ch = in.channels;
    size_t frames = in.samples.size() / static_cast<size_t>(ch);
    double pitchRatio = std::pow(2.0, static_cast<double>(pitchSemitones) / 12.0);
    double stretchFactor = tempoFactor * pitchRatio;
    out = WavData{};
    out.sampleRate = in.sampleRate;
    out.channels = ch;
    // Dimensionar con la duracion destino (frames * tempoFactor), no con la de entrada.
    size_t wantFrames0 = static_cast<size_t>(std::llround(static_cast<double>(frames) * tempoFactor));
    std::vector<float> result(wantFrames0 * static_cast<size_t>(ch), 0.0f);
    for (int c = 0; c < ch; ++c) {
        std::vector<float> mono(frames);
        for (size_t i = 0; i < frames; ++i) mono[i] = in.samples[i * static_cast<size_t>(ch) + static_cast<size_t>(c)];
        std::vector<float> stretched = stretchChannel(mono, stretchFactor);
        std::vector<float> pitched = (pitchSemitones != 0) ? resampleLinear(stretched, 1.0 / pitchRatio) : stretched;
        // Recortar/ajustar a la duracion objetivo exacta (frames * tempoFactor).
        size_t want = static_cast<size_t>(std::llround(static_cast<double>(frames) * tempoFactor));
        pitched.resize(want, 0.0f);
        for (size_t i = 0; i < want; ++i) result[i * static_cast<size_t>(ch) + static_cast<size_t>(c)] = pitched[i];
    }
    // Recortar/ajustar a la duracion objetivo exacta (frames * tempoFactor).
    size_t wantFrames = static_cast<size_t>(std::llround(static_cast<double>(frames) * tempoFactor));
    result.resize(wantFrames * static_cast<size_t>(ch), 0.0f);
    out.samples = std::move(result);
    return true;
}

} // namespace daw::audio
