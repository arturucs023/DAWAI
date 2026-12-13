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
    sampleRate = sr;
    channels = std::max(1, ch);
    // Audibilidad: si hay algún solo, solo suenan los solos no muteados.
    bool anySolo = false;
    for (const auto& t : proj.tracks) if (t.solo) anySolo = true;
    trackAudible.assign(proj.tracks.size(), 0);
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
        if (!trackChains[i].init(proj.tracks[i].effects, sr, ch, eerr)) {
            error = "cadena de efectos inválida (" + proj.tracks[i].name + "): " + eerr;
            return false;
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
    // PDC: calcular retardos por ruta y crear las líneas de retardo.
    pdc_ = computePdc(proj, sr, onlyTrackId);
    directDelays_.assign(proj.tracks.size(), DelayLine{});
    for (size_t i = 0; i < proj.tracks.size() && i < pdc_.tracks.size(); ++i)
        directDelays_[i].init(pdc_.tracks[i].directDelaySamples);
    sendDelays_.assign(proj.tracks.size(), {});
    for (size_t i = 0; i < proj.tracks.size(); ++i) {
        sendDelays_[i].assign(busTrackIdxs.size(), DelayLine{});
        if (i < pdc_.sendDelays.size()) {
            for (size_t o = 0; o < busTrackIdxs.size() && o < pdc_.sendDelays[i].size(); ++o) {
                int64_t d = pdc_.sendDelays[i][o];
                if (d > 0) sendDelays_[i][o].init(d);
            }
        }
    }
    busDelays_.assign(busTrackIdxs.size(), DelayLine{});
    for (const auto& b : pdc_.buses)
        if (b.outputDelaySamples > 0) busDelays_[static_cast<size_t>(b.busOrdinal)].init(b.outputDelaySamples);

    std::map<Id, std::shared_ptr<const WavData>> wavCache;
    for (size_t ti = 0; ti < proj.tracks.size(); ++ti) {
        if (!trackAudible[ti]) continue;
        const auto& t = proj.tracks[ti];
        int preset = 0;
        if (t.instrument) preset = presetIndex(t.instrument->preset);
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
    endSampleAbs = ticksToSamples(proj, proj.projectEndTick(), sr);
    for (auto& v : voices) v = Voice{};
    seekSample(0);
    return true;
}

void BlockRenderer::seekSample(int64_t sampleAbs) {
    for (auto& v : voices) v = Voice{};
    for (auto& c : trackChains) c.reset();
    for (auto& d : directDelays_) d.reset();
    for (auto& row : sendDelays_) for (auto& d : row) d.reset();
    for (auto& d : busDelays_) d.reset();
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

void BlockRenderer::renderBlock(float* out, int frames, int64_t startSampleAbs) {
    if (frames <= 0) return;
    std::fill(out, out + static_cast<size_t>(frames) * static_cast<size_t>(channels), 0.0f);
    const int64_t blockEnd = startSampleAbs + frames;
    const size_t busCount = busTrackIdxs.size();
    const size_t busNeed = busCount * static_cast<size_t>(frames) * 2;
    if (busScratch.size() < busNeed) busScratch.assign(busNeed, 0.0f);
    if (busNeed > 0) std::fill(busScratch.begin(), busScratch.begin() + static_cast<long>(busNeed), 0.0f);

    // Buffers internos por pista (estéreo), a cero para este bloque.
    const size_t trackNeed = static_cast<size_t>(frames) * 2;
    for (size_t ti = 0; ti < trackScratch.size(); ++ti) {
        if (trackScratch[ti].size() < trackNeed) trackScratch[ti].assign(trackNeed, 0.0f);
        else std::fill(trackScratch[ti].begin(), trackScratch[ti].begin() + static_cast<long>(trackNeed), 0.0f);
    }

    // Fase 2: las contribuciones se acumulan en el buffer de su pista (sin
    // ganancia/pan todavía). Tras procesar la cadena de efectos de la pista
    // se aplican fader+pan+automatización y se reparte a salida y sends.
    auto addSample = [&](int trackIdx, int f, float l, float r) {
        if (trackIdx < 0 || trackIdx >= static_cast<int>(trackScratch.size())) return;
        float* dst = trackScratch[static_cast<size_t>(trackIdx)].data() + static_cast<size_t>(f) * 2;
        dst[0] += l;
        dst[1] += r;
    };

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
            break;
        }
    }

    // Voces activas.
    for (auto& v : voices) {
        if (!v.active) continue;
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

    // Pistas: cadena de efectos -> fader/pan/automatización -> salida + sends.
    {
        int64_t blkTick0 = samplesToTicks(project, startSampleAbs, sampleRate);
        for (size_t ti = 0; ti < project.tracks.size(); ++ti) {
            if (busOrdinalByTrack[ti] >= 0) continue; // los buses se mezclan abajo
            if (!trackAudible[ti]) continue;
            float* buf = trackScratch[ti].data();
            if (buf == nullptr || trackScratch[ti].size() < trackNeed) continue;
            if (ti < trackChains.size()) {
                const Track& tt = project.tracks[ti];
                double ppqPos = static_cast<double>(blkTick0) / static_cast<double>(kPpq);
                for (const auto& entry : trackChains[ti].entries()) {
                    if (!entry.proc) continue;
                    entry.proc->setContext(ppqPos, project.tempoBpm, project.timeSigNumerator, project.timeSigDenominator);
                    for (const auto& lane : project.automationLanes) {
                        if (lane.target != "fxParam" || lane.trackId != tt.id || lane.effectId != entry.id) continue;
                        double v = project.automationLaneValueAt(lane, blkTick0, 0.0);
                        entry.proc->setParamNormalized(lane.paramId, v);
                    }
                }
                trackChains[ti].process(buf, frames, 2);
                float pk = 0.0f;
                for (size_t s = 0; s < trackNeed; ++s) pk = std::max(pk, std::fabs(buf[s]));
                if (trackPeaks_ && ti < trackPeakCount_) trackPeaks_[ti].store(pk, std::memory_order_relaxed);
            }
            const Track& t = project.tracks[ti];
            double gl = 1.0, gr = 1.0;
            panGains(project.automationValueAt(t.id, "pan", blkTick0, t.pan), gl, gr);
            double gain = dbToGain(project.automationValueAt(t.id, "gainDb", blkTick0, t.gainDb));
            // Ganancias efectivas de sends en este bloque (automatizacion sendDb si existe).
            float effSendGain[16];
            int effSendCount = 0;
            for (const auto& snd0 : sendsByTrack[ti]) {
                float eff = snd0.second;
                if (static_cast<size_t>(snd0.first) < busTrackIdxs.size()) {
                    const Track& busT = project.tracks[static_cast<size_t>(busTrackIdxs[static_cast<size_t>(snd0.first)])];
                    double baseDb = 0.0;
                    for (const auto& sr2 : t.sends)
                        if (sr2.busTrackId == busT.id) baseDb = sr2.gainDb;
                    for (const auto& lane : project.automationLanes) {
                        if (lane.target == "sendDb" && lane.trackId == t.id && lane.effectId == busT.id) {
                            eff = static_cast<float>(dbToGain(project.automationLaneValueAt(lane, blkTick0, baseDb)));
                            break;
                        }
                    }
                }
                if (effSendCount < 16) effSendGain[effSendCount++] = eff;
            }
            auto sendGainAt = [&](size_t k, float fallback) {
                return k < static_cast<size_t>(effSendCount) ? effSendGain[k] : fallback;
            };
            int64_t directDelay = (ti < directDelays_.size()) ? directDelays_[ti].delay : 0;
            bool anySendDelay = false;
            for (const auto& snd : sendsByTrack[ti])
                if (ti < sendDelays_.size() && static_cast<size_t>(snd.first) < sendDelays_[ti].size() &&
                    sendDelays_[ti][static_cast<size_t>(snd.first)].delay > 0)
                    anySendDelay = true;
            if (directDelay > 0 || anySendDelay) {
                // Ruta con retardo PDC: materializar la señal post-fader.
                if (pdcTmp_.size() < trackNeed) pdcTmp_.assign(trackNeed, 0.0f);
                for (int f = 0; f < frames; ++f) {
                    pdcTmp_[static_cast<size_t>(f) * 2] = buf[static_cast<size_t>(f) * 2] * static_cast<float>(gain * gl);
                    pdcTmp_[static_cast<size_t>(f) * 2 + 1] = buf[static_cast<size_t>(f) * 2 + 1] * static_cast<float>(gain * gr);
                }
                for (size_t sk = 0; sk < sendsByTrack[ti].size(); ++sk) {
                    const auto& snd = sendsByTrack[ti][sk];
                    if (sendTmp_.size() < trackNeed) sendTmp_.assign(trackNeed, 0.0f);
                    std::copy(pdcTmp_.begin(), pdcTmp_.begin() + static_cast<long>(trackNeed), sendTmp_.begin());
                    if (ti < sendDelays_.size() && static_cast<size_t>(snd.first) < sendDelays_[ti].size())
                        sendDelays_[ti][static_cast<size_t>(snd.first)].process(sendTmp_.data(), frames);
                    for (int f = 0; f < frames; ++f) {
                        float* b = busScratch.data() + (static_cast<size_t>(snd.first) * static_cast<size_t>(frames) + static_cast<size_t>(f)) * 2;
                        float sg = sendGainAt(sk, snd.second);
                        b[0] += sendTmp_[static_cast<size_t>(f) * 2] * sg;
                        b[1] += sendTmp_[static_cast<size_t>(f) * 2 + 1] * sg;
                    }
                }
                if (ti < directDelays_.size()) directDelays_[ti].process(pdcTmp_.data(), frames);
                for (int f = 0; f < frames; ++f) {
                    float* dst = out + static_cast<size_t>(f) * static_cast<size_t>(channels);
                    float l = pdcTmp_[static_cast<size_t>(f) * 2];
                    float r = pdcTmp_[static_cast<size_t>(f) * 2 + 1];
                    if (channels >= 2) { dst[0] += l; dst[1] += r; }
                    else dst[0] += (l + r) * 0.5f;
                }
                continue;
            }
            for (int f = 0; f < frames; ++f) {
                float l = buf[static_cast<size_t>(f) * 2] * static_cast<float>(gain * gl);
                float r = buf[static_cast<size_t>(f) * 2 + 1] * static_cast<float>(gain * gr);
                float* dst = out + static_cast<size_t>(f) * static_cast<size_t>(channels);
                if (channels >= 2) { dst[0] += l; dst[1] += r; }
                else dst[0] += (l + r) * 0.5f;
                for (size_t sk = 0; sk < sendsByTrack[ti].size(); ++sk) {
                    const auto& snd = sendsByTrack[ti][sk];
                    float* b = busScratch.data() + (static_cast<size_t>(snd.first) * static_cast<size_t>(frames) + static_cast<size_t>(f)) * 2;
                    float sg = sendGainAt(sk, snd.second);
                    b[0] += l * sg;
                    b[1] += r * sg;
                }
            }
        }
    }

    // Buses: suman lo recibido por sends con su ganancia/pan/mute/solo y
    // automatización evaluada al inicio del bloque.
    if (busCount > 0) {
        int64_t blkTick = samplesToTicks(project, startSampleAbs, sampleRate);
        for (size_t ord = 0; ord < busCount; ++ord) {
            int tidx = busTrackIdxs[ord];
            if (!trackAudible[static_cast<size_t>(tidx)]) continue;
            const Track& bt = project.tracks[static_cast<size_t>(tidx)];
            double gl = 1.0, gr = 1.0;
            panGains(project.automationValueAt(bt.id, "pan", blkTick, bt.pan), gl, gr);
            double gain = dbToGain(project.automationValueAt(bt.id, "gainDb", blkTick, bt.gainDb));
            float* src = busScratch.data() + ord * static_cast<size_t>(frames) * 2;
            if (static_cast<size_t>(tidx) < trackChains.size())
                trackChains[static_cast<size_t>(tidx)].process(src, frames, 2);
            if (ord < busDelays_.size() && busDelays_[ord].delay > 0) {
                if (busTmp_.size() < trackNeed) busTmp_.assign(trackNeed, 0.0f);
                for (int f = 0; f < frames; ++f) {
                    busTmp_[static_cast<size_t>(f) * 2] = src[static_cast<size_t>(f) * 2] * static_cast<float>(gain * gl);
                    busTmp_[static_cast<size_t>(f) * 2 + 1] = src[static_cast<size_t>(f) * 2 + 1] * static_cast<float>(gain * gr);
                }
                busDelays_[ord].process(busTmp_.data(), frames);
                for (int f = 0; f < frames; ++f) {
                    float* dst = out + static_cast<size_t>(f) * static_cast<size_t>(channels);
                    float l = busTmp_[static_cast<size_t>(f) * 2];
                    float r = busTmp_[static_cast<size_t>(f) * 2 + 1];
                    if (channels >= 2) { dst[0] += l; dst[1] += r; }
                    else dst[0] += (l + r) * 0.5f;
                }
                continue;
            }
            for (int f = 0; f < frames; ++f) {
                float l = src[static_cast<size_t>(f) * 2] * static_cast<float>(gain * gl);
                float r = src[static_cast<size_t>(f) * 2 + 1] * static_cast<float>(gain * gr);
                float* dst = out + static_cast<size_t>(f) * static_cast<size_t>(channels);
                if (channels >= 2) { dst[0] += l; dst[1] += r; }
                else dst[0] += (l + r) * 0.5f;
            }
        }
    }

    // Ganancia master del proyecto (post-suma), con automatizacion masterGainDb por bloque.
    {
        int64_t blkTickM = samplesToTicks(project, startSampleAbs, sampleRate);
        double mgDb = project.automationValueAt(0, "masterGainDb", blkTickM, project.masterGainDb);
        if (mgDb != 0.0) {
            float mg = static_cast<float>(dbToGain(mgDb));
            int64_t total = static_cast<int64_t>(frames) * channels;
            for (int64_t i = 0; i < total; ++i) out[static_cast<size_t>(i)] *= mg;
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
