#pragma once
// Render offline y por bloques (en vivo): misma pila de mezcla.
// Fase 1: sintetizador interno (sine/saw/square + ADSR), ganancia/pan/mute/solo,
// clips de audio WAV precargados. Sin plugins (Fase 3).
#include "core/Project.hpp"
#include "audio/Wav.hpp"
#include "audio/Effects.hpp"
#include "audio/Pdc.hpp"
#include "audio/Recording.hpp"
#include "audio/NativeInstruments.hpp"
#include "plugins/Vst3Host.hpp"
#include "plugins/ClapHost.hpp"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace daw::audio {

struct RenderOptions {
    int sampleRate = 48000;
    int channels = 2;
    int64_t startTick = 0;
    int64_t endTick = -1; // -1 = fin del proyecto
    bool normalize = false;
    BitDepth bitDepth = BitDepth::Pcm16;
    int64_t onlyTrackId = -1; // >=0: solo esa pista (stems)
    std::function<void(double)> progress; // 0..1 por chunk (jobs)
    const std::atomic<bool>* cancelRequested = nullptr;
};

struct RenderStats {
    double peak = 0.0;
    double rms = 0.0;
    int64_t frames = 0;
    double durationSeconds = 0.0;
    int sampleRate = 0;
    int channels = 0;
    bool silent = true;
};

struct RenderResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    std::vector<float> samples; // interleaved
    RenderStats stats;
};

int64_t ticksToSamples(const daw::core::Project& p, int64_t ticks, int sampleRate);
int64_t samplesToTicks(const daw::core::Project& p, int64_t samples, int sampleRate);

// `baseDir`: carpeta para resolver rutas relativas de clips de audio.
RenderResult renderProject(const daw::core::Project& project, const RenderOptions& opt,
                           const std::string& baseDir);

struct BlockRenderer {
    struct Voice {
        bool active = false;
        int64_t samplesLeft = 0;
        int64_t totalSamples = 1;
        int64_t delaySamples = 0; // retardo hasta el inicio real de la nota
        int64_t ageSamples = 0;   // edad desde el inicio (para ADSR)
        double phase = 0.0;
        double freq = 440.0;
        double amp = 0.5;
        int preset = 0; // builtin clasico: 0 sine 1 saw 2 square
        int trackIdx = -1;
        double gainL = 1.0, gainR = 1.0;
        // Instrumentos nativos (Fase 6)
        int nativeKind = 0; // NativeKindTag (0 = builtin clasico)
        double phase2 = 0.0, filtLo = 0.0, filtBand = 0.0, freqCur = 440.0, lfoPhase = 0.0, samplePos = 0.0;
        uint32_t rngState = 2463534242u;
    };

