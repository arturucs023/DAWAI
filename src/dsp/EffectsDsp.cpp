#include "dsp/EffectsDsp.hpp"
#include <algorithm>
#include <cmath>

namespace daw::dsp {
namespace {

struct Coeffs { double b0, b1, b2, a1, a2; };

Coeffs normalize(double b0, double b1, double b2, double a0, double a1, double a2) {
    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}
Coeffs peakingCoeffs(double f, double gainDb, double q, double sr) {
    double A = std::pow(10.0, gainDb / 40.0);
    double w = 2 * kPi * f / sr;
    double alpha = std::sin(w) / (2 * q);
    double cw = std::cos(w);
    return normalize(1 + alpha * A, -2 * cw, 1 - alpha * A, 1 + alpha / A, -2 * cw, 1 - alpha / A);
}
Coeffs highpassCoeffs(double f, double q, double sr) {
    double w = 2 * kPi * f / sr;
    double alpha = std::sin(w) / (2 * q);
    double cw = std::cos(w);
    return normalize((1 + cw) / 2, -(1 + cw), (1 + cw) / 2, 1 + alpha, -2 * cw, 1 - alpha);
}
Coeffs lowpassCoeffs(double f, double q, double sr) {
    double w = 2 * kPi * f / sr;
    double alpha = std::sin(w) / (2 * q);
    double cw = std::cos(w);
    return normalize((1 - cw) / 2, 1 - cw, (1 - cw) / 2, 1 + alpha, -2 * cw, 1 - alpha);
}
Coeffs bandpassCoeffs(double f, double q, double sr) {
    double w = 2 * kPi * f / sr;
    double alpha = std::sin(w) / (2 * q);
    double cw = std::cos(w);
    return normalize(alpha, 0.0, -alpha, 1 + alpha, -2 * cw, 1 - alpha);
}
Coeffs notchCoeffs(double f, double q, double sr) {
    double w = 2 * kPi * f / sr;
    double alpha = std::sin(w) / (2 * q);
    double cw = std::cos(w);
    return normalize(1.0, -2 * cw, 1.0, 1 + alpha, -2 * cw, 1 - alpha);
}
Coeffs lowShelfCoeffs(double f, double gainDb, double q, double sr) {
    double A = std::pow(10.0, gainDb / 40.0);
    double w = 2 * kPi * f / sr;
    double cw = std::cos(w);
    double sw = std::sin(w);
    double alpha = sw / (2 * q);
    double sqrtA2a = 2 * std::sqrt(A) * alpha;
    return normalize(A * ((A + 1) - (A - 1) * cw + sqrtA2a),
                     2 * A * ((A - 1) - (A + 1) * cw),
                     A * ((A + 1) - (A - 1) * cw - sqrtA2a),
                     (A + 1) + (A - 1) * cw + sqrtA2a,
                     -2 * ((A - 1) + (A + 1) * cw),
                     (A + 1) + (A - 1) * cw - sqrtA2a);
}
Coeffs highShelfCoeffs(double f, double gainDb, double q, double sr) {
    double A = std::pow(10.0, gainDb / 40.0);
    double w = 2 * kPi * f / sr;
    double cw = std::cos(w);
    double sw = std::sin(w);
    double alpha = sw / (2 * q);
    double sqrtA2a = 2 * std::sqrt(A) * alpha;
    return normalize(A * ((A + 1) + (A - 1) * cw + sqrtA2a),
                     -2 * A * ((A - 1) + (A + 1) * cw),
                     A * ((A + 1) + (A - 1) * cw - sqrtA2a),
                     (A + 1) - (A - 1) * cw + sqrtA2a,
                     2 * ((A - 1) - (A + 1) * cw),
                     (A + 1) - (A - 1) * cw - sqrtA2a);
}
Coeffs toCoeffs(const BiquadState& s) { return {s.b0, s.b1, s.b2, s.a1, s.a2}; }
BiquadState toState(const Coeffs& c) {
    BiquadState s;
    s.b0 = c.b0; s.b1 = c.b1; s.b2 = c.b2; s.a1 = c.a1; s.a2 = c.a2;
    return s;
}
double dbToLin(double db) { return std::pow(10.0, db / 20.0); }
double getP(const std::map<std::string, double>& p, const char* key, double dflt) {
    auto it = p.find(key);
    return it == p.end() ? dflt : it->second;
}
void zeroBiquad(BiquadState& b) { b.x1 = b.x2 = b.y1 = b.y2 = 0; }

// ============================================================================
// EQ (parametric, 4 bandas + HP/LP)
// ============================================================================
class EqDsp final : public EffectProcessor {
public:
    explicit EqDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "eq"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
        ensureChannels(std::max(1, channels));
        dirty_ = true;
    }
    void configure(const std::map<std::string, double>& in) override {
        hpFreq_ = getP(in, "hpFreq", 0);
        lpFreq_ = getP(in, "lpFreq", 0);
        static const char* fk[4] = {"f1", "f2", "f3", "f4"};
        static const char* gk[4] = {"g1", "g2", "g3", "g4"};
        static const char* qk[4] = {"q1", "q2", "q3", "q4"};
        const double fd[4] = {100, 1000, 4000, 12000};
        for (int b = 0; b < 4; ++b) {
            f_[b] = getP(in, fk[b], fd[b]);
            g_[b] = getP(in, gk[b], 0);
            q_[b] = getP(in, qk[b], 1.0);
        }
        dirty_ = true;
        recompute();
    }
    void setParam(const std::string& name, double value) override {
        if (name == "hpFreq") hpFreq_ = value;
        else if (name == "lpFreq") lpFreq_ = value;
        else if (name == "f1") f_[0] = value;
        else if (name == "f2") f_[1] = value;
        else if (name == "f3") f_[2] = value;
        else if (name == "f4") f_[3] = value;
        else if (name == "g1") g_[0] = value;
        else if (name == "g2") g_[1] = value;
        else if (name == "g3") g_[2] = value;
        else if (name == "g4") g_[3] = value;
        else if (name == "q1") q_[0] = value;
        else if (name == "q2") q_[1] = value;
        else if (name == "q3") q_[2] = value;
        else if (name == "q4") q_[3] = value;
        else return;
        dirty_ = true;
    }
    void reset() override {
        for (auto& c : ch_) { zeroBiquad(c.hp); zeroBiquad(c.lp); for (auto& b : c.bands) zeroBiquad(b); }
    }
    void process(float* data, int frames, int channels) override {
        ensureChannels(channels);
        if (dirty_) { recompute(); dirty_ = false; }
        int nch = std::min(channels, static_cast<int>(ch_.size()));
        for (int f = 0; f < frames; ++f) {
            for (int c = 0; c < nch; ++c) {
                auto& chb = ch_[static_cast<size_t>(c)];
                double x = data[static_cast<size_t>(f) * static_cast<size_t>(channels) + static_cast<size_t>(c)];
                x = chb.hp.process(x);
                for (auto& b : chb.bands) x = b.process(x);
                x = chb.lp.process(x);
                data[static_cast<size_t>(f) * static_cast<size_t>(channels) + static_cast<size_t>(c)] =
                    static_cast<float>(x);
            }
        }
    }
    double responseDbAt(double freqHz) const override {
        if (ch_.empty()) return 0.0;
        const auto& chb = ch_[0];
        double m = chb.hp.magnitudeAt(freqHz, sampleRate_);
        for (const auto& b : chb.bands) m *= b.magnitudeAt(freqHz, sampleRate_);
        m *= chb.lp.magnitudeAt(freqHz, sampleRate_);
        return m > 0 ? 20.0 * std::log10(m) : -120.0;
    }
private:
    struct ChannelBands {
        BiquadState hp, lp;
        std::array<BiquadState, 4> bands;
    };
    void ensureChannels(int channels) {
        if (ch_.size() != static_cast<size_t>(std::max(1, channels))) {
            ch_.assign(static_cast<size_t>(std::max(1, channels)), ChannelBands{});
            dirty_ = true;
        }
    }
    void recompute() {
        for (auto& chb : ch_) {
            chb.hp = makeHighpass(hpFreq_ > 0 ? hpFreq_ : 1.0, 0.7071, sampleRate_);
            if (hpFreq_ <= 0) chb.hp = BiquadState{};
            chb.lp = makeLowpass(lpFreq_ > 0 ? lpFreq_ : sampleRate_ * 0.49, 0.7071, sampleRate_);
            if (lpFreq_ <= 0) chb.lp = BiquadState{};
            for (int b = 0; b < 4; ++b) {
                chb.bands[static_cast<size_t>(b)] = (g_[b] == 0.0) ? BiquadState{}
                                                                    : makePeaking(f_[b], g_[b], q_[b], sampleRate_);
            }
        }
    }
    std::vector<ChannelBands> ch_;
    double hpFreq_ = 0, lpFreq_ = 0;
    std::array<double, 4> f_{100, 1000, 4000, 12000};
    std::array<double, 4> g_{0, 0, 0, 0};
    std::array<double, 4> q_{1, 1, 1, 1};
    bool dirty_ = true;
    int sampleRate_ = 48000;
};

// ============================================================================
// Compresor feed-forward con soft-knee y lookahead
// ============================================================================
class CompressorDsp final : public EffectProcessor {
public:
    explicit CompressorDsp(int sr) : sampleRate_(sr) { sidechainBuf_.reserve(8192 * 2); }
    const char* kind() const override { return "compressor"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
        sidechainBuf_.reserve(8192 * 2);
    }
    void configure(const std::map<std::string, double>& in) override {
        thresholdDb_ = getP(in, "thresholdDb", -18);
        ratio_ = getP(in, "ratio", 4);
        kneeDb_ = getP(in, "kneeDb", 6);
        makeupLinear_ = dbToLin(getP(in, "makeupDb", 0));
        double attackMs = getP(in, "attackMs", 10);
        double releaseMs = getP(in, "releaseMs", 100);
        attackCoeff_ = std::exp(-1.0 / (std::max(1.0, attackMs * 0.001 * sampleRate_)));
        releaseCoeff_ = std::exp(-1.0 / (std::max(1.0, releaseMs * 0.001 * sampleRate_)));
        lookaheadSamples_ = static_cast<int64_t>(std::llround(getP(in, "lookaheadMs", 0) * 0.001 * sampleRate_));
        if (lookaheadSamples_ > 0) delayBuf_.assign(static_cast<size_t>(lookaheadSamples_) * 2, 0.0f);
        else delayBuf_.clear();
        delayWrite_ = 0;
    }
    void setParam(const std::string& name, double real) override {
        if (name == "thresholdDb") thresholdDb_ = real;
        else if (name == "ratio") ratio_ = real;
        else if (name == "kneeDb") kneeDb_ = real;
        else if (name == "makeupDb") makeupLinear_ = dbToLin(real);
        else if (name == "attackMs") attackCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
        else if (name == "releaseMs") releaseCoeff_ = std::exp(-1.0 / (std::max(1.0, real * 0.001 * sampleRate_)));
        // lookaheadMs es estructural: se fija en configure/republish.
    }
    void setSidechainBuffer(const float* interleaved, int frames) override {
        if (!interleaved || frames <= 0) {
            sidechainActive_ = false;
            sidechainBufSamples_ = 0;
            return;
        }
        const size_t need = static_cast<size_t>(frames) * 2u;
        if (need > sidechainBuf_.capacity()) {
            sidechainActive_ = false;
            sidechainBufSamples_ = 0;
            return;
        }
        if (sidechainBuf_.size() < need) sidechainBuf_.resize(need);
        std::copy(interleaved, interleaved + need, sidechainBuf_.begin());
        sidechainBufSamples_ = need;
        sidechainActive_ = true;
    }
    void reset() override {
        gainDbState_ = 0.0;
        lastGrDb_ = 0.0;
        maxGrDb_ = 0.0;
        delayWrite_ = 0;
        std::fill(delayBuf_.begin(), delayBuf_.end(), 0.0f);
        sidechainActive_ = false;
        sidechainBufSamples_ = 0;
    }
    int64_t latencySamples() const override { return lookaheadSamples_; }
    double lastGainReductionDb() const override { return lastGrDb_; }
    double maxGainReductionDb() const override { return maxGrDb_; }
    void process(float* data, int frames, int channels) override {
        lastGrDb_ = 0.0;
        const double knee = std::max(0.01, kneeDb_);
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            double inL = frame[0];
            double inR = channels >= 2 ? frame[1] : frame[0];
            double level;
            if (sidechainActive_ && sidechainBufSamples_ >= (static_cast<size_t>(f) + 1) * 2) {
                level = std::max(std::fabs(static_cast<double>(sidechainBuf_[static_cast<size_t>(f) * 2])),
                                 std::fabs(static_cast<double>(sidechainBuf_[static_cast<size_t>(f) * 2 + 1])));
            } else {
                level = std::max(std::fabs(inL), std::fabs(inR));
            }
            double levelDb = level > 1e-9 ? 20.0 * std::log10(level) : -120.0;
            double targetGr = 0.0;
            double over = levelDb - thresholdDb_;
            if (over > knee / 2) {
                targetGr = -(over - knee / 2) * (1.0 - 1.0 / ratio_);
            } else if (over > -knee / 2) {
                double x = over + knee / 2;
                targetGr = -(1.0 - 1.0 / ratio_) * (x * x) / (2.0 * knee);
            }
            double coeff = (targetGr < gainDbState_) ? attackCoeff_ : releaseCoeff_;
            gainDbState_ = coeff * gainDbState_ + (1.0 - coeff) * targetGr;
            double grNow = -gainDbState_;
            if (grNow > lastGrDb_) lastGrDb_ = grNow;
            if (grNow > maxGrDb_) maxGrDb_ = grNow;
            double gainLin = dbToLin(gainDbState_) * makeupLinear_;
            double outL, outR;
            if (lookaheadSamples_ > 0) {
                size_t n = delayBuf_.size() / 2;
                size_t rd = (delayWrite_ + n - static_cast<size_t>(lookaheadSamples_)) % n;
                outL = delayBuf_[rd * 2];
                outR = delayBuf_[rd * 2 + 1];
                delayBuf_[delayWrite_ * 2] = static_cast<float>(inL);
                delayBuf_[delayWrite_ * 2 + 1] = static_cast<float>(inR);
                delayWrite_ = (delayWrite_ + 1) % n;
            } else {
                outL = inL;
                outR = inR;
            }
            frame[0] = static_cast<float>(outL * gainLin);
            if (channels >= 2) frame[1] = static_cast<float>(outR * gainLin);
        }
    }
private:
    double thresholdDb_ = -18, ratio_ = 4, kneeDb_ = 6, makeupLinear_ = 1;
    double attackCoeff_ = 0.9, releaseCoeff_ = 0.999;
    double gainDbState_ = 0.0;
    double lastGrDb_ = 0.0;
    double maxGrDb_ = 0.0;
    int64_t lookaheadSamples_ = 0;
    std::vector<float> delayBuf_;
    size_t delayWrite_ = 0;
    std::vector<float> sidechainBuf_;
    size_t sidechainBufSamples_ = 0;
    bool sidechainActive_ = false;
    int sampleRate_ = 48000;
};

