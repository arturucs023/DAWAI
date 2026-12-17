#include "Wav.hpp"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace daw::audio {
namespace fs = std::filesystem;

std::string toString(BitDepth d) {
    switch (d) {
        case BitDepth::Pcm16: return "pcm16";
        case BitDepth::Pcm24: return "pcm24";
        case BitDepth::Float32: return "float32";
    }
    return "pcm16";
}
bool parseBitDepth(const std::string& s, BitDepth& out) {
    if (s == "pcm16") { out = BitDepth::Pcm16; return true; }
    if (s == "pcm24") { out = BitDepth::Pcm24; return true; }
    if (s == "float32") { out = BitDepth::Float32; return true; }
    return false;
}

namespace {
uint16_t rd16(const unsigned char* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t rd32(const unsigned char* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
void wr16(std::ostream& o, uint16_t v) { unsigned char b[2] = {static_cast<unsigned char>(v), static_cast<unsigned char>(v >> 8)}; o.write(reinterpret_cast<char*>(b), 2); }
void wr32(std::ostream& o, uint32_t v) { unsigned char b[4] = {static_cast<unsigned char>(v), static_cast<unsigned char>(v >> 8), static_cast<unsigned char>(v >> 16), static_cast<unsigned char>(v >> 24)}; o.write(reinterpret_cast<char*>(b), 4); }
}

bool readWav(const std::string& path, WavData& out, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) { error = "no se puede abrir: " + path; return false; }
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() < 44 || std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
        error = "no es un WAV RIFF válido: " + path; return false;
    }
    bool haveFmt = false, haveData = false;
    uint16_t format = 0, channels = 0, bits = 0;
    uint32_t sampleRate = 0;
    const unsigned char* dataPtr = nullptr;
    uint32_t dataSize = 0;
    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const unsigned char* hdr = bytes.data() + pos;
        uint32_t chunkSize = rd32(hdr + 4);
        size_t chunkStart = pos + 8;
        if (chunkStart + chunkSize > bytes.size()) { error = "chunk WAV truncado"; return false; }
        if (std::memcmp(hdr, "fmt ", 4) == 0) {
            if (chunkSize < 16) { error = "chunk fmt demasiado corto"; return false; }
            format = rd16(bytes.data() + chunkStart);
            channels = rd16(bytes.data() + chunkStart + 2);
            sampleRate = rd32(bytes.data() + chunkStart + 4);
            bits = rd16(bytes.data() + chunkStart + 14);
            haveFmt = true;
        } else if (std::memcmp(hdr, "data", 4) == 0) {
            dataPtr = bytes.data() + chunkStart;
            dataSize = chunkSize;
            haveData = true;
        }
        pos = chunkStart + chunkSize + (chunkSize & 1u);
    }
    if (!haveFmt || !haveData) { error = "WAV sin fmt/data"; return false; }
    if (channels == 0 || sampleRate == 0) { error = "WAV con canales/sr inválidos"; return false; }
    out.sampleRate = static_cast<int>(sampleRate);
    out.channels = channels;
    out.samples.clear();
    if (format == 1 && bits == 16) {
        size_t n = dataSize / 2;
        out.samples.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            int16_t v = static_cast<int16_t>(rd16(dataPtr + i * 2));
            out.samples.push_back(static_cast<float>(v) / 32768.0f);
        }
    } else if (format == 1 && bits == 24) {
        size_t n = dataSize / 3;
        out.samples.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            const unsigned char* p = dataPtr + i * 3;
            int32_t v = static_cast<int32_t>(p[0]) | (static_cast<int32_t>(p[1]) << 8) | (static_cast<int32_t>(p[2]) << 16);
            if (v & 0x800000) v -= 0x1000000;
            out.samples.push_back(static_cast<float>(v) / 8388608.0f);
        }
    } else if (format == 3 && bits == 32) {
        size_t n = dataSize / 4;
        out.samples.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            uint32_t u = rd32(dataPtr + i * 4);
            float f; std::memcpy(&f, &u, 4);
            out.samples.push_back(f);
        }
    } else if (format == 1 && bits == 8) {
        size_t n = dataSize;
        out.samples.reserve(n);
        for (size_t i = 0; i < n; ++i) out.samples.push_back((static_cast<int>(dataPtr[i]) - 128) / 128.0f);
    } else {
        error = "formato WAV no soportado (format=" + std::to_string(format) + ", bits=" + std::to_string(bits) + ")";
        return false;
    }
    return true;
}

