#pragma once
// Nodos de dominio FX Grid (Fase 2B.6). Se registran en dawgraph junto con los
// nodos base/routing. Todos los tipos listados tienen descriptor completo y
// runtime C++ real; el catalogo es consultable por agentes via fxgraph/JSON.
#include "graph/NodeRegistry.hpp"
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace daw::graph {

namespace internal { class NodeRuntime; }

// Puente opcional hacia los hosts VST3/CLAP existentes (dawlib lo registra
// al enlazarse; dawgraph puro no depende de los SDK de plugins).
class FxPluginBridge {
public:
    virtual ~FxPluginBridge() = default;
    virtual void setParam(int slot, double normalizedValue) = 0;
    virtual bool process(const float* inputInterleaved, float* outputInterleaved, int frames,
                         std::string& error) = 0;
    virtual std::string infoJson() const = 0;
};
using FxPluginBridgeFactory = std::unique_ptr<FxPluginBridge> (*)(const json::Value& state, int sampleRate,
                                                                   int maxFrames, std::string& error);
void setFxPluginBridgeFactory(FxPluginBridgeFactory factory);
FxPluginBridgeFactory fxPluginBridgeFactory();

void registerFxNodeDescriptors(NodeRegistry& registry);
bool isFxNodeType(const std::string& typeId);
std::unique_ptr<internal::NodeRuntime> createFxNodeRuntime(const std::string& typeId, std::string& error);
size_t estimateFxNodeStateBytes(const std::string& typeId,
                                const std::vector<std::pair<std::string, ParamValue>>& effectiveParams,
                                int sampleRate, int maxBlockFrames, int maxEventsPerBlock);
bool isFxAudioOutputType(const std::string& typeId);

} // namespace daw::graph
