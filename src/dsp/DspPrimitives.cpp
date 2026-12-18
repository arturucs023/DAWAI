#include "dsp/DspPrimitives.hpp"
#include <algorithm>
#include <cmath>

namespace daw::dsp {

double dbToLinear(double db) {
    if (!std::isfinite(db)) return 0.0;
    return std::pow(10.0, db / 20.0);
}

double linearToDb(double linear) {
    if (!std::isfinite(linear) || linear <= 0.0) return -144.0;
    return 20.0 * std::log10(linear);
}

bool sanitizeSample(float& sample) {
    if (!std::isfinite(sample)) {
        sample = 0.0f;
        return true;
    }
    if (std::fpclassify(sample) == FP_SUBNORMAL) {
        sample = 0.0f;
        return true;
    }
    return false;
}

void DelayLine::prepare(int maxDelaySamples, int channels) {
    capacity_ = std::max(1, maxDelaySamples);
    channels_ = std::max(1, channels);
    buffer_.assign(static_cast<size_t>(capacity_) * static_cast<size_t>(channels_), 0.0f);
    writePos_ = 0;
}

void DelayLine::reset() {
    std::fill(buffer_.begin(), buffer_.end(), 0.0f);
    writePos_ = 0;
}

float DelayLine::read(int channel, int64_t delaySamples) const {
    if (capacity_ <= 0 || channels_ <= 0 || channel < 0 || channel >= channels_) return 0.0f;
    int d = static_cast<int>(std::clamp<int64_t>(delaySamples, 1, capacity_));
    int idx = writePos_ - d;
    if (idx < 0) idx += capacity_;
    return buffer_[static_cast<size_t>(idx) * static_cast<size_t>(channels_) + static_cast<size_t>(channel)];
}

void DelayLine::write(int channel, float value) {
    if (capacity_ <= 0 || channels_ <= 0 || channel < 0 || channel >= channels_) return;
    buffer_[static_cast<size_t>(writePos_) * static_cast<size_t>(channels_) + static_cast<size_t>(channel)] = value;
}

void DelayLine::advance() {
    if (capacity_ <= 0) return;
    ++writePos_;
    if (writePos_ >= capacity_) writePos_ = 0;
}

void SineOscillator::prepare(double sampleRate, double initialPhaseCycles) {
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    initialPhase_ = initialPhaseCycles;
    double wrapped = std::fmod(initialPhase_, 1.0);
    if (wrapped < 0.0) wrapped += 1.0;
    phase_ = wrapped;
}

void SineOscillator::reset() {
    double wrapped = std::fmod(initialPhase_, 1.0);
    if (wrapped < 0.0) wrapped += 1.0;
    phase_ = wrapped;
}

float SineOscillator::next(double frequencyHz) {
    float out = static_cast<float>(std::sin(2.0 * kPi * phase_));
    phase_ += frequencyHz / sampleRate_;
    phase_ -= std::floor(phase_);
    return out;
}

void SmoothedValue::configure(double sampleRate, double smoothingMs) {
    if (sampleRate <= 0.0 || smoothingMs <= 0.0) {
        alpha_ = 1.0;
        return;
    }
    const double tauSamples = (smoothingMs * 0.001) * sampleRate;
    alpha_ = tauSamples <= 0.0 ? 1.0 : 1.0 - std::exp(-1.0 / tauSamples);
    alpha_ = std::clamp(alpha_, 0.0, 1.0);
}

void SmoothedValue::reset(double value) {
    current_ = value;
    primed_ = true;
}

double SmoothedValue::process(double target) {
    if (!primed_ || alpha_ >= 1.0) {
        current_ = target;
        primed_ = true;
        return current_;
    }
    current_ += alpha_ * (target - current_);
    if (std::abs(target - current_) <= 1e-9 * std::max(1.0, std::abs(target))) {
        current_ = target;
    }
    return current_;
}

BlockMetrics measureBlock(const float* samples, int frames, int channels) {
    BlockMetrics m;
    if (!samples || frames <= 0 || channels <= 0) return m;
    const size_t count = static_cast<size_t>(frames) * static_cast<size_t>(channels);
    for (size_t i = 0; i < count; ++i) {
        float x = samples[i];
        if (!std::isfinite(x)) {
            ++m.nonFinite;
            continue;
        }
        if (std::fpclassify(x) == FP_SUBNORMAL) x = 0.0f;
        const double v = static_cast<double>(x);
        const double a = std::abs(v);
        if (a > m.peak) m.peak = a;
        m.sumSquares += v * v;
        ++m.samples;
    }
    return m;
}

} // namespace daw::dsp