    daw::core::Project project;
    int sampleRate = 48000;
    int channels = 2;
    std::vector<char> trackAudible; // por índice de pista
    struct NoteEvent {
        int64_t startSample = 0, endSample = 0;
        int trackIdx = -1, pitch = 60, velocity = 100, preset = 0;
        int nativeKind = 0;
    };
    std::vector<NoteEvent> events;
    size_t nextEvent = 0;
    struct AudioSeg {
        int trackIdx = -1;
        int64_t startSample = 0, offsetSample = 0, lengthSamples = 0;
        int64_t fadeInSamples = 0, fadeOutSamples = 0;
        std::shared_ptr<const WavData> wav;
    };
    std::vector<AudioSeg> audioSegs;
    struct PluginTrackState {
        int trackIdx = -1;
        bool isVst3 = false;
        std::unique_ptr<daw::plugins::ClapPluginInstance> inst;
        std::unique_ptr<daw::plugins::Vst3PluginInstance> vst3;
        std::vector<NoteEvent> events;
        std::vector<char> offSent;
        size_t nextOn = 0;
        std::vector<int> activePitches;
        std::vector<daw::plugins::PluginNoteEvent> pending;
        std::vector<float> scratch;
        std::string lastError;
    };
    std::vector<PluginTrackState> pluginTracks;
    Voice voices[64] = {};
    int64_t endSampleAbs = 0;
    // Routing de buses: ordinal de bus por pista (-1 si no es bus) y sends resueltos.
    std::vector<int> busOrdinalByTrack;
    std::vector<int> busTrackIdxs; // ordinal -> índice de pista
    std::vector<std::vector<std::pair<int, double>>> sendsByTrack; // [trackIdx] -> (busOrdinal, ganancia lineal)
    std::vector<float> busScratch; // frames * 2 por bus (reutilizado entre bloques)
    // Cadenas de efectos y buffers internos por pista (Fase 2)
    std::vector<EffectChain> trackChains;                    // por índice de pista
    std::vector<std::vector<float>> trackScratch;            // por pista: frames*2
    // Instrumentos nativos (Fase 6): params base por pista + copia del bloque (con fxParam).
    std::vector<NativeSynthParams> synthParams_;
    std::vector<NativeSynthParams> blockSynth_;
    std::vector<const NativeInstrumentDef*> synthDefs_;
    std::map<int, std::shared_ptr<const WavData>> samplerWav_;
    // Sidechain (Fase 6): fuente por entrada de cadena (-1 = ninguna) y buffer del bloque anterior.
    std::vector<std::vector<int>> chainSidechainSrc_;
    std::vector<std::vector<float>> sidechainCache_;
    // PDC (Fase 2): líneas de retardo por ruta, calculadas en init().
    struct DelayLine {
        std::vector<float> buf; // frames*2 (tamaño == retardo, o vacío si 0)
        size_t writePos = 0;
        int64_t delay = 0;
        void init(int64_t d) {
            delay = d;
            writePos = 0;
            buf.assign(d > 0 ? static_cast<size_t>(d) * 2 : 0, 0.0f);
        }
        void reset() {
            writePos = 0;
            std::fill(buf.begin(), buf.end(), 0.0f);
        }
        void process(float* data, int frames) {
            if (delay <= 0 || buf.empty()) return;
            size_t n = buf.size() / 2;
            for (int f = 0; f < frames; ++f) {
                float inL = data[static_cast<size_t>(f) * 2];
                float inR = data[static_cast<size_t>(f) * 2 + 1];
                float outL = buf[writePos * 2];
                float outR = buf[writePos * 2 + 1];
                buf[writePos * 2] = inL;
                buf[writePos * 2 + 1] = inR;
                data[static_cast<size_t>(f) * 2] = outL;
                data[static_cast<size_t>(f) * 2 + 1] = outR;
                writePos = (writePos + 1) % n;
            }
        }
    };
    PdcInfo pdc_;
    std::vector<DelayLine> directDelays_;                          // por pista
    std::vector<std::vector<DelayLine>> sendDelays_;               // [track][busOrdinal]
    std::vector<DelayLine> busDelays_;                             // por bus
    std::vector<float> pdcTmp_, sendTmp_, busTmp_;
    const PdcInfo& pdcInfo() const { return pdc_; }
    // Picos por pista para medidores (GUI): escritos por el hilo de audio.
    // (array único: std::atomic no es copiable, un vector no vale aquí)
    std::unique_ptr<std::atomic<float>[]> trackPeaks_;
    size_t trackPeakCount_ = 0;
    float trackPeak(int idx) const {
        return (trackPeaks_ && idx >= 0 && static_cast<size_t>(idx) < trackPeakCount_)
                   ? trackPeaks_[static_cast<size_t>(idx)].load(std::memory_order_relaxed)
                   : 0.0f;
    }
    // Monitorización en vivo (Fase 2): anillo de captura compartido.
    std::shared_ptr<SampleRing> monitorRing_;
    void setMonitorRing(std::shared_ptr<SampleRing> ring) { monitorRing_ = std::move(ring); }
    double maxGainReductionDb() const {
        double m = 0;
        for (const auto& c : trackChains) m = std::max(m, c.maxGainReductionDb());
        return m;
    }

    bool init(const daw::core::Project& proj, int sr, int ch, const std::string& baseDir, std::string& error,
              int64_t onlyTrackId = -1);
    // Editores nativos de plugin (Fase 3). effectId=0 -> instrumento de la pista.
    bool openEditorFor(int64_t trackId, int64_t effectId, void* parentHwnd, std::string& error);
    bool capturePluginStateFor(int64_t trackId, int64_t effectId, std::string& outBase64, std::string& error);
    bool closeEditorFor(int64_t trackId, int64_t effectId);
    void closeAllEditors();
    void seekSample(int64_t sampleAbs);
    // Renderiza `frames` desde la posición absoluta indicada (sin estado oculto
    // de posición: el llamador manda; las voces se reconstruyen al saltar atrás).
    void renderBlock(float* out, int frames, int64_t startSampleAbs);
};

int presetIndex(const std::string& preset);

} // namespace daw::audio
