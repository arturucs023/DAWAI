#pragma once
// Sonda de archivos de audio para el sistema de bibliotecas: metadatos de
// cabecera para WAV/AIFF/FLAC/MP3/OGG y decodificacion real de WAV (readWav)
// y AIFF (parser propio). FLAC/MP3/OGG exponen metadatos de cabecera pero
// decodedOk=false hasta integrar un decodificador.
#include "audio/Wav.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace daw::audio {

struct AudioFileMeta {
    bool ok = false;          // probe de cabecera correcto
    bool decodedOk = false;   // hay muestras decodificadas utilizables
    std::string error;
    std::string format;       // wav|aiff|flac|mp3|ogg
    int sampleRate = 0;
    int channels = 0;
    int bitDepth = 0;         // 0 = desconocido (perdida)
    int64_t frames = 0;
    double durationSeconds = 0;
    std::vector<float> peaks; // 64 buckets (solo si decodedOk)
    WavData decoded;          // valido si decodedOk
};

AudioFileMeta probeAudioFile(const std::string& path, bool decodeAudio);
// Estimacion de tempo (60..180 BPM) por autocorrelacion de la novedad de
// energia; 0 si no hay confianza. Es una estimacion, no una medida exacta.
double estimateBpm(const WavData& w);
// Estimacion de tonalidad por correlacion de croma con perfiles
// mayor/menor. Devuelve "" si no hay senal; confidence en [0,1].
std::string estimateKey(const WavData& w, double* confidenceOut);

} // namespace daw::audio
