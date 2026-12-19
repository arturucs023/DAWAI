#include "graph/GraphRuntime.hpp"
#include "graph/NodeRuntimeInternal.hpp"
#include "dsp/DspPrimitives.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <new>

namespace daw::graph {

struct ParamQueueEntry {
    uint32_t slot = 0;
    double real = 0.0;
};

struct ParameterQueue {
    std::array<ParamQueueEntry, kParameterQueueCapacity> buffer{};
    std::atomic<uint32_t> head{0};
    std::atomic<uint32_t> tail{0};

    bool tryPush(uint32_t slot, double real) {
        const uint32_t h = head.load(std::memory_order_relaxed);
        const uint32_t t = tail.load(std::memory_order_acquire);
        if (h - t >= kParameterQueueCapacity) return false;
        buffer[h & (kParameterQueueCapacity - 1)] = {slot, real};
        head.store(h + 1, std::memory_order_release);
        return true;
    }
    bool tryPop(ParamQueueEntry& out) {
        const uint32_t t = tail.load(std::memory_order_relaxed);
        const uint32_t h = head.load(std::memory_order_acquire);
        if (t == h) return false;
        out = buffer[t & (kParameterQueueCapacity - 1)];
        tail.store(t + 1, std::memory_order_release);
        return true;
    }
};

struct ParamSlot {
    ParamDescriptor desc;
    double initialReal = 0.0;
    double baseReal = 0.0;
    int laneIndex = -1;
    daw::dsp::SmoothedValue smoother;
};

struct PreparedAutomationPoint {
    double timeSamples = 0.0;
    double value = 0.0;
    bool step = false;
};

struct AutomationLaneRuntime {
    std::vector<PreparedAutomationPoint> points;
};

struct AlignedDeleter {
    void operator()(float* p) const {
        if (p) ::operator delete(p, std::align_val_t{64});
    }
};
using AlignedFloatPtr = std::unique_ptr<float, AlignedDeleter>;

AlignedFloatPtr allocateAlignedFloats(size_t count, bool zero) {
    if (count == 0) count = 1;
    float* p = static_cast<float*>(::operator new(count * sizeof(float), std::align_val_t{64}));
    if (zero) std::fill_n(p, count, 0.0f);
    return AlignedFloatPtr(p);
}

struct FloatSlotRuntime {
    AlignedFloatPtr data;
    size_t floats = 0;
    int maxChannels = 1;
};

struct EventSlotRuntime {
    std::unique_ptr<MidiEvent[]> storage;
    internal::EventList list;
};

struct FeedbackRuntime {
    int sourceNode = -1;
    int sourceOutputPort = -1;
    int width = 1;
    int maxFrames = 0;
    double gain = 1.0;
    AlignedFloatPtr current;
    AlignedFloatPtr next;
};

struct CompensationRuntime {
    int sourceNode = -1;
    int sourceOutputPort = -1;
    int width = 1;
    int64_t delaySamples = 0;
    int maxFrames = 0;
    daw::dsp::DelayLine delay;
    AlignedFloatPtr scratch;
};

struct AnalyzerSlotRuntime {
    internal::AnalyzerSlot slot;
};

struct NodeRuntimeHolder {
    std::unique_ptr<internal::NodeRuntime> node;
};

class GraphRuntime::Context final : public internal::NodeProcessContext {
public:
    Context(GraphRuntime& runtime, int nodeIndex, const RuntimeBlockContext& blk)
        : rt_(runtime), nodeIndex_(nodeIndex), block_(blk), node_(&runtime.plan_->nodes[static_cast<size_t>(nodeIndex)]) {
        frames = blk.frames;
        startSample = blk.startSample;
        sampleRate = runtime.plan_->sampleRate;
        paramBase_ = runtime.nodeParamBase_[static_cast<size_t>(nodeIndex)];
    }

    const float* floatInput(int inputPortIndex) const override {
        if (inputPortIndex < 0 || inputPortIndex >= static_cast<int>(node_->inputs.size())) return nullptr;
        const CompiledInputBinding& b = node_->inputs[static_cast<size_t>(inputPortIndex)];
        if (!b.connected) return nullptr;
        if (b.feedbackIndex >= 0) {
            if (b.feedbackIndex >= static_cast<int>(rt_.feedback_.size())) return nullptr;
            return rt_.feedback_[static_cast<size_t>(b.feedbackIndex)]->current.get();
        }
        if (b.compensationDelayIndex >= 0) {
            if (b.compensationDelayIndex >= static_cast<int>(rt_.compensation_.size())) return nullptr;
            return rt_.compensation_[static_cast<size_t>(b.compensationDelayIndex)]->scratch.get();
        }
        if (b.sources.empty()) return nullptr;
        const auto& s = b.sources[0];
        const CompiledNode& src = rt_.plan_->nodes[static_cast<size_t>(s.sourceNode)];
        if (s.sourceOutputPort < 0 || s.sourceOutputPort >= static_cast<int>(src.outputPorts.size())) return nullptr;
        const int slot = src.outputPorts[static_cast<size_t>(s.sourceOutputPort)].bufferSlot;
        if (slot < 0 || slot >= static_cast<int>(rt_.floatSlots_.size())) return nullptr;
        return rt_.floatSlots_[static_cast<size_t>(slot)]->data.get();
    }

    float* floatOutput(int outputPortIndex) const override {
        if (outputPortIndex < 0 || outputPortIndex >= static_cast<int>(node_->outputPorts.size())) return nullptr;
        const int slot = node_->outputPorts[static_cast<size_t>(outputPortIndex)].bufferSlot;
        if (slot < 0 || slot >= static_cast<int>(rt_.floatSlots_.size())) return nullptr;
        return rt_.floatSlots_[static_cast<size_t>(slot)]->data.get();
    }

