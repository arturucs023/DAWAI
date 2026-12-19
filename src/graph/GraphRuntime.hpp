#pragma once
// Runtime RT-safe del grafo compilado: buffers preasignados, sin locks,
// asignaciones ni strings en process(). Estado mutable separado del plan
// inmutable (CompiledGraph).
#include "graph/GraphCompiler.hpp"
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace daw::graph {

struct NodeRuntimeHolder;
struct ParamSlot;
struct AutomationLaneRuntime;
struct FloatSlotRuntime;
struct EventSlotRuntime;
struct FeedbackRuntime;
struct CompensationRuntime;
struct AnalyzerSlotRuntime;
struct ParameterQueue;

inline constexpr size_t kParameterQueueCapacity = 256;

struct RuntimePrepareOptions {
    bool enableTiming = true;
};

struct RuntimeBlockContext {
    int frames = 0;
    int64_t startSample = 0; // posición absoluta en muestras, >= 0
    const float* inputStereo = nullptr; // interleaved 2 canales, opcional
    const float* inputMono = nullptr;   // 1 canal, opcional
    const float* sidechainStereo = nullptr; // sidechain externo FX Grid
    float* outputStereo = nullptr;      // interleaved 2 canales, obligatorio
};

struct RuntimeTelemetry {
    uint64_t processCalls = 0;
    uint64_t framesProcessed = 0;
    uint64_t nodesProcessed = 0;
    uint64_t eventOverflows = 0;
    uint64_t droppedEvents = 0;
    uint64_t nonFiniteSamples = 0;
    uint64_t denormalFlushes = 0;
    uint64_t parameterChangesApplied = 0;
    uint64_t parameterQueueOverflows = 0;
    uint64_t blockSizeViolations = 0;
    uint64_t bufferGrowthEvents = 0; // por diseño siempre 0 (buffers preasignados)
    uint64_t feedbackCopies = 0;
    uint64_t totalProcessNs = 0;
    uint64_t lastProcessNs = 0;
    uint64_t maxProcessNs = 0;
    bool timingEnabled = false;
};

class GraphRuntime {
public:
    GraphRuntime();
    ~GraphRuntime();
    GraphRuntime(const GraphRuntime&) = delete;
    GraphRuntime& operator=(const GraphRuntime&) = delete;
    GraphRuntime(GraphRuntime&& other) noexcept;
    GraphRuntime& operator=(GraphRuntime&& other) noexcept;

    // prepare() asigna TODOS los buffers/estado fuera del camino RT. Las
    // opciones de sample rate/frames/eventos vienen del plan compilado.
    bool prepare(std::shared_ptr<const CompiledGraph> plan, const RuntimePrepareOptions& options, std::string& error);
    bool isPrepared() const { return prepared_; }
    const CompiledGraph& plan() const { return *plan_; }

    // Reinicio completo determinista: estado DSP, delays, feedback, eventos,
    // parámetros base a valores iniciales, cola de parámetros descartada,
    // métricas de analizadores y telemetría a cero.
    void reset();

    // Procesa un bloque. Devuelve false si el contexto viola límites (frames,
    // startSample, outputStereo nulo). No asigna memoria ni bloquea.
    bool process(const RuntimeBlockContext& block);

    int resolveNodeIndex(const std::string& nodeId) const;

    // Cambio de parámetro desde hilo de control (productor único SPSC). Se
    // valida tipo/rango/estabilidad y se aplica en la frontera del siguiente
    // bloque. Parámetros requiresRecompile se rechazan: requieren nuevo plan.
    bool stageParameterChange(const std::string& nodeId, const std::string& paramId, const ParamValue& value,
                              GraphError& error);
    // Camino r��pido control->RT sin b��squeda de strings: el llamador ya
    // resolvi�� nodeIndex/paramIndex y valid�� el valor real en control.
    bool stageParameterRealByNodeIndex(int nodeIndex, int paramIndex, double realValue);
    // Uso exclusivo del hilo de audio cuando es due��o ��nico del runtime
    // (automatizaci��n/macros aplicados antes de process()); sin locks/allocs.
    bool setParameterRealImmediateByNodeIndex(int nodeIndex, int paramIndex, double realValue);

    RuntimeTelemetry telemetry() const;
    AnalyzerMetrics analyzerMetrics(int nodeIndex) const;
    // Lectura destructiva de la ventana de telemetria (para medidores en vivo:
    // cada lectura devuelve la actividad acumulada desde la lectura anterior).
    AnalyzerMetrics takeAnalyzerMetrics(int nodeIndex);
    double analyzerGainReductionDb(int nodeIndex) const;
    // Copia el waveform circular de telemetr��a (fuera de RT); devuelve muestras
    // en orden cronol��gico, como m��ximo maxSamples.
    std::vector<float> analyzerWaveform(int nodeIndex, int maxSamples = 256) const;
    // Copia fuera de RT; el llamador debe sincronizar si el runtime está
    // procesando en otro hilo (uso típico: offline o tras detener el consumo).
    std::vector<MidiEvent> copyCapturedEvents(int nodeIndex) const;
    uint64_t sinkDroppedEvents(int nodeIndex) const;

private:
    class Context;
    friend class Context;

    bool prepared_ = false;
    std::shared_ptr<const CompiledGraph> plan_;
    RuntimePrepareOptions options_;

    std::vector<std::unique_ptr<NodeRuntimeHolder>> runtimeNodes_;
    std::vector<int> nodeParamBase_;
    std::vector<int> nodeParamCount_;
    std::unordered_map<std::string, int> nodeIndexById_;
    std::vector<int> audioOutputNodes_;
    std::vector<std::unique_ptr<ParamSlot>> paramSlots_;
    std::vector<std::unique_ptr<AutomationLaneRuntime>> lanes_;
    std::vector<std::unique_ptr<FloatSlotRuntime>> floatSlots_;
    std::vector<std::unique_ptr<EventSlotRuntime>> eventSlots_;
    std::vector<std::unique_ptr<FeedbackRuntime>> feedback_;
    std::vector<std::unique_ptr<CompensationRuntime>> compensation_;
    std::vector<std::vector<int>> feedbackBySource_;
    std::vector<std::vector<int>> compensationByDest_;
    std::unique_ptr<AnalyzerSlotRuntime[]> analyzerSlots_;
    int analyzerSlotCount_ = 0;
    std::unique_ptr<ParameterQueue> paramQueue_;

    std::atomic<uint64_t> processCalls_{0};
    std::atomic<uint64_t> framesProcessed_{0};
    std::atomic<uint64_t> nodesProcessed_{0};
    std::atomic<uint64_t> eventOverflows_{0};
    std::atomic<uint64_t> droppedEvents_{0};
    std::atomic<uint64_t> nonFiniteSamples_{0};
    std::atomic<uint64_t> denormalFlushes_{0};
    std::atomic<uint64_t> parameterChangesApplied_{0};
    std::atomic<uint64_t> parameterQueueOverflows_{0};
    std::atomic<uint64_t> blockSizeViolations_{0};
    std::atomic<uint64_t> feedbackCopies_{0};
    std::atomic<uint64_t> totalProcessNs_{0};
    std::atomic<uint64_t> lastProcessNs_{0};
    std::atomic<uint64_t> maxProcessNs_{0};
};

json::Value runtimeTelemetryToJson(const RuntimeTelemetry& t);

} // namespace daw::graph
