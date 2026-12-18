#pragma once
// Validación de grafos editables antes de compilar o publicar.
#include "graph/GraphTypes.hpp"
#include "graph/NodeRegistry.hpp"
#include <atomic>
#include <set>

namespace daw::graph {

struct ValidationOptions {
    int maxNodes = kMaxGraphNodes;
    int maxConnections = kMaxGraphConnections;
    int maxSubgraphs = kMaxGraphSubgraphs;
    int maxSubgraphDepth = kMaxSubgraphDepth;
    int maxExpandedNodes = kMaxExpandedNodes;
    int sampleRate = 48000;
    int maxBlockFrames = 512;
    int maxEventsPerBlock = 256;
    size_t maxMemoryBytes = 64u * 1024u * 1024u;
    std::set<std::string> authorizedResourceIds;
    // Interno para validar el grafo ya expandido (IDs con namespacing 'a/b').
    bool allowNamespacedIds = false;
    const std::atomic<bool>* cancelRequested = nullptr;
};

ValidationResult validateGraphDocument(const GraphDocument& doc, const NodeRegistry& registry,
                                       const ValidationOptions& options = {});

} // namespace daw::graph
