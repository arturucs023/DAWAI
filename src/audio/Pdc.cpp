#include "audio/Pdc.hpp"
#include "audio/FxGridRuntime.hpp"
#include "core/FxGridModel.hpp"
#include "plugins/ClapHost.hpp"
#include "plugins/Vst3Host.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

namespace daw::audio {
using namespace daw::core;
namespace {

int64_t pluginLatencyCached(const std::string& kind, const std::string& path, const std::string& classId, int sampleRate) {
    static std::mutex cacheMutex;
    static std::map<std::string, int64_t> cache;
    std::string key = kind + "|" + path + "|" + classId + "|" + std::to_string(sampleRate);
    {
        std::lock_guard<std::mutex> lk(cacheMutex);
        auto it = cache.find(key);
        if (it != cache.end()) return it->second;
    }
    daw::plugins::PluginInfo info;
    std::string err;
    bool ok = (kind == "vst3")
                  ? daw::plugins::scanVst3Plugin(path, classId, info, err)
                  : daw::plugins::scanClapPlugin(path, info, err);
    int64_t lat = ok ? info.latencySamples : 0;
    {
        std::lock_guard<std::mutex> lk(cacheMutex);
        cache[key] = lat;
    }
    return lat;
}

} // namespace

int64_t chainLatencySamples(const std::vector<EffectDef>& defs, int sampleRate, const Project* project) {
    int64_t total = 0;
    for (const auto& d : defs) {
        if (!d.enabled) continue;
        if (d.kind == "compressor") {
            double ms = d.paramOr("lookaheadMs", 0);
            total += static_cast<int64_t>(std::llround(ms * 0.001 * sampleRate));
        } else if (d.kind == "vst3" || d.kind == "clap") {
            total += pluginLatencyCached(d.kind, d.pluginPath, d.pluginClassId, sampleRate);
        } else if (d.kind == "fxgrid" && project) {
            if (const FxGridInstance* fx = findFxGrid(*project, d.fxGridId))
                total += fxGridLatencySamples(*fx, sampleRate);
        }
        // EQ (IIR fase mínima) y delay (vía seca sin retardo): 0 muestras.
    }
    return total;
}

int64_t trackLatencySamples(const Track& tr, int sampleRate, const Project* project) {
    int64_t lat = chainLatencySamples(tr.effects, sampleRate, project);
    if (tr.instrument) {
        if (tr.instrument->kind.rfind("vst3:", 0) == 0)
            lat += pluginLatencyCached("vst3", tr.instrument->kind.substr(5), tr.instrument->pluginClassId, sampleRate);
        else if (tr.instrument->kind.rfind("clap:", 0) == 0)
            lat += pluginLatencyCached("clap", tr.instrument->kind.substr(5), "", sampleRate);
    }
    return lat;
}

PdcInfo computePdc(const Project& project, int sampleRate, int64_t onlyTrackId) {
    PdcInfo info;
    info.enabled = project.pdcEnabled;
    const size_t n = project.tracks.size();

    bool anySolo = false;
    for (const auto& t : project.tracks) if (t.solo) anySolo = true;
    std::vector<char> audible(n, 0);
    for (size_t i = 0; i < n; ++i) {
        const auto& t = project.tracks[i];
        bool a = (!t.mute && (!anySolo || t.solo));
        if (onlyTrackId >= 0) a = a && (t.id == onlyTrackId);
        audible[i] = a ? 1 : 0;
    }

    std::vector<int> busOrdinal(n, -1);
    std::vector<int> busTrackIdxs;
    for (size_t i = 0; i < n; ++i) {
        if (project.tracks[i].kind == TrackKind::Bus) {
            busOrdinal[i] = static_cast<int>(busTrackIdxs.size());
            busTrackIdxs.push_back(static_cast<int>(i));
        }
    }

    std::vector<int64_t> trackLat(n, 0);
    for (size_t i = 0; i < n; ++i) trackLat[i] = trackLatencySamples(project.tracks[i], sampleRate, &project);

    const size_t busCount = busTrackIdxs.size();
    std::vector<int64_t> busInputMax(busCount, 0);
    std::vector<char> busHasSource(busCount, 0);
    info.sendDelays.assign(n, std::vector<int64_t>(busCount, -1));
    for (size_t i = 0; i < n; ++i) {
        if (!audible[i] || project.tracks[i].kind == TrackKind::Bus) continue;
        for (const auto& s : project.tracks[i].sends) {
            int srcBusOrd = -1;
            int busIdx = -1;
            for (size_t j = 0; j < n; ++j) {
                if (project.tracks[j].id == s.busTrackId) { busIdx = static_cast<int>(j); srcBusOrd = busOrdinal[j]; }
            }
            if (srcBusOrd < 0 || busIdx < 0 || !audible[static_cast<size_t>(busIdx)]) continue;
            busInputMax[static_cast<size_t>(srcBusOrd)] =
                std::max(busInputMax[static_cast<size_t>(srcBusOrd)], trackLat[i]);
            busHasSource[static_cast<size_t>(srcBusOrd)] = 1;
        }
    }

    int64_t globalMax = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!audible[i]) continue;
        if (project.tracks[i].kind == TrackKind::Bus) continue;
        globalMax = std::max(globalMax, trackLat[i]);
    }
    for (size_t o = 0; o < busCount; ++o) {
        if (!busHasSource[o]) continue;
        int tidx = busTrackIdxs[o];
        if (!audible[static_cast<size_t>(tidx)]) continue;
        globalMax = std::max(globalMax, busInputMax[o] + trackLat[static_cast<size_t>(tidx)]);
    }
    info.globalMaxLatencySamples = globalMax;

    for (size_t i = 0; i < n; ++i) {
        PdcTrackInfo ti;
        ti.trackId = project.tracks[i].id;
        ti.trackIdx = static_cast<int>(i);
        ti.isBus = project.tracks[i].kind == TrackKind::Bus;
        ti.chainLatencySamples = trackLat[i];
        ti.directDelaySamples = (info.enabled && audible[i] && !ti.isBus)
                                    ? std::max<int64_t>(0, globalMax - trackLat[i])
                                    : 0;
        info.tracks.push_back(ti);
    }
    for (size_t o = 0; o < busCount; ++o) {
        PdcBusInfo bi;
        int tidx = busTrackIdxs[o];
        bi.trackIdx = tidx;
        bi.trackId = project.tracks[static_cast<size_t>(tidx)].id;
        bi.busOrdinal = static_cast<int>(o);
        bi.inputMaxLatencySamples = busInputMax[o];
        bi.chainLatencySamples = trackLat[static_cast<size_t>(tidx)];
        int64_t path = busInputMax[o] + bi.chainLatencySamples;
        bi.outputDelaySamples = (info.enabled && busHasSource[o] && audible[static_cast<size_t>(tidx)])
                                    ? std::max<int64_t>(0, globalMax - path)
                                    : 0;
        info.buses.push_back(bi);
    }
    if (info.enabled) {
        for (size_t i = 0; i < n; ++i) {
            if (!audible[i] || project.tracks[i].kind == TrackKind::Bus) continue;
            for (const auto& s : project.tracks[i].sends) {
                for (size_t j = 0; j < n; ++j) {
                    if (project.tracks[j].id == s.busTrackId) {
                        int ord = busOrdinal[j];
                        if (ord >= 0 && audible[j])
                            info.sendDelays[i][static_cast<size_t>(ord)] =
                                std::max<int64_t>(0, busInputMax[static_cast<size_t>(ord)] - trackLat[i]);
                    }
                }
            }
        }
    }
    return info;
}

} // namespace daw::audio