// ============================================================================
// Delay creativo (ring preasignado a 2000 ms; lectura a delaySamples)
// ============================================================================
class DelayDsp final : public EffectProcessor {
public:
    explicit DelayDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "delay"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
        maxDelaySamples_ = static_cast<int>(std::ceil(2.0 * sampleRate_)) + 2;
        if (static_cast<int>(buf_.size() / 2) < maxDelaySamples_) {
            buf_.assign(static_cast<size_t>(maxDelaySamples_) * 2, 0.0f);
        }
        write_ = 0;
    }
    void configure(const std::map<std::string, double>& in) override {
        delayMs_ = getP(in, "delayMs", 250);
        feedback_ = getP(in, "feedback", 0.3);
        mix_ = getP(in, "mix", 0.3);
        updateDelay();
    }
    void setParam(const std::string& name, double value) override {
        if (name == "delayMs") { delayMs_ = value; updateDelay(); }
        else if (name == "feedback") feedback_ = value;
        else if (name == "mix") mix_ = value;
    }
    void reset() override { write_ = 0; std::fill(buf_.begin(), buf_.end(), 0.0f); }
    void process(float* data, int frames, int channels) override {
        if (buf_.empty()) return;
        const int ring = static_cast<int>(buf_.size() / 2);
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            double dryL = frame[0];
            double dryR = channels >= 2 ? frame[1] : frame[0];
            const size_t rd = (write_ + static_cast<size_t>(ring) - static_cast<size_t>(delaySamples_)) %
                              static_cast<size_t>(ring);
            double wetL = buf_[rd * 2];
            double wetR = buf_[rd * 2 + 1];
            buf_[write_ * 2] = static_cast<float>(dryL + wetL * feedback_);
            buf_[write_ * 2 + 1] = static_cast<float>(dryR + wetR * feedback_);
            write_ = (write_ + 1) % static_cast<size_t>(ring);
            frame[0] = static_cast<float>(dryL + wetL * mix_);
            if (channels >= 2) frame[1] = static_cast<float>(dryR + wetR * mix_);
        }
    }
private:
    void updateDelay() {
        delaySamples_ = std::max(1, static_cast<int>(std::llround(delayMs_ * 0.001 * sampleRate_)));
        if (maxDelaySamples_ > 0) delaySamples_ = std::min(delaySamples_, maxDelaySamples_);
        if (maxDelaySamples_ > 0) write_ %= static_cast<size_t>(maxDelaySamples_);
    }
    int sampleRate_ = 48000;
    int maxDelaySamples_ = 0;
    int delaySamples_ = 1;
    double delayMs_ = 250, feedback_ = 0.3, mix_ = 0.3;
    std::vector<float> buf_;
    size_t write_ = 0;
};

