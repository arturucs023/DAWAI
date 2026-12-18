#include "audio/RoutingPlan.hpp"
#include "audio/Render.hpp"
#include "graph/NodeRegistry.hpp"
#include "graph/GraphValidation.hpp"
#include <cmath>

namespace daw::audio {
using namespace daw::core;
namespace {

daw::core::Project normalizedCopy(const daw::core::Project& p) {
    Project copy = p;
    core::normalizeRoutingGraph(copy);
    return copy;
}

} // namespace

RoutingPlanResult compileRoutingPlan(const Project& project, int sampleRate, int maxBlockFrames) {
    RoutingPlanResult result;
    if (sampleRate < 8000 || sampleRate > 384000) {
        result.message = "sampleRate fuera de rango para compilar routing";
        return result;
    }
    Project p = normalizedCopy(project);
    result.routingErrors = core::validateRoutingGraph(p).errors;
    if (!result.routingErrors.empty()) {
        result.message = result.routingErrors.front().code + ": " + result.routingErrors.front().message;
        return result;
    }
    std::vector<core::RoutingValidationIssue> convIssues;
    auto docOpt = core::routingGraphToGraphDocument(p, sampleRate, maxBlockFrames, &convIssues, false);
    if (!docOpt) {
        result.message = "no se pudo convertir RoutingGraph a GraphDocument";
        return result;
    }
    daw::graph::NodeRegistry registry;
    daw::graph::CompileOptions opt;
    opt.sampleRate = sampleRate;
    opt.maxBlockFrames = maxBlockFrames > 0 ? maxBlockFrames : 512;
    opt.maxChannels = 8;
    opt.maxNodes = 2048;
    opt.maxConnections = 8192;
    opt.enableFeedback = false;
    opt.applyPdc = p.pdcEnabled;
    opt.maxMemoryBytes = 128u * 1024u * 1024u;
    opt.maxLatencySamples = 192000;
    auto compiled = daw::graph::compileGraph(*docOpt, registry, opt);
    if (!compiled.ok) {
        result.compileErrors = compiled.errors;
        result.message = daw::graph::graphErrorsToString(compiled.errors);
        return result;
    }
    result.graph = compiled.compiled;
    result.ok = result.graph != nullptr;
    if (!result.ok) return result;
    const auto& g = *result.graph;
    result.nodeTrackIndex.assign(g.nodes.size(), -1);
    for (size_t i = 0; i < g.nodes.size(); ++i) {
        const auto& n = g.nodes[i];
        const core::RoutingNode* rn = core::findRoutingNode(p.routing, n.nodeId);
        if (!rn) continue;
        if (rn->kind == core::RoutingNodeKind::Master) {
            result.masterNodeIndex = static_cast<int>(i);
            result.nodeTrackIndex[i] = -1;
        } else {
            // Indice de pista por trackId (estable en Project).
            int idx = -1;
            for (size_t ti = 0; ti < p.tracks.size(); ++ti)
                if (p.tracks[ti].id == rn->trackId) { idx = static_cast<int>(ti); break; }
            result.nodeTrackIndex[i] = idx;
        }
    }
    result.outputLatencySamples = 0;
    if (result.masterNodeIndex >= 0)
        result.outputLatencySamples = g.nodes[static_cast<size_t>(result.masterNodeIndex)].outputArrivalSamples;
    else
        result.outputLatencySamples = g.outputLatencySamples;
    return result;
}


namespace {

bool sameParams(const std::vector<std::pair<std::string, double>>& a,
                const std::vector<std::pair<std::string, double>>& b, bool skipSidechain) {
    std::vector<const std::pair<std::string, double>*> fa, fb;
    for (const auto& kv : a) if (!skipSidechain || kv.first != "sidechainTrackId") fa.push_back(&kv);
    for (const auto& kv : b) if (!skipSidechain || kv.first != "sidechainTrackId") fb.push_back(&kv);
    if (fa.size() != fb.size()) return false;
    for (size_t i = 0; i < fa.size(); ++i) {
        if (fa[i]->first != fb[i]->first || std::fabs(fa[i]->second - fb[i]->second) > 1e-12) return false;
    }
    return true;
}

bool sameInstrument(const std::optional<InstrumentRef>& a, const std::optional<InstrumentRef>& b) {
    if (a.has_value() != b.has_value()) return false;
    if (!a) return true;
    return a->kind == b->kind && a->preset == b->preset && a->pluginStateBase64 == b->pluginStateBase64 &&
           a->pluginClassId == b->pluginClassId && a->params == b->params;
}

bool sameEffect(const EffectDef& a, const EffectDef& b) {
    return a.id == b.id && a.kind == b.kind && a.enabled == b.enabled && a.pluginPath == b.pluginPath &&
           a.pluginClassId == b.pluginClassId && a.pluginStateBase64 == b.pluginStateBase64 &&
           a.pluginParams == b.pluginParams && sameParams(a.params, b.params, true);
}

bool sameNotes(const std::vector<MidiNote>& a, const std::vector<MidiNote>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const auto& x = a[i];
        const auto& y = b[i];
        if (x.id != y.id || x.pitch != y.pitch || x.startTick != y.startTick || x.lengthTicks != y.lengthTicks ||
            x.velocity != y.velocity || x.channel != y.channel || x.probability != y.probability) return false;
    }
    return true;
}

bool sameClips(const Track& a, const Track& b) {
    if (a.midiClips.size() != b.midiClips.size() || a.audioClips.size() != b.audioClips.size()) return false;
    for (size_t i = 0; i < a.midiClips.size(); ++i) {
        const auto& x = a.midiClips[i];
        const auto& y = b.midiClips[i];
        if (x.id != y.id || x.name != y.name || x.startTick != y.startTick || x.lengthTicks != y.lengthTicks ||
            !sameNotes(x.notes, y.notes)) return false;
    }
    for (size_t i = 0; i < a.audioClips.size(); ++i) {
        const auto& x = a.audioClips[i];
        const auto& y = b.audioClips[i];
        if (x.id != y.id || x.name != y.name || x.startTick != y.startTick || x.lengthTicks != y.lengthTicks ||
            x.sourcePath != y.sourcePath || x.offsetTicks != y.offsetTicks || x.fadeInTicks != y.fadeInTicks ||
            x.fadeOutTicks != y.fadeOutTicks) return false;
    }
    return true;
}

bool sameTrackNonHot(const Track& a, const Track& b) {
    if (a.id != b.id || a.kind != b.kind || a.name != b.name || a.color != b.color || a.groupId != b.groupId ||
        a.monitor != b.monitor) return false;
    if (!sameInstrument(a.instrument, b.instrument)) return false;
    if (a.effects.size() != b.effects.size()) return false;
    for (size_t i = 0; i < a.effects.size(); ++i) if (!sameEffect(a.effects[i], b.effects[i])) return false;
    return sameClips(a, b);
}

bool sameAutomation(const std::vector<AutomationLane>& a, const std::vector<AutomationLane>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const auto& x = a[i];
        const auto& y = b[i];
        if (x.id != y.id || x.trackId != y.trackId || x.target != y.target || x.effectId != y.effectId ||
            x.paramId != y.paramId || x.points.size() != y.points.size()) return false;
        for (size_t j = 0; j < x.points.size(); ++j) {
            if (x.points[j].id != y.points[j].id || x.points[j].tick != y.points[j].tick ||
                std::fabs(x.points[j].value - y.points[j].value) > 1e-12 || x.points[j].curve != y.points[j].curve)
                return false;
        }
    }
    return true;
}

} // namespace

