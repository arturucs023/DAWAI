#pragma once
// Publicación de planes compilados durante procesamiento continuo, reutilizando
// daw::audio::SnapshotChannel (handoff SPSC lock-free y reclamación diferida).
// El hilo de audio nunca destruye planes; el productor/control los retira y
// destruye fuera de RT.
#include "audio/SnapshotChannel.hpp"
#include "graph/GraphRuntime.hpp"
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace daw::graph {

struct PublishedGraph {
    std::shared_ptr<const CompiledGraph> compiled;
    std::unique_ptr<GraphRuntime> runtime;
    // Observador opcional de destrucción (solo para tests/evidencia; se invoca
    // fuera del hilo RT, en el hilo que destruye el plan retirado).
    std::function<void()> destructionObserver;
    ~PublishedGraph();
    PublishedGraph() = default;
    PublishedGraph(const PublishedGraph&) = delete;
    PublishedGraph& operator=(const PublishedGraph&) = delete;
};

std::unique_ptr<PublishedGraph> preparePublishedGraph(std::shared_ptr<const CompiledGraph> compiled,
                                                       const RuntimePrepareOptions& runtimeOptions,
                                                       std::string& error);

struct GraphPublishStats {
    uint64_t attempted = 0;
    uint64_t succeeded = 0;
    uint64_t rejected = 0;
    uint64_t timeouts = 0;
    uint64_t retiredDelivered = 0;
    uint64_t consecutiveAdoptions = 0;
    uint64_t maxAdoptedCount = 0;
};

// Consumidor (hilo de audio simulado/RT). poll() en frontera de bloque; nunca
// asigna ni destruye. exit() entrega el activo al canal para reclamación.
class GraphRenderPort {
public:
    explicit GraphRenderPort(daw::audio::SnapshotChannel<PublishedGraph>& channel);
    bool poll();
    PublishedGraph* active() { return active_; }
    const PublishedGraph* active() const { return active_; }
    bool processBlock(const RuntimeBlockContext& block);
    void exit();
    uint64_t adoptions() const { return adoptions_; }

private:
    daw::audio::SnapshotChannel<PublishedGraph>& channel_;
    PublishedGraph* active_ = nullptr;
    uint64_t adoptions_ = 0;
};

// Productor (hilo de control). Serializa publicaciones con mutex fuera de RT;
// ofrece el plan preparado y espera su adopción en frontera de bloque. El plan
// retirado se devuelve al llamador para destruirlo en el hilo de control.
class GraphPublicationManager {
public:
    GraphPublicationManager();
    ~GraphPublicationManager();
    GraphPublicationManager(const GraphPublicationManager&) = delete;
    GraphPublicationManager& operator=(const GraphPublicationManager&) = delete;

    bool publish(std::unique_ptr<PublishedGraph> next, int timeoutMs,
                 std::unique_ptr<PublishedGraph>& retiredOut, std::string& error);
    void close();
    bool closed() const { return closed_.load(std::memory_order_acquire); }
    GraphPublishStats stats() const;
    daw::audio::SnapshotChannel<PublishedGraph>& channel() { return channel_; }

    // Llamar SOLO tras detener/salir del hilo consumidor. Devuelve handles
    // pendientes (activo entregado en exit, oferta o retorno) para que el
    // llamador los destruya fuera de RT.
    std::vector<std::unique_ptr<PublishedGraph>> reclaimAfterConsumerExit();

private:
    daw::audio::SnapshotChannel<PublishedGraph> channel_;
    mutable std::mutex publishMutex_;
    std::atomic<bool> closed_{false};
    std::atomic<uint64_t> attempted_{0};
    std::atomic<uint64_t> succeeded_{0};
    std::atomic<uint64_t> rejected_{0};
    std::atomic<uint64_t> timeouts_{0};
    std::atomic<uint64_t> retiredDelivered_{0};
    std::atomic<uint64_t> consecutive_{0};
};

json::Value graphPublishStatsToJson(const GraphPublishStats& s);

} // namespace daw::graph
