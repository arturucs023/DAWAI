// Fase 2B.5 - Prueba real WASAPI del Routing Graph: playback real, niveles por
// nodo, hot params (SPSC + smoothing), transicion topologica con crossfade,
// reclamacion diferida, rechazo de plan invalido sin perder motor activo y
// stop limpio. Si no hay dispositivo de salida, finaliza como SKIP (no fallo).
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "audio/Wasapi.hpp"
#include "core/Commands.hpp"
#include "core/Project.hpp"
#include "core/RoutingGraph.hpp"
#include "json/Json.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using namespace daw::core;
namespace json = daw::json;

static int g_ok = 0, g_fail = 0;
#define CHECK(cond, msg) do { if (cond) { ++g_ok; } else { \
    std::cerr << "FAIL linea " << __LINE__ << ": " << msg << "\n"; ++g_fail; } } while (0)

static ExecResult exec(Dispatcher& d, const std::string& cmd, const json::Value& p, bool confirm = false) {
    CallContext ctx;
    ctx.permissions = {"read", "edit", "delete", "export", "file"};
    ctx.confirm = confirm;
    ctx.actor = "routing-live-test";
    return d.execute(cmd, p, ctx);
}
static json::Value obj() { return json::Value::object(); }
static json::Value params(std::initializer_list<std::pair<const char*, json::Value>> items) {
    json::Value o = json::Value::object();
    for (const auto& kv : items) o.set(kv.first, kv.second);
    return o;
}
static int64_t intOf(const json::Value* v, const char* key, int64_t def = 0);
static double numOf(const json::Value* v, const char* key, double def = 0.0);
static bool boolOf(const json::Value* v, const char* key, bool def = false);
static int64_t intOf(const json::Value& v, const char* key, int64_t def = 0) { return intOf(&v, key, def); }
static double numOf(const json::Value& v, const char* key, double def = 0.0) { return numOf(&v, key, def); }
static bool boolOf(const json::Value& v, const char* key, bool def = false) { return boolOf(&v, key, def); }
static int64_t intOf(const json::Value* v, const char* key, int64_t def) {
    if (!v || !v->isObject()) return def;
    const json::Value* x = v->find(key);
    return (x && x->isNumber()) ? x->asInt() : def;
}
static double numOf(const json::Value* v, const char* key, double def) {
    if (!v || !v->isObject()) return def;
    const json::Value* x = v->find(key);
    return (x && x->isNumber()) ? x->asDouble() : def;
}
static bool boolOf(const json::Value* v, const char* key, bool def) {
    if (!v || !v->isObject()) return def;
    const json::Value* x = v->find(key);
    return (x && x->isBool()) ? x->asBool() : def;
}