bool diffHotRoutingParams(const Project& before, const Project& after, std::vector<HotParamChange>& out) {
    out.clear();
    if (before.routing.nodes.empty() || after.routing.nodes.empty()) return false;
    if (before.id != after.id || before.name != after.name || before.nextId != after.nextId ||
        std::fabs(before.tempoBpm - after.tempoBpm) > 1e-12 || before.timeSigNumerator != after.timeSigNumerator ||
        before.timeSigDenominator != after.timeSigDenominator || before.sampleRate != after.sampleRate ||
        before.loopEndTick != after.loopEndTick || before.pdcEnabled != after.pdcEnabled) return false;
    if (before.tracks.size() != after.tracks.size()) return false;
    if (!sameAutomation(before.automationLanes, after.automationLanes)) return false;
    std::vector<HotParamChange> changes;
    for (size_t i = 0; i < before.tracks.size(); ++i) {
        const Track& a = before.tracks[i];
        const Track& b = after.tracks[i];
        if (!sameTrackNonHot(a, b)) return false;
        if (std::fabs(a.gainDb - b.gainDb) > 1e-12)
            changes.push_back({LiveParamOp::TrackGainDb, b.id, {}, b.gainDb});
        if (std::fabs(a.pan - b.pan) > 1e-12)
            changes.push_back({LiveParamOp::TrackPan, b.id, {}, b.pan});
        if (a.mute != b.mute)
            changes.push_back({LiveParamOp::TrackMute, b.id, {}, b.mute ? 1.0 : 0.0});
        if (a.solo != b.solo)
            changes.push_back({LiveParamOp::TrackSolo, b.id, {}, b.solo ? 1.0 : 0.0});
    }
    if (std::fabs(before.masterGainDb - after.masterGainDb) > 1e-12)
        changes.push_back({LiveParamOp::MasterGainDb, 0, {}, after.masterGainDb});
    // Routing: misma topologia (nodos y conexiones), solo gainDb/sendMode.
    if (before.routing.schemaVersion != after.routing.schemaVersion ||
        before.routing.graphId != after.routing.graphId ||
        before.routing.nextConnectionSeq != after.routing.nextConnectionSeq) return false;
    if (before.routing.nodes.size() != after.routing.nodes.size()) return false;
    for (size_t i = 0; i < before.routing.nodes.size(); ++i) {
        const auto& a = before.routing.nodes[i];
        const auto& b = after.routing.nodes[i];
        if (a.id != b.id || a.kind != b.kind || a.trackId != b.trackId) return false;
    }
    if (before.routing.connections.size() != after.routing.connections.size()) return false;
    for (size_t i = 0; i < before.routing.connections.size(); ++i) {
        const auto& a = before.routing.connections[i];
        const auto& b = after.routing.connections[i];
        if (a.id != b.id || a.sourceNodeId != b.sourceNodeId || a.targetNodeId != b.targetNodeId ||
            a.kind != b.kind || a.enabled != b.enabled || a.targetEffectId != b.targetEffectId) return false;
        if (std::fabs(a.gainDb - b.gainDb) > 1e-12)
            changes.push_back({LiveParamOp::EdgeGainDb, 0, b.id, b.gainDb});
        if (a.sendMode != b.sendMode)
            changes.push_back({LiveParamOp::EdgeSendMode, 0, b.id, b.sendMode == RoutingSendMode::PreFader ? 1.0 : 0.0});
    }
    out = std::move(changes);
    return true;
}

} // namespace daw::audio
