#include "audio/RoutingPlan.hpp"
#include "audio/Render.hpp"
#include "graph/NodeRegistry.hpp"
#include "graph/GraphSerialization.hpp"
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
    return a.id == b.id && a.kind == b.kind && a.enabled == b.enabled && a.fxGridId == b.fxGridId &&
           a.pluginPath == b.pluginPath &&
           a.pluginClassId == b.pluginClassId && a.pluginStateBase64 == b.pluginStateBase64 &&
           a.pluginParams == b.pluginParams && sameParams(a.params, b.params, true);
}

bool sameMeta(const json::Value& a, const json::Value& b) { return json::stringify(a) == json::stringify(b); }

bool sameConnection(const daw::graph::Connection& a, const daw::graph::Connection& b) {
    return a.edgeId == b.edgeId && a.from.nodeId == b.from.nodeId && a.from.portId == b.from.portId &&
           a.to.nodeId == b.to.nodeId && a.to.portId == b.to.portId && a.feedback == b.feedback &&
           std::fabs(a.feedbackGain - b.feedbackGain) <= 1e-12 && sameMeta(a.metadata, b.metadata);
}

bool sameAutomationLaneGraph(const daw::graph::AutomationLane& a, const daw::graph::AutomationLane& b) {
    if (a.laneId != b.laneId || a.nodeId != b.nodeId || a.paramId != b.paramId || a.points.size() != b.points.size())
        return false;
    for (size_t i = 0; i < a.points.size(); ++i) {
        if (std::fabs(a.points[i].timeMs - b.points[i].timeMs) > 1e-12 ||
            std::fabs(a.points[i].value - b.points[i].value) > 1e-12 || a.points[i].curve != b.points[i].curve)
            return false;
    }
    return true;
}

bool sameFxMapping(const daw::core::FxMacroMapping& a, const daw::core::FxMacroMapping& b) {
    return a.nodeId == b.nodeId && a.paramId == b.paramId && std::fabs(a.minValue - b.minValue) <= 1e-12 &&
           std::fabs(a.maxValue - b.maxValue) <= 1e-12 && a.invert == b.invert && std::fabs(a.curve - b.curve) <= 1e-12;
}