// ============================================================================
// Limiter, Gate, Transient, Multiband, Dynamic EQ, De-Esser
// ============================================================================
class LimiterDsp final : public EffectProcessor {
public:
    explicit LimiterDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "limiter"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
    }
    void configure(const std::map<std::string, double>& in) override {
        thresholdDb_ = getP(in, "thresholdDb", -6);
        ceilingDb_ = getP(in, "ceilingDb", -0.3);
        double relMs = getP(in, "releaseMs", 100);
        releaseCoeff_ = std::exp(-1.0 / std::max(1.0, relMs * 0.001 * sampleRate_));
        makeupLinear_ = dbToLin(getP(in, "makeupDb", 0));
    }
    void setParam(const std::string& name, double real) override {
        if (name == "thresholdDb") thresholdDb_ = real;
        else if (name == "ceilingDb") ceilingDb_ = real;
        else if (name == "releaseMs") releaseCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
        else if (name == "makeupDb") makeupLinear_ = dbToLin(real);
    }
    void reset() override { gainState_ = 1.0; }
    void process(float* data, int frames, int channels) override {
        double capLin = dbToLin(std::min(ceilingDb_, 0.0));
        double thrLin = dbToLin(thresholdDb_);
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            double inL = frame[0];
            double inR = channels >= 2 ? frame[1] : frame[0];
            double env = std::max(std::fabs(inL), std::fabs(inR));
            double desired = 1.0;
            if (env > capLin) desired = capLin / std::max(1e-9, env);
            else if (env > thrLin && thrLin > 0) desired = std::pow(capLin / std::max(1e-9, env), 0.25);
            if (desired < gainState_) gainState_ = desired;
            else gainState_ = releaseCoeff_ * gainState_ + (1.0 - releaseCoeff_) * desired;
            double gg = gainState_ * makeupLinear_;
            frame[0] = static_cast<float>(inL * gg);
            if (channels >= 2) frame[1] = static_cast<float>(inR * gg);
        }
    }
private:
    double thresholdDb_ = -6, ceilingDb_ = -0.3, gainLinear_ = 1, makeupLinear_ = 1, gainState_ = 1;
    double releaseCoeff_ = 0.999;
    int sampleRate_ = 48000;
};

class GateDsp final : public EffectProcessor {
public:
    explicit GateDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "gate"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
    }
    void configure(const std::map<std::string, double>& in) override {
        thresholdDb_ = getP(in, "thresholdDb", -40);
        double attMs = getP(in, "attackMs", 1), relMs = getP(in, "releaseMs", 200);
        attackCoeff_ = std::exp(-1.0 / std::max(1.0, attMs * 0.001 * sampleRate_));
        releaseCoeff_ = std::exp(-1.0 / std::max(1.0, relMs * 0.001 * sampleRate_));
        holdSamples_ = std::max(0.0, getP(in, "holdMs", 50) * 0.001 * sampleRate_);
        closedGain_ = dbToLin(-getP(in, "rangeDb", 60));
    }
    void setParam(const std::string& name, double real) override {
        if (name == "thresholdDb") thresholdDb_ = real;
        else if (name == "attackMs") attackCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
        else if (name == "holdMs") holdSamples_ = std::max(0.0, real * 0.001 * sampleRate_);
        else if (name == "releaseMs") releaseCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
        else if (name == "rangeDb") closedGain_ = dbToLin(-real);
    }
    void reset() override { env_ = 0; gain_ = 0; holdLeft_ = 0; }
    void process(float* data, int frames, int channels) override {
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            double inL = frame[0];
            double inR = channels >= 2 ? frame[1] : frame[0];
            double level = std::max(std::fabs(inL), std::fabs(inR));
            double coeff = (level > env_) ? attackCoeff_ : releaseCoeff_;
            env_ = coeff * env_ + (1.0 - coeff) * level;
            double envDb = env_ > 1e-9 ? 20.0 * std::log10(env_) : -120.0;
            if (envDb > thresholdDb_) holdLeft_ = static_cast<int64_t>(holdSamples_);
            double target = (envDb > thresholdDb_ || holdLeft_ > 0) ? 1.0 : closedGain_;
            if (holdLeft_ > 0) --holdLeft_;
            double gc = (target > gain_) ? attackCoeff_ : releaseCoeff_;
            gain_ = gc * gain_ + (1.0 - gc) * target;
            frame[0] = static_cast<float>(inL * gain_);
            if (channels >= 2) frame[1] = static_cast<float>(inR * gain_);
        }
    }
private:
    double thresholdDb_ = -40, attackCoeff_ = 0.9, releaseCoeff_ = 0.999, holdSamples_ = 0, closedGain_ = 0.001;
    double env_ = 0, gain_ = 0;
    int64_t holdLeft_ = 0;
    int sampleRate_ = 48000;
};

class TransientShaperDsp final : public EffectProcessor {
public:
    explicit TransientShaperDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "transient-shaper"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
    }
    void configure(const std::map<std::string, double>& in) override {
        attackAmt_ = getP(in, "attack", 0);
        sustainAmt_ = getP(in, "sustain", 0);
    }
    void setParam(const std::string& name, double real) override {
        if (name == "attack") attackAmt_ = real;
        else if (name == "sustain") sustainAmt_ = real;
    }
    void reset() override { fastEnv_ = slowEnv_ = 0; gainState_ = 1; }
    void process(float* data, int frames, int channels) override {
        double fastC = std::exp(-1.0 / std::max(1.0, 0.001 * sampleRate_));
        double slowC = std::exp(-1.0 / std::max(1.0, 0.1 * sampleRate_));
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            double level = std::fabs(static_cast<double>(frame[0]));
            if (channels >= 2) level = std::max(level, std::fabs(static_cast<double>(frame[1])));
            fastEnv_ = std::max(level, fastEnv_ * fastC);
            slowEnv_ = slowC * slowEnv_ + (1.0 - slowC) * level;
            double ratio = slowEnv_ > 1e-6 ? fastEnv_ / slowEnv_ : 1.0;
            double target = 1.0 + (attackAmt_ / 100.0) * (ratio - 1.0) + (sustainAmt_ / 100.0) * (slowEnv_ - fastEnv_);
            target = std::max(0.2, std::min(5.0, target));
            gainState_ += (target - gainState_) * 0.05;
            frame[0] = static_cast<float>(frame[0] * gainState_);
            if (channels >= 2) frame[1] = static_cast<float>(frame[1] * gainState_);
        }
    }
private:
    double attackAmt_ = 0, sustainAmt_ = 0;
    double fastEnv_ = 0, slowEnv_ = 0, gainState_ = 1;
    int sampleRate_ = 48000;
};

double softKneeGr(double levelDb, double thresholdDb, double ratio, double kneeDb) {
    double over = levelDb - thresholdDb;
    double knee = std::max(0.01, kneeDb);
    if (over > knee / 2) return -(over - knee / 2) * (1.0 - 1.0 / std::max(1.0, ratio));
    if (over > -knee / 2) {
        double x = over + knee / 2;
        return -(1.0 - 1.0 / std::max(1.0, ratio)) * (x * x) / (2.0 * knee);
    }
    return 0.0;
}

class MultibandCompressorDsp final : public EffectProcessor {
public:
    explicit MultibandCompressorDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "multiband-compressor"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
    }
    void configure(const std::map<std::string, double>& in) override {
        f1_ = getP(in, "freq1Hz", 200); f2_ = getP(in, "freq2Hz", 4000);
        thresholdDb_ = getP(in, "thresholdDb", -18); ratio_ = getP(in, "ratio", 3);
        double attMs = getP(in, "attackMs", 10), relMs = getP(in, "releaseMs", 120);
        attackCoeff_ = std::exp(-1.0 / std::max(1.0, attMs * 0.001 * sampleRate_));
        releaseCoeff_ = std::exp(-1.0 / std::max(1.0, relMs * 0.001 * sampleRate_));
        bandGainDb_[0] = getP(in, "gainLowDb", 0);
        bandGainDb_[1] = getP(in, "gainMidDb", 0);
        bandGainDb_[2] = getP(in, "gainHighDb", 0);
        makeupLinear_ = dbToLin(getP(in, "makeupDb", 0));
    }
    void setParam(const std::string& name, double real) override {
        if (name == "freq1Hz") f1_ = real;
        else if (name == "freq2Hz") f2_ = real;
        else if (name == "thresholdDb") thresholdDb_ = real;
        else if (name == "ratio") ratio_ = real;
        else if (name == "attackMs") attackCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
        else if (name == "releaseMs") releaseCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
        else if (name == "gainLowDb") bandGainDb_[0] = real;
        else if (name == "gainMidDb") bandGainDb_[1] = real;
        else if (name == "gainHighDb") bandGainDb_[2] = real;
        else if (name == "makeupDb") makeupLinear_ = dbToLin(real);
    }
    void reset() override { lpA_[0] = lpA_[1] = lpB_[0] = lpB_[1] = 0; grState_[0] = grState_[1] = grState_[2] = 0; }
    void process(float* data, int frames, int channels) override {
        double c1 = 1.0 - std::exp(-2.0 * kPi * f1_ / sampleRate_);
        double c2 = 1.0 - std::exp(-2.0 * kPi * f2_ / sampleRate_);
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            double bands[2][3];
            for (int c = 0; c < 2; ++c) {
                double x = frame[static_cast<size_t>(c)];
                lpA_[c] += c1 * (x - lpA_[c]);
                double low = lpA_[c];
                double rest = x - low;
                lpB_[c] += c2 * (rest - lpB_[c]);
                double mid = lpB_[c];
                double high = rest - mid;
                bands[c][0] = low; bands[c][1] = mid; bands[c][2] = high;
            }
            double outBands[2][3];
            for (int b = 0; b < 3; ++b) {
                double level = std::max(std::fabs(bands[0][b]), std::fabs(bands[1][b]));
                double levelDb = level > 1e-9 ? 20.0 * std::log10(level) : -120.0;
                double target = softKneeGr(levelDb, thresholdDb_, ratio_, kneeDb_);
                double coeff = (target < grState_[b]) ? attackCoeff_ : releaseCoeff_;
                grState_[b] = coeff * grState_[b] + (1.0 - coeff) * target;
                double g = dbToLin(grState_[b] + bandGainDb_[b]) * makeupLinear_;
                outBands[0][b] = bands[0][b] * g;
                outBands[1][b] = bands[1][b] * g;
            }
            frame[0] = static_cast<float>(outBands[0][0] + outBands[0][1] + outBands[0][2]);
            if (channels >= 2) frame[1] = static_cast<float>(outBands[1][0] + outBands[1][1] + outBands[1][2]);
        }
    }
