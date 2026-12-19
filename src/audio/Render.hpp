#pragma once
// Render offline y por bloques (en vivo): misma pila de mezcla.
// Fase 2B.5: el enrutamiento se compila desde RoutingGraph mediante dawgraph
// (orden topologico + PDC por arista) y lo ejecuta este mismo renderer tanto
// en reproduccion WASAPI como en render offline.
#include "core/Project.hpp"
#include "core/RoutingGraph.hpp"
#include "audio/Wav.hpp"
#include "audio/Effects.hpp"
#include "audio/Pdc.hpp"
#include "audio/Recording.hpp"
#include "audio/NativeInstruments.hpp"
#include "audio/RoutingPlan.hpp"
#include "plugins/Vst3Host.hpp"
#include "plugins/ClapHost.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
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

// Operacion de parametro en caliente (cola SPSC control->RT, sin recompilar
// topologia). indices = indice estable de pista o de arista en el renderer.
struct LiveParamOp {
    enum Kind : int {
        TrackGainDb = 0,
        TrackPan,
        TrackMute,
        TrackSolo,
        MasterGainDb,
        EdgeGainDb,
        EdgeEnabled,
        EdgeSendMode, // value: 0 post_fader, 1 pre_fader
        FxGridParam,  // index = indice de binding FX Grid (findFxGridParamBinding)
    };
    int kind = 0;
    int index = 0;
    double value = 0.0;
};