    const internal::EventList* eventInput(int inputPortIndex) const override {
        const auto* list = eventInputConnection(inputPortIndex, 0);
        return list;
    }
    int eventInputConnectionCount(int inputPortIndex) const override {
        if (inputPortIndex < 0 || inputPortIndex >= static_cast<int>(node_->inputs.size())) return 0;
        const auto& b = node_->inputs[static_cast<size_t>(inputPortIndex)];
        if (!b.connected || b.feedbackIndex >= 0) return 0;
        return static_cast<int>(b.sources.size());
    }
    const internal::EventList* eventInputConnection(int inputPortIndex, int connectionIndex) const override {
        if (inputPortIndex < 0 || inputPortIndex >= static_cast<int>(node_->inputs.size())) return nullptr;
        const auto& b = node_->inputs[static_cast<size_t>(inputPortIndex)];
        if (!b.connected || b.feedbackIndex >= 0) return nullptr;
        if (connectionIndex < 0 || connectionIndex >= static_cast<int>(b.sources.size())) return nullptr;
        const auto& s = b.sources[static_cast<size_t>(connectionIndex)];
        const CompiledNode& src = rt_.plan_->nodes[static_cast<size_t>(s.sourceNode)];
        if (s.sourceOutputPort < 0 || s.sourceOutputPort >= static_cast<int>(src.outputPorts.size())) return nullptr;
        const int eb = src.outputPorts[static_cast<size_t>(s.sourceOutputPort)].eventBuffer;
        if (eb < 0 || eb >= static_cast<int>(rt_.eventSlots_.size())) return nullptr;
        return &rt_.eventSlots_[static_cast<size_t>(eb)]->list;
    }
    internal::EventList* eventOutput(int outputPortIndex) const override {
        if (outputPortIndex < 0 || outputPortIndex >= static_cast<int>(node_->outputPorts.size())) return nullptr;
        const int eb = node_->outputPorts[static_cast<size_t>(outputPortIndex)].eventBuffer;
        if (eb < 0 || eb >= static_cast<int>(rt_.eventSlots_.size())) return nullptr;
        return &rt_.eventSlots_[static_cast<size_t>(eb)]->list;
    }

    double paramReal(int paramIndex, int64_t frameInBlock, double modulationNormalized = 0.0) const override {
        const int global = paramBase_ + paramIndex;
        if (global < 0 || global >= static_cast<int>(rt_.paramSlots_.size())) return 0.0;
        ParamSlot& slot = *rt_.paramSlots_[static_cast<size_t>(global)];
        double pre = slot.baseReal;
        if (slot.laneIndex >= 0 && slot.laneIndex < static_cast<int>(rt_.lanes_.size())) {
            pre = evaluateAutomation(*rt_.lanes_[static_cast<size_t>(slot.laneIndex)],
                                     static_cast<double>(block_.startSample + frameInBlock));
        }
        double target = pre;
        if (slot.desc.modulable && modulationNormalized != 0.0) {
            target += std::clamp(modulationNormalized, -1.0, 1.0) * slot.desc.modulationDepth;
        }
        target = clampParamReal(slot.desc, target);
        if (!std::isfinite(target)) target = 0.0;
        return slot.smoother.process(target);
    }
    bool paramCanBlockEvaluate(int paramIndex, double modulationNormalized = 0.0) const override {
        const int global = paramBase_ + paramIndex;
        if (global < 0 || global >= static_cast<int>(rt_.paramSlots_.size())) return true;
        const ParamSlot& slot = *rt_.paramSlots_[static_cast<size_t>(global)];
        if (slot.laneIndex >= 0) return false;
        double target = slot.baseReal;
        if (slot.desc.modulable && modulationNormalized != 0.0) {
            target += std::clamp(modulationNormalized, -1.0, 1.0) * slot.desc.modulationDepth;
        }
        target = clampParamReal(slot.desc, target);
        if (!std::isfinite(target)) target = 0.0;
        return slot.smoother.current() == target;
    }
    int64_t paramInteger(int paramIndex) const override {
        const int global = paramBase_ + paramIndex;
        if (global < 0 || global >= static_cast<int>(rt_.paramSlots_.size())) return 0;
        return static_cast<int64_t>(std::llround(rt_.paramSlots_[static_cast<size_t>(global)]->baseReal));
    }
    bool paramBool(int paramIndex) const override {
        const int global = paramBase_ + paramIndex;
        if (global < 0 || global >= static_cast<int>(rt_.paramSlots_.size())) return false;
        return rt_.paramSlots_[static_cast<size_t>(global)]->baseReal >= 0.5;
    }
    double paramInitialReal(int paramIndex) const override {
        const int global = paramBase_ + paramIndex;
        if (global < 0 || global >= static_cast<int>(rt_.paramSlots_.size())) return 0.0;
        return rt_.paramSlots_[static_cast<size_t>(global)]->initialReal;
    }

    const float* externalStereoInput() const override { return block_.inputStereo; }
    const float* externalMonoInput() const override { return block_.inputMono; }
    const float* externalSidechainInput() const override { return block_.sidechainStereo; }
    float* masterOutput() const override { return block_.outputStereo; }
    internal::AnalyzerSlot* analyzerSlot() const override {
        if (!rt_.analyzerSlots_ || nodeIndex_ < 0 || nodeIndex_ >= rt_.analyzerSlotCount_) return nullptr;
        return &rt_.analyzerSlots_[nodeIndex_].slot;
    }

    void countEventOverflow(int count) const override { rt_.eventOverflows_.fetch_add(static_cast<uint64_t>(count), std::memory_order_relaxed); }
    void countDroppedEvents(int count) const override { rt_.droppedEvents_.fetch_add(static_cast<uint64_t>(count), std::memory_order_relaxed); }
    void countNonFinite(int count) const override { rt_.nonFiniteSamples_.fetch_add(static_cast<uint64_t>(count), std::memory_order_relaxed); }
    void countDenormal(int count) const override { rt_.denormalFlushes_.fetch_add(static_cast<uint64_t>(count), std::memory_order_relaxed); }

private:
    static double evaluateAutomation(const AutomationLaneRuntime& lane, double sample) {
        const auto& pts = lane.points;
        if (pts.empty()) return 0.0;
        if (sample <= pts.front().timeSamples) return pts.front().value;
        if (sample >= pts.back().timeSamples) return pts.back().value;
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            if (sample >= pts[i].timeSamples && sample < pts[i + 1].timeSamples) {
                if (pts[i].step) return pts[i].value;
                const double span = pts[i + 1].timeSamples - pts[i].timeSamples;
                if (span <= 0.0) return pts[i + 1].value;
                const double t = (sample - pts[i].timeSamples) / span;
                return pts[i].value + t * (pts[i + 1].value - pts[i].value);
            }
        }
        return pts.back().value;
    }