int main() {
    Dispatcher d;
    auto tr = exec(d, "track.create", params({{"kind", json::Value::str("midi")}, {"name", json::Value::str("Live T")}}));
    CHECK(tr.ok, "track.create");
    int64_t tid = tr.result.find("id") ? tr.result.find("id")->asInt() : 0;
    auto cl = exec(d, "midi.create_clip", params({{"trackId", json::Value::integer(tid)}, {"lengthTicks", json::Value::integer(3840)}}));
    int64_t cid = cl.result.find("id") ? cl.result.find("id")->asInt() : 0;
    CHECK(cl.ok && cid > 0, "clip creado");
    CHECK(exec(d, "midi.add_note", params({{"trackId", json::Value::integer(tid)}, {"clipId", json::Value::integer(cid)},
                                           {"pitch", json::Value::integer(69)}, {"startTick", json::Value::integer(0)},
                                           {"lengthTicks", json::Value::integer(3840)}, {"velocity", json::Value::integer(110)}})).ok,
          "nota creada");
    auto busRes = exec(d, "routing.create_bus", params({{"name", json::Value::str("Live Bus")}}));
    CHECK(busRes.ok, "bus creado");
    int64_t busId = busRes.result.find("id") ? busRes.result.find("id")->asInt() : 0;
    auto sendRes = exec(d, "routing.connect", params({{"sourceNodeId", json::Value::str("track." + std::to_string(tid))},
                                                      {"targetNodeId", json::Value::str("bus." + std::to_string(busId))},
                                                      {"kind", json::Value::str("send")}, {"gainDb", json::Value::number(-6.0)}}));
    CHECK(sendRes.ok, "send creado");
    const std::string sendId = sendRes.ok && sendRes.result.find("connection")
                                   ? sendRes.result.find("connection")->find("id")->asString() : std::string();

    daw::audio::WasapiEngine eng;
    std::string err;
    if (!eng.start(-1, err)) {
        std::cout << "SKIP: WASAPI no disponible: " << err << "\n";
        return 0;
    }
    std::cout << "[routing-live] dispositivo: " << eng.deviceName() << " @ " << eng.sampleRate() << " Hz\n";
    CHECK(eng.ready(), "motor listo");

    std::string baseDir = ".";
    if (!eng.publish(d.project(), baseDir, err)) {
        std::cerr << "FAIL publish inicial: " << err << "\n";
        eng.stop();
        return 1;
    }
    CHECK(eng.play(err), "play real");
    std::this_thread::sleep_for(std::chrono::milliseconds(220));
    int64_t pos0 = eng.positionSamples();
    CHECK(eng.isPlaying() && pos0 > 500, "posicion avanza con audio real");

    auto parseInfo = [&]() {
        auto p = json::parse(eng.routingEngineInfoJson());
        return p.value ? *p.value : json::Value::object();
    };
    auto parseLevels = [&]() {
        auto p = json::parse(eng.routingLevelsJson());
        return p.value ? *p.value : json::Value::object();
    };
    json::Value info0 = parseInfo();
    CHECK(boolOf(info0, "available", false) && boolOf(info0, "audioReady", false) && boolOf(info0, "playing", false),
          "engine info disponible/playing");
    CHECK(intOf(info0, "sampleRate") == eng.sampleRate() && intOf(info0, "callbacks") > 0, "callbacks reales");
    CHECK(numOf(info0, "fadeMs", 0.0) >= 9.0 && numOf(info0, "hotSmoothingMs", 0.0) == 5.0, "politica fade 10ms/smoothing 5ms");
    const int64_t full0 = intOf(info0, "fullPublications");
    const int64_t hot0 = intOf(info0, "hotParameterUpdates");
    const int64_t topo0 = intOf(info0, "topologyTransitions");

    auto levels0 = parseLevels();
    CHECK(boolOf(levels0, "available", false) && boolOf(levels0, "playing", false), "niveles disponibles en playback");
    CHECK(levels0.find("levels") && levels0.find("levels")->isArray() && levels0.find("levels")->asArray().size() >= 3,
          "niveles por nodo (track, bus, master)");
    auto nodePeak = [&](const json::Value& lv, const std::string& id) {
        if (const auto* arr = lv.find("levels"); arr && arr->isArray())
            for (const auto& n : arr->asArray())
                if (n.find("nodeId") && n.find("nodeId")->asString() == id)
                    return std::max(numOf(&n, "peakL"), numOf(&n, "peakR"));
        return 0.0;
    };
    double masterPeak0 = nodePeak(levels0, "master");
    double trackPeak0 = nodePeak(levels0, "track." + std::to_string(tid));
    double busPeak0 = nodePeak(levels0, "bus." + std::to_string(busId));
    // El peak se mide en el ultimo bloque; repetir lectura unos ms para no
    // depender de que el bloque coincida con una nota activa.
    for (int i = 0; i < 10 && (masterPeak0 <= 1e-5 || trackPeak0 <= 1e-5 || busPeak0 <= 1e-5); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        levels0 = parseLevels();
        masterPeak0 = nodePeak(levels0, "master");
        trackPeak0 = nodePeak(levels0, "track." + std::to_string(tid));
        busPeak0 = nodePeak(levels0, "bus." + std::to_string(busId));
    }
    CHECK(masterPeak0 > 1e-4, "medidor real master con senal");
    CHECK(trackPeak0 > 1e-4, "medidor real track con senal");
    CHECK(busPeak0 > 1e-4, "medidor real bus con send");
    CHECK(trackPeak0 > busPeak0, "send -6 dB menor que fuente en medidores reales");

    // ---- Hot params: gain de pista + gain de send, sin recomponer plan ----
    CHECK(exec(d, "mixer.set_gain_db", params({{"trackId", json::Value::integer(tid)}, {"gainDb", json::Value::number(-24.0)}})).ok,
          "set_gain_db -24");
    CHECK(exec(d, "routing.set_send_gain", params({{"connectionId", json::Value::str(sendId)}, {"gainDb", json::Value::number(-12.0)}})).ok,
          "set_send_gain -12");
    CHECK(eng.publish(d.project(), baseDir, err), "publish hot ok");
    std::this_thread::sleep_for(std::chrono::milliseconds(160));
    json::Value info1 = parseInfo();
    CHECK(intOf(info1, "hotParameterUpdates") == hot0 + 1, "hotParameterUpdates incrementa");
    CHECK(intOf(info1, "fullPublications") == full0, "hot no incrementa fullPublications");
    CHECK(intOf(info1, "topologyTransitions") == topo0, "hot no incrementa topologyTransitions");
    CHECK(intOf(info1, "liveParameterOpsApplied") >= 2, "ops aplicadas por el hilo RT");
    auto levels1 = parseLevels();
    double masterPeak1 = nodePeak(levels1, "master");
    for (int i = 0; i < 10 && masterPeak1 > masterPeak0 * 0.5; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        levels1 = parseLevels();
        masterPeak1 = nodePeak(levels1, "master");
    }
    CHECK(masterPeak1 > 0.0 && masterPeak1 < masterPeak0 * 0.55, "hot params reducen nivel real (master)");

    // Restaurar niveles (otra hot update) antes de topologia.
    exec(d, "mixer.set_gain_db", params({{"trackId", json::Value::integer(tid)}, {"gainDb", json::Value::number(0.0)}}));
    exec(d, "routing.set_send_gain", params({{"connectionId", json::Value::str(sendId)}, {"gainDb", json::Value::number(0.0)}}));
    CHECK(eng.publish(d.project(), baseDir, err), "publish hot restore");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    // ---- Topologia: eliminar salida directa de pista (solo bus) ----
    CHECK(exec(d, "routing.disconnect", params({{"connectionId", json::Value::str("direct." + std::to_string(tid))}})).ok,
          "disconnect directo de pista");
    auto infoPreTopo = parseInfo();
    CHECK(eng.publish(d.project(), baseDir, err), "publish topologia ok");
    CHECK(eng.isPlaying(), "sigue reproduciendo tras topologia");
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    // Otra hot update fuerza drenaje de la cola de renderers retirados.
    exec(d, "mixer.set_gain_db", params({{"trackId", json::Value::integer(tid)}, {"gainDb", json::Value::number(-1.0)}}));
    CHECK(eng.publish(d.project(), baseDir, err), "publish hot post-topologia");
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    auto infoTopo = parseInfo();
    CHECK(intOf(infoTopo, "topologyTransitions") >= intOf(infoPreTopo, "topologyTransitions") + 1, "topologyTransitions incrementa");
    CHECK(intOf(infoTopo, "fullPublications") >= intOf(infoPreTopo, "fullPublications") + 1, "fullPublications incrementa");
    CHECK(intOf(infoTopo, "retiredAfterFade") >= 1, "renderer anterior retirado tras crossfade");
    CHECK(intOf(infoTopo, "pendingRetired") == 0, "sin renderers retirados pendientes");
    auto levelsTopo = parseLevels();
    double masterPeakTopo = nodePeak(levelsTopo, "master");
    for (int i = 0; i < 10 && masterPeakTopo <= 1e-5; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        levelsTopo = parseLevels();
        masterPeakTopo = nodePeak(levelsTopo, "master");
    }
    CHECK(masterPeakTopo > 1e-5, "senal real tras transicion topologica (ruta via bus)");
    CHECK(eng.positionSamples() > pos0, "posicion sigue avanzando tras transiciones");

    // ---- Plan invalido: publish falla y el motor anterior sigue activo ----
    auto infoBeforeBad = parseInfo();
    const std::string fpBefore = infoBeforeBad.find("activePlanFingerprint")
                                     ? infoBeforeBad.find("activePlanFingerprint")->asString() : std::string();
    Project bad = d.project();
    bad.routing.connections.push_back(RoutingConnection{"bad.x", "track." + std::to_string(tid), "track." + std::to_string(tid),
                                                         RoutingConnectionKind::Direct, 0.0, true, RoutingSendMode::PostFader, 0,
                                                         json::Value::object()});
    std::string badErr;
    CHECK(!eng.publish(bad, baseDir, badErr) && !badErr.empty(), "publish rechaza routing invalido");
    auto infoAfterBad = parseInfo();
    CHECK(boolOf(infoAfterBad, "audioReady", false) && boolOf(infoAfterBad, "playing", false), "motor previo sigue activo");
    CHECK(infoAfterBad.find("activePlanFingerprint") &&
              infoAfterBad.find("activePlanFingerprint")->asString() == fpBefore, "plan activo intacto tras fallo");
    int64_t posBeforeBad = eng.positionSamples();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(eng.positionSamples() > posBeforeBad, "audio sigue avanzando tras publish fallido");

    // ---- stopPlayback limpia medidores y playing ----
    eng.stopPlayback();
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    auto infoStopped = parseInfo();
    CHECK(!boolOf(infoStopped, "playing", true), "playing false tras stop");
    auto levelsStopped = parseLevels();
    CHECK(!boolOf(levelsStopped, "playing", true) && nodePeak(levelsStopped, "master") <= 1e-6,
          "medidores a cero tras stopPlayback");
    eng.stop();
    CHECK(!eng.ready(), "motor detenido");

    std::cout << "RESULTADO routing live: " << g_ok << " ok, " << g_fail << " fallos\n";
    return g_fail == 0 ? 0 : 1;
}