private:
    double f1_ = 200, f2_ = 4000, thresholdDb_ = -18, ratio_ = 3, kneeDb_ = 6;
    double attackCoeff_ = 0.99, releaseCoeff_ = 0.999;
    double bandGainDb_[3] = {0, 0, 0}, makeupLinear_ = 1;
    double lpA_[2] = {0, 0}, lpB_[2] = {0, 0};
    double grState_[3] = {0, 0, 0};
    double lastGr_ = 0;
    int sampleRate_ = 48000;
};

class DynamicEqDsp final : public EffectProcessor {
public:
    explicit DynamicEqDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "dynamic-eq"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
        for (auto& b : bands_) b = makePeaking(freqHz_, 0.0, q_, sampleRate_);
    }
    void configure(const std::map<std::string, double>& in) override {
        freqHz_ = getP(in, "freqHz", 3000); maxGainDb_ = getP(in, "maxGainDb", 6);
        q_ = getP(in, "q", 1); thresholdDb_ = getP(in, "thresholdDb", -30); rangeDb_ = getP(in, "rangeDb", 12);
        for (auto& b : bands_) b = makePeaking(freqHz_, 0.0, q_, sampleRate_);
    }
    void setParam(const std::string& name, double real) override {
        if (name == "freqHz") freqHz_ = real;
        else if (name == "maxGainDb") maxGainDb_ = real;
        else if (name == "q") q_ = real;
        else if (name == "thresholdDb") thresholdDb_ = real;
        else if (name == "rangeDb") rangeDb_ = real;
    }
    void reset() override {
        for (auto& b : bands_) { b.x1 = b.x2 = b.y1 = b.y2 = 0; }
        envDb_ = -60;
    }
    void process(float* data, int frames, int channels) override {
        const int chunk = 64;
        for (int start = 0; start < frames; start += chunk) {
            int n = std::min(chunk, frames - start);
            double acc = 0;
            BiquadState det = bands_[0];
            for (int f = start; f < start + n; ++f) {
                float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
                double x = (frame[0] + (channels >= 2 ? frame[1] : frame[0])) * 0.5;
                double filtered = det.process(x);
                acc += filtered * filtered;
            }
            double rms = std::sqrt(acc / std::max(1, n));
            double envDb = rms > 1e-9 ? 20.0 * std::log10(rms) : -120.0;
            double amt = std::max(0.0, std::min(1.0, (envDb - thresholdDb_) / std::max(1.0, rangeDb_)));
            double dynGain = maxGainDb_ * amt;
            envDb_ = envDb;
            for (auto& b : bands_) b = makePeaking(freqHz_, dynGain, q_, sampleRate_);
            for (int f = start; f < start + n; ++f) {
                float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
                for (int c = 0; c < std::min(channels, 2); ++c) {
                    double x = frame[static_cast<size_t>(c)];
                    frame[static_cast<size_t>(c)] = static_cast<float>(bands_[static_cast<size_t>(c)].process(x));
                }
            }
        }
    }
private:
    double freqHz_ = 3000, maxGainDb_ = 6, q_ = 1, thresholdDb_ = -30, rangeDb_ = 12;
    std::array<BiquadState, 2> bands_{};
    double envDb_ = -60;
    int sampleRate_ = 48000;
};

class DeEsserDsp final : public EffectProcessor {
public:
    explicit DeEsserDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "de-esser"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
    }
    void configure(const std::map<std::string, double>& in) override {
        freqHz_ = getP(in, "freqHz", 6000);
        thresholdDb_ = getP(in, "thresholdDb", -24);
        ratio_ = getP(in, "ratio", 4);
        double attMs = getP(in, "attackMs", 1), relMs = getP(in, "releaseMs", 100);
        attackCoeff_ = std::exp(-1.0 / std::max(1.0, attMs * 0.001 * sampleRate_));
        releaseCoeff_ = std::exp(-1.0 / std::max(1.0, relMs * 0.001 * sampleRate_));
    }
    void setParam(const std::string& name, double real) override {
        if (name == "freqHz") freqHz_ = real;
        else if (name == "thresholdDb") thresholdDb_ = real;
        else if (name == "ratio") ratio_ = real;
        else if (name == "attackMs") attackCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
        else if (name == "releaseMs") releaseCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
    }
    void reset() override { hpState_[0] = hpState_[1] = 0; gainDbState_ = 0; }
    void process(float* data, int frames, int channels) override {
        double hpCoeff = 1.0 - std::exp(-2.0 * kPi * freqHz_ / sampleRate_);
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            double level = 0;
            for (int c = 0; c < std::min(channels, 2); ++c) {
                hpState_[c] += hpCoeff * (static_cast<double>(frame[static_cast<size_t>(c)]) - hpState_[c]);
                double hp = static_cast<double>(frame[static_cast<size_t>(c)]) - hpState_[c];
                level = std::max(level, std::fabs(hp));
            }
            double levelDb = level > 1e-9 ? 20.0 * std::log10(level) : -120.0;
            double target = softKneeGr(levelDb, thresholdDb_, ratio_, 6.0);
            double coeff = (target < gainDbState_) ? attackCoeff_ : releaseCoeff_;
            gainDbState_ = coeff * gainDbState_ + (1.0 - coeff) * target;
            double g = dbToLin(gainDbState_);
            frame[0] = static_cast<float>(frame[0] * g);
            if (channels >= 2) frame[1] = static_cast<float>(frame[1] * g);
        }
    }
private:
    double freqHz_ = 6000, thresholdDb_ = -24, ratio_ = 4, kneeDb_ = 6;
    double attackCoeff_ = 0.99, releaseCoeff_ = 0.999, gainDbState_ = 0;
    double hpState_[2] = {0, 0};
    int sampleRate_ = 48000;
};

// ============================================================================
// Modulacion: Chorus, Flanger, Phaser
// ============================================================================
class ChorusDsp final : public EffectProcessor {
public:
    explicit ChorusDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "chorus"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
        bufLen_ = static_cast<int>(sampleRate_ * 0.1) + 2;
        buf_.assign(static_cast<size_t>(bufLen_) * 2, 0.0f);
        write_ = 0;
    }
    void configure(const std::map<std::string, double>& in) override {
        rateHz_ = getP(in, "rateHz", 0.8); depthMs_ = getP(in, "depthMs", 7);
        mix_ = getP(in, "mix", 0.5); feedback_ = getP(in, "feedback", 0.3);
    }
    void setParam(const std::string& name, double real) override {
        if (name == "rateHz") rateHz_ = real;
        else if (name == "depthMs") depthMs_ = real;
        else if (name == "mix") mix_ = real;
        else if (name == "feedback") feedback_ = real;
    }
    void reset() override { std::fill(buf_.begin(), buf_.end(), 0.0f); write_ = 0; lfoPhase_ = 0; }
    void process(float* data, int frames, int channels) override {
        double base = 0.018 * sampleRate_;
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            double dryL = frame[0];
            double dryR = channels >= 2 ? frame[1] : frame[0];
            double lfo = std::sin(2.0 * kPi * lfoPhase_);
            lfoPhase_ += rateHz_ / sampleRate_;
            if (lfoPhase_ >= 1.0) lfoPhase_ -= std::floor(lfoPhase_);
            double dly = base + lfo * depthMs_ * 0.001 * sampleRate_;
            double wetL = 0, wetR = 0;
            for (int c = 0; c < 2; ++c) {
                double pos = static_cast<double>(write_) - dly - static_cast<double>(c) * 0.3;
                double wmod = static_cast<double>(bufLen_);
                pos = std::fmod(pos, wmod);
                if (pos < 0) pos += wmod;
                int64_t i0 = static_cast<int64_t>(std::floor(pos));
                double frac = pos - static_cast<double>(i0);
                int64_t i1 = (i0 + 1) % bufLen_;
                double a = buf_[static_cast<size_t>(i0) * 2 + static_cast<size_t>(c)];
                double b = buf_[static_cast<size_t>(i1) * 2 + static_cast<size_t>(c)];
                double wet = a * (1.0 - frac) + b * frac;
                if (c == 0) wetL = wet; else wetR = wet;
            }
            buf_[write_ * 2] = static_cast<float>(dryL + wetL * feedback_);
            buf_[write_ * 2 + 1] = static_cast<float>(dryR + wetR * feedback_);
            write_ = (write_ + 1) % static_cast<size_t>(bufLen_);
            frame[0] = static_cast<float>(dryL * (1.0 - mix_) + wetL * mix_);
            if (channels >= 2) frame[1] = static_cast<float>(dryR * (1.0 - mix_) + wetR * mix_);
        }
    }
