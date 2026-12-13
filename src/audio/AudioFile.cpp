#include "audio/AudioFile.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace daw::audio {
namespace {

constexpr double kPi = 3.14159265358979323846;

struct ByteReader {
    const std::vector<unsigned char>& d;
    size_t pos = 0;
    explicit ByteReader(const std::vector<unsigned char>& data) : d(data) {}
    bool u8(unsigned char& v) {
        if (pos >= d.size()) return false;
        v = d[pos++];
        return true;
    }
    bool u16be(uint16_t& v) {
        unsigned char a = 0, b = 0;
        if (!u8(a) || !u8(b)) return false;
        v = static_cast<uint16_t>((a << 8) | b);
        return true;
    }
    bool u32be(uint32_t& v) {
        uint32_t x = 0;
        unsigned char b = 0;
        for (int i = 0; i < 4; ++i) {
            if (!u8(b)) return false;
            x = (x << 8) | b;
        }
        v = x;
        return true;
    }
    bool i16be(int16_t& v) {
        uint16_t u = 0;
        if (!u16be(u)) return false;
        v = static_cast<int16_t>(u);
        return true;
    }
    bool bytes(size_t n, unsigned char* out) {
        if (pos + n > d.size()) return false;
        std::memcpy(out, d.data() + pos, n);
        pos += n;
        return true;
    }
    void skip(size_t n) { pos = std::min(d.size(), pos + n); }
};

std::vector<float> computePeaks(const WavData& w, int buckets = 64) {
    std::vector<float> peaks(static_cast<size_t>(buckets), 0.0f);
    int64_t frames = w.frames();
    if (frames <= 0 || w.channels <= 0) return peaks;
    for (int b = 0; b < buckets; ++b) {
        int64_t a = frames * b / buckets;
        int64_t z = frames * (b + 1) / buckets;
        float pk = 0.0f;
        for (int64_t f = a; f < z; ++f)
            for (int c = 0; c < w.channels; ++c)
                pk = std::max(pk, std::fabs(w.samples[static_cast<size_t>(f) * static_cast<size_t>(w.channels) + static_cast<size_t>(c)]));
        peaks[static_cast<size_t>(b)] = pk;
    }
    return peaks;
}

std::string extOf(const std::string& path) {
    size_t dot = path.find_last_of('.');
    if (dot == std::string::npos) return "";
    std::string e = path.substr(dot + 1);
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

bool readAll(const std::string& path, std::vector<unsigned char>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    in.seekg(0, std::ios::end);
    std::streamoff size = in.tellg();
    if (size < 0) return false;
    in.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(size));
    return size == 0 || static_cast<bool>(in.read(reinterpret_cast<char*>(out.data()), size));
}

// --- AIFF/AIFC ---
double parseFloat80(const unsigned char* p) {
    bool negative = (p[0] & 0x80) != 0;
    int expBits = ((p[0] & 0x7F) << 8) | p[1];
    if (expBits == 0 && p[2] == 0 && p[3] == 0) return 0.0;
    uint64_t mant = 0;
    for (int i = 0; i < 8; ++i) mant = (mant << 8) | p[2 + i];
    int e = expBits - 16383 - 63;
    double v = static_cast<double>(mant);
    v = std::ldexp(v, e);
    return negative ? -v : v;
}

AudioFileMeta probeAiff(const std::vector<unsigned char>& data, bool decode) {
    AudioFileMeta m;
    m.format = "aiff";
    ByteReader r(data);
    unsigned char tag[4] = {};
    if (!r.bytes(4, tag) || std::memcmp(tag, "FORM", 4) != 0) { m.error = "AIFF: falta FORM"; return m; }
    uint32_t formLen = 0;
    r.u32be(formLen);
    if (!r.bytes(4, tag)) { m.error = "AIFF truncado"; return m; }
    bool isAifc = std::memcmp(tag, "AIFC", 4) == 0;
    if (!isAifc && std::memcmp(tag, "AIFF", 4) != 0) { m.error = "AIFF: tipo desconocido"; return m; }
    std::string compression = "NONE";
    bool haveComm = false, haveSsnd = false;
    int channels = 0, bits = 0;
    int64_t totalFrames = 0;
    double sampleRate = 0;
    size_t ssndPos = 0;
    uint32_t ssndOffset = 0;
    size_t ssndDataSize = 0;
    while (r.pos + 8 <= data.size()) {
        unsigned char id[4] = {};
        uint32_t csize = 0;
        r.bytes(4, id);
        r.u32be(csize);
        size_t chunkStart = r.pos;
        if (std::memcmp(id, "COMM", 4) == 0) {
            int16_t ch = 0;
            uint32_t frames = 0;
            int16_t bits16 = 0;
            unsigned char sr80[10] = {};
            if (csize >= 18 && r.i16be(ch) && r.u32be(frames) && r.i16be(bits16) && r.bytes(10, sr80)) {
                channels = ch;
                bits = bits16;
                totalFrames = frames;
                sampleRate = parseFloat80(sr80);
                haveComm = true;
                if (isAifc && csize >= 22) {
                    unsigned char comp[4] = {};
                    r.bytes(4, comp);
                    compression.assign(reinterpret_cast<char*>(comp), 4);
                }
            }
        } else if (std::memcmp(id, "SSND", 4) == 0) {
            uint32_t off = 0, block = 0;
            if (r.u32be(off) && r.u32be(block)) {
                ssndOffset = off;
                ssndPos = chunkStart + 8 + off;
                ssndDataSize = csize > 8 + off ? csize - 8 - off : 0;
                haveSsnd = true;
            }
        }
        r.pos = chunkStart + csize + (csize & 1u);
    }
    if (!haveComm || sampleRate <= 0 || channels <= 0) { m.error = "AIFF: COMM invalido"; return m; }
    m.sampleRate = static_cast<int>(std::lround(sampleRate));
    m.channels = channels;
    m.bitDepth = bits;
    m.frames = totalFrames;
    m.durationSeconds = sampleRate > 0 ? static_cast<double>(totalFrames) / sampleRate : 0.0;
    m.ok = true;
    if (!decode) return m;
    if (!haveSsnd) { m.error = "AIFF: falta SSND"; return m; }
    int bytesPerSample = (bits + 7) / 8;
    if (bytesPerSample <= 0 || compression == "ulaw" || compression == "alaw") {
        m.error = "AIFF: compresion no soportada (" + compression + ")";
        return m;
    }
    WavData w;
    w.sampleRate = m.sampleRate;
    w.channels = channels;
    int64_t availFrames = static_cast<int64_t>(ssndDataSize) / (bytesPerSample * channels);
    int64_t useFrames = std::min(totalFrames, availFrames);
    if (useFrames <= 0) { m.error = "AIFF: sin muestras"; return m; }
    w.samples.resize(static_cast<size_t>(useFrames) * static_cast<size_t>(channels));
    for (int64_t f = 0; f < useFrames; ++f) {
        for (int c = 0; c < channels; ++c) {
            size_t at = ssndPos + (static_cast<size_t>(f) * static_cast<size_t>(channels) + static_cast<size_t>(c)) * static_cast<size_t>(bytesPerSample);
            double v = 0;
            auto byteAt = [&](size_t i) { return i < data.size() ? data[i] : static_cast<unsigned char>(0); };
            if (compression == "fl32" || compression == "FL32") {
                uint32_t u = (static_cast<uint32_t>(byteAt(at)) << 24) | (static_cast<uint32_t>(byteAt(at + 1)) << 16) |
                             (static_cast<uint32_t>(byteAt(at + 2)) << 8) | byteAt(at + 3);
                float fv = 0;
                std::memcpy(&fv, &u, 4);
                v = fv;
            } else if (compression == "sowt") { // little-endian
                uint32_t u = 0;
                for (int i = 0; i < bytesPerSample; ++i) u |= static_cast<uint32_t>(byteAt(at + i)) << (8 * i);
                if (bits == 8) v = (static_cast<int>(static_cast<int8_t>(u)) / 128.0);
                else {
                    int32_t sv = static_cast<int32_t>(u << (32 - bits * 8 < 32 ? 32 - bits * 8 : 0)) >> (32 - bits * 8 < 32 ? 32 - bits * 8 : 0);
                    v = static_cast<double>(sv) / std::pow(2.0, bits - 1);
                }
            } else { // NONE: big-endian
                uint32_t u = 0;
                for (int i = 0; i < bytesPerSample; ++i) u = (u << 8) | byteAt(at + i);
                if (bits == 8) v = (static_cast<int>(static_cast<int8_t>(u)) / 128.0);
                else {
                    int shift = 32 - bits * 8;
                    int32_t sv = static_cast<int32_t>(u << shift) >> shift;
                    v = static_cast<double>(sv) / std::pow(2.0, bits - 1);
                }
            }
            w.samples[static_cast<size_t>(f) * static_cast<size_t>(channels) + static_cast<size_t>(c)] = static_cast<float>(v);
        }
    }
    m.decoded = w;
    m.decodedOk = true;
    m.ok = true;
    m.peaks = computePeaks(w);
    return m;
}

// --- FLAC (solo metadatos STREAMINFO) ---
AudioFileMeta probeFlac(const std::vector<unsigned char>& data) {
    AudioFileMeta m;
    m.format = "flac";
    if (data.size() < 42 || std::memcmp(data.data(), "fLaC", 4) != 0) { m.error = "FLAC: cabecera invalida"; return m; }
    unsigned char blockType = data[4] & 0x7F;
    uint32_t blockLen = (static_cast<uint32_t>(data[5]) << 16) | (static_cast<uint32_t>(data[6]) << 8) | data[7];
    if (blockType != 0 || blockLen < 34 || data.size() < 8 + 18) { m.error = "FLAC: sin STREAMINFO"; return m; }
    const unsigned char* si = data.data() + 8;
    uint32_t sr = (static_cast<uint32_t>(si[10]) << 12) | (static_cast<uint32_t>(si[11]) << 4) | (si[12] >> 4);
    int ch = ((si[12] >> 1) & 0x7) + 1;
    int bps = (((si[12] & 0x1) << 4) | (si[13] >> 4)) + 1;
    uint64_t total = (static_cast<uint64_t>(si[13] & 0xF) << 32) |
                     (static_cast<uint64_t>(si[14]) << 24) | (static_cast<uint64_t>(si[15]) << 16) |
                     (static_cast<uint64_t>(si[16]) << 8) | si[17];
    m.sampleRate = static_cast<int>(sr);
    m.channels = ch;
    m.bitDepth = bps;
    m.frames = static_cast<int64_t>(total);
    m.durationSeconds = sr > 0 ? static_cast<double>(total) / sr : 0.0;
    m.ok = sr > 0 && ch > 0;
    m.error = "flac: solo metadatos (sin decodificador en este motor)";
    return m;
}

// --- MP3 (solo metadatos por escaneo de frames) ---
AudioFileMeta probeMp3(const std::vector<unsigned char>& data) {
    AudioFileMeta m;
    m.format = "mp3";
    size_t pos = 0;
    if (data.size() >= 10 && std::memcmp(data.data(), "ID3", 3) == 0) {
        uint32_t sz = ((data[6] & 0x7F) << 21) | ((data[7] & 0x7F) << 14) | ((data[8] & 0x7F) << 7) | (data[9] & 0x7F);
        pos = 10 + sz;
    }
    static const int kBitratesV1L3[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static const int kBitratesV2L3[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    static const int kSrs[3][4] = {{11025, 12000, 8000, 0}, {0, 0, 0, 0}, {22050, 24000, 16000, 0}};
    static const int kSrsV1[4] = {44100, 48000, 32000, 0};
    int64_t frames = 0;
    int sr = 0, channels = 0, samplesPerFrame = 1152;
    size_t guard = 0;
    while (pos + 4 <= data.size() && guard++ < 200000) {
        if (!(data[pos] == 0xFF && (data[pos + 1] & 0xE0) == 0xE0)) { ++pos; continue; }
        int verBits = (data[pos + 1] >> 3) & 0x3;   // 3=MPEG1, 2=MPEG2, 0=MPEG2.5
        int layerBits = (data[pos + 1] >> 1) & 0x3; // 01 = Layer III
        if (layerBits != 1 || verBits == 1) { ++pos; continue; }
        int brIdx = (data[pos + 2] >> 4) & 0xF;
        int srIdx = (data[pos + 2] >> 2) & 0x3;
        int padding = (data[pos + 2] >> 1) & 0x1;
        int chMode = (data[pos + 3] >> 6) & 0x3;
        int frameSr = 0, bitrate = 0, frameLen = 0, spf = 1152;
        if (verBits == 3) {
            frameSr = kSrsV1[srIdx];
            bitrate = kBitratesV1L3[brIdx] * 1000;
            if (frameSr > 0 && bitrate > 0) frameLen = 144 * bitrate / frameSr + padding;
        } else {
            frameSr = verBits == 2 ? kSrs[2][srIdx] : kSrs[0][srIdx];
            bitrate = kBitratesV2L3[brIdx] * 1000;
            spf = 576;
            if (frameSr > 0 && bitrate > 0) frameLen = 72 * bitrate / frameSr + padding;
        }
        if (frameSr <= 0 || frameLen <= 0) { ++pos; continue; }
        if (sr == 0) { sr = frameSr; channels = chMode == 3 ? 1 : 2; samplesPerFrame = spf; }
        ++frames;
        pos += static_cast<size_t>(frameLen);
    }
    if (frames == 0 || sr == 0) { m.error = "MP3: sin frames validos"; return m; }
    m.sampleRate = sr;
    m.channels = channels;
    m.bitDepth = 0;
    int64_t totalSamples = frames * samplesPerFrame;
    m.frames = totalSamples;
    m.durationSeconds = sr > 0 ? static_cast<double>(totalSamples) / sr : 0.0;
    m.ok = true;
    m.error = "mp3: solo metadatos (sin decodificador en este motor)";
    return m;
}

// --- OGG Vorbis (solo metadatos) ---
AudioFileMeta probeOgg(const std::vector<unsigned char>& data) {
    AudioFileMeta m;
    m.format = "ogg";
    size_t pos = 0;
    int64_t lastGranule = -1;
    int sr = 0, channels = 0;
    while (pos + 27 <= data.size()) {
        if (std::memcmp(data.data() + pos, "OggS", 4) != 0) break;
        uint64_t granule = 0;
        for (int i = 0; i < 8; ++i) granule |= static_cast<uint64_t>(data[pos + 6 + static_cast<size_t>(i)]) << (8 * i);
        int segCount = data[pos + 26];
        size_t payloadPos = pos + 27 + static_cast<size_t>(segCount);
        int payloadLen = 0;
        for (int i = 0; i < segCount && pos + 26 + static_cast<size_t>(i) < data.size(); ++i) payloadLen += data[pos + 26 + static_cast<size_t>(i)];
        if (sr == 0 && payloadPos + 30 <= data.size() && std::memcmp(data.data() + payloadPos, "\x01vorbis", 7) == 0) {
            channels = data[payloadPos + 11];
            sr = static_cast<int>(static_cast<uint32_t>(data[payloadPos + 12]) |
                                   (static_cast<uint32_t>(data[payloadPos + 13]) << 8) |
                                   (static_cast<uint32_t>(data[payloadPos + 14]) << 16) |
                                   (static_cast<uint32_t>(data[payloadPos + 15]) << 24));
        }
        if (static_cast<int64_t>(granule) >= 0) lastGranule = static_cast<int64_t>(granule);
        size_t next = payloadPos + static_cast<size_t>(payloadLen);
        if (next <= pos) break;
        pos = next;
    }
    if (sr <= 0) { m.error = "OGG: sin cabecera Vorbis valida"; return m; }
    m.sampleRate = sr;
    m.channels = channels;
    m.frames = lastGranule;
    m.durationSeconds = lastGranule > 0 ? static_cast<double>(lastGranule) / sr : 0.0;
    m.ok = true;
    m.error = "ogg: solo metadatos (sin decodificador en este motor)";
    return m;
}

} // namespace

AudioFileMeta probeAudioFile(const std::string& path, bool decodeAudio) {
    AudioFileMeta m;
    std::string ext = extOf(path);
    if (ext == "wav") {
        WavData w;
        std::string err;
        m.format = "wav";
        if (!readWav(path, w, err)) {
            m.error = err;
            return m;
        }
        m.sampleRate = w.sampleRate;
        m.channels = w.channels;
        m.bitDepth = 16; // readWav no conserva la profundidad: se infiere al escanear en el handler si hace falta
        m.frames = w.frames();
        m.durationSeconds = w.durationSeconds();
        m.ok = true;
        m.decodedOk = true;
        m.decoded = w;
        m.peaks = computePeaks(w);
        return m;
    }
    std::vector<unsigned char> data;
    if (!readAll(path, data)) {
        m.error = "no se pudo leer el archivo";
        return m;
    }
    if (ext == "aiff" || ext == "aif") return probeAiff(data, decodeAudio);
    if (ext == "flac") return probeFlac(data);
    if (ext == "mp3") return probeMp3(data);
    if (ext == "ogg") return probeOgg(data);
    m.error = "formato no soportado: ." + ext;
    return m;
}

double estimateBpm(const WavData& w) {
    if (w.sampleRate <= 0 || w.frames() < w.sampleRate) return 0.0;
    const int win = 1024, hop = 256;
    std::vector<double> energies;
    for (int64_t start = 0; start + win <= w.frames(); start += hop) {
        double e = 0;
        for (int i = 0; i < win; ++i) {
            double acc = 0;
            for (int c = 0; c < w.channels; ++c)
                acc += w.samples[static_cast<size_t>(start + i) * static_cast<size_t>(w.channels) + static_cast<size_t>(c)];
            double mono = acc / std::max(1, w.channels);
            e += mono * mono;
        }
        energies.push_back(e / win);
    }
    if (energies.size() < 16) return 0.0;
    std::vector<double> nov(energies.size(), 0.0);
    for (size_t i = 1; i < energies.size(); ++i) nov[i] = std::max(0.0, energies[i] - energies[i - 1]);
    double mean = 0;
    for (double v : nov) mean += v;
    mean /= static_cast<double>(nov.size());
    for (double& v : nov) v -= mean;
    double hopSec = static_cast<double>(hop) / w.sampleRate;
    double bestCorr = -1e30;
    double bestBpm = 0;
    for (double bpm = 60.0; bpm <= 180.0; bpm += 0.5) {
        double lagSec = 60.0 / bpm;
        auto lag = static_cast<size_t>(std::llround(lagSec / hopSec));
        if (lag < 1 || lag >= nov.size() / 2) continue;
        double corr = 0;
        size_t n = nov.size() - lag;
        for (size_t i = 0; i < n; ++i) corr += nov[i] * nov[i + lag];
        corr /= static_cast<double>(n);
        if (corr > bestCorr) { bestCorr = corr; bestBpm = bpm; }
    }
    // Confianza: correlacion normalizada contra la energia de la serie.
    double var = 0;
    for (double v : nov) var += v * v;
    var /= static_cast<double>(nov.size());
    if (var <= 0 || bestCorr / var < 0.08) return 0.0;
    return bestBpm;
}

std::string estimateKey(const WavData& w, double* confidenceOut) {
    if (confidenceOut) *confidenceOut = 0.0;
    if (w.sampleRate <= 0 || w.frames() < 4096) return "";
    const int win = 4096, hop = 2048;
    double chroma[12] = {};
    // Goertzel por clase de tono en 4 octavas (midi 36..83).
    for (int64_t start = 0; start + win <= w.frames(); start += hop) {
        for (int midi = 36; midi <= 83; ++midi) {
            double freq = 440.0 * std::pow(2.0, (midi - 69) / 12.0);
            if (freq >= w.sampleRate * 0.5) continue;
            double coeff = 2.0 * kPi * freq / w.sampleRate;
            double sPrev = 0, sPrev2 = 0;
            double cw = std::cos(coeff);
            for (int i = 0; i < win; ++i) {
                double acc = 0;
                for (int c = 0; c < w.channels; ++c)
                    acc += w.samples[static_cast<size_t>(start + i) * static_cast<size_t>(w.channels) + static_cast<size_t>(c)];
                double x = acc / std::max(1, w.channels);
                double s = x + 2.0 * cw * sPrev - sPrev2;
                sPrev2 = sPrev;
                sPrev = s;
            }
            double power = sPrev * sPrev + sPrev2 * sPrev2 - 2.0 * cw * sPrev * sPrev2;
            chroma[((midi % 12) + 12) % 12] += std::max(0.0, power);
        }
    }
    double total = 0;
    for (double v : chroma) total += v;
    if (total <= 0) return "";
    for (double& v : chroma) v /= total;
    static const double kMaj[12] = {6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88};
    static const double kMin[12] = {6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17};
    static const char* kNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    double best = -1e30;
    int bestRoot = 0;
    bool bestMinor = false;
    for (int root = 0; root < 12; ++root) {
        for (int mode = 0; mode < 2; ++mode) {
            const double* prof = mode == 0 ? kMaj : kMin;
            double score = 0;
            for (int pc = 0; pc < 12; ++pc) score += chroma[pc] * prof[((pc - root) % 12 + 12) % 12];
            if (score > best) { best = score; bestRoot = root; bestMinor = mode == 1; }
        }
    }
    double profSum = 0;
    const double* bp = bestMinor ? kMin : kMaj;
    for (int pi = 0; pi < 12; ++pi) profSum += bp[pi];
    if (confidenceOut) *confidenceOut = std::max(0.0, std::min(1.0, best / std::max(1e-9, profSum) * 4.0));
    return std::string(kNames[bestRoot]) + (bestMinor ? " minor" : " major");
}

} // namespace daw::audio
