#pragma once
// Exportación MP3 mediante el Microsoft MP3 Encoder (Media Foundation MFT).
// No se enlaza ni redistribuye ningún codec: se usa el componente del SO en
// tiempo de ejecución (ver PHASE_2_REPORT.md, sección de licencias).
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace daw::audio {

// Codifica samples float interleaved a MP3 (stereo/mono). Escritura atómica.
// progress 0..1 y cancelación cooperativa opcionales (jobs).
bool encodeMp3File(const float* samples, int64_t frames, int channels, int sampleRate,
                   int bitrateKbps, const std::string& path, std::string& error,
                   const std::function<void(double)>* progress = nullptr,
                   const std::atomic<bool>* cancelRequested = nullptr);

} // namespace daw::audio