private:
    double rateHz_ = 0.8, depthMs_ = 7, mix_ = 0.5, feedback_ = 0.3;
    std::vector<float> buf_;
    size_t write_ = 0;
    double lfoPhase_ = 0;
    int bufLen_ = 1;
    int sampleRate_ = 48000;
};

class FlangerDsp final : public EffectProcessor {
public:
    explicit FlangerDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "flanger"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
        bufLen_ = static_cast<int>(sampleRate_ * 0.02) + 2;
        buf_.assign(static_cast<size_t>(bufLen_) * 2, 0.0f);
        write_ = 0;
    }
    void configure(const std::map<std::string, double>& in) override {
        rateHz_ = getP(in, "rateHz", 0.3); depthMs_ = getP(in, "depthMs", 2);
        feedback_ = getP(in, "feedback", 0.5); mix_ = getP(in, "mix", 0.5);
    }
    void setParam(const std::string& name, double real) override {
        if (name == "rateHz") rateHz_ = real;
        else if (name == "depthMs") depthMs_ = real;
        else if (name == "feedback") feedback_ = real;
        else if (name == "mix") mix_ = real;
    }
    void reset() override { std::fill(buf_.begin(), buf_.end(), 0.0f); write_ = 0; lfoPhase_ = 0; }
    void process(float* data, int frames, int channels) override {
        double base = 0.002 * sampleRate_;
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            double dryL = frame[0];
            double dryR = channels >= 2 ? frame[1] : frame[0];
            double lfo = std::sin(2.0 * kPi * lfoPhase_);
            lfoPhase_ += rateHz_ / sampleRate_;
            if (lfoPhase_ >= 1.0) lfoPhase_ -= std::floor(lfoPhase_);
            double dly = base + lfo * depthMs_ * 0.001 * sampleRate_;
            double wetL = 0, wetR = 0;
            for (int c = 0; c < 2; ++c) {
                double pos = static_cast<double>(write_) - dly;
                double wmod = static_cast<double>(bufLen_);
                pos = std::fmod(pos, wmod);
                if (pos < 0) pos += wmod;
                int64_t i0 = static_cast<int64_t>(std::floor(pos));
                double frac = pos - static_cast<double>(i0);
                int64_t i1 = (i0 + 1) % bufLen_;
                double a = buf_[static_cast<size_t>(i0) * 2 + static_cast<size_t>(c)];
                double b = buf_[static_cast<size_t>(i1) * 2 + static_cast<size_t>(c)];
                double wet = a * (1.0 - frac) + b * frac;
                if (c == 0) wetL = wet; else wetR = wet;
            }
            buf_[write_ * 2] = static_cast<float>(dryL + wetL * feedback_);
            buf_[write_ * 2 + 1] = static_cast<float>(dryR + wetR * feedback_);
            write_ = (write_ + 1) % static_cast<size_t>(bufLen_);
            frame[0] = static_cast<float>(dryL * (1.0 - mix_) + wetL * mix_);
            if (channels >= 2) frame[1] = static_cast<float>(dryR * (1.0 - mix_) + wetR * mix_);
        }
    }
private:
    double rateHz_ = 0.3, depthMs_ = 2, feedback_ = 0.5, mix_ = 0.5;
    std::vector<float> buf_;
    size_t write_ = 0;
    double lfoPhase_ = 0;
    int bufLen_ = 1;
    int sampleRate_ = 48000;
};

class PhaserDsp final : public EffectProcessor {
public:
    explicit PhaserDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "phaser"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
    }
    void configure(const std::map<std::string, double>& in) override {
        rateHz_ = getP(in, "rateHz", 0.3); depth_ = getP(in, "depth", 0.7);
        stages_ = std::max(2, std::min(12, static_cast<int>(std::lround(getP(in, "stages", 4)))));
        feedback_ = getP(in, "feedback", 0.3); mix_ = getP(in, "mix", 0.5);
        stagesState_.assign(static_cast<size_t>(stages_), {});
    }
    void setParam(const std::string& name, double real) override {
        if (name == "rateHz") rateHz_ = real;
        else if (name == "depth") depth_ = real;
        else if (name == "feedback") feedback_ = real;
        else if (name == "mix") mix_ = real;
        // stages es estructural.
    }
    void reset() override {
        for (auto& s : stagesState_) for (auto& st : s) st = StageState{};
        fbPrev_[0] = fbPrev_[1] = 0; lfoPhase_ = 0;
    }
    void process(float* data, int frames, int channels) override {
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            double dryL = frame[0];
            double dryR = channels >= 2 ? frame[1] : frame[0];
            double lfo = 0.5 + 0.5 * std::sin(2.0 * kPi * lfoPhase_);
            lfoPhase_ += rateHz_ / sampleRate_;
            if (lfoPhase_ >= 1.0) lfoPhase_ -= std::floor(lfoPhase_);
            double fc = 200.0 + depth_ * 1800.0 * lfo;
            double tanv = std::tan(kPi * fc / sampleRate_);
            double a = (1.0 - tanv) / (1.0 + tanv);
            double wetL = dryL, wetR = dryR;
            for (int c = 0; c < 2; ++c) {
                double x = (c == 0 ? dryL : dryR) + fbPrev_[c] * feedback_;
                double y = x;
                for (int s = 0; s < stages_; ++s) {
                    auto& st = stagesState_[static_cast<size_t>(s)][static_cast<size_t>(c)];
                    double out = -a * y + st.x1 + a * st.y1;
                    st.x1 = y; st.y1 = out; y = out;
                }
                fbPrev_[c] = y;
                if (c == 0) wetL = y; else wetR = y;
            }
            frame[0] = static_cast<float>(dryL * (1.0 - mix_) + wetL * mix_);
            if (channels >= 2) frame[1] = static_cast<float>(dryR * (1.0 - mix_) + wetR * mix_);
        }
    }
private:
    struct StageState { double x1 = 0, y1 = 0; };
    double rateHz_ = 0.3, depth_ = 0.7, feedback_ = 0.3, mix_ = 0.5;
    int stages_ = 4;
    std::vector<std::array<StageState, 2>> stagesState_;
    double fbPrev_[2] = {0, 0};
    double lfoPhase_ = 0;
    int sampleRate_ = 48000;
};

// ============================================================================
// Reverb (Freeverb) con predelay y buffers preasignados
// ============================================================================
class ReverbDsp final : public EffectProcessor {
public:
    explicit ReverbDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "reverb"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
        rebuildBiquadsAndAllpass();
    }
    void configure(const std::map<std::string, double>& in) override {
        size_ = getP(in, "size", 0.6); damping_ = getP(in, "damping", 0.5);
        wet_ = getP(in, "wet", 0.35); width_ = getP(in, "width", 1.0);
        predelaySamples_ = static_cast<int64_t>(std::llround(getP(in, "predelayMs", 0) * 0.001 * sampleRate_));
        if (predelaySamples_ > 0) predelayBuf_.assign(static_cast<size_t>(predelaySamples_) * 2, 0.0f);
        else predelayBuf_.clear();
        predelayWrite_ = 0;
        buildCombs();
        buildAllpass();
    }
    void setParam(const std::string& name, double real) override {
        if (name == "damping") damping_ = real;
        else if (name == "wet") wet_ = real;
        else if (name == "width") width_ = real;
        // size/predelayMs son estructurales (requieren republish).
    }
    int64_t latencySamples() const override { return predelaySamples_; }
    void reset() override {
        for (auto& per : combs_) for (auto& comb : per) { std::fill(comb.buf.begin(), comb.buf.end(), 0.0f); comb.idx = 0; comb.filter = 0; }
        for (auto& per : allpassBufs_) for (auto& ab : per) std::fill(ab.begin(), ab.end(), 0.0f);
        for (auto& per : allpassIdx_) for (auto& idx : per) idx = 0;
        predelayWrite_ = 0;
        std::fill(predelayBuf_.begin(), predelayBuf_.end(), 0.0f);
    }
    void process(float* data, int frames, int channels) override {
        static const int kApLen[4] = {556, 441, 341, 225};
        (void)kApLen;
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            double dryL = frame[0];
            double dryR = channels >= 2 ? frame[1] : frame[0];
            double inL = dryL, inR = dryR;
            if (predelaySamples_ > 0) {
                size_t w = predelayWrite_;
                double outL = predelayBuf_[w * 2];
                double outR = predelayBuf_[w * 2 + 1];
                predelayBuf_[w * 2] = static_cast<float>(dryL);
                predelayBuf_[w * 2 + 1] = static_cast<float>(dryR);
                predelayWrite_ = (predelayWrite_ + 1) % static_cast<size_t>(predelaySamples_);
                inL = outL; inR = outR;
            }
            double wetCh[2] = {0, 0};
            const double ins[2] = {inL, inR};
            for (int c = 0; c < 2; ++c) {
                double sum = 0;
                for (auto& comb : combs_[static_cast<size_t>(c)]) {
                    double out = comb.buf[comb.idx];
                    comb.filter = out * (1.0 - damping_) + comb.filter * damping_;
                    comb.buf[comb.idx] = static_cast<float>(ins[c] + comb.filter * 0.84);
                    comb.idx = (comb.idx + 1) % static_cast<size_t>(comb.len);
                    sum += out;
                }
                sum /= 8.0;
                for (int a = 0; a < 4; ++a) {
                    auto& abuf = allpassBufs_[static_cast<size_t>(c)][static_cast<size_t>(a)];
                    size_t& aidx = allpassIdx_[static_cast<size_t>(c)][static_cast<size_t>(a)];
                    if (abuf.empty()) continue;
                    double delayed = abuf[aidx];
                    double nv = sum + delayed * 0.5;
                    abuf[aidx] = static_cast<float>(nv);
                    aidx = (aidx + 1) % abuf.size();
                    sum = delayed - sum * 0.5;
                }
                wetCh[c] = sum;
            }
            double wl = wetCh[0], wr = wetCh[1];
            double mid = (wl + wr) * 0.5, side = (wl - wr) * 0.5 * width_;
            wl = mid + side;
            wr = mid - side;
            frame[0] = static_cast<float>(dryL * (1.0 - wet_) + wl * wet_);
            if (channels >= 2) frame[1] = static_cast<float>(dryR * (1.0 - wet_) + wr * wet_);
        }
    }