    GraphRuntime& rt_;
    int nodeIndex_ = -1;
    const RuntimeBlockContext& block_;
    const CompiledNode* node_ = nullptr;
    int paramBase_ = 0;
};

GraphRuntime::GraphRuntime() = default;
GraphRuntime::~GraphRuntime() = default;

GraphRuntime::GraphRuntime(GraphRuntime&& other) noexcept { *this = std::move(other); }

GraphRuntime& GraphRuntime::operator=(GraphRuntime&& other) noexcept {
    if (this == &other) return *this;
    prepared_ = other.prepared_;
    plan_ = std::move(other.plan_);
    options_ = other.options_;
    runtimeNodes_ = std::move(other.runtimeNodes_);
    nodeParamBase_ = std::move(other.nodeParamBase_);
    nodeParamCount_ = std::move(other.nodeParamCount_);
    nodeIndexById_ = std::move(other.nodeIndexById_);
    audioOutputNodes_ = std::move(other.audioOutputNodes_);
    paramSlots_ = std::move(other.paramSlots_);
    lanes_ = std::move(other.lanes_);
    floatSlots_ = std::move(other.floatSlots_);
    eventSlots_ = std::move(other.eventSlots_);
    feedback_ = std::move(other.feedback_);
    compensation_ = std::move(other.compensation_);
    feedbackBySource_ = std::move(other.feedbackBySource_);
    compensationByDest_ = std::move(other.compensationByDest_);
    analyzerSlots_ = std::move(other.analyzerSlots_);
    analyzerSlotCount_ = other.analyzerSlotCount_;
    paramQueue_ = std::move(other.paramQueue_);
    processCalls_.store(other.processCalls_.load());
    framesProcessed_.store(other.framesProcessed_.load());
    nodesProcessed_.store(other.nodesProcessed_.load());
    eventOverflows_.store(other.eventOverflows_.load());
    droppedEvents_.store(other.droppedEvents_.load());
    nonFiniteSamples_.store(other.nonFiniteSamples_.load());
    denormalFlushes_.store(other.denormalFlushes_.load());
    parameterChangesApplied_.store(other.parameterChangesApplied_.load());
    parameterQueueOverflows_.store(other.parameterQueueOverflows_.load());
    blockSizeViolations_.store(other.blockSizeViolations_.load());
    feedbackCopies_.store(other.feedbackCopies_.load());
    totalProcessNs_.store(other.totalProcessNs_.load());
    lastProcessNs_.store(other.lastProcessNs_.load());
    maxProcessNs_.store(other.maxProcessNs_.load());
    other.prepared_ = false;
    return *this;
}

