#pragma once
// Plan compilado inmutable y planificación de buffers/latencia (Fase 2B.4).
#include "graph/GraphTypes.hpp"
#include "graph/NodeRegistry.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace daw::graph {

struct CompiledParam {
    std::string id;
    ParamDescriptor descriptor;
    ParamValue initialValue = 0.0;
    double initialReal = 0.0;
};

struct CompiledInputBinding {
    bool connected = false;
    struct SourceRef {
        int sourceNode = -1;
        int sourceOutputPort = -1;
    };
    std::vector<SourceRef> sources; // orden determinista = orden de conexiones
    int feedbackIndex = -1;
    int compensationDelayIndex = -1;
};

struct CompiledPort {
    std::string id;
    PortDescriptor descriptor;
    int width = 0;          // floats por frame (0 en puertos de evento)
    int bufferSlot = -1;    // salida float (Audio/Control/Modulation/Pitch)
    int eventBuffer = -1;   // salida de evento
};

struct CompiledNode {
    std::string nodeId;
    std::string typeId;
    std::string name;
    int typeVersion = 1;
    bool bypass = false;
    json::Value state = json::Value::object();
    std::vector<CompiledPort> inputPorts;
    std::vector<CompiledPort> outputPorts;
    std::vector<CompiledInputBinding> inputs; // misma longitud que inputPorts
    std::vector<CompiledParam> params;
    int64_t declaredLatencySamples = 0; // latencia efectiva (0 si bypass la elimina)
    int64_t inputArrivalSamples = 0;    // PDC: llegada máxima a la entrada
    int64_t outputArrivalSamples = 0;   // PDC: llegada a la salida
    bool isAudioOutput = false;
};

struct CompiledConnection {
    std::string edgeId;
    std::string fromNodeId;
    std::string fromPortId;
    std::string toNodeId;
    std::string toPortId;
    int fromNode = -1;
    int fromOutputPort = -1;
    int toNode = -1;
    int toInputPort = -1;
    bool feedback = false;
    double feedbackGain = 1.0;
    int64_t compensationDelaySamples = 0;
    int compensationDelayIndex = -1;
};

struct CompiledAutomationPoint {
    double timeMs = 0.0;
    double value = 0.0;
    bool step = false;
};

struct CompiledAutomationLane {
    std::string laneId;
    std::string nodeId;
    std::string paramId;
    int nodeIndex = -1;
    int paramIndex = -1;
    std::vector<CompiledAutomationPoint> points;
};

struct BufferSlotPlan {
    int slot = 0;
    int maxChannels = 1;
    int maxFrames = 0;
    size_t bytes = 0;
    int alignmentBytes = 64;
    int reuseCount = 0;
    std::vector<std::string> assignedPorts; // "nodeId:portId" para diagnóstico
};

struct EventBufferPlan {
    int index = 0;
    int capacity = 0;
    size_t bytes = 0;
    std::string owner; // "nodeId:portId"
};

struct FeedbackDelayPlan {
    int index = 0;
    int connectionIndex = -1;
    int sourceNode = -1;
    int sourceOutputPort = -1;
    int width = 0;
    int maxFrames = 0;
    size_t bytes = 0; // doble buffer (bloque actual/siguiente)
};

struct CompensationDelayPlan {
    int index = 0;
    int connectionIndex = -1;
    int width = 0;
    int64_t delaySamples = 0;
    int maxFrames = 0;
    size_t bytes = 0;
};

struct CompiledGraph {
    int schemaVersion = kGraphSchemaVersion;
    std::string graphId;
    std::string name;
    GraphDomain domain = GraphDomain::Generic;
    int sampleRate = 48000;
    int maxBlockFrames = 512;
    int maxChannels = 8;
    int maxEventsPerBlock = 256;
    bool pdcEnabled = true;
    bool hasFeedback = false;
    std::vector<CompiledNode> nodes; // orden topológico determinista
    std::vector<CompiledConnection> connections;
    std::vector<BufferSlotPlan> bufferSlots;
    std::vector<EventBufferPlan> eventBuffers;
    std::vector<FeedbackDelayPlan> feedbackDelays;
    std::vector<CompensationDelayPlan> compensationDelays;
    std::vector<CompiledAutomationLane> automation;
    int64_t outputLatencySamples = 0;
    size_t memoryEstimateBytes = 0;
    size_t buffersReusedCount = 0;
    int expandedNodeCount = 0;
    int expandedSubgraphCount = 0;
    int maxSubgraphDepthUsed = 0;
    uint64_t acousticFingerprint = 0; // excluye metadata/posición visual
    std::vector<std::string> warnings;
};

struct CompileOptions {
    int sampleRate = 48000;
    // 0 = usar doc.processing.maxBlockFrames/maxEventsPerBlock; >0 los impone
    // como límite de ejecución del plan compilado.
    int maxBlockFrames = 0;
    int maxChannels = 8;
    size_t maxMemoryBytes = 64u * 1024u * 1024u;
    int maxNodes = kMaxGraphNodes;
    int maxConnections = kMaxGraphConnections;
    int maxSubgraphs = kMaxGraphSubgraphs;
    int maxSubgraphDepth = kMaxSubgraphDepth;
    int maxExpandedNodes = kMaxExpandedNodes;
    int maxEventsPerBlock = 0;
    int64_t maxLatencySamples = 192000;
    bool applyPdc = true;
    bool enableFeedback = true;
    const std::atomic<bool>* cancelRequested = nullptr;
};

struct CompileResult {
    bool ok = false;
    bool cancelled = false;
    std::shared_ptr<const CompiledGraph> compiled;
    std::vector<GraphError> errors;
    std::vector<GraphError> warnings;
};

CompileResult compileGraph(const GraphDocument& doc, const NodeRegistry& registry, const CompileOptions& options);
json::Value compiledGraphDiagnosticsToJson(const CompiledGraph& g);

} // namespace daw::graph