private:
    struct Comb { std::vector<float> buf; size_t idx = 0; double filter = 0; int len = 0; };
    void buildCombs() {
        static const int kCombBase[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
        double scale = static_cast<double>(sampleRate_) / 44100.0 * (0.7 + 0.6 * size_);
        for (int c = 0; c < 2; ++c) {
            for (int i = 0; i < 8; ++i) {
                auto& comb = combs_[static_cast<size_t>(c)][static_cast<size_t>(i)];
                comb.len = std::max(8, static_cast<int>(std::lround(kCombBase[i] * scale)) + (c == 1 ? 23 : 0));
                comb.buf.assign(static_cast<size_t>(comb.len), 0.0f);
                comb.idx = 0; comb.filter = 0;
            }
        }
    }
    void buildAllpass() {
        static const int kApLen[4] = {556, 441, 341, 225};
        double apScale = static_cast<double>(sampleRate_) / 44100.0;
        for (int c = 0; c < 2; ++c) {
            for (int a = 0; a < 4; ++a) {
                int alen = std::max(8, static_cast<int>(std::lround(kApLen[a] * apScale)));
                allpassBufs_[static_cast<size_t>(c)][static_cast<size_t>(a)].assign(static_cast<size_t>(alen), 0.0f);
                allpassIdx_[static_cast<size_t>(c)][static_cast<size_t>(a)] = 0;
            }
        }
    }
    void rebuildBiquadsAndAllpass() {
        if (combs_[0][0].buf.empty()) buildCombs();
        bool needAp = allpassBufs_[0][0].empty();
        if (needAp) buildAllpass();
    }
    double size_ = 0.6, damping_ = 0.5, wet_ = 0.35, width_ = 1.0;
    int64_t predelaySamples_ = 0;
    std::vector<float> predelayBuf_;
    size_t predelayWrite_ = 0;
    std::array<std::array<Comb, 8>, 2> combs_{};
    std::array<std::array<std::vector<float>, 4>, 2> allpassBufs_{};
    std::array<std::array<size_t, 4>, 2> allpassIdx_{{}};
    int sampleRate_ = 48000;
};

// ============================================================================
// Saturacion / Distorsion / Clipper / Imagen / Tape
// ============================================================================
class SaturationDsp final : public EffectProcessor {
public:
    explicit SaturationDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "saturation"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
    }
    void configure(const std::map<std::string, double>& in) override {
        driveDb_ = getP(in, "driveDb", 6); mode_ = getP(in, "mode", 0);
        mix_ = getP(in, "mix", 1); outputLinear_ = dbToLin(getP(in, "outputDb", 0));
    }
    void setParam(const std::string& name, double real) override {
        if (name == "driveDb") driveDb_ = real;
        else if (name == "mode") mode_ = real;
        else if (name == "mix") mix_ = real;
        else if (name == "outputDb") outputLinear_ = dbToLin(real);
    }
    void reset() override {}
    void process(float* data, int frames, int channels) override {
        double drive = dbToLin(driveDb_);
        int mode = static_cast<int>(std::lround(mode_));
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            for (int c = 0; c < std::min(channels, 2); ++c) {
                double x = frame[static_cast<size_t>(c)] * drive;
                double y;
                if (mode == 1) y = std::max(-0.9, std::min(0.9, x));
                else if (mode == 2) y = x >= 0 ? std::tanh(x) : 0.6 * std::tanh(x * 1.6);
                else y = std::tanh(x) * 0.85;
                double dry = frame[static_cast<size_t>(c)];
                frame[static_cast<size_t>(c)] = static_cast<float>((dry * (1.0 - mix_) + y * mix_) * outputLinear_);
            }
        }
    }
private:
    double driveDb_ = 6, mode_ = 0, mix_ = 1, outputLinear_ = 1;
    int sampleRate_ = 48000;
};

class DistortionDsp final : public EffectProcessor {
public:
    explicit DistortionDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "distortion"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
    }
    void configure(const std::map<std::string, double>& in) override {
        driveDb_ = getP(in, "driveDb", 12); toneHz_ = getP(in, "toneHz", 6000);
        toneCoeff_ = 1.0 - std::exp(-2.0 * kPi * toneHz_ / sampleRate_);
        mix_ = getP(in, "mix", 1); outputLinear_ = dbToLin(getP(in, "outputDb", 0));
    }
    void setParam(const std::string& name, double real) override {
        if (name == "driveDb") driveDb_ = real;
        else if (name == "toneHz") { toneHz_ = real; toneCoeff_ = 1.0 - std::exp(-2.0 * kPi * toneHz_ / sampleRate_); }
        else if (name == "mix") mix_ = real;
        else if (name == "outputDb") outputLinear_ = dbToLin(real);
    }
    void reset() override { lpState_[0] = lpState_[1] = 0; }
    void process(float* data, int frames, int channels) override {
        double drive = dbToLin(driveDb_);
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            for (int c = 0; c < std::min(channels, 2); ++c) {
                double dry = frame[static_cast<size_t>(c)];
                double x = std::tanh(dry * drive) * 0.9;
                lpState_[c] += toneCoeff_ * (x - lpState_[c]);
                double y = lpState_[c] * (1.0 + (1.0 - toneCoeff_) * 0.5);
                frame[static_cast<size_t>(c)] = static_cast<float>((dry * (1.0 - mix_) + y * mix_) * outputLinear_);
            }
        }
    }
private:
    double driveDb_ = 12, toneHz_ = 6000, toneCoeff_ = 0.5, mix_ = 1, outputLinear_ = 1;
    double lpState_[2] = {0, 0};
    int sampleRate_ = 48000;
};

class ClipperDsp final : public EffectProcessor {
public:
    explicit ClipperDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "clipper"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
    }
    void configure(const std::map<std::string, double>& in) override {
        thresholdDb_ = getP(in, "thresholdDb", -6);
        ceilingDb_ = getP(in, "ceilingDb", -0.3);
        kneeDb_ = getP(in, "kneeDb", 6);
    }
    void setParam(const std::string& name, double real) override {
        if (name == "thresholdDb") thresholdDb_ = real;
        else if (name == "ceilingDb") ceilingDb_ = real;
        else if (name == "kneeDb") kneeDb_ = real;
    }
    void reset() override {}
    void process(float* data, int frames, int channels) override {
        double thr = dbToLin(thresholdDb_);
        double ceil = dbToLin(ceilingDb_);
        double knee = std::max(0.05, kneeDb_ / 24.0);
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            for (int c = 0; c < std::min(channels, 2); ++c) {
                double x = frame[static_cast<size_t>(c)];
                double ax = std::fabs(x);
                double y;
                if (ax <= thr) y = x;
                else {
                    double over = (ax - thr) / std::max(1e-6, (ceil - thr) * (0.4 + knee));
                    y = (thr + (ceil - thr) * std::tanh(over)) * (x < 0 ? -1.0 : 1.0);
                }
                frame[static_cast<size_t>(c)] = static_cast<float>(y);
            }
        }
    }
private:
    double thresholdDb_ = -6, ceilingDb_ = -0.3, kneeDb_ = 6;
    int sampleRate_ = 48000;
};

