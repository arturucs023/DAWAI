#pragma once
// Modelo de grafo editable de la Fase 2B.4 (librería dawgraph, C++20, sin Qt).
// Este modelo es independiente del Project v7: no se persiste en .daw.json ni
// modifica el formato de proyecto. El plan compilado y el estado runtime viven
// en GraphCompiler.hpp / GraphRuntime.hpp.
#include "json/Json.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace daw::graph {

inline constexpr int kGraphSchemaVersion = 1;
inline constexpr int kMaxGraphNodes = 1024;
inline constexpr int kMaxGraphConnections = 4096;
inline constexpr int kMaxGraphSubgraphs = 64;
inline constexpr int kMaxSubgraphDepth = 8;
inline constexpr int kMaxExpandedNodes = 4096;
inline constexpr int kMaxNodeParameters = 64;
inline constexpr int kMaxNodePorts = 64;
inline constexpr size_t kMaxSerializedGraphBytes = 4u * 1024u * 1024u;
inline constexpr int kMaxMetadataJsonDepth = 16;
inline constexpr size_t kMaxMetadataJsonBytes = 64u * 1024u;
inline constexpr const char* kSubgraphTypePrefix = "subgraph:";

enum class GraphDomain { Generic, Routing, Fx, Sound };
enum class GraphParamType { Float, Integer, Boolean, Enum };
enum class ParamScale { Linear, Logarithmic };

using ParamValue = std::variant<double, int64_t, bool, std::string>;

std::string toString(GraphDomain d);
std::optional<GraphDomain> parseGraphDomain(const std::string& s);
std::string toString(GraphParamType t);
std::optional<GraphParamType> parseGraphParamType(const std::string& s);
std::string toString(ParamScale s);
std::optional<ParamScale> parseParamScale(const std::string& s);

GraphParamType paramValueType(const ParamValue& v);
const char* paramValueTypeName(GraphParamType t);
json::Value paramValueToJson(const ParamValue& v);
bool paramValueFromJson(const json::Value& v, GraphParamType expected, ParamValue& out, std::string& error);
std::string paramValueToString(const ParamValue& v);
bool paramValueEquals(const ParamValue& a, const ParamValue& b);

struct ProcessingConfig {
    bool pdcEnabled = true;
    int maxBlockFrames = 512;
    int maxEventsPerBlock = 256;
};

enum class MidiEventKind : uint8_t { NoteOn = 0, NoteOff = 1, ControlChange = 2 };

struct MidiEvent {
    int32_t sampleOffset = 0; // offset dentro del bloque, 0..frames-1
    MidiEventKind kind = MidiEventKind::NoteOn;
    uint8_t channel = 0;
    uint8_t data1 = 0; // pitch / controller
    uint8_t data2 = 0; // velocity / value
};

struct AnalyzerMetrics {
    double peak = 0.0;
    double peakL = 0.0;
    double peakR = 0.0;
    double rms = 0.0;
    uint64_t samples = 0;
    bool clipped = false;
};

struct NodeInstance {
    std::string nodeId;
    std::string typeId;
    int typeVersion = 1;
    std::string name;
    bool bypass = false;
    // Lista ordenada de parámetros establecidos explícitamente. Los ausentes
    // toman el valor por defecto del descriptor al compilar.
    std::vector<std::pair<std::string, ParamValue>> parameters;
    // Estado persistente opaco opcional (no ejecuta código; no se usa en los
    // nodos nativos de 2B.4 y se conserva en el round-trip).
    json::Value state = json::Value::object();
    // Metadatos de presentación (posición, color, notas). No afectan al
    // resultado acústico ni se pasan al plan compilado.
    json::Value metadata = json::Value::object();
};

struct PortEndpoint {
    std::string nodeId;
    std::string portId;
};

struct Connection {
    std::string edgeId;
    PortEndpoint from; // salida
    PortEndpoint to;   // entrada
    bool feedback = false;
    double feedbackGain = 1.0;
    json::Value metadata = json::Value::object();
};

struct AutomationPoint {
    double timeMs = 0.0;
    double value = 0.0;
    std::string curve = "linear"; // linear | step (tramo que empieza en este punto)
};

struct AutomationLane {
    std::string laneId;
    std::string nodeId;
    std::string paramId;
    std::vector<AutomationPoint> points;
};

struct GraphDefinition {
    std::vector<NodeInstance> nodes;
    std::vector<Connection> connections;
    std::vector<AutomationLane> automation;
};