struct RoutingLevelSnapshot {
    std::string nodeId;
    int64_t trackId = 0;
    bool isMaster = false;
    float peakL = 0.0f;
    float peakR = 0.0f;
    float rms = 0.0f;
    bool clipped = false;
};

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
    int64_t onlyTrackId_ = -1;
    std::vector<char> trackAudible; // por índice de pista (estado inicial)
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
    // Routing de buses legacy (se conserva para monitorizacion/compatibilidad).
    std::vector<int> busOrdinalByTrack;
    std::vector<int> busTrackIdxs;
    std::vector<std::vector<std::pair<int, double>>> sendsByTrack;
    // Cadenas de efectos y buffers internos por pista (y cadena Master)
    std::vector<EffectChain> trackChains;
    EffectChain masterChain_;
    std::vector<std::vector<float>> trackScratch;      // fuente/entrada -> post-fader
    std::vector<std::vector<float>> preFaderScratch_;  // post-FX pre-fader
    std::vector<std::vector<float>> sidechainCache_;   // compatibilidad (post-FX)
    std::vector<NativeSynthParams> synthParams_;
    std::vector<NativeSynthParams> blockSynth_;
    std::vector<const NativeInstrumentDef*> synthDefs_;
    std::map<int, std::shared_ptr<const WavData>> samplerWav_;
    std::vector<std::vector<int>> chainSidechainSrc_;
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
    // PDC legacy (introspeccion/compatibilidad)
    PdcInfo pdc_;
    std::vector<DelayLine> directDelays_;
    std::vector<std::vector<DelayLine>> sendDelays_;
    std::vector<DelayLine> busDelays_;
    std::vector<float> pdcTmp_, sendTmp_, busTmp_;

    // ---- Fase 2B.5: plan de routing dawgraph y runtime de mezcla ----
    struct Ramp {
        double current = 0.0;
        double target = 0.0;
        double step = 0.0;
        int remaining = 0;
    };
    struct RoutingNodeRuntime {
        std::string id;
        daw::core::RoutingNodeKind kind = daw::core::RoutingNodeKind::Track;
        int64_t trackId = 0;
        int trackIdx = -1;
        int order = -1;
        int levelIndex = -1;
        int64_t inputArrivalSamples = 0;
        int64_t latencySamples = 0;
        DelayLine inputDelay;          // solo pistas: alinea fuente con sidechain/PDC
        int64_t inputDelaySamples = 0;
        std::vector<int> outgoingEdges;
        std::vector<int> chainSidechainEdge; // por entrada de EffectChain
    };
    struct RoutingEdgeState {
        std::string edgeId;
        daw::core::RoutingConnectionKind kind = daw::core::RoutingConnectionKind::Direct;
        daw::core::RoutingSendMode sendMode = daw::core::RoutingSendMode::PostFader;
        double gainDb = 0.0;
        bool enabled = true;
        int64_t targetEffectId = 0;
        int sourceNode = -1;
        int targetNode = -1;
        int sourceTrack = -1;
        int targetTrack = -1;
        int64_t compDelaySamples = 0;
        DelayLine compDelay;
        std::vector<float> sidechainBuffer; // persistente hasta procesar destino
        Ramp gainRamp;
    };
    std::shared_ptr<const daw::graph::CompiledGraph> routingPlan_;
    std::vector<RoutingNodeRuntime> routingNodes_;
    std::vector<RoutingEdgeState> routingEdges_;
    std::unordered_map<std::string, int> routingEdgeIndexById_;
    std::vector<daw::core::Id> trackIds_;
    std::vector<int> trackNodeByTrackIdx_;
    int masterNodeOrder_ = -1;
    int64_t outputLatencySamples_ = 0;
    int64_t routingInputArrivalSamples_ = 0;
    int preallocFrames_ = 8192;
    std::vector<float> masterMix_;
    std::vector<float> edgeTmp_;
    std::vector<float> liveScratch_;
    std::vector<Ramp> trackGainRamps_;
    std::vector<Ramp> trackPanRamps_;
    Ramp masterGainRamp_;
    int liveSmoothingSamples_ = 240;
    bool routingPdcEnabled_ = true;

    // Cola SPSC de parametros en caliente (control->RT), sin allocs en RT.
    static constexpr size_t kLiveParamQueueCapacity = 1024;
    std::unique_ptr<LiveParamOp[]> liveQueue_;
    std::atomic<uint32_t> liveHead_{0};
    std::atomic<uint32_t> liveTail_{0};
    std::atomic<uint64_t> liveOpsAccepted_{0};
    std::atomic<uint64_t> liveOpsApplied_{0};
    bool enqueueLiveOpLockFree(const LiveParamOp& op); // productor unico (control)
    void drainLiveOps();                               // consumidor RT

    // Metadatos/niveles reales por nodo (track/bus/return/master).
    struct LevelMeta {
        std::string nodeId;
        int64_t trackId = 0;
        bool isMaster = false;
        int trackIdx = -1;
    };
    std::vector<LevelMeta> levelMeta_;
    std::unique_ptr<std::atomic<float>[]> levelPeakL_;
    std::unique_ptr<std::atomic<float>[]> levelPeakR_;
    std::unique_ptr<std::atomic<float>[]> levelRms_;
    std::unique_ptr<std::atomic<uint32_t>[]> levelClipped_;
    size_t levelCount_ = 0;
    void resetMeters();
    std::vector<RoutingLevelSnapshot> routingLevels() const;
    // Telemetria real de todos los dispositivos/nodos FX Grid del renderer
    // activo (llamada en hilo control; los datos se leen de atomos RT).
    std::string fxGridLevelsJson() const;
    std::string fxGridEngineJson() const;
    const daw::graph::CompiledGraph* routingPlan() const { return routingPlan_.get(); }
    int64_t outputLatencySamples() const { return outputLatencySamples_; }
    uint64_t liveParameterOpsApplied() const { return liveOpsApplied_.load(std::memory_order_acquire); }
    int findTrackIndexById(int64_t trackId) const;
    int findRoutingEdgeIndex(const std::string& edgeId) const;
    struct FxGridHotBinding {
        int trackIdx = -1;      // -1 = cadena master
        int entryIdx = -1;
        int nodeIndex = -1;
        int paramIndex = -1;
    };
    std::vector<FxGridHotBinding> fxGridHotBindings_;
    std::unordered_map<std::string, int> fxGridBindingByKey_;
    int findFxGridParamBinding(int64_t trackId, int64_t effectId, const std::string& nodeId,
                               const std::string& paramId) const;
    bool stageLiveOps(const std::vector<LiveParamOp>& ops); // control: encola hacia RT
    const daw::core::Project& lastKnownProject() const { return project; }

    // Picos por pista para medidores (GUI): escritos por el hilo de audio.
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
    bool openEditorFor(int64_t trackId, int64_t effectId, void* parentHwnd, std::string& error);
    bool capturePluginStateFor(int64_t trackId, int64_t effectId, std::string& outBase64, std::string& error);
    bool closeEditorFor(int64_t trackId, int64_t effectId);
    void closeAllEditors();
    void seekSample(int64_t sampleAbs);
    void renderBlock(float* out, int frames, int64_t startSampleAbs);
};

int presetIndex(const std::string& preset);

} // namespace daw::audio
