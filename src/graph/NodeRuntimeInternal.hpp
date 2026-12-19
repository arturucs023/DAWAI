#pragma once
// Interfaz interna entre GraphRuntime y los nodos nativos. No forma parte de
// la API pública estable; no se serializa ni se expone a agentes.
#include "graph/GraphCompiler.hpp"
#include <array>
#include <atomic>
#include <memory>
#include <string>

namespace daw::graph::internal {

struct EventList {
    MidiEvent* events = nullptr;
    int capacity = 0;
    int count = 0;

    bool tryPush(const MidiEvent& e) {
        if (!events || count >= capacity) return false;
        events[count++] = e;
        return true;
    }
    void clear() { count = 0; }
};

inline constexpr int kAnalyzerWaveformCapacity = 256;

struct AnalyzerSlot {
    std::atomic<double> peak{0.0};
    std::atomic<double> peakL{0.0};
    std::atomic<double> peakR{0.0};
    std::atomic<double> sumSquares{0.0};
    std::atomic<uint64_t> samples{0};
    std::atomic<bool> clipped{false};
    std::atomic<double> gainReductionDb{0.0};
    std::array<std::atomic<float>, kAnalyzerWaveformCapacity> waveform{};
    std::atomic<uint32_t> waveformWrite{0};
};

class NodeProcessContext {
public:
    int frames = 0;
    int64_t startSample = 0;
    int sampleRate = 48000;
    virtual ~NodeProcessContext() = default;

    virtual const float* floatInput(int inputPortIndex) const = 0;
    virtual float* floatOutput(int outputPortIndex) const = 0;
    virtual const EventList* eventInput(int inputPortIndex) const = 0;
    virtual int eventInputConnectionCount(int inputPortIndex) const = 0;
    virtual const EventList* eventInputConnection(int inputPortIndex, int connectionIndex) const = 0;
    virtual EventList* eventOutput(int outputPortIndex) const = 0;

    // Valor real efectivo del parámetro para el frame indicado:
    // clamp((automation ? automation : base) + modulationNormalized * depth).
    // Aplica el suavizado declarado por el descriptor y actualiza su estado.
    virtual double paramReal(int paramIndex, int64_t frameInBlock, double modulationNormalized = 0.0) const = 0;
    // True si el valor efectivo (sin automatización y con el suavizado ya en
    // destino) es constante durante todo el bloque para la modulación dada.
    virtual bool paramCanBlockEvaluate(int paramIndex, double modulationNormalized = 0.0) const = 0;
    virtual int64_t paramInteger(int paramIndex) const = 0;
    virtual bool paramBool(int paramIndex) const = 0;
    virtual double paramInitialReal(int paramIndex) const = 0;

    virtual const float* externalStereoInput() const = 0; // interleaved, o nullptr
    virtual const float* externalMonoInput() const = 0;   // mono, o nullptr
    virtual const float* externalSidechainInput() const { return nullptr; }
    virtual float* masterOutput() const = 0;
    virtual AnalyzerSlot* analyzerSlot() const { return nullptr; }              // estéreo interleaved del bloque

    virtual void countEventOverflow(int count = 1) const = 0;
    virtual void countDroppedEvents(int count = 1) const = 0;
    virtual void countNonFinite(int count = 1) const = 0;
    virtual void countDenormal(int count = 1) const = 0;
};

struct NodeRuntimeInit {
    const CompiledNode* compiledNode = nullptr;
    const NodeDescriptor* descriptor = nullptr;
    int sampleRate = 48000;
    int maxBlockFrames = 512;
    int maxEventsPerBlock = 256;
    uint32_t nodeIndex = 0;
    AnalyzerSlot* analyzerSlot = nullptr;
};

class NodeRuntime {
public:
    virtual ~NodeRuntime() = default;
    virtual bool prepare(const NodeRuntimeInit& init, std::string& error) = 0;
    virtual void reset() = 0;
    virtual void process(const NodeProcessContext& ctx) = 0;
    virtual const EventList* capturedEvents() const { return nullptr; }
    virtual uint64_t droppedEvents() const { return 0; }
    virtual double gainReductionDb() const { return 0.0; }
};

std::unique_ptr<NodeRuntime> createBuiltinNodeRuntime(const std::string& typeId, std::string& error);

int portIndexById(const CompiledNode& node, bool input, const std::string& portId);
int paramIndexById(const CompiledNode& node, const std::string& paramId);

} // namespace daw::graph::internal