// True si el cambio de FX Grids es solo de valores de parametros/valores de
// macros (hot), sin topologia, bypass, automatizacion, metadatos ni estructura.
bool fxGridsHotDiff(const Project& before, const Project& after, std::vector<HotParamChange>& changes) {
    if (before.fxGrids.size() != after.fxGrids.size()) return false;
    if (before.masterEffects.size() != after.masterEffects.size()) return false;
    for (size_t i = 0; i < before.masterEffects.size(); ++i)
        if (!sameEffect(before.masterEffects[i], after.masterEffects[i])) return false;
    // Si hay FX Grids, las cadenas de efectos que referencian deben ser iguales.
    if (!before.fxGrids.empty()) {
        for (size_t ti = 0; ti < before.tracks.size() && ti < after.tracks.size(); ++ti) {
            const auto& ea = before.tracks[ti].effects;
            const auto& eb = after.tracks[ti].effects;
            if (ea.size() != eb.size()) return false;
            for (size_t ei = 0; ei < ea.size(); ++ei)
                if (!sameEffect(ea[ei], eb[ei])) return false;
        }
    }
    auto attachmentOf = [](const Project& p, const std::string& fxId, int64_t& trackId, int64_t& effectId) -> bool {
        for (const auto& t : p.tracks)
            for (const auto& e : t.effects)
                if (e.kind == "fxgrid" && e.fxGridId == fxId) { trackId = t.id; effectId = e.id; return true; }
        for (const auto& e : p.masterEffects)
            if (e.kind == "fxgrid" && e.fxGridId == fxId) { trackId = 0; effectId = e.id; return true; }
        return false;
    };
    daw::graph::NodeRegistry registry;
    for (size_t fi = 0; fi < before.fxGrids.size(); ++fi) {
        const auto& a = before.fxGrids[fi];
        const auto& b = after.fxGrids[fi];
        if (a.schemaVersion != b.schemaVersion || a.id != b.id || a.name != b.name || a.presetId != b.presetId ||
            a.bypass != b.bypass || !sameMeta(a.metadata, b.metadata))
            return false;
        if (a.graph.schemaVersion != b.graph.schemaVersion || a.graph.graphId != b.graph.graphId ||
            a.graph.name != b.graph.name || a.graph.graphVersion != b.graph.graphVersion ||
            a.graph.domain != b.graph.domain || a.graph.processing.pdcEnabled != b.graph.processing.pdcEnabled ||
            a.graph.processing.maxBlockFrames != b.graph.processing.maxBlockFrames ||
            a.graph.processing.maxEventsPerBlock != b.graph.processing.maxEventsPerBlock ||
            !sameMeta(a.graph.metadata, b.graph.metadata))
            return false;
        {
            json::Value sa = daw::graph::graphDocumentToJson(a.graph);
            json::Value sb = daw::graph::graphDocumentToJson(b.graph);
            const json::Value* ra = sa.find("resources");
            const json::Value* rb = sb.find("resources");
            const json::Value* sga = sa.find("subgraphs");
            const json::Value* sgb = sb.find("subgraphs");
            if (!ra || !rb || !sameMeta(*ra, *rb)) return false;
            if (!sga || !sgb || !sameMeta(*sga, *sgb)) return false;
        }
        if (a.macros.size() != b.macros.size()) return false;
        for (size_t mi = 0; mi < a.macros.size(); ++mi) {
            const auto& ma = a.macros[mi];
            const auto& mb = b.macros[mi];
            if (ma.id != mb.id || ma.name != mb.name || std::fabs(ma.minValue - mb.minValue) > 1e-12 ||
                std::fabs(ma.maxValue - mb.maxValue) > 1e-12 || std::fabs(ma.defaultValue - mb.defaultValue) > 1e-12 ||
                ma.mappings.size() != mb.mappings.size())
                return false;
            for (size_t k = 0; k < ma.mappings.size(); ++k)
                if (!sameFxMapping(ma.mappings[k], mb.mappings[k])) return false;
            // El valor del macro puede cambiar en caliente; los cambios de
            // parametros reales se emiten desde los nodos (applyFxMacrosToGraph).
        }
        if (a.graph.graph.nodes.size() != b.graph.graph.nodes.size()) return false;
        if (a.graph.graph.connections.size() != b.graph.graph.connections.size()) return false;
        if (a.graph.graph.automation.size() != b.graph.graph.automation.size()) return false;
        for (size_t ci = 0; ci < a.graph.graph.connections.size(); ++ci)
            if (!sameConnection(a.graph.graph.connections[ci], b.graph.graph.connections[ci])) return false;
        for (size_t li = 0; li < a.graph.graph.automation.size(); ++li)
            if (!sameAutomationLaneGraph(a.graph.graph.automation[li], b.graph.graph.automation[li])) return false;
        int64_t trackId = 0, effectId = 0;
        const bool attached = attachmentOf(after, b.id, trackId, effectId);
        for (size_t ni = 0; ni < a.graph.graph.nodes.size(); ++ni) {
            const auto& na = a.graph.graph.nodes[ni];
            const auto& nb = b.graph.graph.nodes[ni];
            if (na.nodeId != nb.nodeId || na.typeId != nb.typeId || na.typeVersion != nb.typeVersion ||
                na.name != nb.name || na.bypass != nb.bypass || !sameMeta(na.state, nb.state) ||
                !sameMeta(na.metadata, nb.metadata) || na.parameters.size() != nb.parameters.size())
                return false;
            const daw::graph::NodeDescriptor* desc = registry.find(nb.typeId, nb.typeVersion);
            if (!desc) return false;
            for (size_t pi = 0; pi < na.parameters.size(); ++pi) {
                const auto& pa = na.parameters[pi];
                const auto& pb = nb.parameters[pi];
                if (pa.first != pb.first) return false;
                if (daw::graph::paramValueEquals(pa.second, pb.second)) continue;
                const daw::graph::ParamDescriptor* pd = desc->findParam(pb.first);
                if (!pd || pd->requiresRecompile || pd->type == daw::graph::GraphParamType::Enum) return false;
                double ra = 0.0, rb = 0.0;
                if (!daw::graph::paramValueToReal(*pd, pa.second, ra) ||
                    !daw::graph::paramValueToReal(*pd, pb.second, rb))
                    return false;
                if (std::fabs(ra - rb) <= 1e-12) continue;
                if (attached) {
                    HotParamChange ch;
                    ch.kind = LiveParamOp::FxGridParam;
                    ch.trackId = trackId;
                    ch.effectId = effectId;
                    ch.nodeId = nb.nodeId;
                    ch.paramId = pb.first;
                    ch.value = rb;
                    changes.push_back(std::move(ch));
                }
            }
        }
    }
    return true;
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
            x.paramId != y.paramId || x.key != y.key || x.points.size() != y.points.size()) return false;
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
    if (!fxGridsHotDiff(before, after, changes)) return false;
    out = std::move(changes);
    return true;
}

} // namespace daw::audio
