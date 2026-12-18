#pragma once
// Contratos de introspección/validación/compilación reutilizables por CLI,
// API, MCP y SDK. En 2B.4 las operaciones de lectura se ejecutan realmente en
// la librería; las mutantes sobre el proyecto quedan preparadas como contrato
// futuro y NO se registran en Dispatcher/MCP (eso corresponde a 2B.5/2B.8).
#include "graph/GraphCompiler.hpp"
#include "graph/GraphRuntime.hpp"
#include "graph/GraphValidation.hpp"
#include "graph/NodeRegistry.hpp"
#include <optional>
#include <string>

namespace daw::graph {

json::Value validationResultToJson(const ValidationResult& r, const std::string& graphId = {});
json::Value validateGraphToJson(const GraphDocument& doc, const NodeRegistry& registry,
                                const ValidationOptions& options = {});
json::Value describeGraphToJson(const GraphDocument& doc, const NodeRegistry& registry,
                                const ValidationOptions& options = {});
json::Value describeNodeTypeToJson(const NodeRegistry& registry, const std::string& typeId, int version,
                                   bool* found = nullptr);
json::Value compileGraphToJson(const GraphDocument& doc, const NodeRegistry& registry, const CompileOptions& options);
json::Value graphToolContractsJson();

// Hash acústico del modelo editable que excluye metadata visual, posiciones y
// nombres. Un host puede comparar el hash antes/después de mover nodos y no
// recompilar/publicar si no cambió ningún dato acústico.
uint64_t graphAcousticModelHash(const GraphDocument& doc);

} // namespace daw::graph
