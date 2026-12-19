#include "Render.hpp"
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>

namespace daw::audio {
namespace fs = std::filesystem;
using namespace daw::core;

int64_t ticksToSamples(const Project& p, int64_t ticks, int sampleRate) {
    return static_cast<int64_t>(std::llround(p.ticksToSeconds(ticks) * sampleRate));
}
int64_t samplesToTicks(const Project& p, int64_t samples, int sampleRate) {
    return p.secondsToTicks(static_cast<double>(samples) / static_cast<double>(sampleRate));
}

bool BlockRenderer::openEditorFor(int64_t trackId, int64_t effectId, void* parentHwnd, std::string& error) {
    int tidx = -1;
    for (size_t i = 0; i < project.tracks.size(); ++i)
        if (project.tracks[i].id == trackId) tidx = static_cast<int>(i);
    if (tidx < 0) { error = "pista no encontrada"; return false; }
    if (effectId == 0) {
        for (auto& ps : pluginTracks) {
            if (ps.trackIdx != tidx) continue;
            if (ps.isVst3 && ps.vst3) return ps.vst3->openEditor(parentHwnd, error);
            error = "instrumento CLAP: editor todavía no implementado (ext/gui pendiente)";
            return false;
        }
        error = "la pista no tiene instrumento de plugin";
        return false;
    }
    if (static_cast<size_t>(tidx) < trackChains.size()) {
        for (const auto& entry : trackChains[static_cast<size_t>(tidx)].entries()) {
            if (entry.id == effectId && entry.proc) return entry.proc->openEditor(parentHwnd, error);
        }
    }
    error = "efecto no encontrado en la pista";
    return false;
}

bool BlockRenderer::capturePluginStateFor(int64_t trackId, int64_t effectId, std::string& outBase64, std::string& error) {
    int tidx = -1;
    for (size_t i = 0; i < project.tracks.size(); ++i)
        if (project.tracks[i].id == trackId) tidx = static_cast<int>(i);
    if (tidx < 0) { error = "pista no encontrada"; return false; }
    if (effectId == 0) {
        for (auto& ps : pluginTracks) {
            if (ps.trackIdx != tidx) continue;
            if (ps.vst3) return ps.vst3->getStateBase64(outBase64, error);
            error = "CLAP: captura de estado opaco no implementada (usa parametros)";
            return false;
        }
        error = "la pista no tiene instrumento de plugin";
        return false;
    }
    if (static_cast<size_t>(tidx) < trackChains.size()) {
        for (const auto& entry : trackChains[static_cast<size_t>(tidx)].entries()) {
            if (entry.id == effectId && entry.proc) return entry.proc->captureState(outBase64, error);
        }
    }
    error = "efecto no encontrado en la pista";
    return false;
}

bool BlockRenderer::closeEditorFor(int64_t trackId, int64_t effectId) {
    int tidx = -1;
    for (size_t i = 0; i < project.tracks.size(); ++i)
        if (project.tracks[i].id == trackId) tidx = static_cast<int>(i);
    if (tidx < 0) return false;
    if (effectId == 0) {
        for (auto& ps : pluginTracks) {
            if (ps.trackIdx != tidx) continue;
            if (ps.vst3) ps.vst3->closeEditor();
            return true;
        }
        return false;
    }
    if (static_cast<size_t>(tidx) < trackChains.size()) {
        for (const auto& entry : trackChains[static_cast<size_t>(tidx)].entries()) {
            if (entry.id == effectId && entry.proc) { entry.proc->closeEditor(); return true; }
        }
    }
    return false;
}

void BlockRenderer::closeAllEditors() {
    for (auto& ps : pluginTracks)
        if (ps.vst3) ps.vst3->closeEditor();
    for (auto& chain : trackChains)
        for (const auto& entry : chain.entries())
            if (entry.proc) entry.proc->closeEditor();
    for (const auto& entry : masterChain_.entries())
        if (entry.proc) entry.proc->closeEditor();
}

int presetIndex(const std::string& preset) {
    if (preset == "saw") return 1;
    if (preset == "square") return 2;
    return 0; // sine por defecto
}

namespace {
double midiFreq(int pitch) { return 440.0 * std::pow(2.0, (pitch - 69) / 12.0); }
double voiceEnv(const BlockRenderer::Voice& v, int64_t ageSamples, int sr) {
    const double attack = 0.005 * sr, decay = 0.08 * sr, release = 0.05 * sr;
    double e;
    if (ageSamples < attack) e = static_cast<double>(ageSamples) / std::max(1.0, attack);
    else if (ageSamples < attack + decay) {
        double t = (ageSamples - attack) / std::max(1.0, decay);
        e = 1.0 - 0.3 * t;
    } else e = 0.7;
    int64_t remaining = v.samplesLeft; // decrece fuera; aquí aproximamos con total
    (void)remaining;
    // Release basado en muestras restantes conocidas por el llamador vía members:
    return e;
}
std::string resolvePath(const std::string& p, const std::string& baseDir) {
    fs::path path(p);
    if (path.is_absolute()) return path.string();
    if (!baseDir.empty()) return (fs::path(baseDir) / path).string();
    return p;
}
void panGains(double pan, double& l, double& r) {
    double angle = (pan + 1.0) * 3.14159265358979323846 / 4.0; // 0..pi/2
    l = std::cos(angle);
    r = std::sin(angle);
}
} // namespace

bool BlockRenderer::init(const Project& proj, int sr, int ch, const std::string& baseDir, std::string& error,
                         int64_t onlyTrackId) {
    project = proj;
    onlyTrackId_ = onlyTrackId;
    if (project.routing.nodes.empty()) {
        if (!project.tracks.empty()) buildRoutingGraphFromLegacy(project);
        else normalizeRoutingGraph(project);
    } else {
        normalizeRoutingGraph(project);
    }
    sampleRate = sr;
    channels = std::max(1, ch);
    // Fase 2B.5: validar/compilar el RoutingGraph mediante dawgraph antes de
    // preparar cualquier recurso de audio. Un fallo conserva el motor anterior.
    RoutingPlanResult planRes = compileRoutingPlan(project, sr, 512);
    if (!planRes.ok) {
        error = "routing invalido: " + planRes.message;
        return false;
    }
    routingPlan_ = planRes.graph;
    routingPdcEnabled_ = routingPlan_ && routingPlan_->pdcEnabled;
    outputLatencySamples_ = planRes.outputLatencySamples;
    // Audibilidad: si hay algún solo, solo suenan los solos no muteados.
    bool anySolo = false;
    for (const auto& t : proj.tracks) if (t.solo) anySolo = true;
    trackAudible.assign(proj.tracks.size(), 0);
    synthParams_.assign(proj.tracks.size(), NativeSynthParams{});
    blockSynth_.assign(proj.tracks.size(), NativeSynthParams{});
    synthDefs_.assign(proj.tracks.size(), nullptr);
    samplerWav_.clear();
    for (size_t i = 0; i < proj.tracks.size(); ++i) {
        const auto& t = proj.tracks[i];
        bool audible = (!t.mute && (!anySolo || t.solo));
        if (onlyTrackId >= 0) audible = audible && (t.id == onlyTrackId);
        trackAudible[i] = audible ? 1 : 0;
    }
    // Mapa de buses y resolución de sends (error claro si un bus no existe).
    busOrdinalByTrack.assign(proj.tracks.size(), -1);
    busTrackIdxs.clear();
    for (size_t i = 0; i < proj.tracks.size(); ++i) {
        if (proj.tracks[i].kind == TrackKind::Bus) {
            busOrdinalByTrack[i] = static_cast<int>(busTrackIdxs.size());
            busTrackIdxs.push_back(static_cast<int>(i));
        }
    }
    trackChains.clear();
    trackChains.resize(proj.tracks.size());
    for (size_t i = 0; i < proj.tracks.size(); ++i) {
        std::string eerr;
        if (!trackChains[i].init(proj.tracks[i].effects, sr, ch, eerr, &project)) {
            error = "cadena de efectos inválida (" + proj.tracks[i].name + "): " + eerr;
            return false;
        }
    }
    {
        std::string merr;
        if (!masterChain_.init(project.masterEffects, sr, ch, merr, &project)) {
            error = "cadena de efectos master invalida: " + merr;
            return false;
        }
    }
    chainSidechainSrc_.assign(proj.tracks.size(), {});
    sidechainCache_.assign(proj.tracks.size(), {});
    for (size_t i = 0; i < proj.tracks.size(); ++i) {
        for (const auto& edef : proj.tracks[i].effects) {
            int src = -1;
            if (edef.kind == "compressor" || edef.kind == "fxgrid") {
                double sid = edef.paramOr("sidechainTrackId", 0);
                if (sid != 0) {
                    for (size_t j = 0; j < proj.tracks.size(); ++j)
                        if (proj.tracks[j].id == static_cast<Id>(sid)) src = static_cast<int>(j);
                    if (src < 0) {
                        error = "sidechainTrackId inexistente en la pista " + proj.tracks[i].name;
                        return false;
                    }
                }
            }
            chainSidechainSrc_[i].push_back(src);
        }
    }
    trackScratch.assign(proj.tracks.size(), {});
    trackPeakCount_ = proj.tracks.size();
    trackPeaks_ = std::make_unique<std::atomic<float>[]>(trackPeakCount_);
    sendsByTrack.assign(proj.tracks.size(), {});
    for (size_t i = 0; i < proj.tracks.size(); ++i) {
        for (const auto& s : proj.tracks[i].sends) {
            int busOrd = -1;
            for (size_t j = 0; j < proj.tracks.size(); ++j)
                if (proj.tracks[j].id == s.busTrackId) busOrd = busOrdinalByTrack[j];
            if (busOrd < 0) { error = "send hacia bus inexistente en pista " + proj.tracks[i].name; return false; }
            sendsByTrack[i].push_back({busOrd, dbToGain(s.gainDb)});
        }
    }
    events.clear();
    audioSegs.clear();
    pluginTracks.clear();
    // Vistas legacy de solo lectura (pdc.get/compatibilidad); el motor usa el
    // plan de RoutingPlan (compilado con dawgraph) y sus lineas por arista.
    pdc_ = computePdc(project, sr, onlyTrackId);
    directDelays_.clear();
    sendDelays_.clear();
    busDelays_.clear();

    std::map<Id, std::shared_ptr<const WavData>> wavCache;
    for (size_t ti = 0; ti < project.tracks.size(); ++ti) {
        // En proyectos completos se cargan fuentes de todas las pistas para
        // permitir mute/unmute en caliente sin reconstruir; stems filtran.
        if (onlyTrackId >= 0 && project.tracks[ti].id != onlyTrackId) continue;
        const auto& t = project.tracks[ti];
        int preset = 0;
        if (t.instrument) preset = presetIndex(t.instrument->preset);
        int nativeTag = 0;
        if (t.instrument) {
            nativeTag = nativeKindTagOf(t.instrument->kind);
            if (nativeTag != NS_NONE) {
                const NativeInstrumentDef* def = findNativeInstrument(nativeIdOfKind(t.instrument->kind));
                if (!def) { error = "instrumento nativo desconocido (" + t.instrument->kind + ")"; return false; }
                synthDefs_[ti] = def;
                synthParams_[ti] = resolveNativeParams(*t.instrument, *def);
                blockSynth_[ti] = synthParams_[ti];
                if (def->tag == NS_SAMPLER) {
                    const std::string prefix = "dawai.sampler:";
                    std::string spath = t.instrument->kind.size() > prefix.size() ? t.instrument->kind.substr(prefix.size()) : "";
                    auto w = std::make_shared<WavData>();
                    std::string werr;
                    if (spath.empty() || !readWav(resolvePath(spath, baseDir), *w, werr)) {
                        error = "sample del sampler ilegible (" + t.name + "): " + werr;
                        return false;
                    }
                    samplerWav_[static_cast<int>(ti)] = w;
                }
            }
        }
        int plugIdx = -1;
        if (t.instrument && t.instrument->kind.rfind("vst3:", 0) == 0) {
            std::string path = t.instrument->kind.substr(5);
            PluginTrackState st;
            st.trackIdx = static_cast<int>(ti);
            st.isVst3 = true;
            st.vst3 = std::make_unique<daw::plugins::Vst3PluginInstance>();
            daw::plugins::PluginInfo info;
            std::string perr;
            if (!st.vst3->load(path, t.instrument->pluginClassId, sr, 8192, t.instrument->params,
                                t.instrument->pluginStateBase64, info, perr)) {
                error = "instrumento VST3 no cargó (" + t.name + "): " + perr;
                return false;
            }
            pluginTracks.push_back(std::move(st));
            plugIdx = static_cast<int>(pluginTracks.size()) - 1;
        } else if (t.instrument && t.instrument->kind.rfind("clap:", 0) == 0) {
            std::string path = t.instrument->kind.substr(5);
            PluginTrackState st;
            st.trackIdx = static_cast<int>(ti);
            st.inst = std::make_unique<daw::plugins::ClapPluginInstance>();
            daw::plugins::PluginInfo info;
            std::string perr;
            if (!st.inst->load(path, sr, 8192, t.instrument->params, info, perr)) {
                error = "plugin CLAP no cargó (" + t.name + "): " + perr;
                return false;
            }
            pluginTracks.push_back(std::move(st));
            plugIdx = static_cast<int>(pluginTracks.size()) - 1;
        }
        for (const auto& clip : t.midiClips) {
            for (const auto& n : clip.notes) {
                // Probabilidad de reproduccion: determinista por id de nota (hash).
                if (n.probability < 100) {
                    uint32_t h = static_cast<uint32_t>(n.id) * 2654435761u;
                    if (static_cast<int>(h % 100u) >= n.probability) continue;
                }
                NoteEvent ev;
                ev.startSample = ticksToSamples(proj, clip.startTick + n.startTick, sr);
                ev.endSample = ticksToSamples(proj, clip.startTick + n.startTick + n.lengthTicks, sr);
                ev.trackIdx = static_cast<int>(ti);
                ev.pitch = n.pitch;
                ev.velocity = n.velocity;
                ev.preset = preset;
                ev.nativeKind = nativeTag;
                if (plugIdx >= 0) pluginTracks[static_cast<size_t>(plugIdx)].events.push_back(ev);
                else events.push_back(ev);
            }
        }
        for (const auto& clip : t.audioClips) {
            auto it = wavCache.find(clip.id);
            std::shared_ptr<const WavData> wav;
            if (it != wavCache.end()) wav = it->second;
            else {
                auto w = std::make_shared<WavData>();
                std::string err;
                std::string path = resolvePath(clip.sourcePath, baseDir);
                if (!readWav(path, *w, err)) { error = "clip de audio ilegible (" + clip.name + "): " + err; return false; }
                wav = w;
                wavCache[clip.id] = wav;
            }
            AudioSeg seg;
            seg.trackIdx = static_cast<int>(ti);
            seg.startSample = ticksToSamples(proj, clip.startTick, sr);
            seg.offsetSample = ticksToSamples(proj, clip.offsetTicks, sr);
            seg.lengthSamples = ticksToSamples(proj, clip.lengthTicks, sr);
            seg.fadeInSamples = ticksToSamples(proj, clip.fadeInTicks, sr);
            seg.fadeOutSamples = ticksToSamples(proj, clip.fadeOutTicks, sr);
            seg.wav = wav;
            audioSegs.push_back(std::move(seg));
        }
    }
    std::sort(events.begin(), events.end(), [](const NoteEvent& a, const NoteEvent& b) { return a.startSample < b.startSample; });
    for (auto& ps : pluginTracks) {
        std::sort(ps.events.begin(), ps.events.end(),
                  [](const NoteEvent& a, const NoteEvent& b) { return a.startSample < b.startSample; });
        ps.offSent.assign(ps.events.size(), 0);
        ps.nextOn = 0;
        ps.activePitches.clear();
        ps.pending.clear();
    }
    endSampleAbs = ticksToSamples(project, project.projectEndTick(), sr);
    for (auto& v : voices) v = Voice{};

    // ---- Fase 2B.5: construir runtime de routing a partir del plan dawgraph ----
    preallocFrames_ = std::max(8192, 64);
    trackIds_.clear();
    for (const auto& t : project.tracks) trackIds_.push_back(t.id);
    routingNodes_.clear();
    routingEdges_.clear();
    routingEdgeIndexById_.clear();
    masterNodeOrder_ = -1;
    const auto& g = *routingPlan_;
    routingNodes_.resize(g.nodes.size());
    trackNodeByTrackIdx_.assign(project.tracks.size(), -1);
    std::unordered_map<std::string, int> routingNodeIdxByProjectId;
    for (size_t oi = 0; oi < g.nodes.size(); ++oi) {
        const auto& cn = g.nodes[oi];
        const RoutingNode* rn = findRoutingNode(project.routing, cn.nodeId);
        RoutingNodeRuntime nr;
        nr.id = cn.nodeId;
        nr.order = static_cast<int>(oi);
        nr.inputArrivalSamples = cn.inputArrivalSamples;
        nr.latencySamples = cn.declaredLatencySamples;
        if (rn) {
            nr.kind = rn->kind;
            nr.trackId = rn->trackId;
            nr.trackIdx = -1;
            if (rn->kind != RoutingNodeKind::Master) {
                for (size_t ti = 0; ti < project.tracks.size(); ++ti)
                    if (project.tracks[ti].id == rn->trackId) { nr.trackIdx = static_cast<int>(ti); break; }
            }
        }
        if (nr.trackIdx >= 0) trackNodeByTrackIdx_[static_cast<size_t>(nr.trackIdx)] = nr.order;
        if (nr.kind == RoutingNodeKind::Master) masterNodeOrder_ = nr.order;
        if (nr.kind == RoutingNodeKind::Track && routingPdcEnabled_ && nr.inputArrivalSamples > 0) {
            nr.inputDelaySamples = nr.inputArrivalSamples;
            nr.inputDelay.init(nr.inputDelaySamples);
        }
        if (nr.trackIdx >= 0) {
            nr.chainSidechainEdge.assign(trackChains[static_cast<size_t>(nr.trackIdx)].entries().size(), -1);
        }
        routingNodes_[oi] = std::move(nr);
        routingNodeIdxByProjectId[cn.nodeId] = static_cast<int>(oi);
    }
    for (size_t ci = 0; ci < g.connections.size(); ++ci) {
        const auto& cc = g.connections[ci];
        const RoutingConnection* rc = findRoutingConnection(project.routing, cc.edgeId);
        if (!rc) continue;
        RoutingEdgeState er;
        er.edgeId = rc->id;
        er.kind = rc->kind;
        er.sendMode = rc->sendMode;
        er.gainDb = rc->gainDb;
        er.enabled = rc->enabled;
        er.targetEffectId = rc->targetEffectId;
        er.sourceNode = cc.fromNode;
        er.targetNode = cc.toNode;
        er.sourceTrack = routingNodes_[static_cast<size_t>(cc.fromNode)].trackIdx;
        er.targetTrack = routingNodes_[static_cast<size_t>(cc.toNode)].trackIdx;
        er.compDelaySamples = (routingPdcEnabled_ && cc.compensationDelaySamples > 0) ? cc.compensationDelaySamples : 0;
        if (er.compDelaySamples > 0) er.compDelay.init(er.compDelaySamples);
        er.gainRamp.current = dbToGain(er.gainDb);
        er.gainRamp.target = er.gainRamp.current;
        if (er.kind == RoutingConnectionKind::Sidechain) {
            er.sidechainBuffer.assign(static_cast<size_t>(preallocFrames_) * 2u, 0.0f);
        }
        const int ei = static_cast<int>(routingEdges_.size());
        routingEdges_.push_back(std::move(er));
        routingEdgeIndexById_[rc->id] = ei;
        routingNodes_[static_cast<size_t>(cc.fromNode)].outgoingEdges.push_back(ei);
        if (rc->kind == RoutingConnectionKind::Sidechain && rc->targetEffectId != 0) {
            RoutingNodeRuntime& dst = routingNodes_[static_cast<size_t>(cc.toNode)];
            if (dst.trackIdx >= 0 && dst.trackIdx < static_cast<int>(project.tracks.size())) {
                const auto& effects = project.tracks[static_cast<size_t>(dst.trackIdx)].effects;
                for (size_t ex = 0; ex < effects.size(); ++ex) {
                    if (effects[ex].id == rc->targetEffectId && ex < dst.chainSidechainEdge.size()) {
                        dst.chainSidechainEdge[ex] = ei;
                        break;
                    }
                }
            }
        }
    }
    // Buffers preasignados (fuera de RT).
    trackScratch.assign(project.tracks.size(), std::vector<float>(static_cast<size_t>(preallocFrames_) * 2u, 0.0f));
    preFaderScratch_.assign(project.tracks.size(), std::vector<float>(static_cast<size_t>(preallocFrames_) * 2u, 0.0f));
    masterMix_.assign(static_cast<size_t>(preallocFrames_) * 2u, 0.0f);
    edgeTmp_.assign(static_cast<size_t>(preallocFrames_) * 2u, 0.0f);
    liveScratch_.assign(static_cast<size_t>(preallocFrames_) * 2u, 0.0f);
    trackGainRamps_.assign(project.tracks.size(), Ramp{});
    trackPanRamps_.assign(project.tracks.size(), Ramp{});
    for (size_t ti = 0; ti < project.tracks.size(); ++ti) {
        trackGainRamps_[ti].current = trackGainRamps_[ti].target = dbToGain(project.tracks[ti].gainDb);
        trackPanRamps_[ti].current = trackPanRamps_[ti].target = project.tracks[ti].pan;
    }
    masterGainRamp_.current = masterGainRamp_.target = dbToGain(project.masterGainDb);
    liveSmoothingSamples_ = std::max(1, sr / 200); // 5 ms
    liveQueue_ = std::make_unique<LiveParamOp[]>(kLiveParamQueueCapacity);
    liveHead_.store(0, std::memory_order_relaxed);
    liveTail_.store(0, std::memory_order_relaxed);
    liveOpsAccepted_.store(0, std::memory_order_relaxed);
    liveOpsApplied_.store(0, std::memory_order_relaxed);
    // Metadatos de niveles reales: un nivel por nodo de routing (pista/bus/return/master).
    levelMeta_.clear();
    for (size_t oi = 0; oi < routingNodes_.size(); ++oi) {
        LevelMeta m;
        m.nodeId = routingNodes_[oi].id;
        m.trackId = routingNodes_[oi].trackId;
        m.trackIdx = routingNodes_[oi].trackIdx;
        m.isMaster = routingNodes_[oi].kind == RoutingNodeKind::Master;
        routingNodes_[oi].levelIndex = static_cast<int>(levelMeta_.size());
        levelMeta_.push_back(std::move(m));
    }
    levelCount_ = levelMeta_.size();
    levelPeakL_ = std::make_unique<std::atomic<float>[]>(levelCount_);
    levelPeakR_ = std::make_unique<std::atomic<float>[]>(levelCount_);
    levelRms_ = std::make_unique<std::atomic<float>[]>(levelCount_);
    levelClipped_ = std::make_unique<std::atomic<uint32_t>[]>(levelCount_);
    for (size_t i = 0; i < levelCount_; ++i) {
        levelPeakL_[i].store(0.0f, std::memory_order_relaxed);
        levelPeakR_[i].store(0.0f, std::memory_order_relaxed);
        levelRms_[i].store(0.0f, std::memory_order_relaxed);
        levelClipped_[i].store(0u, std::memory_order_relaxed);
    }
    // Indice de parametros FX Grid para hot updates sin busqueda de strings en RT.
    fxGridHotBindings_.clear();
    fxGridBindingByKey_.clear();
    auto addFxBindings = [&](EffectChain& chain, int trackIdx, int64_t trackId) {
        const auto& entries = chain.entries();
        for (size_t ei = 0; ei < entries.size(); ++ei) {
            const auto& entry = entries[ei];
            if (!entry.proc || entry.kind != "fxgrid") continue;
            const daw::graph::CompiledGraph* plan = entry.proc->fxGridPlan();
            if (!plan) continue;
            for (size_t ni = 0; ni < plan->nodes.size(); ++ni) {
                const auto& cn = plan->nodes[ni];
                for (size_t pi = 0; pi < cn.params.size(); ++pi) {
                    FxGridHotBinding b;
                    b.trackIdx = trackIdx;
                    b.entryIdx = static_cast<int>(ei);
                    b.nodeIndex = static_cast<int>(ni);
                    b.paramIndex = static_cast<int>(pi);
                    const int idx = static_cast<int>(fxGridHotBindings_.size());
                    fxGridHotBindings_.push_back(b);
                    fxGridBindingByKey_[std::to_string(trackId) + "|" + std::to_string(entry.id) + "|" +
                                         cn.nodeId + "|" + cn.params[pi].id] = idx;
                }
            }
        }
    };
    for (size_t ti = 0; ti < trackChains.size() && ti < project.tracks.size(); ++ti)
        addFxBindings(trackChains[ti], static_cast<int>(ti), project.tracks[ti].id);
    addFxBindings(masterChain_, -1, 0);
    seekSample(0);
    return true;
}

int BlockRenderer::findFxGridParamBinding(int64_t trackId, int64_t effectId, const std::string& nodeId,
                                          const std::string& paramId) const {
    auto it = fxGridBindingByKey_.find(std::to_string(trackId) + "|" + std::to_string(effectId) + "|" +
                                       nodeId + "|" + paramId);
    return it == fxGridBindingByKey_.end() ? -1 : it->second;
}

void BlockRenderer::seekSample(int64_t sampleAbs) {
    for (auto& v : voices) v = Voice{};
    for (auto& c : trackChains) c.reset();
    masterChain_.reset();
    for (auto& d : directDelays_) d.reset();
    for (auto& row : sendDelays_) for (auto& d : row) d.reset();
    for (auto& d : busDelays_) d.reset();
    for (auto& n : routingNodes_) n.inputDelay.reset();
    for (auto& e : routingEdges_) {
        e.compDelay.reset();
        if (!e.sidechainBuffer.empty()) std::fill(e.sidechainBuffer.begin(), e.sidechainBuffer.end(), 0.0f);
    }
    resetMeters();
    nextEvent = 0;
    while (nextEvent < events.size() && events[nextEvent].endSample <= sampleAbs) ++nextEvent;
    // Notas solapadas en el destino: arrancar con fase y envolvente avanzadas.
    for (size_t i = nextEvent; i < events.size() && events[i].startSample <= sampleAbs; ++i) {
        const auto& ev = events[i];
        if (ev.endSample <= sampleAbs) continue;
        const Track& t = project.tracks[static_cast<size_t>(ev.trackIdx)];
        double gl = 1.0, gr = 1.0;
        (void)t; // ganancia/pan de pista se aplican tras la cadena (Fase 2)
        double gain = 1.0;
        for (auto& v : voices) {
            if (v.active) continue;
            v.active = true;
            v.freq = midiFreq(ev.pitch);
            v.amp = 0.5 * (ev.velocity / 127.0) * gain;
            v.preset = ev.preset;
            v.trackIdx = ev.trackIdx;
            v.gainL = gl; v.gainR = gr;
            int64_t age = sampleAbs - ev.startSample;
            v.totalSamples = std::max<int64_t>(1, ev.endSample - ev.startSample);
            v.samplesLeft = std::max<int64_t>(1, ev.endSample - sampleAbs);
            v.ageSamples = age;
            v.delaySamples = 0;
            double cycles = (static_cast<double>(age) * v.freq) / sampleRate;
            v.phase = cycles - std::floor(cycles);
            v.nativeKind = ev.nativeKind;
            if (ev.nativeKind != 0 && ev.trackIdx >= 0 && ev.trackIdx < static_cast<int>(synthParams_.size())) {
                const NativeSynthParams& P = synthParams_[static_cast<size_t>(ev.trackIdx)];
                double f2rel = std::pow(2.0, P.osc2PitchSemi / 12.0 + P.osc2DetuneCents / 1200.0);
                double cyc2 = static_cast<double>(age) * v.freq * f2rel / sampleRate;
                v.phase2 = cyc2 - std::floor(cyc2);
                v.freqCur = v.freq;
                double lfoCyc = static_cast<double>(age) * P.lfoRateHz / sampleRate;
                v.lfoPhase = lfoCyc - std::floor(lfoCyc);
                if (ev.nativeKind == NS_SAMPLER) {
                    auto wit = samplerWav_.find(ev.trackIdx);
                    if (wit != samplerWav_.end() && wit->second) {
                        double rootFreq = 440.0 * std::pow(2.0, (P.samplerRoot - 69.0) / 12.0);
                        v.samplePos = static_cast<double>(age) * (v.freq / std::max(1.0, rootFreq)) *
                                      (static_cast<double>(wit->second->sampleRate) / sampleRate);
                        if (P.samplerLoop > 0.5 && wit->second->frames() > 0)
                            v.samplePos = std::fmod(v.samplePos, static_cast<double>(wit->second->frames()));
                    }
                }
                v.rngState = 2463534242u ^ (static_cast<uint32_t>(ev.pitch + 1) * 2654435761u);
            }
            break;
        }
    }
    // Las notas ya iniciadas se consumen: nextEvent apunta a la primera futura.
    while (nextEvent < events.size() && events[nextEvent].startSample <= sampleAbs) ++nextEvent;

    // Plugins CLAP: apagar notas activas y rearmar índices al destino.
    for (auto& ps : pluginTracks) {
        if (ps.isVst3 && ps.vst3 && !ps.activePitches.empty()) {
            ps.vst3->allNotesOff(ps.activePitches);
            ps.activePitches.clear();
        } else if (ps.inst && !ps.activePitches.empty()) {
            std::vector<daw::plugins::PluginNoteEvent> offs;
            for (int pitch : ps.activePitches) {
                daw::plugins::PluginNoteEvent e;
                e.offset = 0; e.noteOn = false; e.pitch = pitch;
                offs.push_back(e);
            }
            ps.activePitches.clear();
            if (ps.scratch.size() < 128) ps.scratch.assign(128, 0.0f);
            std::string perr;
            ps.inst->processStereo(ps.scratch.data(), 64, offs, perr);
        }
        ps.pending.clear();
        ps.nextOn = 0;
        for (size_t i = 0; i < ps.events.size(); ++i) {
            const auto& ev = ps.events[i];
            ps.offSent[i] = (ev.endSample <= sampleAbs) ? 1 : 0;
            if (ev.startSample <= sampleAbs && ev.endSample > sampleAbs) {
                daw::plugins::PluginNoteEvent on;
                on.offset = 0; on.noteOn = true; on.pitch = ev.pitch; on.velocity = ev.velocity / 127.0;
                ps.pending.push_back(on);
                ps.activePitches.push_back(ev.pitch);
            }
            if (ev.startSample > sampleAbs) { ps.nextOn = i; break; }
            if (i + 1 == ps.events.size()) ps.nextOn = ps.events.size();
        }
    }
}

void BlockRenderer::resetMeters() {
    if (trackPeaks_) {
        for (size_t i = 0; i < trackPeakCount_; ++i) trackPeaks_[i].store(0.0f, std::memory_order_relaxed);
    }
    for (size_t i = 0; i < levelCount_; ++i) {
        if (levelPeakL_) levelPeakL_[i].store(0.0f, std::memory_order_relaxed);
        if (levelPeakR_) levelPeakR_[i].store(0.0f, std::memory_order_relaxed);
        if (levelRms_) levelRms_[i].store(0.0f, std::memory_order_relaxed);
        if (levelClipped_) levelClipped_[i].store(0u, std::memory_order_relaxed);
    }
}

std::string BlockRenderer::fxGridLevelsJson() const {
    using json::Value;
    Value j = Value::object();
    Value levels = Value::array();
    auto collect = [&](const EffectChain& chain, int64_t trackId, const std::string& scope) {
        for (const auto& entry : chain.entries()) {
            if (!entry.proc || entry.kind != "fxgrid") continue;
            entry.proc->appendFxGridLevels(levels, entry.id, trackId, scope);
        }
    };
    for (size_t ti = 0; ti < trackChains.size() && ti < project.tracks.size(); ++ti)
        collect(trackChains[ti], project.tracks[ti].id, "track");
    collect(masterChain_, 0, "master");
    bool anyFx = false;
    for (const auto& t : project.tracks)
        for (const auto& e : t.effects) if (e.kind == "fxgrid") anyFx = true;
    for (const auto& e : project.masterEffects) if (e.kind == "fxgrid") anyFx = true;
    j.set("available", Value::boolean(anyFx));
    if (!anyFx) j.set("reason", Value::str("no hay dispositivos FX Grid en el renderer activo"));
    j.set("levels", std::move(levels));
    return json::stringify(j);
}

std::string BlockRenderer::fxGridEngineJson() const {
    using json::Value;
    Value j = Value::object();
    size_t fxDevices = 0, fxNodes = 0;
    auto count = [&](const EffectChain& chain) {
        for (const auto& e : chain.entries()) {
            if (!e.proc || e.kind != "fxgrid") continue;
            ++fxDevices;
            if (const auto* plan = e.proc->fxGridPlan()) fxNodes += plan->nodes.size();
        }
    };
    for (const auto& c : trackChains) count(c);
    count(masterChain_);
    j.set("available", Value::boolean(fxDevices > 0));
    j.set("devices", Value::integer(static_cast<int64_t>(fxDevices)));
    j.set("nodes", Value::integer(static_cast<int64_t>(fxNodes)));
    j.set("latencySamples", Value::integer(outputLatencySamples_));
    return json::stringify(j);
}

std::vector<RoutingLevelSnapshot> BlockRenderer::routingLevels() const {
    std::vector<RoutingLevelSnapshot> out;
    out.reserve(levelCount_);
    for (size_t i = 0; i < levelCount_ && i < levelMeta_.size(); ++i) {
        RoutingLevelSnapshot s;
        s.nodeId = levelMeta_[i].nodeId;
        s.trackId = levelMeta_[i].trackId;
        s.isMaster = levelMeta_[i].isMaster;
        s.peakL = levelPeakL_ ? levelPeakL_[i].load(std::memory_order_relaxed) : 0.0f;
        s.peakR = levelPeakR_ ? levelPeakR_[i].load(std::memory_order_relaxed) : 0.0f;
        s.rms = levelRms_ ? levelRms_[i].load(std::memory_order_relaxed) : 0.0f;
        s.clipped = levelClipped_ ? levelClipped_[i].load(std::memory_order_relaxed) != 0 : false;
        out.push_back(std::move(s));
    }
    return out;
}

int BlockRenderer::findTrackIndexById(int64_t trackId) const {
    for (size_t i = 0; i < trackIds_.size(); ++i) if (trackIds_[i] == trackId) return static_cast<int>(i);
    return -1;
}

int BlockRenderer::findRoutingEdgeIndex(const std::string& edgeId) const {
    auto it = routingEdgeIndexById_.find(edgeId);
    return it == routingEdgeIndexById_.end() ? -1 : it->second;
}

bool BlockRenderer::enqueueLiveOpLockFree(const LiveParamOp& op) {
    if (!liveQueue_) return false;
    const uint32_t h = liveHead_.load(std::memory_order_relaxed);
    const uint32_t t = liveTail_.load(std::memory_order_acquire);
    if (h - t >= kLiveParamQueueCapacity) return false;
    liveQueue_[h & (kLiveParamQueueCapacity - 1)] = op;
    liveHead_.store(h + 1, std::memory_order_release);
    return true;
}

bool BlockRenderer::stageLiveOps(const std::vector<LiveParamOp>& ops) {
    if (!liveQueue_ || ops.size() > kLiveParamQueueCapacity) return false;
    const uint32_t h = liveHead_.load(std::memory_order_relaxed);
    const uint32_t t = liveTail_.load(std::memory_order_acquire);
    if (h - t + ops.size() > kLiveParamQueueCapacity) return false;
    uint32_t w = h;
    for (const auto& op : ops) liveQueue_[w++ & (kLiveParamQueueCapacity - 1)] = op;
    liveHead_.store(w, std::memory_order_release);
    liveOpsAccepted_.fetch_add(ops.size(), std::memory_order_relaxed);
    return true;
}

void BlockRenderer::drainLiveOps() {
    if (!liveQueue_) return;
    const uint32_t h = liveHead_.load(std::memory_order_acquire);
    uint32_t t = liveTail_.load(std::memory_order_relaxed);
    while (t != h) {
        const LiveParamOp op = liveQueue_[t & (kLiveParamQueueCapacity - 1)];
        ++t;
        auto setRamp = [&](Ramp& r, double target) {
            if (std::fabs(r.target - target) <= 1e-12 && r.remaining == 0) return;
            r.target = target;
            r.remaining = std::max(1, liveSmoothingSamples_);
            r.step = (r.target - r.current) / static_cast<double>(r.remaining);
        };
        switch (static_cast<LiveParamOp::Kind>(op.kind)) {
            case LiveParamOp::TrackGainDb:
                if (op.index >= 0 && op.index < static_cast<int>(project.tracks.size())) {
                    project.tracks[static_cast<size_t>(op.index)].gainDb = op.value;
                    setRamp(trackGainRamps_[static_cast<size_t>(op.index)], dbToGain(op.value));
                }
                break;
            case LiveParamOp::TrackPan:
                if (op.index >= 0 && op.index < static_cast<int>(project.tracks.size())) {
                    project.tracks[static_cast<size_t>(op.index)].pan = op.value;
                    setRamp(trackPanRamps_[static_cast<size_t>(op.index)], op.value);
                }
                break;
            case LiveParamOp::TrackMute:
                if (op.index >= 0 && op.index < static_cast<int>(project.tracks.size()))
                    project.tracks[static_cast<size_t>(op.index)].mute = op.value >= 0.5;
                break;
            case LiveParamOp::TrackSolo:
                if (op.index >= 0 && op.index < static_cast<int>(project.tracks.size()))
                    project.tracks[static_cast<size_t>(op.index)].solo = op.value >= 0.5;
                break;
            case LiveParamOp::MasterGainDb:
                project.masterGainDb = op.value;
                setRamp(masterGainRamp_, dbToGain(op.value));
                break;
            case LiveParamOp::EdgeGainDb:
                if (op.index >= 0 && op.index < static_cast<int>(routingEdges_.size())) {
                    RoutingEdgeState& e = routingEdges_[static_cast<size_t>(op.index)];
                    e.gainDb = op.value;
                    setRamp(e.gainRamp, dbToGain(op.value));
                }
                break;
            case LiveParamOp::EdgeEnabled:
                if (op.index >= 0 && op.index < static_cast<int>(routingEdges_.size()))
                    routingEdges_[static_cast<size_t>(op.index)].enabled = op.value >= 0.5;
                break;
            case LiveParamOp::EdgeSendMode:
                if (op.index >= 0 && op.index < static_cast<int>(routingEdges_.size()))
                    routingEdges_[static_cast<size_t>(op.index)].sendMode =
                        op.value >= 0.5 ? RoutingSendMode::PreFader : RoutingSendMode::PostFader;
                break;
            case LiveParamOp::FxGridParam:
                if (op.index >= 0 && op.index < static_cast<int>(fxGridHotBindings_.size())) {
                    const FxGridHotBinding& b = fxGridHotBindings_[static_cast<size_t>(op.index)];
                    EffectChain* chain = b.trackIdx >= 0 && b.trackIdx < static_cast<int>(trackChains.size())
                                             ? &trackChains[static_cast<size_t>(b.trackIdx)]
                                             : &masterChain_;
                    const auto& entries = chain->entries();
                    if (b.entryIdx >= 0 && b.entryIdx < static_cast<int>(entries.size()) &&
                        entries[static_cast<size_t>(b.entryIdx)].proc) {
                        entries[static_cast<size_t>(b.entryIdx)].proc->stageFxGridParameterByIndex(
                            b.nodeIndex, b.paramIndex, op.value);
                    }
                }
                break;
        }
        liveOpsApplied_.fetch_add(1, std::memory_order_relaxed);
    }
    liveTail_.store(t, std::memory_order_release);
}

void BlockRenderer::renderBlock(float* out, int frames, int64_t startSampleAbs) {
    if (frames <= 0) return;
    drainLiveOps();
    std::fill(out, out + static_cast<size_t>(frames) * static_cast<size_t>(channels), 0.0f);
    const int64_t blockEnd = startSampleAbs + frames;

    // Buffers internos por pista (estéreo), a cero para este bloque.
    const size_t trackNeed = static_cast<size_t>(frames) * 2;
    if (preFaderScratch_.size() != trackScratch.size()) preFaderScratch_.resize(trackScratch.size());
    for (size_t ti = 0; ti < trackScratch.size(); ++ti) {
        if (trackScratch[ti].size() < trackNeed) trackScratch[ti].assign(trackNeed, 0.0f);
        else std::fill(trackScratch[ti].begin(), trackScratch[ti].begin() + static_cast<long>(trackNeed), 0.0f);
        if (preFaderScratch_[ti].size() < trackNeed) preFaderScratch_[ti].assign(trackNeed, 0.0f);
    }
    if (masterMix_.size() < trackNeed) masterMix_.assign(trackNeed, 0.0f);
    else std::fill(masterMix_.begin(), masterMix_.begin() + static_cast<long>(trackNeed), 0.0f);
    if (edgeTmp_.size() < trackNeed) edgeTmp_.assign(trackNeed, 0.0f);

    // Fase 2: las contribuciones se acumulan en el buffer de su pista (sin
    // ganancia/pan todavía). Tras procesar la cadena de efectos de la pista
    // se aplican fader+pan+automatización y se reparte a salida y sends.
    auto addSample = [&](int trackIdx, int f, float l, float r) {
        if (trackIdx < 0 || trackIdx >= static_cast<int>(trackScratch.size())) return;
        float* dst = trackScratch[static_cast<size_t>(trackIdx)].data() + static_cast<size_t>(f) * 2;
        dst[0] += l;
        dst[1] += r;
    };

    // Parametros nativos del bloque: base + automatizacion fxParam del instrumento.
    blockSynth_ = synthParams_;
    {
        int64_t blkTickB = samplesToTicks(project, startSampleAbs, sampleRate);
        for (const auto& lane : project.automationLanes) {
            if (lane.target != "fxParam" || lane.effectId != 0) continue;
            int tiFound = -1;
            for (size_t ti2 = 0; ti2 < project.tracks.size(); ++ti2)
                if (project.tracks[ti2].id == lane.trackId) { tiFound = static_cast<int>(ti2); break; }
            if (tiFound < 0 || tiFound >= static_cast<int>(synthDefs_.size()) || !synthDefs_[static_cast<size_t>(tiFound)]) continue;
            const NativeInstrumentDef* def = synthDefs_[static_cast<size_t>(tiFound)];
            const NativeParamDef* pd = nullptr;
            for (const auto& cand : def->params)
                if (cand.id == lane.paramId) pd = &cand;
            if (!pd) continue;
            double nv = project.automationLaneValueAt(lane, blkTickB, 0.0);
            double real = pd->minV + nv * (pd->maxV - pd->minV);
            applyNativeParam(blockSynth_[static_cast<size_t>(tiFound)], lane.paramId, real);
        }
    }

    // Pistas con plugin CLAP: process() por bloque con eventos de nota.
    for (auto& ps : pluginTracks) {
        std::vector<daw::plugins::PluginNoteEvent> evts;
        evts.reserve(ps.pending.size() + 8);
        for (const auto& pe : ps.pending) evts.push_back(pe);
        ps.pending.clear();
        while (ps.nextOn < ps.events.size() && ps.events[ps.nextOn].startSample < blockEnd) {
            const auto& ev = ps.events[ps.nextOn++];
            if (ev.endSample <= startSampleAbs) continue;
            daw::plugins::PluginNoteEvent e;
            e.offset = static_cast<uint32_t>(std::max<int64_t>(0, ev.startSample - startSampleAbs));
            e.noteOn = true;
            e.pitch = ev.pitch;
            e.velocity = ev.velocity / 127.0;
            evts.push_back(e);
            ps.activePitches.push_back(ev.pitch);
        }
        for (size_t i = 0; i < ps.events.size(); ++i) {
            const auto& ev = ps.events[i];
            if (!ps.offSent[i] && ev.endSample >= startSampleAbs && ev.endSample < blockEnd) {
                daw::plugins::PluginNoteEvent e;
                e.offset = static_cast<uint32_t>(std::max<int64_t>(0, ev.endSample - startSampleAbs));
                if (e.offset >= static_cast<uint32_t>(frames)) e.offset = static_cast<uint32_t>(frames - 1);
                e.noteOn = false;
                e.pitch = ev.pitch;
                evts.push_back(e);
                ps.offSent[i] = 1;
                ps.activePitches.erase(std::remove(ps.activePitches.begin(), ps.activePitches.end(), ev.pitch),
                                       ps.activePitches.end());
            }
        }
        std::stable_sort(evts.begin(), evts.end(),
                         [](const daw::plugins::PluginNoteEvent& a, const daw::plugins::PluginNoteEvent& b) {
                             return a.offset < b.offset;
                         });
        const size_t need = static_cast<size_t>(frames) * 2;
        if (ps.scratch.size() < need) ps.scratch.assign(need, 0.0f);
        std::string perr;
        {
            const Track& pt = project.tracks[static_cast<size_t>(ps.trackIdx)];
            int64_t blkTickP = samplesToTicks(project, startSampleAbs, sampleRate);
            double ppqPos = static_cast<double>(blkTickP) / static_cast<double>(kPpq);
            // Automatización fxParam del instrumento (effectId=0).
            std::vector<std::pair<uint32_t, double>> fxParams;
            for (const auto& lane : project.automationLanes) {
                if (lane.target != "fxParam" || lane.trackId != pt.id || lane.effectId != 0) continue;
                double v = project.automationLaneValueAt(lane, blkTickP, 0.0);
                fxParams.push_back({lane.paramId, v});
            }
            if (ps.isVst3 && ps.vst3) {
                if (!ps.vst3->processStereo(ps.scratch.data(), frames, evts, fxParams, ppqPos, perr,
                                            project.tempoBpm, project.timeSigNumerator, project.timeSigDenominator))
                    ps.lastError = perr;
            } else if (ps.inst) {
                for (const auto& kv : fxParams) {
                    double real = kv.second;
                    for (const auto& pp : ps.inst->info().params)
                        if (pp.id == kv.first) real = pp.minValue + kv.second * (pp.maxValue - pp.minValue);
                    ps.inst->setParam(kv.first, real);
                }
                if (!ps.inst->processStereo(ps.scratch.data(), frames, evts, perr)) ps.lastError = perr;
            }
        }
        for (int f = 0; f < frames; ++f) {
            addSample(ps.trackIdx, f, ps.scratch[static_cast<size_t>(f) * 2],
                      ps.scratch[static_cast<size_t>(f) * 2 + 1]);
        }
    }

    // Lanzar eventos que empiezan dentro del bloque.
    while (nextEvent < events.size() && events[nextEvent].startSample < blockEnd) {
        const auto& ev = events[nextEvent++];
        if (ev.endSample <= startSampleAbs) continue;
        const Track& t = project.tracks[static_cast<size_t>(ev.trackIdx)];
        double gl = 1.0, gr = 1.0;
        (void)t; // ganancia/pan de pista se aplican tras la cadena (Fase 2)
        double gain = 1.0;
        int64_t delay = std::max<int64_t>(0, ev.startSample - startSampleAbs);
        bool spawned = false;
        if (ev.nativeKind == NS_MONO || ev.nativeKind == NS_SUB) {
            for (auto& v2 : voices) {
                if (!v2.active || v2.trackIdx != ev.trackIdx) continue;
                v2.freq = midiFreq(ev.pitch);
                v2.amp = 0.5 * (ev.velocity / 127.0) * gain;
                int64_t tot = std::max<int64_t>(1, ev.endSample - ev.startSample);
                v2.samplesLeft = std::max(v2.samplesLeft, tot);
                v2.totalSamples = std::max(v2.totalSamples, tot);
                v2.delaySamples = delay;
                if (ev.trackIdx >= 0 && ev.trackIdx < static_cast<int>(blockSynth_.size()) &&
                    blockSynth_[static_cast<size_t>(ev.trackIdx)].glideMs <= 0)
                    v2.ageSamples = 0;
                spawned = true;
                break;
            }
        }
        if (!spawned) {
            for (auto& v : voices) {
                if (v.active) continue;
                v.active = true;
                v.freq = midiFreq(ev.pitch);
                v.amp = 0.5 * (ev.velocity / 127.0) * gain;
                v.preset = ev.preset;
                v.trackIdx = ev.trackIdx;
                v.gainL = gl; v.gainR = gr;
                v.totalSamples = std::max<int64_t>(1, ev.endSample - ev.startSample);
                v.samplesLeft = v.totalSamples;
                v.delaySamples = delay;
                v.ageSamples = 0;
                v.phase = 0.0;
                v.nativeKind = ev.nativeKind;
                v.phase2 = 0.0;
                v.filtLo = 0.0;
                v.filtBand = 0.0;
                v.freqCur = v.freq;
                v.lfoPhase = 0.0;
                v.samplePos = 0.0;
                v.rngState = 2463534242u ^ (static_cast<uint32_t>(ev.pitch + 1) * 2654435761u);
                break;
            }
        }
    }

    // Voces activas (clasicas builtin o instrumentos nativos Fase 6).
    auto waveOf = [](double wave, double ph) {
        double frac = ph - std::floor(ph);
        int w = static_cast<int>(std::lround(wave));
        if (w == 0) return std::sin(2.0 * 3.14159265358979323846 * ph);
        if (w == 2) return frac < 0.5 ? 1.0 : -1.0;
        if (w == 3) return frac < 0.5 ? (4.0 * frac - 1.0) : (3.0 - 4.0 * frac);
        return 2.0 * frac - 1.0; // saw
    };
    for (auto& v : voices) {
        if (!v.active) continue;
        if (v.nativeKind == 0) {
            double phaseInc = v.freq / sampleRate;
            for (int f = 0; f < frames && v.samplesLeft > 0; ++f) {
                if (v.delaySamples > 0) { --v.delaySamples; continue; }
                double env = voiceEnv(v, v.ageSamples, sampleRate);
                // Release en los últimos 50 ms.
                double releaseSecs = 0.05 * sampleRate;
                if (v.samplesLeft < releaseSecs) env *= static_cast<double>(v.samplesLeft) / std::max(1.0, releaseSecs);
                double osc = 0.0;
                double frac = v.phase - std::floor(v.phase);
                if (v.preset == 0) osc = std::sin(2.0 * 3.14159265358979323846 * v.phase);
                else if (v.preset == 1) osc = 2.0 * frac - 1.0;
                else osc = frac < 0.5 ? 1.0 : -1.0;
                float s = static_cast<float>(osc * env * v.amp);
                addSample(v.trackIdx, f, s * static_cast<float>(v.gainL), s * static_cast<float>(v.gainR));
                v.phase += phaseInc;
                if (v.phase >= 1.0) v.phase -= std::floor(v.phase);
                ++v.ageSamples;
                --v.samplesLeft;
            }
            if (v.samplesLeft <= 0) v.active = false;
            continue;
        }
        // --- Instrumento nativo ---
        const NativeSynthParams& P = (v.trackIdx >= 0 && v.trackIdx < static_cast<int>(blockSynth_.size()))
                                         ? blockSynth_[static_cast<size_t>(v.trackIdx)]
                                         : synthParams_[0];
        const double gainLin = dbToGain(P.gainDb);
        const double srD = static_cast<double>(sampleRate);
        for (int f = 0; f < frames && v.samplesLeft > 0; ++f) {
            if (v.delaySamples > 0) { --v.delaySamples; continue; }
            double ageSec = static_cast<double>(v.ageSamples) / srD;
            double s = 0.0;
            if (v.nativeKind == NS_DRUMS) {
                double vel01 = std::min(1.0, v.amp * 2.0);
                s = drumSample(static_cast<int>(std::lround(69.0 + 12.0 * std::log2(std::max(1.0, v.freq) / 440.0))),
                               ageSec, vel01, P.drumDecay, P.drumTune, v.rngState);
                s *= gainLin;
            } else if (v.nativeKind == NS_SAMPLER) {
                auto wit = samplerWav_.find(v.trackIdx);
                if (wit != samplerWav_.end() && wit->second && wit->second->frames() > 0) {
                    const WavData& w = *wit->second;
                    double rootFreq = 440.0 * std::pow(2.0, (P.samplerRoot - 69.0) / 12.0);
                    double rate = (v.freq / std::max(1.0, rootFreq)) * (static_cast<double>(w.sampleRate) / srD);
                    int64_t idx = static_cast<int64_t>(std::floor(v.samplePos));
                    if (idx >= w.frames()) {
                        if (P.samplerLoop > 0.5 && w.frames() > 0) v.samplePos = std::fmod(v.samplePos, static_cast<double>(w.frames()));
                        idx = static_cast<int64_t>(std::floor(v.samplePos));
                    }
                    if (idx >= 0 && idx < w.frames()) {
                        double fr = v.samplePos - static_cast<double>(idx);
                        auto smp = [&](int64_t fr2) {
                            double acc = 0.0;
                            for (int cch = 0; cch < w.channels; ++cch)
                                acc += w.samples[static_cast<size_t>(fr2) * static_cast<size_t>(w.channels) + static_cast<size_t>(cch)];
                            return acc / std::max(1, w.channels);
                        };
                        int64_t idx2 = std::min<int64_t>(w.frames() - 1, idx + 1);
                        double raw = smp(idx) * (1.0 - fr) + smp(idx2) * fr;
                        double coeff = 1.0 - std::exp(-2.0 * 3.14159265358979323846 * P.cutoffHz / srD);
                        v.filtLo += coeff * (raw - v.filtLo);
                        double attS = P.attackMs / 1000.0 * srD, relS = P.releaseMs / 1000.0 * srD;
                        double env = 1.0;
                        if (attS > 0 && v.ageSamples < attS) env *= static_cast<double>(v.ageSamples) / attS;
                        if (relS > 0 && v.samplesLeft < relS) env *= static_cast<double>(v.samplesLeft) / relS;
                        s = v.filtLo * env * gainLin * (v.amp * 2.0);
                    }
                    v.samplePos += rate;
                }
            } else if (v.nativeKind == NS_PIANO) {
                double vel01 = std::min(1.0, v.amp * 2.0);
                double acc = 0.0;
                for (int k = 1; k <= 6; ++k) {
                    double ph = v.phase * static_cast<double>(k);
                    double ampK = std::pow(1.0 / static_cast<double>(k), 0.4 + 1.6 * (1.0 - P.pianoBright) * (1.2 - vel01 * 0.4));
                    acc += std::sin(2.0 * 3.14159265358979323846 * ph) * ampK *
                           std::exp(-ageSec * (0.45 + 0.35 * static_cast<double>(k)) / P.pianoDecay);
                }
                double coeff = 1.0 - std::exp(-2.0 * 3.14159265358979323846 * P.cutoffHz / srD);
                v.filtLo += coeff * (acc - v.filtLo);
                double relS = 0.08 * srD;
                double env = 1.0;
                if (v.samplesLeft < relS) env = static_cast<double>(v.samplesLeft) / std::max(1.0, relS);
                s = v.filtLo * 0.45 * env * vel01 * gainLin;
                v.phase += v.freq / srD;
                if (v.phase >= 1.0) v.phase -= std::floor(v.phase);
            } else {
                // Sintetizadores (poly/mono/bass/sub)
                if (P.glideMs > 0) {
                    double c = 1.0 - std::exp(-1.0 / std::max(1.0, (P.glideMs / 1000.0) * srD));
                    v.freqCur += (v.freq - v.freqCur) * c;
                } else v.freqCur = v.freq;
                double lfo = std::sin(2.0 * 3.14159265358979323846 * v.lfoPhase);
                v.lfoPhase += P.lfoRateHz / srD;
                if (v.lfoPhase >= 1.0) v.lfoPhase -= std::floor(v.lfoPhase);
                double pitchF = std::pow(2.0, lfo * P.lfoToPitch / 12.0);
                double attS = P.attackMs / 1000.0 * srD, decS = P.decayMs / 1000.0 * srD, relS = P.releaseMs / 1000.0 * srD;
                double env;
                if (v.ageSamples < attS) env = attS > 0 ? static_cast<double>(v.ageSamples) / attS : 1.0;
                else if (v.ageSamples < attS + decS) {
                    double tt = decS > 0 ? static_cast<double>(v.ageSamples - static_cast<int64_t>(attS)) / decS : 1.0;
                    env = 1.0 - (1.0 - P.sustain) * tt;
                } else env = P.sustain;
                if (relS > 0 && v.samplesLeft < relS) env *= static_cast<double>(v.samplesLeft) / relS;
                int uni = std::max(1, std::min(4, static_cast<int>(std::lround(P.unison))));
                double f2rel = std::pow(2.0, P.osc2PitchSemi / 12.0 + P.osc2DetuneCents / 1200.0);
                double acc = 0.0;
                for (int u = 0; u < uni; ++u) {
                    double detSemi = uni > 1 ? (static_cast<double>(u) - (uni - 1) / 2.0) * (P.detuneCents / 100.0) : 0.0;
                    double ratio1 = std::pow(2.0, detSemi / 12.0) * pitchF;
                    double o1 = waveOf(P.osc1Wave, v.phase * ratio1 + static_cast<double>(u) * 0.137);
                    double o2 = waveOf(P.osc2Wave, v.phase2 * ratio1 * f2rel + static_cast<double>(u) * 0.211);
                    acc += o1 * (1.0 - P.osc2Mix) + o2 * P.osc2Mix;
                }
                acc /= static_cast<double>(uni);
                double fc = std::max(20.0, std::min(srD * 0.45, P.cutoffHz * std::pow(2.0, lfo * P.lfoToCutoff * 2.0)));
                double F = std::min(1.8, 2.0 * std::sin(3.14159265358979323846 * fc / srD));
                double damp = 2.0 - 1.9 * std::max(0.0, std::min(1.0, P.resonance));
                // SVF Chamberlin: low se alimenta del bandpass (no del high).
                double high = acc - v.filtLo - damp * v.filtBand;
                v.filtLo += F * v.filtBand;
                v.filtBand += F * high;
                s = v.filtLo * env * v.amp * gainLin;
                v.phase += v.freqCur / srD;
                if (v.phase >= 1.0) v.phase -= std::floor(v.phase);
                v.phase2 += v.freqCur * f2rel / srD;
                if (v.phase2 >= 1.0) v.phase2 -= std::floor(v.phase2);
            }
            addSample(v.trackIdx, f, static_cast<float>(s * v.gainL), static_cast<float>(s * v.gainR));
            ++v.ageSamples;
            --v.samplesLeft;
        }
        if (v.samplesLeft <= 0) v.active = false;
    }

    // Clips de audio que solapan el bloque (con remuestreo lineal si hace falta).
    for (const auto& seg : audioSegs) {
        const int64_t segEnd = seg.startSample + seg.lengthSamples;
        if (segEnd <= startSampleAbs || seg.startSample >= blockEnd) continue;
        const Track& t = project.tracks[static_cast<size_t>(seg.trackIdx)];
        const WavData& w = *seg.wav;
        const double ratio = static_cast<double>(w.sampleRate) / std::max(1, sampleRate);
        const int64_t from = std::max<int64_t>(startSampleAbs, seg.startSample);
        const int64_t to = std::min<int64_t>(blockEnd, segEnd);
        (void)t; // ganancia/pan tras la cadena de efectos
        for (int64_t sAbs = from; sAbs < to; ++sAbs) {
            int64_t rel = sAbs - seg.startSample;
            double srcPos = static_cast<double>(seg.offsetSample) * ratio + static_cast<double>(rel) * ratio;
            int64_t srcFrame = static_cast<int64_t>(std::floor(srcPos));
            if (srcFrame < 0 || srcFrame + 1 >= w.frames()) {
                if (srcFrame < 0 || srcFrame >= w.frames()) continue;
            }
            double frac = srcPos - static_cast<double>(srcFrame);
            auto sampleAt = [&](int64_t fr, int chIdx) -> float {
                if (fr < 0) fr = 0;
                if (fr >= w.frames()) fr = w.frames() - 1;
                int c = w.channels == 1 ? 0 : std::min(chIdx, w.channels - 1);
                return w.samples[static_cast<size_t>(fr) * static_cast<size_t>(w.channels) + static_cast<size_t>(c)];
            };
            float lIn = static_cast<float>(sampleAt(srcFrame, 0) * (1.0 - frac) + sampleAt(srcFrame + 1, 0) * frac);
            float rIn = static_cast<float>(sampleAt(srcFrame, 1) * (1.0 - frac) + sampleAt(srcFrame + 1, 1) * frac);
            if (w.channels == 1) rIn = lIn;
            if (seg.fadeInSamples > 0 || seg.fadeOutSamples > 0) {
                double fg = 1.0;
                if (seg.fadeInSamples > 0 && rel < seg.fadeInSamples)
                    fg *= static_cast<double>(rel) / static_cast<double>(seg.fadeInSamples);
                if (seg.fadeOutSamples > 0 && rel > seg.lengthSamples - seg.fadeOutSamples)
                    fg *= static_cast<double>(seg.lengthSamples - rel) / static_cast<double>(seg.fadeOutSamples);
                lIn = static_cast<float>(lIn * fg);
                rIn = static_cast<float>(rIn * fg);
            }
            addSample(seg.trackIdx, static_cast<int>(sAbs - startSampleAbs), lIn, rIn);
        }
    }

    // Monitorización: la primera pista audible con monitor tira del anillo.
    if (monitorRing_) {
        for (size_t ti = 0; ti < project.tracks.size(); ++ti) {
            if (busOrdinalByTrack[ti] >= 0 || !trackAudible[ti] || !project.tracks[ti].monitor) continue;
            auto& buf = trackScratch[ti];
            if (buf.size() >= trackNeed) monitorRing_->read(buf.data(), frames, 2);
            break;
        }
    }

    // ---- Fase 2B.5: mezcla segun plan de RoutingGraph compilado por dawgraph ----
    const int64_t blkTick = samplesToTicks(project, startSampleAbs, sampleRate);
    bool anySourceSolo = false, anyBusSolo = false;
    for (size_t ti = 0; ti < project.tracks.size(); ++ti) {
        const Track& t = project.tracks[ti];
        if (t.mute) continue;
        if (t.kind == TrackKind::Bus) { if (t.solo) anyBusSolo = true; }
        else if (t.solo) anySourceSolo = true;
    }
    auto audibleAt = [&](int ti) -> bool {
        if (ti < 0 || ti >= static_cast<int>(project.tracks.size())) return false;
        const Track& t = project.tracks[static_cast<size_t>(ti)];
        if (onlyTrackId_ >= 0 && t.id != onlyTrackId_) return false;
        if (t.mute) return false;
        if (t.kind == TrackKind::Bus) return anyBusSolo ? t.solo : true;
        return anySourceSolo ? t.solo : true;
    };
    auto findTrackLane = [&](Id tid, const char* target) -> const AutomationLane* {
        for (const auto& l : project.automationLanes)
            if (l.trackId == tid && l.target == target) return &l;
        return nullptr;
    };
    auto findMasterLane = [&]() -> const AutomationLane* {
        for (const auto& l : project.automationLanes)
            if (l.target == "masterGainDb" && l.trackId == kInvalidId) return &l;
        return nullptr;
    };
    auto findSendLane = [&](Id srcTid, Id dstTid) -> const AutomationLane* {
        for (const auto& l : project.automationLanes)
            if (l.target == "sendDb" && l.trackId == srcTid && l.effectId == dstTid) return &l;
        return nullptr;
    };
    auto stepRamp = [](Ramp& r) -> double {
        if (r.remaining > 0) {
            r.current += r.step;
            --r.remaining;
            if (r.remaining == 0) r.current = r.target;
        }
        return r.current;
    };
    auto updateLevels = [&](int levelIdx, const float* stereo, int n) {
        if (levelIdx < 0 || static_cast<size_t>(levelIdx) >= levelCount_) return;
        double sumSq = 0.0, pkL = 0.0, pkR = 0.0;
        bool clip = false;
        for (int f = 0; f < n; ++f) {
            const double l = stereo[static_cast<size_t>(f) * 2u];
            const double r = stereo[static_cast<size_t>(f) * 2u + 1u];
            pkL = std::max(pkL, std::fabs(l));
            pkR = std::max(pkR, std::fabs(r));
            if (std::fabs(l) > 1.0 || std::fabs(r) > 1.0) clip = true;
            sumSq += l * l + r * r;
        }
        const float rms = static_cast<float>(std::sqrt(sumSq / std::max(1.0, static_cast<double>(n) * 2.0)));
        levelPeakL_[static_cast<size_t>(levelIdx)].store(static_cast<float>(pkL), std::memory_order_relaxed);
        levelPeakR_[static_cast<size_t>(levelIdx)].store(static_cast<float>(pkR), std::memory_order_relaxed);
        levelRms_[static_cast<size_t>(levelIdx)].store(rms, std::memory_order_relaxed);
        if (clip) levelClipped_[static_cast<size_t>(levelIdx)].store(1u, std::memory_order_relaxed);
    };

    for (size_t oi = 0; oi < routingNodes_.size(); ++oi) {
        RoutingNodeRuntime& node = routingNodes_[oi];
        if (node.kind == RoutingNodeKind::Master) continue;
        const int ti = node.trackIdx;
        if (ti < 0 || ti >= static_cast<int>(project.tracks.size())) continue;
        if (ti >= static_cast<int>(trackScratch.size())) continue;
        float* work = trackScratch[static_cast<size_t>(ti)].data();
        float* pre = preFaderScratch_[static_cast<size_t>(ti)].data();

        // PDC de sidechain: la fuente de una pista se alinea con la llegada
        // maxima calculada por GraphCompiler antes de su cadena de efectos.
        if (node.kind == RoutingNodeKind::Track && routingPdcEnabled_ && node.inputDelaySamples > 0) {
            std::copy(work, work + trackNeed, edgeTmp_.begin());
            node.inputDelay.process(edgeTmp_.data(), frames);
            std::copy(edgeTmp_.begin(), edgeTmp_.begin() + static_cast<long>(trackNeed), work);
        }

        const Track& tt = project.tracks[static_cast<size_t>(ti)];
        if (ti < static_cast<int>(trackChains.size())) {
            auto& entries = trackChains[static_cast<size_t>(ti)].entries();
            const double ppqPos = static_cast<double>(blkTick) / static_cast<double>(kPpq);
            for (const auto& entry : entries) {
                if (!entry.proc) continue;
                entry.proc->setContext(ppqPos, project.tempoBpm, project.timeSigNumerator, project.timeSigDenominator);
                entry.proc->setBlockTiming(startSampleAbs);
                for (const auto& lane : project.automationLanes) {
                    if (lane.trackId != tt.id || lane.effectId != entry.id) continue;
                    if (lane.target == "fxgridMacro" || lane.target == "fxgridParam") {
                        const double v = project.automationLaneValueAt(lane, blkTick, 0.0);
                        entry.proc->setFxGridAutomation(lane.target, lane.key, v);
                    } else if (lane.target == "fxParam") {
                        const double v = project.automationLaneValueAt(lane, blkTick, 0.0);
                        entry.proc->setParamNormalized(lane.paramId, v);
                    }
                }
            }
            for (size_t ei = 0; ei < entries.size(); ++ei) {
                if (!entries[ei].proc) continue;
                const int edgeIdx = ei < node.chainSidechainEdge.size() ? node.chainSidechainEdge[ei] : -1;
                if (edgeIdx >= 0 && edgeIdx < static_cast<int>(routingEdges_.size())) {
                    const RoutingEdgeState& se = routingEdges_[static_cast<size_t>(edgeIdx)];
                    if (se.sidechainBuffer.size() >= trackNeed)
                        entries[ei].proc->setSidechainBuffer(se.sidechainBuffer.data(), frames);
                }
            }
            trackChains[static_cast<size_t>(ti)].process(work, frames, 2);
        }
        std::copy(work, work + trackNeed, pre);

        const bool audible = audibleAt(ti);
        const AutomationLane* gainLane = findTrackLane(tt.id, "gainDb");
        const AutomationLane* panLane = findTrackLane(tt.id, "pan");
        Ramp& gainRamp = trackGainRamps_[static_cast<size_t>(ti)];
        Ramp& panRamp = trackPanRamps_[static_cast<size_t>(ti)];
        const bool gainRampActive = audible && !gainLane && gainRamp.remaining > 0;
        const bool panRampActive = audible && !panLane && panRamp.remaining > 0;
        double gainConst = gainLane ? dbToGain(project.automationLaneValueAt(*gainLane, blkTick, tt.gainDb))
                                    : (gainRamp.remaining > 0 ? gainRamp.current : gainRamp.target);
        double panConst = panLane ? project.automationLaneValueAt(*panLane, blkTick, tt.pan)
                                  : (panRamp.remaining > 0 ? panRamp.current : panRamp.target);
        float legacyPeak = 0.0f;
        if (!audible) {
            std::fill(pre, pre + trackNeed, 0.0f);
            std::fill(work, work + trackNeed, 0.0f);
        } else if (!gainRampActive && !panRampActive) {
            double gl = 1.0, gr = 1.0;
            panGains(panConst, gl, gr);
            for (int f = 0; f < frames; ++f) {
                const size_t bi = static_cast<size_t>(f) * 2u;
                const float l = static_cast<float>(pre[bi] * gainConst * gl);
                const float r = static_cast<float>(pre[bi + 1u] * gainConst * gr);
                work[bi] = l;
                work[bi + 1u] = r;
                legacyPeak = std::max(legacyPeak, std::max(std::fabs(l), std::fabs(r)));
            }
        } else {
            for (int f = 0; f < frames; ++f) {
                const double g = gainLane ? gainConst : stepRamp(gainRamp);
                const double pan = panLane ? panConst : stepRamp(panRamp);
                double gl = 1.0, gr = 1.0;
                panGains(pan, gl, gr);
                const size_t bi = static_cast<size_t>(f) * 2u;
                const float l = static_cast<float>(pre[bi] * g * gl);
                const float r = static_cast<float>(pre[bi + 1u] * g * gr);
                work[bi] = l;
                work[bi + 1u] = r;
                legacyPeak = std::max(legacyPeak, std::max(std::fabs(l), std::fabs(r)));
            }
        }
        if (trackPeaks_ && static_cast<size_t>(ti) < trackPeakCount_)
            trackPeaks_[static_cast<size_t>(ti)].store(audible ? legacyPeak : 0.0f, std::memory_order_relaxed);
        if (audible) updateLevels(node.levelIndex, work, frames);
        else {
            if (node.levelIndex >= 0 && static_cast<size_t>(node.levelIndex) < levelCount_) {
                levelPeakL_[static_cast<size_t>(node.levelIndex)].store(0.0f, std::memory_order_relaxed);
                levelPeakR_[static_cast<size_t>(node.levelIndex)].store(0.0f, std::memory_order_relaxed);
                levelRms_[static_cast<size_t>(node.levelIndex)].store(0.0f, std::memory_order_relaxed);
            }
        }

        // Distribucion por aristas salientes (direct/send/sidechain).
        for (int edgeIdx : node.outgoingEdges) {
            if (edgeIdx < 0 || edgeIdx >= static_cast<int>(routingEdges_.size())) continue;
            RoutingEdgeState& e = routingEdges_[static_cast<size_t>(edgeIdx)];
            const bool usePreFader = (e.kind == RoutingConnectionKind::Send && e.sendMode == RoutingSendMode::PreFader) ||
                                     e.kind == RoutingConnectionKind::Sidechain; // sidechain: post-FX/pre-fader
            const float* src = usePreFader ? pre : work;
            const AutomationLane* sendLane = nullptr;
            if (e.kind == RoutingConnectionKind::Send && e.targetTrack >= 0 &&
                e.targetTrack < static_cast<int>(project.tracks.size())) {
                sendLane = findSendLane(tt.id, project.tracks[static_cast<size_t>(e.targetTrack)].id);
            }
            const bool edgeRampActive = !sendLane && e.gainRamp.remaining > 0;
            if (!edgeRampActive) {
                const double g = sendLane ? dbToGain(project.automationLaneValueAt(*sendLane, blkTick, e.gainDb))
                                          : (e.gainRamp.remaining > 0 ? e.gainRamp.current : e.gainRamp.target);
                const float gf = static_cast<float>(g);
                for (int f = 0; f < frames; ++f) {
                    const size_t bi = static_cast<size_t>(f) * 2u;
                    edgeTmp_[bi] = src[bi] * gf;
                    edgeTmp_[bi + 1u] = src[bi + 1u] * gf;
                }
            } else {
                for (int f = 0; f < frames; ++f) {
                    const double g = stepRamp(e.gainRamp);
                    const size_t bi = static_cast<size_t>(f) * 2u;
                    edgeTmp_[bi] = static_cast<float>(src[bi] * g);
                    edgeTmp_[bi + 1u] = static_cast<float>(src[bi + 1u] * g);
                }
            }
            if (e.compDelaySamples > 0) e.compDelay.process(edgeTmp_.data(), frames);
            if (e.kind == RoutingConnectionKind::Sidechain) {
                if (e.sidechainBuffer.size() < trackNeed) e.sidechainBuffer.assign(trackNeed, 0.0f);
                std::copy(edgeTmp_.begin(), edgeTmp_.begin() + static_cast<long>(trackNeed), e.sidechainBuffer.begin());
                continue;
            }
            if (e.targetNode >= 0 && e.targetNode < static_cast<int>(routingNodes_.size()) &&
                routingNodes_[static_cast<size_t>(e.targetNode)].kind == RoutingNodeKind::Master) {
                for (size_t i2 = 0; i2 < trackNeed; ++i2) masterMix_[i2] += edgeTmp_[i2];
            } else if (e.targetTrack >= 0 && e.targetTrack < static_cast<int>(trackScratch.size())) {
                float* dst = trackScratch[static_cast<size_t>(e.targetTrack)].data();
                for (size_t i2 = 0; i2 < trackNeed; ++i2) dst[i2] += edgeTmp_[i2];
            }
        }
    }

    // Master: suma ya alineada por PDC + cadena de efectos master + automatizacion/rampa de masterGainDb.
    float* master = masterMix_.data();
    if (!masterChain_.entries().empty()) {
        const double ppqMaster = static_cast<double>(blkTick) / static_cast<double>(kPpq);
        for (const auto& entry : masterChain_.entries()) {
            if (!entry.proc) continue;
            entry.proc->setContext(ppqMaster, project.tempoBpm, project.timeSigNumerator, project.timeSigDenominator);
            entry.proc->setBlockTiming(startSampleAbs);
            for (const auto& lane : project.automationLanes) {
                if (lane.trackId != kInvalidId || lane.effectId != entry.id) continue;
                if (lane.target == "fxgridMacro" || lane.target == "fxgridParam") {
                    entry.proc->setFxGridAutomation(lane.target, lane.key,
                                                   project.automationLaneValueAt(lane, blkTick, 0.0));
                } else if (lane.target == "fxParam") {
                    entry.proc->setParamNormalized(lane.paramId, project.automationLaneValueAt(lane, blkTick, 0.0));
                }
            }
        }
        masterChain_.process(master, frames, 2);
    }
    const AutomationLane* masterLane = findMasterLane();
    const bool masterRampActive = !masterLane && masterGainRamp_.remaining > 0;
    double masterGainConst = masterLane ? dbToGain(project.automationLaneValueAt(*masterLane, blkTick, project.masterGainDb))
                                        : (masterGainRamp_.remaining > 0 ? masterGainRamp_.current : masterGainRamp_.target);
    if (!masterRampActive) {
        const float mg = static_cast<float>(masterGainConst);
        for (size_t i2 = 0; i2 < trackNeed; ++i2) master[i2] *= mg;
    } else {
        for (int f = 0; f < frames; ++f) {
            const double mg = stepRamp(masterGainRamp_);
            const size_t bi = static_cast<size_t>(f) * 2u;
            master[bi] = static_cast<float>(master[bi] * mg);
            master[bi + 1u] = static_cast<float>(master[bi + 1u] * mg);
        }
    }
    if (masterNodeOrder_ >= 0) updateLevels(routingNodes_[static_cast<size_t>(masterNodeOrder_)].levelIndex, master, frames);
    for (int f = 0; f < frames; ++f) {
        const size_t bi = static_cast<size_t>(f) * 2u;
        const size_t di = static_cast<size_t>(f) * static_cast<size_t>(channels);
        if (channels >= 2) {
            out[di] = master[bi];
            out[di + 1u] = master[bi + 1u];
        } else {
            out[di] = 0.5f * (master[bi] + master[bi + 1u]);
        }
    }
}

RenderResult renderProject(const Project& project, const RenderOptions& opt, const std::string& baseDir) {
    RenderResult res;
    if (opt.sampleRate <= 0 || opt.channels <= 0) { res.error = "sampleRate/canales inválidos"; return res; }
    BlockRenderer renderer;
    std::string err;
    if (!renderer.init(project, opt.sampleRate, opt.channels, baseDir, err, opt.onlyTrackId)) { res.error = err; return res; }
    const int64_t startSample = ticksToSamples(project, opt.startTick, opt.sampleRate);
    int64_t endSample = opt.endTick >= 0 ? ticksToSamples(project, opt.endTick, opt.sampleRate) : renderer.endSampleAbs;
    if (endSample < startSample) endSample = startSample;
    const int64_t frames = endSample - startSample;
    res.samples.assign(static_cast<size_t>(frames) * static_cast<size_t>(opt.channels), 0.0f);
    const int chunk = 4096;
    renderer.seekSample(startSample);
    for (int64_t done = 0; done < frames;) {
        if (opt.cancelRequested && opt.cancelRequested->load(std::memory_order_relaxed)) {
            res.cancelled = true;
            res.error = "cancelled";
            return res;
        }
        int n = static_cast<int>(std::min<int64_t>(chunk, frames - done));
        renderer.renderBlock(res.samples.data() + static_cast<size_t>(done) * static_cast<size_t>(opt.channels),
                             n, startSample + done);
        done += n;
        if (opt.progress) opt.progress(frames > 0 ? static_cast<double>(done) / static_cast<double>(frames) : 1.0);
    }
    RenderStats st;
    st.frames = frames;
    st.sampleRate = opt.sampleRate;
    st.channels = opt.channels;
    st.durationSeconds = opt.sampleRate > 0 ? static_cast<double>(frames) / opt.sampleRate : 0.0;
    double sumSq = 0.0;
    for (float s : res.samples) {
        double a = std::fabs(static_cast<double>(s));
        if (a > st.peak) st.peak = a;
        sumSq += static_cast<double>(s) * static_cast<double>(s);
    }
    st.rms = res.samples.empty() ? 0.0 : std::sqrt(sumSq / static_cast<double>(res.samples.size()));
    st.silent = st.peak == 0.0;
    if (opt.normalize && st.peak > 0.0) {
        float scale = static_cast<float>(0.999 / st.peak);
        for (float& s : res.samples) s *= scale;
        st.peak = 0.999;
        st.rms *= scale;
    }
    res.stats = st;
    res.ok = true;
    return res;
}

} // namespace daw::audio
