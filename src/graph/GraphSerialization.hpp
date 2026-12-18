#pragma once
// Serialización JSON versionada, validación en carga, ficheros y presets de
// grafos. Formato independiente del proyecto v7 (no se guarda en .daw.json).
#include "graph/GraphTypes.hpp"
#include "graph/NodeRegistry.hpp"
#include "graph/GraphValidation.hpp"
#include <string>
#include <vector>

namespace daw::graph {

inline constexpr int kGraphPresetSchemaVersion = 1;

json::Value graphDocumentToJson(const GraphDocument& doc);
std::string serializeGraphDocument(const GraphDocument& doc, bool pretty = true);

// Parseo estructural estricto (campos desconocidos, tipos, schemaVersion).
// No valida contra NodeRegistry; usar loadGraphDocument para carga completa.
bool graphDocumentFromJson(const json::Value& root, GraphDocument& out, std::vector<GraphError>& errors);

bool saveGraphDocumentToFile(const std::string& path, const GraphDocument& doc, bool pretty,
                             std::vector<GraphError>& errors,
                             size_t maxBytes = kMaxSerializedGraphBytes);

struct GraphLoadResult {
    bool ok = false;
    GraphDocument document;
    ValidationResult validation;
};
GraphLoadResult loadGraphDocument(const json::Value& root, const NodeRegistry& registry,
                                  const ValidationOptions& options = {});
GraphLoadResult loadGraphDocumentFromFile(const std::string& path, const NodeRegistry& registry,
                                          const ValidationOptions& options = {},
                                          size_t maxBytes = kMaxSerializedGraphBytes);
GraphLoadResult loadGraphDocumentFromString(const std::string& text, const NodeRegistry& registry,
                                            const ValidationOptions& options = {},
                                            size_t maxBytes = kMaxSerializedGraphBytes);

struct GraphPreset {
    int schemaVersion = kGraphPresetSchemaVersion;
    std::string presetId;
    std::string name;
    std::string description;
    GraphDocument graph;
    json::Value metadata = json::Value::object();
};

GraphPreset makePresetFromGraph(const GraphDocument& graph, const std::string& presetId, const std::string& name,
                                const std::string& description = {});
GraphDocument instantiatePreset(const GraphPreset& preset, const std::string& graphId, const std::string& name);

json::Value graphPresetToJson(const GraphPreset& preset);
bool graphPresetFromJson(const json::Value& root, GraphPreset& out, std::vector<GraphError>& errors);
bool saveGraphPresetToFile(const std::string& path, const GraphPreset& preset, bool pretty,
                           std::vector<GraphError>& errors, size_t maxBytes = kMaxSerializedGraphBytes);

bool loadGraphPresetFromFile(const std::string& path, const NodeRegistry& registry, GraphPreset& out,
                             std::vector<GraphError>& errors, const ValidationOptions& options = {},
                             size_t maxBytes = kMaxSerializedGraphBytes);

// Punto de entrada de migraciones de esquema. En 2B.4 solo existe schema v1;
// versiones desconocidas/ausentes se rechazan con GRAPH_UNSUPPORTED_SCHEMA.
bool migrateGraphJson(json::Value& root, std::vector<GraphError>& errors);

} // namespace daw::graph