bool writeWav(const std::string& path, const float* samples, int64_t frames, int channels,
              int sampleRate, BitDepth depth, std::string& error) {
    if (channels <= 0 || sampleRate <= 0 || frames < 0) { error = "parámetros WAV inválidos"; return false; }
    const uint16_t bits = depth == BitDepth::Pcm16 ? 16 : (depth == BitDepth::Pcm24 ? 24 : 32);
    const uint16_t format = depth == BitDepth::Float32 ? 3 : 1;
    const uint32_t bytesPerSample = bits / 8;
    const uint64_t dataSize64 = static_cast<uint64_t>(frames) * static_cast<uint32_t>(channels) * bytesPerSample;
    if (dataSize64 > 0xFFFFFFF0ull) { error = "WAV demasiado grande para RIFF"; return false; }
    const uint32_t dataSize = static_cast<uint32_t>(dataSize64);

    fs::path target(path);
    fs::path tmp = target;
    tmp += ".tmp";
    std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
    if (!o) { error = "no se puede crear: " + tmp.string(); return false; }
    auto fail = [&](const char* m) { error = m; o.close(); std::error_code ec; fs::remove(tmp, ec); return false; };

    o.write("RIFF", 4); wr32(o, 36 + dataSize); o.write("WAVE", 4);
    o.write("fmt ", 4); wr32(o, 16);
    wr16(o, format); wr16(o, static_cast<uint16_t>(channels)); wr32(o, static_cast<uint32_t>(sampleRate));
    wr32(o, static_cast<uint32_t>(sampleRate * channels * bytesPerSample));
    wr16(o, static_cast<uint16_t>(channels * bytesPerSample)); wr16(o, bits);
    o.write("data", 4); wr32(o, dataSize);

    std::vector<unsigned char> buf;
    buf.reserve(65536);
    auto flushBuf = [&]() { if (!buf.empty()) { o.write(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size())); buf.clear(); } };
    const int64_t total = frames * channels;
    for (int64_t i = 0; i < total; ++i) {
        float f = samples ? samples[i] : 0.0f;
        if (!std::isfinite(f)) f = 0.0f;
        if (depth == BitDepth::Float32) {
            // Fase 2B.2: float32 conserva el headroom real (> 1.0) del mezclador;
            // solo PCM16/PCM24 recortan a [-1, 1]. No se normaliza implicitamente.
            uint32_t u;
            std::memcpy(&u, &f, 4);
            for (int b = 0; b < 4; ++b) buf.push_back(static_cast<unsigned char>(u >> (8 * b)));
        } else {
            f = std::max(-1.0f, std::min(1.0f, f));
            if (depth == BitDepth::Pcm16) {
                int32_t v = static_cast<int32_t>(std::lround(f * 32767.0f));
                uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(v));
                buf.push_back(static_cast<unsigned char>(u)); buf.push_back(static_cast<unsigned char>(u >> 8));
            } else {
                int32_t v = static_cast<int32_t>(std::lround(f * 8388607.0f));
                uint32_t u = static_cast<uint32_t>(v);
                buf.push_back(static_cast<unsigned char>(u)); buf.push_back(static_cast<unsigned char>(u >> 8)); buf.push_back(static_cast<unsigned char>(u >> 16));
            }
        }
        if (buf.size() >= 65536) flushBuf();
    }
    flushBuf();
    o.flush();
    if (!o) return fail("error escribiendo WAV");
    o.close();
    std::error_code ec;
    fs::rename(tmp, target, ec);
    if (ec) {
        // rename no reemplaza en todos los FS: reintento con remove previo.
        fs::remove(target, ec);
        fs::rename(tmp, target, ec);
        if (ec) { error = "no se pudo publicar el WAV: " + ec.message(); fs::remove(tmp, ec); return false; }
    }
    return true;
}

} // namespace daw::audio