bool GraphRuntime::prepare(std::shared_ptr<const CompiledGraph> plan, const RuntimePrepareOptions& options,
                           std::string& error) {
    prepared_ = false;
    if (!plan) {
        error = "plan compilado nulo";
        return false;
    }
    plan_ = std::move(plan);
    options_ = options;
    try {
        nodeParamBase_.assign(plan_->nodes.size(), 0);
        nodeParamCount_.assign(plan_->nodes.size(), 0);
        nodeIndexById_.clear();
        audioOutputNodes_.clear();
        feedbackBySource_.assign(plan_->nodes.size(), {});
        compensationByDest_.assign(plan_->nodes.size(), {});
        // Un único bloque contiguo de parámetros runtime (sin allocs en process).
        size_t totalParams = 0;
        for (const auto& n : plan_->nodes) totalParams += n.params.size();
        paramSlots_.clear();
        paramSlots_.reserve(totalParams);
        for (size_t ni = 0; ni < plan_->nodes.size(); ++ni) {
            const CompiledNode& n = plan_->nodes[ni];
            nodeIndexById_[n.nodeId] = static_cast<int>(ni);
            nodeParamBase_[ni] = static_cast<int>(paramSlots_.size());
            nodeParamCount_[ni] = static_cast<int>(n.params.size());
            if (n.isAudioOutput) audioOutputNodes_.push_back(static_cast<int>(ni));
            for (const auto& p : n.params) {
                auto slot = std::make_unique<ParamSlot>();
                slot->desc = p.descriptor;
                slot->initialReal = p.initialReal;
                slot->baseReal = p.initialReal;
                slot->smoother.configure(static_cast<double>(plan_->sampleRate), p.descriptor.smoothingMs);
                slot->smoother.reset(p.initialReal);
                paramSlots_.push_back(std::move(slot));
            }
        }
        lanes_.clear();
        lanes_.reserve(plan_->automation.size());
        for (const auto& lane : plan_->automation) {
            auto rl = std::make_unique<AutomationLaneRuntime>();
            rl->points.reserve(lane.points.size());
            for (const auto& pt : lane.points) {
                rl->points.push_back({pt.timeMs * 0.001 * static_cast<double>(plan_->sampleRate), pt.value, pt.step});
            }
            if (lane.nodeIndex >= 0 && lane.nodeIndex < static_cast<int>(plan_->nodes.size()) && lane.paramIndex >= 0 &&
                lane.paramIndex < nodeParamCount_[static_cast<size_t>(lane.nodeIndex)]) {
                const int global = nodeParamBase_[static_cast<size_t>(lane.nodeIndex)] + lane.paramIndex;
                if (global >= 0 && global < static_cast<int>(paramSlots_.size())) {
                    paramSlots_[static_cast<size_t>(global)]->laneIndex = static_cast<int>(lanes_.size());
                }
            }
            lanes_.push_back(std::move(rl));
        }
        floatSlots_.clear();
        floatSlots_.reserve(plan_->bufferSlots.size());
        for (const auto& s : plan_->bufferSlots) {
            auto fs = std::make_unique<FloatSlotRuntime>();
            fs->maxChannels = std::max(1, s.maxChannels);
            const size_t count = static_cast<size_t>(std::max(1, s.maxFrames)) * static_cast<size_t>(fs->maxChannels);
            fs->floats = count;
            fs->data = allocateAlignedFloats(count, true);
            floatSlots_.push_back(std::move(fs));
        }
        eventSlots_.clear();
        eventSlots_.reserve(plan_->eventBuffers.size());
        for (const auto& e : plan_->eventBuffers) {
            auto es = std::make_unique<EventSlotRuntime>();
            const int cap = std::max(1, e.capacity);
            es->storage = std::make_unique<MidiEvent[]>(static_cast<size_t>(cap));
            es->list.events = es->storage.get();
            es->list.capacity = cap;
            es->list.count = 0;
            eventSlots_.push_back(std::move(es));
        }
        feedback_.clear();
        feedback_.reserve(plan_->feedbackDelays.size());
        for (const auto& fb : plan_->feedbackDelays) {
            auto fr = std::make_unique<FeedbackRuntime>();
            fr->sourceNode = fb.sourceNode;
            fr->sourceOutputPort = fb.sourceOutputPort;
            fr->width = std::max(1, fb.width);
            fr->maxFrames = std::max(1, fb.maxFrames);
            fr->gain = 1.0;
            if (fb.connectionIndex >= 0 && fb.connectionIndex < static_cast<int>(plan_->connections.size())) {
                fr->gain = plan_->connections[static_cast<size_t>(fb.connectionIndex)].feedbackGain;
            }
            const size_t count = static_cast<size_t>(fr->maxFrames) * static_cast<size_t>(fr->width);
            fr->current = allocateAlignedFloats(count, true);
            fr->next = allocateAlignedFloats(count, true);
            if (fb.sourceNode >= 0 && fb.sourceNode < static_cast<int>(feedbackBySource_.size())) {
                feedbackBySource_[static_cast<size_t>(fb.sourceNode)].push_back(fb.index);
            }
            feedback_.push_back(std::move(fr));
        }
        compensation_.clear();
        compensation_.reserve(plan_->compensationDelays.size());
        for (const auto& cp : plan_->compensationDelays) {
            if (cp.connectionIndex < 0 || cp.connectionIndex >= static_cast<int>(plan_->connections.size())) {
                error = "plan de compensación referencia conexión inválida";
                return false;
            }
            const CompiledConnection& conn = plan_->connections[static_cast<size_t>(cp.connectionIndex)];
            auto cr = std::make_unique<CompensationRuntime>();
            cr->sourceNode = conn.fromNode;
            cr->sourceOutputPort = conn.fromOutputPort;
            cr->width = std::max(1, cp.width);
            cr->delaySamples = cp.delaySamples;
            cr->maxFrames = std::max(1, cp.maxFrames);
            cr->delay.prepare(static_cast<int>(cr->delaySamples), cr->width);
            cr->scratch = allocateAlignedFloats(static_cast<size_t>(cr->maxFrames) * static_cast<size_t>(cr->width), true);
            if (conn.toNode >= 0 && conn.toNode < static_cast<int>(compensationByDest_.size())) {
                compensationByDest_[static_cast<size_t>(conn.toNode)].push_back(cp.index);
            }
            compensation_.push_back(std::move(cr));
        }
        const int nodeCount = static_cast<int>(plan_->nodes.size());
        analyzerSlotCount_ = nodeCount;
        analyzerSlots_.reset(nodeCount > 0 ? new AnalyzerSlotRuntime[static_cast<size_t>(nodeCount)] : nullptr);
        runtimeNodes_.clear();
        runtimeNodes_.resize(plan_->nodes.size());
        // Registro local solo para prepare (fuera de RT); los nodos nativos
        // usan el descriptor durante prepare y no retienen el puntero.
        NodeRegistry prepareRegistry;
        for (size_t ni = 0; ni < plan_->nodes.size(); ++ni) {
            const CompiledNode& n = plan_->nodes[ni];
            const NodeDescriptor* desc = prepareRegistry.find(n.typeId, n.typeVersion);
            if (!desc) {
                error = "descriptor no disponible en prepare para " + n.typeId;
                prepared_ = false;
                return false;
            }
            std::string nodeError;
            auto rtNode = internal::createBuiltinNodeRuntime(n.typeId, nodeError);
            if (!rtNode) {
                error = nodeError;
                prepared_ = false;
                return false;
            }
            internal::NodeRuntimeInit init;
            init.compiledNode = &n;
            init.descriptor = desc;
            init.sampleRate = plan_->sampleRate;
            init.maxBlockFrames = plan_->maxBlockFrames;
            init.maxEventsPerBlock = plan_->maxEventsPerBlock;
            init.nodeIndex = static_cast<uint32_t>(ni);
            init.analyzerSlot = analyzerSlots_ ? &analyzerSlots_[ni].slot : nullptr;
            if (!rtNode->prepare(init, nodeError)) {
                error = "prepare falló en nodo '" + n.nodeId + "': " + nodeError;
                prepared_ = false;
                return false;
            }
            auto holder = std::make_unique<NodeRuntimeHolder>();
            holder->node = std::move(rtNode);
            runtimeNodes_[ni] = std::move(holder);
        }
        paramQueue_ = std::make_unique<ParameterQueue>();
        processCalls_.store(0);
        framesProcessed_.store(0);
        nodesProcessed_.store(0);
        eventOverflows_.store(0);
        droppedEvents_.store(0);
        nonFiniteSamples_.store(0);
        denormalFlushes_.store(0);
        parameterChangesApplied_.store(0);
        parameterQueueOverflows_.store(0);
        blockSizeViolations_.store(0);
        feedbackCopies_.store(0);
        totalProcessNs_.store(0);
        lastProcessNs_.store(0);
        maxProcessNs_.store(0);
        prepared_ = true;
        return true;
    } catch (const std::bad_alloc&) {
        error = "memoria insuficiente al preparar el runtime";
        prepared_ = false;
        return false;
    }
}

