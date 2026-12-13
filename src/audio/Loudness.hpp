#pragma once
// Medición de loudness ITU-R BS.1770 (gating integrado básico) + EBU Tech
// 3342 para el rango de loudness. Coeficientes K recalculados para cualquier
// frecuencia de muestreo con el método de libebur128/FFmpeg (reparametrización
// inversa de los filtros definidos a 48 kHz en BS.1770, con f0/G/Q publicados).
#include <atomic>
#include <cstdint>
#include <vector>

namespace daw::audio {

struct LoudnessResult {
    double integratedLufs = 0.0;     // -inf si no hay bloques sobre la puerta absoluta
    double momentaryMaxLufs = 0.0;   // máx. de bloques de 400 ms
    double shortTermMaxLufs = 0.0;   // máx. de bloques de 3 s
    double loudnessRangeLu = 0.0;    // P95-P10 tras gating de Tech 3342
    double truePeakLinear = 0.0;     // por canal, sobremuestreo 4x
    double truePeakDbTp = 0.0;
    bool hasSignal = false;
    bool cancelled = false;
};

// samples: interleaved, channels>=1. Orden de canales asumido L,R,C,Ls,Rs…
LoudnessResult measureLoudness(const float* samples, int64_t frames, int channels, int sampleRate,
                               const std::atomic<bool>* cancelRequested = nullptr);

} // namespace daw::audio
