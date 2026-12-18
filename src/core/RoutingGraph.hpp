#pragma once
// RoutingGraph (Fase 2B.5): representacion explicita y autoritativa del
// enrutamiento del proyecto. Es el modelo persistente v8; el motor de audio
// lo compila mediante dawgraph (GraphCompiler) y las proyecciones legacy
// (tracks[].sends, sidechainTrackId) se derivan de aqui para v7/compatibilidad.
#include "core/Project.hpp"
#include "core/RoutingGraphModel.hpp"
#include "graph/GraphTypes.hpp"
#include "json/Json.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace daw::core {

struct RoutingValidationIssue {
    std::string code;
    std::string message;
    std::string nodeId;
    std::string connectionId;
    std::string field;
    json::Value details = json::Value::object();
};

struct RoutingValidationResult {
    bool valid = false;
    std::vector<RoutingValidationIssue> errors;
    std::vector<RoutingValidationIssue> warnings;
    bool hasErrors() const { return !errors.empty(); }
};

// Identidad canonica de nodos y conexiones legacy.
std::string canonicalNodeId(RoutingNodeKind kind, Id trackId);
const RoutingNode* findRoutingNode(const RoutingGraph& g, const std::string& nodeId);
RoutingNode* findRoutingNode(RoutingGraph& g, const std::string& nodeId);
const RoutingNode* findRoutingNodeByTrackId(const RoutingGraph& g, Id trackId);
RoutingNode* findRoutingNodeByTrackId(RoutingGraph& g, Id trackId);
const RoutingConnection* findRoutingConnection(const RoutingGraph& g, const std::string& connectionId);
RoutingConnection* findRoutingConnection(RoutingGraph& g, const std::string& connectionId);
std::string trackNodeIdFor(const Project& p, Id trackId);

// Normaliza/crea nodos para pistas existentes sin inventar conexiones.
void normalizeRoutingGraph(Project& p);
// Migracion determinista desde pistas/sends/sidechainTrackId legacy (v1..v7).
void buildRoutingGraphFromLegacy(Project& p);
// Proyecta el routing autoritativo a los campos legacy en memoria para el
// motor/Comandos historicos. No se persiste duplicado en documentos v8.
void syncLegacyProjectionsFromRouting(Project& p);
// Escribe (y normaliza antes) campos legacy: solo usar al construir un
// documento v7; en v8 se omiten las proyecciones legacy.
bool routingIsV7Representable(const Project& p, std::string* reason = nullptr);
int projectFormatVersionFor(const Project& p);

std::optional<Error> routingGraphFromJson(const json::Value& j, const Project& project, RoutingGraph& out);
json::Value routingNodeEnrichedToJson(const Project& p, const RoutingNode& n);

// Validacion de dominio (referencias musicales, ciclos, sidechain, canales,
// limites, feedback prohibido en routing de proyecto). Reutiliza dawgraph para
// la conversion/validacion estructural.
RoutingValidationResult validateRoutingGraph(const Project& p);
// Convierte el modelo a un GraphDocument dominio Routing compatible con
// GraphCompiler (nodos routing.*, puertos audio/sidechain, latencias de cadena).
std::optional<daw::graph::GraphDocument> routingGraphToGraphDocument(
    const Project& p, int sampleRate, int maxBlockFrames, std::vector<RoutingValidationIssue>* issues = nullptr,
    bool includeDisabled = false);

// Utilidades de edicion (mutan el modelo; el Dispatcher valida/transacciona).
RoutingConnection* addRoutingConnection(RoutingGraph& g, RoutingConnection c, std::string* error = nullptr);
bool removeRoutingConnection(RoutingGraph& g, const std::string& connectionId);
std::string nextConnectionId(RoutingGraph& g, const std::string& prefix = "route");

} // namespace daw::core