void GraphRuntime::reset() {
    if (!prepared_ || !plan_) return;
    ParamQueueEntry dummy;
    while (paramQueue_ && paramQueue_->tryPop(dummy)) {}
    for (auto& s : paramSlots_) {
        s->baseReal = s->initialReal;
        s->smoother.configure(static_cast<double>(plan_->sampleRate), s->desc.smoothingMs);
        s->smoother.reset(s->initialReal);
    }
    for (auto& fs : floatSlots_) {
        std::fill_n(fs->data.get(), fs->floats, 0.0f);
    }
    for (auto& es : eventSlots_) es->list.clear();
    for (auto& fb : feedback_) {
        std::fill_n(fb->current.get(), static_cast<size_t>(fb->maxFrames) * static_cast<size_t>(fb->width), 0.0f);
        std::fill_n(fb->next.get(), static_cast<size_t>(fb->maxFrames) * static_cast<size_t>(fb->width), 0.0f);
    }
    for (auto& cp : compensation_) {
        cp->delay.reset();
        std::fill_n(cp->scratch.get(), static_cast<size_t>(cp->maxFrames) * static_cast<size_t>(cp->width), 0.0f);
    }
    for (auto& holder : runtimeNodes_) if (holder && holder->node) holder->node->reset();
    for (int i = 0; i < analyzerSlotCount_; ++i) {
        analyzerSlots_[i].slot.peak.store(0.0, std::memory_order_relaxed);
        analyzerSlots_[i].slot.peakL.store(0.0, std::memory_order_relaxed);
        analyzerSlots_[i].slot.peakR.store(0.0, std::memory_order_relaxed);
        analyzerSlots_[i].slot.sumSquares.store(0.0, std::memory_order_relaxed);
        analyzerSlots_[i].slot.samples.store(0, std::memory_order_relaxed);
        analyzerSlots_[i].slot.clipped.store(false, std::memory_order_relaxed);
        analyzerSlots_[i].slot.gainReductionDb.store(0.0, std::memory_order_relaxed);
        analyzerSlots_[i].slot.waveformWrite.store(0, std::memory_order_relaxed);
        for (auto& s : analyzerSlots_[i].slot.waveform) s.store(0.0f, std::memory_order_relaxed);
    }
    processCalls_.store(0);
    framesProcessed_.store(0);
    nodesProcessed_.store(0);
    eventOverflows_.store(0);
    droppedEvents_.store(0);
    nonFiniteSamples_.store(0);
    denormalFlushes_.store(0);
    parameterChangesApplied_.store(0);
    parameterQueueOverflows_.store(0);
    blockSizeViolations_.store(0);
    feedbackCopies_.store(0);
    totalProcessNs_.store(0);
    lastProcessNs_.store(0);
    maxProcessNs_.store(0);
}

