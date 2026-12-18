#include "graph/GraphPublication.hpp"
#include <utility>

namespace daw::graph {

PublishedGraph::~PublishedGraph() {
    if (destructionObserver) destructionObserver();
}

std::unique_ptr<PublishedGraph> preparePublishedGraph(std::shared_ptr<const CompiledGraph> compiled,
                                                       const RuntimePrepareOptions& runtimeOptions,
                                                       std::string& error) {
    if (!compiled) {
        error = "plan compilado nulo";
        return nullptr;
    }
    auto graph = std::make_unique<PublishedGraph>();
    graph->compiled = compiled;
    graph->runtime = std::make_unique<GraphRuntime>();
    if (!graph->runtime->prepare(compiled, runtimeOptions, error)) return nullptr;
    return graph;
}

GraphRenderPort::GraphRenderPort(daw::audio::SnapshotChannel<PublishedGraph>& channel) : channel_(channel) {}

bool GraphRenderPort::poll() {
    PublishedGraph* incoming = channel_.poll(active_);
    if (!incoming) return false;
    active_ = incoming;
    ++adoptions_;
    return true;
}

bool GraphRenderPort::processBlock(const RuntimeBlockContext& block) {
    if (!active_ || !active_->runtime) return false;
    return active_->runtime->process(block);
}

void GraphRenderPort::exit() {
    if (active_) {
        channel_.consumerExit(active_);
        active_ = nullptr;
    }
}

GraphPublicationManager::GraphPublicationManager() = default;
GraphPublicationManager::~GraphPublicationManager() = default;

bool GraphPublicationManager::publish(std::unique_ptr<PublishedGraph> next, int timeoutMs,
                                      std::unique_ptr<PublishedGraph>& retiredOut, std::string& error) {
    retiredOut.reset();
    std::lock_guard<std::mutex> lock(publishMutex_);
    attempted_.fetch_add(1, std::memory_order_relaxed);
    if (closed_.load(std::memory_order_acquire)) {
        rejected_.fetch_add(1, std::memory_order_relaxed);
        error = "publicador cerrado";
        return false;
    }
    if (!next || !next->runtime || !next->compiled || !next->runtime->isPrepared()) {
        rejected_.fetch_add(1, std::memory_order_relaxed);
        error = "plan de publicación nulo o no preparado";
        return false;
    }
    bool ok = false;
    PublishedGraph* previous = channel_.publish(next.get(), timeoutMs, ok);
    if (!ok) {
        rejected_.fetch_add(1, std::memory_order_relaxed);
        timeouts_.fetch_add(1, std::memory_order_relaxed);
        consecutive_.store(0, std::memory_order_relaxed);
        error = "tiempo de espera agotado esperando adopción en frontera de bloque";
        return false; // `next` conserva ownership (oferta retirada)
    }
    (void)next.release(); // ownership transferido al consumidor
    succeeded_.fetch_add(1, std::memory_order_relaxed);
    consecutive_.fetch_add(1, std::memory_order_relaxed);
    if (previous) {
        retiredDelivered_.fetch_add(1, std::memory_order_relaxed);
        retiredOut.reset(previous);
    }
    return true;
}

void GraphPublicationManager::close() { closed_.store(true, std::memory_order_release); }

GraphPublishStats GraphPublicationManager::stats() const {
    GraphPublishStats s;
    s.attempted = attempted_.load(std::memory_order_relaxed);
    s.succeeded = succeeded_.load(std::memory_order_relaxed);
    s.rejected = rejected_.load(std::memory_order_relaxed);
    s.timeouts = timeouts_.load(std::memory_order_relaxed);
    s.retiredDelivered = retiredDelivered_.load(std::memory_order_relaxed);
    s.consecutiveAdoptions = consecutive_.load(std::memory_order_relaxed);
    s.maxAdoptedCount = 0;
    return s;
}

std::vector<std::unique_ptr<PublishedGraph>> GraphPublicationManager::reclaimAfterConsumerExit() {
    std::vector<std::unique_ptr<PublishedGraph>> out;
    if (PublishedGraph* p = channel_.takeExitReturn()) out.emplace_back(p);
    if (PublishedGraph* p = channel_.takeReturned()) out.emplace_back(p);
    if (PublishedGraph* p = channel_.takeOffer()) out.emplace_back(p);
    return out;
}

json::Value graphPublishStatsToJson(const GraphPublishStats& s) {
    json::Value o = json::Value::object();
    o.set("attempted", json::Value::integer(static_cast<int64_t>(s.attempted)));
    o.set("succeeded", json::Value::integer(static_cast<int64_t>(s.succeeded)));
    o.set("rejected", json::Value::integer(static_cast<int64_t>(s.rejected)));
    o.set("timeouts", json::Value::integer(static_cast<int64_t>(s.timeouts)));
    o.set("retiredDelivered", json::Value::integer(static_cast<int64_t>(s.retiredDelivered)));
    o.set("consecutiveAdoptions", json::Value::integer(static_cast<int64_t>(s.consecutiveAdoptions)));
    return o;
}

} // namespace daw::graph