struct SubgraphPublicPort {
    std::string portId;
    std::string name;
    std::string innerNodeId;
    std::string innerPortId;
};

struct SubgraphExposedParameter {
    std::string paramId;
    std::string name;
    std::string innerNodeId;
    std::string innerParameterId;
};

struct SubgraphDefinition {
    std::string subgraphId;
    std::string name;
    std::string description;
    int subgraphVersion = 1;
    json::Value metadata = json::Value::object();
    GraphDefinition graph;
    std::vector<SubgraphPublicPort> publicInputs;
    std::vector<SubgraphPublicPort> publicOutputs;
    std::vector<SubgraphExposedParameter> exposedParameters;
};

// Referencia declarativa a recurso. En 2B.4 ningún nodo nativo carga recursos:
// el campo se serializa/valida y un recurso no autorizado/existente se rechaza.
struct ResourceRef {
    std::string resourceId;
    std::string kind;
    std::string uri;
    bool authorized = false;
};

struct GraphDocument {
    int schemaVersion = kGraphSchemaVersion;
    std::string graphId;
    std::string name;
    int graphVersion = 1;
    GraphDomain domain = GraphDomain::Generic;
    ProcessingConfig processing;
    GraphDefinition graph;
    std::vector<SubgraphDefinition> subgraphs;
    std::vector<ResourceRef> resources;
    json::Value metadata = json::Value::object();
};

struct GraphError {
    std::string code;
    std::string message;
    std::string severity = "error"; // error | warning
    std::string graphId;
    std::string nodeId;
    std::string edgeId;
    std::string portId;
    std::string paramId;
    json::Value details = json::Value::object();
};

json::Value graphErrorToJson(const GraphError& e);
std::string graphErrorsToString(const std::vector<GraphError>& errors);

struct ValidationResult {
    bool valid = false;
    std::vector<GraphError> errors;
    std::vector<GraphError> warnings;
    bool hasErrors() const { return !errors.empty(); }
};

GraphError makeGraphError(const std::string& code, const std::string& message,
                          const std::string& nodeId = {}, const std::string& edgeId = {},
                          const std::string& portId = {}, const std::string& paramId = {});

// Identificadores locales: [A-Za-z_][A-Za-z0-9_.-]{0,79}. No admiten '/'
// (reservado para el namespacing de expansión de subgrafos) ni ':'.
bool isValidIdentifier(const std::string& id);
bool isValidTypeId(const std::string& typeId);
bool isSubgraphTypeId(const std::string& typeId);
std::string subgraphIdFromType(const std::string& typeId);
bool isMetadataJsonAllowed(const json::Value& v, std::string* why = nullptr);
int jsonDepth(const json::Value& v);
size_t jsonApproxBytes(const json::Value& v);

// Operaciones puras de edición del modelo (no publican ni compilan). El
// llamador debe validar/compilar tras editar; no existe estado global.
GraphDocument createGraphDocument(const std::string& graphId, const std::string& name,
                                  GraphDomain domain = GraphDomain::Generic);
NodeInstance* findNode(GraphDefinition& g, const std::string& nodeId);
const NodeInstance* findNode(const GraphDefinition& g, const std::string& nodeId);
Connection* findConnection(GraphDefinition& g, const std::string& edgeId);
const Connection* findConnection(const GraphDefinition& g, const std::string& edgeId);
AutomationLane* findLane(GraphDefinition& g, const std::string& laneId);
ParamValue* findNodeParameter(NodeInstance& n, const std::string& paramId);
const ParamValue* findNodeParameter(const NodeInstance& n, const std::string& paramId);
NodeInstance& addNode(GraphDocument& doc, const std::string& nodeId, const std::string& typeId,
                      int typeVersion = 1, const std::string& name = {});
bool removeNode(GraphDocument& doc, const std::string& nodeId);
Connection* addConnection(GraphDocument& doc, const std::string& edgeId, const std::string& fromNode,
                          const std::string& fromPort, const std::string& toNode, const std::string& toPort,
                          bool feedback = false, double feedbackGain = 1.0);
bool removeConnection(GraphDocument& doc, const std::string& edgeId);
bool setNodeParameter(GraphDocument& doc, const std::string& nodeId, const std::string& paramId,
                      ParamValue value);
bool setAutomationLane(GraphDocument& doc, const std::string& laneId, const std::string& nodeId,
                       const std::string& paramId, std::vector<AutomationPoint> points);

} // namespace daw::graph