bool GraphRuntime::process(const RuntimeBlockContext& block) {
    if (!prepared_ || !plan_) return false;
    if (!block.outputStereo || block.frames < 0 || block.frames > plan_->maxBlockFrames || block.startSample < 0) {
        blockSizeViolations_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (block.frames == 0) {
        processCalls_.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    uint64_t t0 = 0;
    if (options_.enableTiming) {
        t0 = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                       std::chrono::steady_clock::now().time_since_epoch())
                                       .count());
    }
    const int frames = block.frames;
    // 1) Drenar cola SPSC de parámetros en frontera de bloque.
    ParamQueueEntry pe;
    while (paramQueue_ && paramQueue_->tryPop(pe)) {
        if (pe.slot < paramSlots_.size()) {
            ParamSlot& s = *paramSlots_[pe.slot];
            s.baseReal = clampParamReal(s.desc, pe.real);
            parameterChangesApplied_.fetch_add(1, std::memory_order_relaxed);
        }
    }
    // 2) Limpiar listas de evento y salida master.
    for (auto& es : eventSlots_) es->list.clear();
    std::fill_n(block.outputStereo, static_cast<size_t>(frames) * 2u, 0.0f);

    // 3) Procesar nodos en orden topológico.
    for (size_t oi = 0; oi < plan_->nodes.size(); ++oi) {
        // Líneas de compensación de latencia que alimentan este nodo.
        for (int ci : compensationByDest_[oi]) {
            if (ci < 0 || ci >= static_cast<int>(compensation_.size())) continue;
            CompensationRuntime& cr = *compensation_[static_cast<size_t>(ci)];
            const CompiledNode& sn = plan_->nodes[static_cast<size_t>(cr.sourceNode)];
            const int slot = sn.outputPorts[static_cast<size_t>(cr.sourceOutputPort)].bufferSlot;
            const float* src = (slot >= 0 && slot < static_cast<int>(floatSlots_.size()))
                                   ? floatSlots_[static_cast<size_t>(slot)]->data.get()
                                   : nullptr;
            float* scr = cr.scratch.get();
            const int w = cr.width;
            for (int f = 0; f < frames; ++f) {
                for (int ch = 0; ch < w; ++ch) {
                    const float delayed = cr.delay.read(ch, cr.delaySamples);
                    const float in = src ? src[static_cast<size_t>(f) * w + ch] : 0.0f;
                    cr.delay.write(ch, in);
                    scr[static_cast<size_t>(f) * w + ch] = delayed;
                }
                cr.delay.advance();
            }
        }
        Context ctx(*this, static_cast<int>(oi), block);
        if (runtimeNodes_[oi] && runtimeNodes_[oi]->node) runtimeNodes_[oi]->node->process(ctx);
        // Telemetria real por nodo (sin allocs): mide la primera salida float
        // disponible o, en sumideros sin salida, la primera entrada conectada.
        if (analyzerSlots_ && oi < static_cast<size_t>(analyzerSlotCount_) &&
            plan_->nodes[oi].typeId.rfind("fx.", 0) == 0) {
            internal::AnalyzerSlot& slot = analyzerSlots_[oi].slot;
            const float* buf = nullptr;
            int width = 1;
            const CompiledNode& cn = plan_->nodes[oi];
            for (size_t pi = 0; pi < cn.outputPorts.size(); ++pi) {
                const CompiledPort& cp = cn.outputPorts[pi];
                if (cp.width > 0 && cp.bufferSlot >= 0 && cp.bufferSlot < static_cast<int>(floatSlots_.size())) {
                    buf = floatSlots_[static_cast<size_t>(cp.bufferSlot)]->data.get();
                    width = cp.width;
                    break;
                }
            }
            if (!buf) {
                for (size_t pi = 0; pi < cn.inputPorts.size(); ++pi) {
                    if (cn.inputPorts[pi].width <= 0) continue;
                    buf = ctx.floatInput(static_cast<int>(pi));
                    if (buf) { width = cn.inputPorts[pi].width; break; }
                }
            }
            if (buf && width > 0) {
                const size_t count = static_cast<size_t>(frames) * static_cast<size_t>(width);
                double peak = 0.0, peakL = 0.0, peakR = 0.0, sumSq = 0.0;
                bool clipped = false;
                if (width == 2) {
                    for (int f = 0; f < frames; ++f) {
                        const double l = static_cast<double>(buf[static_cast<size_t>(f) * 2u]);
                        const double r = static_cast<double>(buf[static_cast<size_t>(f) * 2u + 1u]);
                        const double al = std::fabs(l), ar = std::fabs(r);
                        if (al > peakL) peakL = al;
                        if (ar > peakR) peakR = ar;
                        if (al > 1.0 || ar > 1.0) clipped = true;
                        sumSq += l * l + r * r;
                    }
                    peak = std::max(peakL, peakR);
                } else {
                    for (size_t i = 0; i < count; ++i) {
                        const double v = static_cast<double>(buf[i]);
                        const double a = std::fabs(v);
                        if (a > peak) peak = a;
                        if (a > 1.0) clipped = true;
                        sumSq += v * v;
                    }
                    peakL = peakR = peak;
                }
                if (peak > slot.peak.load(std::memory_order_relaxed))
                    slot.peak.store(peak, std::memory_order_relaxed);
                if (peakL > slot.peakL.load(std::memory_order_relaxed))
                    slot.peakL.store(peakL, std::memory_order_relaxed);
                if (peakR > slot.peakR.load(std::memory_order_relaxed))
                    slot.peakR.store(peakR, std::memory_order_relaxed);
                if (clipped) slot.clipped.store(true, std::memory_order_relaxed);
                slot.sumSquares.fetch_add(sumSq, std::memory_order_relaxed);
                slot.samples.fetch_add(static_cast<uint64_t>(count), std::memory_order_relaxed);
                const int cap = internal::kAnalyzerWaveformCapacity;
                const size_t want = std::min<size_t>(static_cast<size_t>(cap), count);
                uint32_t wr = slot.waveformWrite.load(std::memory_order_relaxed);
                for (size_t k = 0; k < want; ++k) {
                    const size_t idx = want == 1 ? 0 : (k * count) / want;
                    slot.waveform[(wr + k) % static_cast<uint32_t>(cap)].store(buf[idx], std::memory_order_relaxed);
                }
                slot.waveformWrite.store(static_cast<uint32_t>((wr + want) % static_cast<uint32_t>(cap)),
                                         std::memory_order_relaxed);
            }
            double gr = 0.0;
            if (runtimeNodes_[oi] && runtimeNodes_[oi]->node) gr = runtimeNodes_[oi]->node->gainReductionDb();
            slot.gainReductionDb.store(gr > 0.0 ? gr : 0.0, std::memory_order_relaxed);
        }
        // Captura de feedback: el bloque actual se usará como anterior en el siguiente.
        for (int fi : feedbackBySource_[oi]) {
            if (fi < 0 || fi >= static_cast<int>(feedback_.size())) continue;
            FeedbackRuntime& fb = *feedback_[static_cast<size_t>(fi)];
            const CompiledNode& sn = plan_->nodes[static_cast<size_t>(fb.sourceNode)];
            const int slot = sn.outputPorts[static_cast<size_t>(fb.sourceOutputPort)].bufferSlot;
            if (slot < 0 || slot >= static_cast<int>(floatSlots_.size())) continue;
            const float* src = floatSlots_[static_cast<size_t>(slot)]->data.get();
            const size_t count = static_cast<size_t>(frames) * static_cast<size_t>(fb.width);
            float* dst = fb.next.get();
            uint64_t bad = 0;
            for (size_t i = 0; i < count; ++i) {
                float y = static_cast<float>(static_cast<double>(src[i]) * fb.gain);
                if (!std::isfinite(y)) {
                    y = 0.0f;
                    ++bad;
                } else if (std::fpclassify(y) == FP_SUBNORMAL) {
                    y = 0.0f;
                }
                dst[i] = y;
            }
            if (bad) nonFiniteSamples_.fetch_add(bad, std::memory_order_relaxed);
            feedbackCopies_.fetch_add(1, std::memory_order_relaxed);
        }
    }
    // 4) Intercambiar buffers de feedback (doble buffer sin copia adicional).
    for (auto& fb : feedback_) std::swap(fb->current, fb->next);

    // 5) Sanitizar solo valores no finitos/subnormales en la salida master.
    const size_t outCount = static_cast<size_t>(frames) * 2u;
    uint64_t nonFinite = 0, denormals = 0;
    for (size_t i = 0; i < outCount; ++i) {
        float& y = block.outputStereo[i];
        if (!std::isfinite(y)) {
            y = 0.0f;
            ++nonFinite;
        } else if (std::fpclassify(y) == FP_SUBNORMAL) {
            y = 0.0f;
            ++denormals;
        }
    }
    if (nonFinite) nonFiniteSamples_.fetch_add(nonFinite, std::memory_order_relaxed);
    if (denormals) denormalFlushes_.fetch_add(denormals, std::memory_order_relaxed);

    nodesProcessed_.fetch_add(plan_->nodes.size(), std::memory_order_relaxed);
    framesProcessed_.fetch_add(static_cast<uint64_t>(frames), std::memory_order_relaxed);
    processCalls_.fetch_add(1, std::memory_order_relaxed);
    if (options_.enableTiming) {
        const uint64_t t1 = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                      std::chrono::steady_clock::now().time_since_epoch())
                                                      .count());
        const uint64_t dt = t1 >= t0 ? t1 - t0 : 0;
        totalProcessNs_.fetch_add(dt, std::memory_order_relaxed);
        lastProcessNs_.store(dt, std::memory_order_relaxed);
        uint64_t prevMax = maxProcessNs_.load(std::memory_order_relaxed);
        while (dt > prevMax && !maxProcessNs_.compare_exchange_weak(prevMax, dt, std::memory_order_relaxed)) {}
    }
    return true;
}

