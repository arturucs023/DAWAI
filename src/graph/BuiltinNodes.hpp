#pragma once
#include "graph/NodeRegistry.hpp"
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace daw::graph {

void registerBuiltinNodeDescriptors(NodeRegistry& registry);

// Estimación de memoria de estado del nodo (buffers internos preasignados en
// prepare) usada por validación y buffer planner. No incluye buffers de puerto.
size_t estimateBuiltinNodeStateBytes(const std::string& typeId,
                                     const std::vector<std::pair<std::string, ParamValue>>& effectiveParams,
                                     int sampleRate, int maxBlockFrames, int maxEventsPerBlock);

} // namespace daw::graph