class StereoImagerDsp final : public EffectProcessor {
public:
    explicit StereoImagerDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "stereo-imager"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
    }
    void configure(const std::map<std::string, double>& in) override { width_ = getP(in, "width", 1); }
    void setParam(const std::string&, double real) override { width_ = real; }
    void reset() override {}
    void process(float* data, int frames, int channels) override {
        if (channels < 2) return;
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * 2;
            double mid = (static_cast<double>(frame[0]) + frame[1]) * 0.5;
            double side = (static_cast<double>(frame[0]) - frame[1]) * 0.5 * width_;
            frame[0] = static_cast<float>(mid + side);
            frame[1] = static_cast<float>(mid - side);
        }
    }
private:
    double width_ = 1;
    int sampleRate_ = 48000;
};

class TapeDsp final : public EffectProcessor {
public:
    explicit TapeDsp(int sr) : sampleRate_(sr) {}
    const char* kind() const override { return "tape"; }
    void prepare(int sampleRate, int channels, int maxBlockFrames) override {
        (void)channels; (void)maxBlockFrames;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
        baseDelay_ = static_cast<int>(std::llround(0.005 * sampleRate_));
        int blen = baseDelay_ + static_cast<int>(sampleRate_ * 0.01) + 4;
        buf_.assign(static_cast<size_t>(blen) * 2, 0.0f);
        write_ = 0;
    }
    void configure(const std::map<std::string, double>& in) override {
        wowDepthMs_ = getP(in, "wowDepthMs", 1.5);
        flutterDepthMs_ = getP(in, "flutterDepthMs", 0.3);
        driveDb_ = getP(in, "driveDb", 4);
        toneHz_ = getP(in, "toneHz", 12000);
        mix_ = getP(in, "mix", 1);
    }
    void setParam(const std::string& name, double real) override {
        if (name == "wowDepthMs") wowDepthMs_ = real;
        else if (name == "flutterDepthMs") flutterDepthMs_ = real;
        else if (name == "driveDb") driveDb_ = real;
        else if (name == "toneHz") toneHz_ = real;
        else if (name == "mix") mix_ = real;
    }
    int64_t latencySamples() const override { return baseDelay_; }
    void reset() override {
        std::fill(buf_.begin(), buf_.end(), 0.0f);
        write_ = 0; lfoPhase_ = 0; lpState_[0] = lpState_[1] = 0;
    }
    void process(float* data, int frames, int channels) override {
        double drive = dbToLin(driveDb_);
        double toneCoeff = 1.0 - std::exp(-2.0 * kPi * toneHz_ / sampleRate_);
        int blen = static_cast<int>(buf_.size() / 2);
        for (int f = 0; f < frames; ++f) {
            float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
            double wow = std::sin(2.0 * kPi * 0.5 * lfoPhase_);
            double flutter = std::sin(2.0 * kPi * 6.0 * lfoPhase_);
            lfoPhase_ += 1.0 / sampleRate_;
            if (lfoPhase_ >= 1.0) lfoPhase_ -= std::floor(lfoPhase_);
            double dly = baseDelay_ + (wow * wowDepthMs_ + flutter * flutterDepthMs_) * 0.001 * sampleRate_;
            for (int c = 0; c < std::min(channels, 2); ++c) {
                double dry = frame[static_cast<size_t>(c)];
                double sat = std::tanh(dry * drive) * 0.85;
                double pos = static_cast<double>(write_) - dly;
                pos = std::fmod(pos, static_cast<double>(blen));
                if (pos < 0) pos += blen;
                int64_t i0 = static_cast<int64_t>(std::floor(pos));
                double frac = pos - static_cast<double>(i0);
                int64_t i1 = (i0 + 1) % blen;
                double wet = buf_[static_cast<size_t>(i0) * 2 + static_cast<size_t>(c)] * (1.0 - frac) +
                             buf_[static_cast<size_t>(i1) * 2 + static_cast<size_t>(c)] * frac;
                buf_[write_ * 2 + static_cast<size_t>(c)] = static_cast<float>(sat);
                lpState_[c] += toneCoeff * (wet - lpState_[c]);
                frame[static_cast<size_t>(c)] = static_cast<float>(dry * (1.0 - mix_) + lpState_[c] * mix_);
            }
            write_ = (write_ + 1) % static_cast<size_t>(blen);
        }
    }
private:
    double wowDepthMs_ = 1.5, flutterDepthMs_ = 0.3, driveDb_ = 4, toneHz_ = 12000, mix_ = 1;
    int baseDelay_ = 240;
    std::vector<float> buf_;
    size_t write_ = 0;
    double lfoPhase_ = 0, lpState_[2] = {0, 0};
    int sampleRate_ = 48000;
};

} // namespace

double BiquadState::magnitudeAt(double freqHz, double sampleRate) const {
    if (sampleRate <= 0) return 1.0;
    double w = 2.0 * kPi * freqHz / sampleRate;
    double cw = std::cos(w), sw = std::sin(w);
    double re1 = b0 + b1 * cw + b2 * (2 * cw * cw - 1);
    double im1 = -(b1 * sw + b2 * 2 * sw * cw);
    double re2 = 1 + a1 * cw + a2 * (2 * cw * cw - 1);
    double im2 = -(a1 * sw + a2 * 2 * sw * cw);
    double num = re1 * re1 + im1 * im1;
    double den = re2 * re2 + im2 * im2;
    return den > 0 ? std::sqrt(num / den) : 0.0;
}
BiquadState makePeaking(double f, double g, double q, double sr) { return toState(peakingCoeffs(f, g, q, sr)); }
BiquadState makeHighpass(double f, double q, double sr) { return toState(highpassCoeffs(f, q, sr)); }
BiquadState makeLowpass(double f, double q, double sr) { return toState(lowpassCoeffs(f, q, sr)); }
BiquadState makeBandpass(double f, double q, double sr) { return toState(bandpassCoeffs(f, q, sr)); }
BiquadState makeNotch(double f, double q, double sr) { return toState(notchCoeffs(f, q, sr)); }
BiquadState makeLowShelf(double f, double g, double q, double sr) { return toState(lowShelfCoeffs(f, g, q, sr)); }
BiquadState makeHighShelf(double f, double g, double q, double sr) { return toState(highShelfCoeffs(f, g, q, sr)); }
BiquadState makeFilter(FilterMode mode, double f, double g, double q, double sr) {
    switch (mode) {
        case FilterMode::Lowpass: return makeLowpass(f, q, sr);
        case FilterMode::Highpass: return makeHighpass(f, q, sr);
        case FilterMode::Bandpass: return makeBandpass(f, q, sr);
        case FilterMode::Notch: return makeNotch(f, q, sr);
        case FilterMode::LowShelf: return makeLowShelf(f, g, q, sr);
        case FilterMode::HighShelf: return makeHighShelf(f, g, q, sr);
        case FilterMode::Peak: return makePeaking(f, g, q, sr);
    }
    return makeLowpass(f, q, sr);
}

void FilterDsp::prepare(int sampleRate, int channels, int maxBlockFrames) {
    (void)channels; (void)maxBlockFrames;
    sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
    dirty_ = true;
    recompute();
}
void FilterDsp::configure(const std::map<std::string, double>& params) {
    cutoffHz_ = getP(params, "cutoffHz", 1000.0);
    resonance_ = getP(params, "q", 0.70710678);
    gainDb_ = getP(params, "gainDb", 0.0);
    dirty_ = true;
    recompute();
}
void FilterDsp::setParam(const std::string& name, double value) {
    if (name == "cutoffHz") { cutoffHz_ = value; dirty_ = true; }
    else if (name == "q") { resonance_ = value; dirty_ = true; }
    else if (name == "gainDb") { gainDb_ = value; dirty_ = true; }
}
void FilterDsp::reset() { for (auto& b : bands_) zeroBiquad(b); }
void FilterDsp::recompute() {
    const double sr = static_cast<double>(sampleRate_);
    double f = std::clamp(cutoffHz_, 10.0, sr * 0.49);
    double q = std::clamp(resonance_, 0.05, 20.0);
    BiquadState c = makeFilter(mode_, f, gainDb_, q, sr);
    for (auto& b : bands_) {
        double x1 = b.x1, x2 = b.x2, y1 = b.y1, y2 = b.y2;
        b = c; b.x1 = x1; b.x2 = x2; b.y1 = y1; b.y2 = y2;
    }
    dirty_ = false;
}
void FilterDsp::process(float* data, int frames, int channels) {
    if (dirty_) recompute();
    int nch = std::min(channels, 2);
    for (int f = 0; f < frames; ++f) {
        for (int c = 0; c < nch; ++c) {
            size_t idx = static_cast<size_t>(f) * static_cast<size_t>(channels) + static_cast<size_t>(c);
            double x = data[idx];
            data[idx] = static_cast<float>(bands_[static_cast<size_t>(c)].process(x));
        }
    }
}
double FilterDsp::responseDbAt(double freqHz) const {
    double m = bands_[0].magnitudeAt(freqHz, static_cast<double>(sampleRate_));
    return m > 0 ? 20.0 * std::log10(m) : -120.0;
}