int GraphRuntime::resolveNodeIndex(const std::string& nodeId) const {
    if (!prepared_) return -1;
    const auto it = nodeIndexById_.find(nodeId);
    return it == nodeIndexById_.end() ? -1 : it->second;
}

bool GraphRuntime::stageParameterChange(const std::string& nodeId, const std::string& paramId, const ParamValue& value,
                                        GraphError& error) {
    if (!prepared_ || !plan_) {
        error = makeGraphError("GRAPH_RUNTIME_NOT_PREPARED", "runtime no preparado", nodeId, {}, {}, paramId);
        return false;
    }
    const auto it = nodeIndexById_.find(nodeId);
    if (it == nodeIndexById_.end()) {
        error = makeGraphError("GRAPH_NODE_NOT_FOUND", "nodo inexistente: " + nodeId, nodeId, {}, {}, paramId);
        return false;
    }
    const CompiledNode& node = plan_->nodes[static_cast<size_t>(it->second)];
    int pidx = -1;
    for (size_t i = 0; i < node.params.size(); ++i) if (node.params[i].id == paramId) pidx = static_cast<int>(i);
    if (pidx < 0) {
        error = makeGraphError("GRAPH_UNKNOWN_PARAMETER", "parámetro desconocido: " + paramId, nodeId, {}, {}, paramId);
        return false;
    }
    const ParamDescriptor& d = node.params[static_cast<size_t>(pidx)].descriptor;
    if (d.requiresRecompile || node.typeId == "dsp.lookahead_gain" && paramId == "latencySamples") {
        error = makeGraphError("GRAPH_PARAM_REQUIRES_RECOMPILE",
                               "el parámetro es estructural y requiere compilar/publicar un nuevo plan", nodeId, {}, {},
                               paramId);
        return false;
    }
    if (d.type == GraphParamType::Enum) {
        error = makeGraphError("GRAPH_PARAM_REQUIRES_RECOMPILE",
                               "parámetros enum requieren recompilar/publicar un nuevo plan", nodeId, {}, {}, paramId);
        return false;
    }
    if (!validateParamValue(d, value, error)) {
        error.nodeId = nodeId;
        error.paramId = paramId;
        return false;
    }
    double real = 0.0;
    if (!paramValueToReal(d, value, real)) {
        error = makeGraphError("GRAPH_INVALID_PARAMETER_TYPE", "valor de parámetro inválido", nodeId, {}, {}, paramId);
        return false;
    }
    const uint32_t global = static_cast<uint32_t>(nodeParamBase_[static_cast<size_t>(it->second)] + pidx);
    if (!paramQueue_ || !paramQueue_->tryPush(global, real)) {
        parameterQueueOverflows_.fetch_add(1, std::memory_order_relaxed);
        error = makeGraphError("GRAPH_PARAMETER_QUEUE_FULL", "cola SPSC de parámetros llena", nodeId, {}, {}, paramId);
        return false;
    }
    return true;
}

bool GraphRuntime::stageParameterRealByNodeIndex(int nodeIndex, int paramIndex, double realValue) {
    if (!prepared_ || !plan_ || !paramQueue_) return false;
    if (nodeIndex < 0 || nodeIndex >= static_cast<int>(plan_->nodes.size())) return false;
    const CompiledNode& node = plan_->nodes[static_cast<size_t>(nodeIndex)];
    if (paramIndex < 0 || paramIndex >= static_cast<int>(node.params.size())) return false;
    const ParamDescriptor& d = node.params[static_cast<size_t>(paramIndex)].descriptor;
    double real = clampParamReal(d, std::isfinite(realValue) ? realValue : 0.0);
    const uint32_t global = static_cast<uint32_t>(nodeParamBase_[static_cast<size_t>(nodeIndex)] + paramIndex);
    if (!paramQueue_->tryPush(global, real)) {
        parameterQueueOverflows_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    return true;
}

bool GraphRuntime::setParameterRealImmediateByNodeIndex(int nodeIndex, int paramIndex, double realValue) {
    if (!prepared_ || !plan_) return false;
    if (nodeIndex < 0 || nodeIndex >= static_cast<int>(plan_->nodes.size())) return false;
    const CompiledNode& node = plan_->nodes[static_cast<size_t>(nodeIndex)];
    if (paramIndex < 0 || paramIndex >= static_cast<int>(node.params.size())) return false;
    const int global = nodeParamBase_[static_cast<size_t>(nodeIndex)] + paramIndex;
    if (global < 0 || global >= static_cast<int>(paramSlots_.size())) return false;
    ParamSlot& slot = *paramSlots_[static_cast<size_t>(global)];
    slot.baseReal = clampParamReal(slot.desc, std::isfinite(realValue) ? realValue : 0.0);
    return true;
}

double GraphRuntime::analyzerGainReductionDb(int nodeIndex) const {
    if (!prepared_ || nodeIndex < 0 || nodeIndex >= analyzerSlotCount_) return 0.0;
    return analyzerSlots_[nodeIndex].slot.gainReductionDb.load(std::memory_order_relaxed);
}

std::vector<float> GraphRuntime::analyzerWaveform(int nodeIndex, int maxSamples) const {
    std::vector<float> out;
    if (!prepared_ || nodeIndex < 0 || nodeIndex >= analyzerSlotCount_ || maxSamples <= 0) return out;
    const internal::AnalyzerSlot& s = analyzerSlots_[nodeIndex].slot;
    const int cap = internal::kAnalyzerWaveformCapacity;
    const int n = std::min(cap, maxSamples);
    const uint32_t w = s.waveformWrite.load(std::memory_order_relaxed) % static_cast<uint32_t>(cap);
    out.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        const uint32_t idx = (w + static_cast<uint32_t>(cap - n + i)) % static_cast<uint32_t>(cap);
        out.push_back(s.waveform[idx].load(std::memory_order_relaxed));
    }
    return out;
}

