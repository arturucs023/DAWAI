#pragma once
// WAV PCM16/PCM24/float32: lectura y escritura atómica. Sin dependencias.
#include <cstdint>
#include <string>
#include <vector>

namespace daw::audio {

enum class BitDepth { Pcm16, Pcm24, Float32 };
std::string toString(BitDepth d);
bool parseBitDepth(const std::string& s, BitDepth& out);

struct WavData {
    int sampleRate = 0;
    int channels = 0;
    std::vector<float> samples; // interleaved
    int64_t frames() const { return channels > 0 ? static_cast<int64_t>(samples.size()) / channels : 0; }
    double durationSeconds() const { return sampleRate > 0 ? static_cast<double>(frames()) / sampleRate : 0.0; }
};

// Lee WAV (PCM 16/24 o IEEE float 32). En error devuelve false y rellena `error`.
bool readWav(const std::string& path, WavData& out, std::string& error);
// Escribe atómicamente (temporal + replace): nunca deja un WAV a medias en destino.
bool writeWav(const std::string& path, const float* samples, int64_t frames, int channels,
              int sampleRate, BitDepth depth, std::string& error);

} // namespace daw::audio
