#pragma once
// dawdsp - infraestructura DSP mínima y reutilizable de la Fase 2B.4.
// Sin dependencias de Qt, del modelo Project ni de plugins. Los procesadores
// reales de nodos del grafo se construyen sobre estas primitivas.
#include <cstdint>
#include <vector>

namespace daw::dsp {

inline constexpr double kPi = 3.14159265358979323846264338327950288;

double dbToLinear(double db);
double linearToDb(double linear);

// Devuelve true si el valor se sustituyó por 0 (NaN/Inf) o se aplanó un
// subnormal. No modifica muestras finitas normales (no oculta clipping ni
// crecimiento válido de la señal).
bool sanitizeSample(float& sample);

// Línea de retardo circular preasignada. prepare() puede asignar memoria;
// read/write/advance nunca asignan ni bloquean.
class DelayLine {
public:
    void prepare(int maxDelaySamples, int channels);
    void reset();
    int maxDelaySamples() const { return capacity_; }
    int channels() const { return channels_; }
    float read(int channel, int64_t delaySamples) const;
    void write(int channel, float value);
    void advance();

private:
    int capacity_ = 0;
    int channels_ = 0;
    int writePos_ = 0;
    std::vector<float> buffer_; // capacity_ * channels_, interleaved
};

class SineOscillator {
public:
    void prepare(double sampleRate, double initialPhaseCycles = 0.0);
    void reset();
    float next(double frequencyHz);
    double phase() const { return phase_; }

private:
    double sampleRate_ = 48000.0;
    double phase_ = 0.0;
    double initialPhase_ = 0.0;
};

// Suavizado exponencial de un parámetro real por muestra. Es la primitiva que
// usa el Parameter Runtime para parámetros con smoothingMs > 0.
class SmoothedValue {
public:
    void configure(double sampleRate, double smoothingMs);
    void reset(double value);
    double current() const { return current_; }
    double process(double target);

private:
    double alpha_ = 1.0;
    double current_ = 0.0;
    bool primed_ = false;
};

struct BlockMetrics {
    double peak = 0.0;
    double sumSquares = 0.0;
    uint64_t samples = 0;
    uint64_t nonFinite = 0;
};

// Recorre un bloque interleaved. No asigna memoria. No modifica la señal.
BlockMetrics measureBlock(const float* samples, int frames, int channels);

} // namespace daw::dsp