RuntimeTelemetry GraphRuntime::telemetry() const {
    RuntimeTelemetry t;
    t.processCalls = processCalls_.load(std::memory_order_relaxed);
    t.framesProcessed = framesProcessed_.load(std::memory_order_relaxed);
    t.nodesProcessed = nodesProcessed_.load(std::memory_order_relaxed);
    t.eventOverflows = eventOverflows_.load(std::memory_order_relaxed);
    t.droppedEvents = droppedEvents_.load(std::memory_order_relaxed);
    t.nonFiniteSamples = nonFiniteSamples_.load(std::memory_order_relaxed);
    t.denormalFlushes = denormalFlushes_.load(std::memory_order_relaxed);
    t.parameterChangesApplied = parameterChangesApplied_.load(std::memory_order_relaxed);
    t.parameterQueueOverflows = parameterQueueOverflows_.load(std::memory_order_relaxed);
    t.blockSizeViolations = blockSizeViolations_.load(std::memory_order_relaxed);
    t.bufferGrowthEvents = 0;
    t.feedbackCopies = feedbackCopies_.load(std::memory_order_relaxed);
    t.totalProcessNs = totalProcessNs_.load(std::memory_order_relaxed);
    t.lastProcessNs = lastProcessNs_.load(std::memory_order_relaxed);
    t.maxProcessNs = maxProcessNs_.load(std::memory_order_relaxed);
    t.timingEnabled = options_.enableTiming;
    return t;
}

AnalyzerMetrics GraphRuntime::analyzerMetrics(int nodeIndex) const {
    AnalyzerMetrics m;
    if (!prepared_ || nodeIndex < 0 || nodeIndex >= analyzerSlotCount_) return m;
    const internal::AnalyzerSlot& s = analyzerSlots_[nodeIndex].slot;
    m.peak = s.peak.load(std::memory_order_relaxed);
    m.peakL = s.peakL.load(std::memory_order_relaxed);
    m.peakR = s.peakR.load(std::memory_order_relaxed);
    m.clipped = s.clipped.load(std::memory_order_relaxed);
    const double sum = s.sumSquares.load(std::memory_order_relaxed);
    m.samples = s.samples.load(std::memory_order_relaxed);
    m.rms = m.samples > 0 ? std::sqrt(std::max(0.0, sum) / static_cast<double>(m.samples)) : 0.0;
    return m;
}

AnalyzerMetrics GraphRuntime::takeAnalyzerMetrics(int nodeIndex) {
    AnalyzerMetrics m;
    if (!prepared_ || nodeIndex < 0 || nodeIndex >= analyzerSlotCount_) return m;
    internal::AnalyzerSlot& s = analyzerSlots_[nodeIndex].slot;
    m.peak = s.peak.exchange(0.0, std::memory_order_relaxed);
    m.peakL = s.peakL.exchange(0.0, std::memory_order_relaxed);
    m.peakR = s.peakR.exchange(0.0, std::memory_order_relaxed);
    m.clipped = s.clipped.exchange(false, std::memory_order_relaxed);
    const double sum = s.sumSquares.exchange(0.0, std::memory_order_relaxed);
    m.samples = s.samples.exchange(0, std::memory_order_relaxed);
    m.rms = m.samples > 0 ? std::sqrt(std::max(0.0, sum) / static_cast<double>(m.samples)) : 0.0;
    return m;
}

std::vector<MidiEvent> GraphRuntime::copyCapturedEvents(int nodeIndex) const {
    std::vector<MidiEvent> out;
    if (!prepared_ || nodeIndex < 0 || nodeIndex >= static_cast<int>(runtimeNodes_.size())) return out;
    if (!runtimeNodes_[static_cast<size_t>(nodeIndex)] || !runtimeNodes_[static_cast<size_t>(nodeIndex)]->node) return out;
    const internal::EventList* list = runtimeNodes_[static_cast<size_t>(nodeIndex)]->node->capturedEvents();
    if (!list || !list->events || list->count <= 0) return out;
    out.assign(list->events, list->events + list->count);
    return out;
}

uint64_t GraphRuntime::sinkDroppedEvents(int nodeIndex) const {
    if (!prepared_ || nodeIndex < 0 || nodeIndex >= static_cast<int>(runtimeNodes_.size())) return 0;
    if (!runtimeNodes_[static_cast<size_t>(nodeIndex)] || !runtimeNodes_[static_cast<size_t>(nodeIndex)]->node) return 0;
    return runtimeNodes_[static_cast<size_t>(nodeIndex)]->node->droppedEvents();
}

json::Value runtimeTelemetryToJson(const RuntimeTelemetry& t) {
    json::Value o = json::Value::object();
    o.set("processCalls", json::Value::integer(static_cast<int64_t>(t.processCalls)));
    o.set("framesProcessed", json::Value::integer(static_cast<int64_t>(t.framesProcessed)));
    o.set("nodesProcessed", json::Value::integer(static_cast<int64_t>(t.nodesProcessed)));
    o.set("eventOverflows", json::Value::integer(static_cast<int64_t>(t.eventOverflows)));
    o.set("droppedEvents", json::Value::integer(static_cast<int64_t>(t.droppedEvents)));
    o.set("nonFiniteSamplesSanitized", json::Value::integer(static_cast<int64_t>(t.nonFiniteSamples)));
    o.set("denormalFlushes", json::Value::integer(static_cast<int64_t>(t.denormalFlushes)));
    o.set("parameterChangesApplied", json::Value::integer(static_cast<int64_t>(t.parameterChangesApplied)));
    o.set("parameterQueueOverflows", json::Value::integer(static_cast<int64_t>(t.parameterQueueOverflows)));
    o.set("blockSizeViolations", json::Value::integer(static_cast<int64_t>(t.blockSizeViolations)));
    o.set("bufferGrowthEvents", json::Value::integer(static_cast<int64_t>(t.bufferGrowthEvents)));
    o.set("feedbackCopies", json::Value::integer(static_cast<int64_t>(t.feedbackCopies)));
    o.set("timingEnabled", json::Value::boolean(t.timingEnabled));
    o.set("totalProcessNs", json::Value::integer(static_cast<int64_t>(t.totalProcessNs)));
    o.set("lastProcessNs", json::Value::integer(static_cast<int64_t>(t.lastProcessNs)));
    o.set("maxProcessNs", json::Value::integer(static_cast<int64_t>(t.maxProcessNs)));
    return o;
}

} // namespace daw::graph