void StereoDelayDsp::prepare(int sampleRate, int channels, int maxBlockFrames) {
    (void)channels; (void)maxBlockFrames;
    sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
    maxDelay_ = static_cast<int>(std::ceil(2.0 * sampleRate_)) + 2;
    buf_.assign(static_cast<size_t>(maxDelay_) * 2, 0.0f);
    write_ = 0;
}
void StereoDelayDsp::configure(const std::map<std::string, double>& p) {
    delayLeftMs_ = getP(p, "delayLeftMs", 250.0);
    delayRightMs_ = getP(p, "delayRightMs", 375.0);
    feedback_ = getP(p, "feedback", 0.3);
    crossFeedback_ = getP(p, "crossFeedback", 0.0);
    mix_ = getP(p, "mix", 0.3);
}
void StereoDelayDsp::setParam(const std::string& name, double v) {
    if (name == "delayLeftMs") delayLeftMs_ = v;
    else if (name == "delayRightMs") delayRightMs_ = v;
    else if (name == "feedback") feedback_ = v;
    else if (name == "crossFeedback") crossFeedback_ = v;
    else if (name == "mix") mix_ = v;
}
void StereoDelayDsp::reset() { std::fill(buf_.begin(), buf_.end(), 0.0f); write_ = 0; }
void StereoDelayDsp::process(float* data, int frames, int channels) {
    if (buf_.empty()) return;
    int dl = std::clamp(static_cast<int>(std::llround(delayLeftMs_ * 0.001 * sampleRate_)), 1, maxDelay_);
    int dr = std::clamp(static_cast<int>(std::llround(delayRightMs_ * 0.001 * sampleRate_)), 1, maxDelay_);
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double dryL = frame[0], dryR = channels >= 2 ? frame[1] : frame[0];
        size_t rl = (write_ + static_cast<size_t>(maxDelay_) - static_cast<size_t>(dl)) % static_cast<size_t>(maxDelay_);
        size_t rr = (write_ + static_cast<size_t>(maxDelay_) - static_cast<size_t>(dr)) % static_cast<size_t>(maxDelay_);
        double wl = buf_[rl * 2], wr = buf_[rr * 2 + 1];
        double inL = dryL + wl * feedback_ + wr * crossFeedback_;
        double inR = dryR + wr * feedback_ + wl * crossFeedback_;
        buf_[write_ * 2] = static_cast<float>(inL);
        buf_[write_ * 2 + 1] = static_cast<float>(inR);
        write_ = (write_ + 1) % static_cast<size_t>(maxDelay_);
        frame[0] = static_cast<float>(dryL * (1.0 - mix_) + wl * mix_);
        if (channels >= 2) frame[1] = static_cast<float>(dryR * (1.0 - mix_) + wr * mix_);
    }
}

void ExpanderDsp::prepare(int sampleRate, int channels, int maxBlockFrames) {
    (void)channels; (void)maxBlockFrames;
    sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
}
void ExpanderDsp::configure(const std::map<std::string, double>& p) {
    thresholdDb_ = getP(p, "thresholdDb", -40.0);
    ratio_ = getP(p, "ratio", 2.0);
    rangeDb_ = getP(p, "rangeDb", 40.0);
    double attMs = getP(p, "attackMs", 1.0), relMs = getP(p, "releaseMs", 150.0);
    attackCoeff_ = std::exp(-1.0 / std::max(1.0, attMs * 0.001 * sampleRate_));
    releaseCoeff_ = std::exp(-1.0 / std::max(1.0, relMs * 0.001 * sampleRate_));
}
void ExpanderDsp::setParam(const std::string& name, double real) {
    if (name == "thresholdDb") thresholdDb_ = real;
    else if (name == "ratio") ratio_ = real;
    else if (name == "rangeDb") rangeDb_ = real;
    else if (name == "attackMs") attackCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
    else if (name == "releaseMs") releaseCoeff_ = std::exp(-1.0 / std::max(1.0, real * 0.001 * sampleRate_));
}
void ExpanderDsp::reset() { envDb_ = -120.0; gainDb_ = 0.0; lastGr_ = 0.0; }
void ExpanderDsp::process(float* data, int frames, int channels) {
    lastGr_ = 0.0;
    for (int f = 0; f < frames; ++f) {
        float* frame = data + static_cast<size_t>(f) * static_cast<size_t>(channels);
        double l = frame[0], r = channels >= 2 ? frame[1] : frame[0];
        double level = std::max(std::fabs(l), std::fabs(r));
        double levelDb = level > 1e-9 ? 20.0 * std::log10(level) : -120.0;
        double over = levelDb - thresholdDb_;
        double target = 0.0;
        if (over < 0.0) target = std::max(-rangeDb_, over * (ratio_ - 1.0));
        double coeff = target < gainDb_ ? attackCoeff_ : releaseCoeff_;
        gainDb_ = coeff * gainDb_ + (1.0 - coeff) * target;
        double g = dbToLin(gainDb_);
        lastGr_ = std::max(lastGr_, -gainDb_);
        frame[0] = static_cast<float>(l * g);
        if (channels >= 2) frame[1] = static_cast<float>(r * g);
        (void)envDb_;
    }
}

std::unique_ptr<EffectProcessor> createEffectProcessor(const std::string& kind, int sampleRate, int channels,
                                                       const std::map<std::string, double>& params) {
    std::unique_ptr<EffectProcessor> p;
    if (kind == "eq") p = std::make_unique<EqDsp>(sampleRate);
    else if (kind == "compressor") p = std::make_unique<CompressorDsp>(sampleRate);
    else if (kind == "delay") p = std::make_unique<DelayDsp>(sampleRate);
    else if (kind == "limiter") p = std::make_unique<LimiterDsp>(sampleRate);
    else if (kind == "gate") p = std::make_unique<GateDsp>(sampleRate);
    else if (kind == "chorus") p = std::make_unique<ChorusDsp>(sampleRate);
    else if (kind == "flanger") p = std::make_unique<FlangerDsp>(sampleRate);
    else if (kind == "phaser") p = std::make_unique<PhaserDsp>(sampleRate);
    else if (kind == "reverb") p = std::make_unique<ReverbDsp>(sampleRate);
    else if (kind == "saturation") p = std::make_unique<SaturationDsp>(sampleRate);
    else if (kind == "distortion") p = std::make_unique<DistortionDsp>(sampleRate);
    else if (kind == "clipper") p = std::make_unique<ClipperDsp>(sampleRate);
    else if (kind == "stereo-imager") p = std::make_unique<StereoImagerDsp>(sampleRate);
    else if (kind == "transient-shaper") p = std::make_unique<TransientShaperDsp>(sampleRate);
    else if (kind == "multiband-compressor") p = std::make_unique<MultibandCompressorDsp>(sampleRate);
    else if (kind == "dynamic-eq") p = std::make_unique<DynamicEqDsp>(sampleRate);
    else if (kind == "de-esser") p = std::make_unique<DeEsserDsp>(sampleRate);
    else if (kind == "tape") p = std::make_unique<TapeDsp>(sampleRate);
    else if (kind == "stereo-delay") p = std::make_unique<StereoDelayDsp>();
    else if (kind == "expander") p = std::make_unique<ExpanderDsp>();
    else if (kind == "lowpass") p = std::make_unique<FilterDsp>(FilterMode::Lowpass);
    else if (kind == "highpass") p = std::make_unique<FilterDsp>(FilterMode::Highpass);
    else if (kind == "bandpass") p = std::make_unique<FilterDsp>(FilterMode::Bandpass);
    else if (kind == "notch") p = std::make_unique<FilterDsp>(FilterMode::Notch);
    else if (kind == "low_shelf") p = std::make_unique<FilterDsp>(FilterMode::LowShelf);
    else if (kind == "high_shelf") p = std::make_unique<FilterDsp>(FilterMode::HighShelf);
    else if (kind == "bell") p = std::make_unique<FilterDsp>(FilterMode::Peak);
    if (!p) return nullptr;
    p->prepare(sampleRate, channels, 8192);
    p->configure(params);
    p->reset();
    return p;
}

std::unique_ptr<EffectProcessor> createFreeFilter(FilterMode mode, int sampleRate, int channels,
                                                   const std::map<std::string, double>& params) {
    auto p = std::make_unique<FilterDsp>(mode);
    p->prepare(sampleRate, channels, 8192);
    p->configure(params);
    p->reset();
    return p;
}

bool isDspEffectKind(const std::string& k) {
    return k == "eq" || k == "compressor" || k == "delay" || k == "limiter" || k == "gate" ||
           k == "chorus" || k == "flanger" || k == "phaser" || k == "reverb" || k == "saturation" ||
           k == "distortion" || k == "clipper" || k == "stereo-imager" || k == "transient-shaper" ||
           k == "multiband-compressor" || k == "dynamic-eq" || k == "de-esser" || k == "tape";
}
std::vector<std::string> dspEffectKinds() {
    return {"eq", "compressor", "delay", "limiter", "gate", "chorus", "flanger", "phaser", "reverb",
            "saturation", "distortion", "clipper", "stereo-imager", "transient-shaper",
            "multiband-compressor", "dynamic-eq", "de-esser", "tape"};
}

} // namespace daw::dsp
