#pragma once
// Time-stretch y pitch-shift offline por phase vocoder (FFT radix-2, ventana
// Hann). tempoFactor > 1 alarga sin cambiar el tono; pitchSemitones desplaza
// la altura manteniendo la duracion. Procesamiento por canal independiente.
#include "audio/Wav.hpp"
#include <string>

namespace daw::audio {

// out = entrada estirada por tempoFactor (duracion x tempoFactor) y, si
// pitchSemitones != 0, con la altura desplazada (duracion restaurada).
bool stretchWav(const WavData& in, double tempoFactor, int pitchSemitones, WavData& out, std::string& error);

} // namespace daw::audio
