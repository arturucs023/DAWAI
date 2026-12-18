// Fase 2B.5 - Pruebas del Routing Graph (C++20, sin Qt).
// Cobertura: API routing.*, modelo/v8/migracion v1-v7, convergencia Mixer/
// Effects/Track, semantica de audio real (offline + BlockRenderer), PDC,
// sidechain, batch/undo/simulate/permisos, ChangeSets, sesion (revision/opId)
// y ausencia de asignaciones en el camino RT nativo.
#define NOMINMAX
#include <windows.h>
#include "audio/Pdc.hpp"
#include "audio/Render.hpp"
#include "audio/RoutingPlan.hpp"
#include "core/Commands.hpp"
#include "core/Project.hpp"
#include "core/RoutingGraph.hpp"
#include "core/session/ChangeSet.hpp"
#include "core/session/ProjectSession.hpp"
#include "graph/BuiltinNodes.hpp"
#include "graph/GraphValidation.hpp"
#include "graph/NodeRegistry.hpp"
#include "json/Json.hpp"

#include <malloc.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <new>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

// ---------------- Detector de asignaciones (solo hilo con t_track=true) ----------------
static thread_local bool t_track = false;
static thread_local uint64_t t_allocs = 0;
static thread_local uint64_t t_frees = 0;
static void* trackedMalloc(size_t size, size_t align) {
    if (align > 0) return _aligned_malloc(size ? size : 1, align);
    return std::malloc(size ? size : 1);
}
static void trackedFree(void* p, size_t align) {
    if (!p) return;
    if (align > 0) _aligned_free(p);
    else std::free(p);
}
void* operator new(size_t size) {
    if (t_track) ++t_allocs;
    if (void* p = trackedMalloc(size, 0)) return p;
    throw std::bad_alloc();
}
void* operator new[](size_t size) {
    if (t_track) ++t_allocs;
    if (void* p = trackedMalloc(size, 0)) return p;
    throw std::bad_alloc();
}
void* operator new(size_t size, std::align_val_t al) {
    if (t_track) ++t_allocs;
    if (void* p = trackedMalloc(size, static_cast<size_t>(al))) return p;
    throw std::bad_alloc();
}
void* operator new[](size_t size, std::align_val_t al) {
    if (t_track) ++t_allocs;
    if (void* p = trackedMalloc(size, static_cast<size_t>(al))) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    if (p && t_track) ++t_frees;
    trackedFree(p, 0);
}
void operator delete[](void* p) noexcept {
    if (p && t_track) ++t_frees;
    trackedFree(p, 0);
}
void operator delete(void* p, size_t) noexcept {
    if (p && t_track) ++t_frees;
    trackedFree(p, 0);
}
void operator delete[](void* p, size_t) noexcept {
    if (p && t_track) ++t_frees;
    trackedFree(p, 0);
}
void operator delete(void* p, std::align_val_t al) noexcept {
    if (p && t_track) ++t_frees;
    trackedFree(p, static_cast<size_t>(al));
}
void operator delete[](void* p, std::align_val_t al) noexcept {
    if (p && t_track) ++t_frees;
    trackedFree(p, static_cast<size_t>(al));
}

using namespace daw::core;
namespace json = daw::json;
namespace fs = std::filesystem;

static int g_pass = 0, g_fail = 0;
static std::string g_current;
static fs::path g_tmp;

#define CHECK(cond, msg) do { if (cond) { ++g_pass; } else { \
    std::cerr << "FAIL [" << g_current << "] linea " << __LINE__ << ": " << msg << "\n"; ++g_fail; } } while (0)

struct Params {
    json::Value v = json::Value::object();
    Params& str(const char* k, const std::string& val) { v.set(k, json::Value::str(val)); return *this; }
    Params& num(const char* k, double val) { v.set(k, json::Value::number(val)); return *this; }
    Params& integer(const char* k, int64_t val) { v.set(k, json::Value::integer(val)); return *this; }
    Params& boolean(const char* k, bool val) { v.set(k, json::Value::boolean(val)); return *this; }
    Params& val(const char* k, json::Value x) { v.set(k, std::move(x)); return *this; }
};

static ExecResult exec(Dispatcher& d, const std::string& cmd, const json::Value& p,
                       std::vector<std::string> perms = {},
                       bool confirm = false, bool simulate = false) {
    CallContext ctx;
    ctx.permissions = perms.empty() ? std::vector<std::string>{"read", "edit", "delete", "export", "file"} : perms;
    ctx.confirm = confirm;
    ctx.simulate = simulate;
    ctx.actor = "test";
    return d.execute(cmd, p, ctx);
}

static int64_t idOf(const ExecResult& r, const char* key = "id") {
    const json::Value* v = r.result.find(key);
    return v ? v->asInt() : 0;
}
static std::string strOf(const json::Value* v, const char* key);
static int64_t intOf(const json::Value* v, const char* key, int64_t def = 0);
static bool boolOf(const json::Value* v, const char* key, bool def = false);
static std::vector<std::string> strArray(const json::Value* v, const char* key);
static std::string strOf(const json::Value& v, const char* key) { return strOf(&v, key); }
static int64_t intOf(const json::Value& v, const char* key, int64_t def = 0) { return intOf(&v, key, def); }
static bool boolOf(const json::Value& v, const char* key, bool def = false) { return boolOf(&v, key, def); }
static std::vector<std::string> strArray(const json::Value& v, const char* key) { return strArray(&v, key); }
static std::string strOf(const json::Value* v, const char* key) {
    if (!v || !v->isObject()) return {};
    const json::Value* x = v->find(key);
    return (x && x->isString()) ? x->asString() : std::string();
}
static int64_t intOf(const json::Value* v, const char* key, int64_t def) {
    if (!v || !v->isObject()) return def;
    const json::Value* x = v->find(key);
    return (x && x->isNumber()) ? x->asInt() : def;
}
static bool boolOf(const json::Value* v, const char* key, bool def) {
    if (!v || !v->isObject()) return def;
    const json::Value* x = v->find(key);
    return (x && x->isBool()) ? x->asBool() : def;
}
static std::vector<std::string> strArray(const json::Value* v, const char* key) {
    std::vector<std::string> out;
    if (!v || !v->isObject()) return out;
    const json::Value* x = v->find(key);
    if (!x || !x->isArray()) return out;
    for (const auto& e : x->asArray()) if (e.isString()) out.push_back(e.asString());
    return out;
}

static int64_t createMidiTrack(Dispatcher& d, const std::string& name, bool withNote = false,
                               int pitch = 69, int64_t clipLen = 1920, int64_t noteLen = 0, int velocity = 110) {
    auto r = exec(d, "track.create", Params().str("kind", "midi").str("name", name).v);
    CHECK(r.ok, "track.create midi ok");
    int64_t tid = idOf(r);
    if (withNote) {
        auto cl = exec(d, "midi.create_clip", Params().integer("trackId", tid).integer("lengthTicks", clipLen).v);
        CHECK(cl.ok, "midi.create_clip ok");
        int64_t cid = idOf(cl);
        int64_t nl = noteLen > 0 ? noteLen : clipLen;
        auto n = exec(d, "midi.add_note", Params().integer("trackId", tid).integer("clipId", cid)
                          .integer("pitch", pitch).integer("startTick", 0).integer("lengthTicks", nl)
                          .integer("velocity", velocity).v);
        CHECK(n.ok, "midi.add_note ok");
    }
    return tid;
}

static int64_t createBus(Dispatcher& d, const std::string& name, const char* cmd = "routing.create_bus") {
    auto r = exec(d, cmd, Params().str("name", name).v);
    CHECK(r.ok, std::string(cmd) + " ok");
    return idOf(r);
}

static json::Value nodeConn(const json::Value& routing, const std::string& id) {
    const json::Value* cs = routing.find("connections");
    if (!cs || !cs->isArray()) return json::Value::null();
    for (const auto& c : cs->asArray())
        if (strOf(c, "id") == id) return c;
    return json::Value::null();
}
static json::Value nodeById(const json::Value& routing, const std::string& id) {
    const json::Value* ns = routing.find("nodes");
    if (!ns || !ns->isArray()) return json::Value::null();
    for (const auto& n : ns->asArray())
        if (strOf(n, "id") == id) return n;
    return json::Value::null();
}
static bool hasConnection(const Project& p, const std::string& id) {
    return findRoutingConnection(p.routing, id) != nullptr;
}
static std::string sortedRoutingKey(const Project& p) {
    RoutingGraph g = p.routing;
    std::sort(g.nodes.begin(), g.nodes.end(), [](const RoutingNode& a, const RoutingNode& b) { return a.id < b.id; });
    std::sort(g.connections.begin(), g.connections.end(), [](const RoutingConnection& a, const RoutingConnection& b) { return a.id < b.id; });
    return json::stringify(routingGraphToJson(g));
}
static json::Value routingOf(Dispatcher& d) {
    auto r = exec(d, "routing.describe", json::Value::object());
    return r.ok && r.result.find("routing") ? *r.result.find("routing") : json::Value::null();
}
static int64_t connectionCount(Dispatcher& d) {
    auto r = exec(d, "routing.describe", json::Value::object());
    return r.ok ? intOf(r.result.find("routing"), "connectionCount") : -1;
}

struct RenderCfg {
    int64_t endTick = 1920;
    int sampleRate = 48000;
    int channels = 2;
    int64_t onlyTrackId = -1;
    bool pdc = true;
};
static daw::audio::RenderResult renderOf(Dispatcher& d, const RenderCfg& cfg = {}) {
    Project p = d.project();
    p.pdcEnabled = cfg.pdc;
    daw::audio::RenderOptions o;
    o.sampleRate = cfg.sampleRate;
    o.channels = cfg.channels;
    o.startTick = 0;
    o.endTick = cfg.endTick;
    o.onlyTrackId = cfg.onlyTrackId;
    return daw::audio::renderProject(p, o, ".");
}
static double peakOf(const daw::audio::RenderResult& r, int ch = -1) {
    double pk = 0.0;
    int chs = std::max(1, r.stats.channels);
    for (size_t i = 0; i < r.samples.size(); ++i) {
        if (ch >= 0 && static_cast<int>(i % static_cast<size_t>(chs)) != ch) continue;
        pk = std::max(pk, static_cast<double>(std::fabs(r.samples[i])));
    }
    return pk;
}
static double rmsOf(const daw::audio::RenderResult& r, int ch = -1) {
    double sum = 0.0; size_t n = 0;
    int chs = std::max(1, r.stats.channels);
    for (size_t i = 0; i < r.samples.size(); ++i) {
        if (ch >= 0 && static_cast<int>(i % static_cast<size_t>(chs)) != ch) continue;
        sum += static_cast<double>(r.samples[i]) * static_cast<double>(r.samples[i]); ++n;
    }
    return n > 0 ? std::sqrt(sum / static_cast<double>(n)) : 0.0;
}
static int64_t onsetSample(const daw::audio::RenderResult& r, int ch, double threshold = 0.01) {
    int chs = std::max(1, r.stats.channels);
    for (size_t i = 0; i < r.samples.size(); ++i) {
        if (static_cast<int>(i % static_cast<size_t>(chs)) != ch) continue;
        if (std::fabs(r.samples[i]) > threshold) return static_cast<int64_t>(i / static_cast<size_t>(chs));
    }
    return -1;
}
static bool approx(double a, double b, double rel, double absTol = 0.0) {
    return std::fabs(a - b) <= std::max(absTol, rel * std::max(std::fabs(a), std::fabs(b)));
}

// ---------------------------------------------------------------------------
// 1. Describe / paginacion / introspeccion base
// ---------------------------------------------------------------------------
static void t01DescribeBaselineAndPagination() {
    g_current = "t01 describe/paginacion";
    Dispatcher d;
    auto r = exec(d, "routing.describe", json::Value::object());
    CHECK(r.ok, "routing.describe ok");
    const json::Value* rt = r.result.find("routing");
    CHECK(rt && rt->isObject(), "describe incluye routing");
    CHECK(intOf(rt, "nodeCount") == 1 && intOf(rt, "connectionCount") == 0, "proyecto vacio: solo nodo master");
    CHECK(boolOf(rt, "valid", false), "routing valido en proyecto vacio");
    const json::Value* nodes = rt ? rt->find("nodes") : nullptr;
    CHECK(nodes && nodes->isArray() && nodes->asArray().size() == 1, "un nodo listado");
    if (nodes && nodes->asArray().size() == 1) {
        const auto& m = nodes->asArray()[0];
        CHECK(strOf(m, "id") == "master" && strOf(m, "kind") == "master" && strOf(m, "type") == "master", "master canonico");
        CHECK(intOf(m, "trackId") == 0 && intOf(m, "chainLatencySamples") == 0, "master sin pista ni latencia");
    }
    const json::Value* caps = rt ? rt->find("capabilities") : nullptr;
    CHECK(caps && boolOf(caps, "busToBus", false) && boolOf(caps, "returns", false) &&
              boolOf(caps, "preFaderSends", false) && boolOf(caps, "sidechainCompressor", false),
          "capabilities reales 2B.5");
    CHECK(caps && boolOf(caps, "audioFeedback", true) == false && boolOf(caps, "hardwareInputs", true) == false,
          "sin feedback ni hardware io");
    const json::Value* pag = r.result.find("pagination");
    CHECK(pag && intOf(pag, "nodeTotal") == 1 && intOf(pag, "nextNodeOffset") == -1, "paginacion nodos");

    int64_t t1 = createMidiTrack(d, "T1"), t2 = createMidiTrack(d, "T2");
    int64_t b1 = createBus(d, "B1");
    CHECK(t1 > 0 && t2 > 0 && b1 > 0, "ids reales");
    auto d2 = exec(d, "routing.describe", json::Value::object());
    const json::Value* rt2 = d2.result.find("routing");
    CHECK(intOf(rt2, "nodeCount") == 4 && intOf(rt2, "connectionCount") == 3, "3 pistas + master, 3 directas");
    CHECK(nodeById(*rt2, "track." + std::to_string(t1)).isObject(), "nodo track.<id>");
    CHECK(nodeById(*rt2, "bus." + std::to_string(b1)).isObject(), "nodo bus.<id>");
    CHECK(nodeConn(*rt2, "direct." + std::to_string(t1)).isObject(), "conexion direct.<id>");
    CHECK(nodeConn(*rt2, "busmaster." + std::to_string(b1)).isObject(), "conexion busmaster.<id>");
    CHECK(!nodeConn(*rt2, "route.1").isObject(), "sin conexiones espurias");

    auto ln = exec(d, "routing.list_nodes", Params().integer("offset", 1).integer("limit", 2).v);
    CHECK(ln.ok && ln.result.find("total") && ln.result.find("total")->asInt() == 4, "list_nodes total");
    CHECK(ln.result.find("nodes") && ln.result.find("nodes")->asArray().size() == 2, "list_nodes limit 2");
    CHECK(ln.result.find("nextOffset") && ln.result.find("nextOffset")->asInt() == 3, "list_nodes nextOffset");
    auto lnb = exec(d, "routing.list_nodes", Params().str("kind", "bus").v);
    CHECK(lnb.ok && lnb.result.find("nodes")->asArray().size() == 1 &&
              strOf(lnb.result.find("nodes")->asArray()[0], "id") == "bus." + std::to_string(b1), "list_nodes filtro kind");
    auto lc = exec(d, "routing.list_connections", Params().str("sourceNodeId", "track." + std::to_string(t1)).v);
    CHECK(lc.ok && lc.result.find("total")->asInt() == 1 &&
              strOf(lc.result.find("connections")->asArray()[0], "id") == "direct." + std::to_string(t1), "list_connections filtro source");
    auto lc2 = exec(d, "routing.list_connections", Params().str("kind", "send").v);
    CHECK(lc2.ok && lc2.result.find("total")->asInt() == 0, "list_connections filtro kind");
    auto badPage = exec(d, "routing.list_nodes", Params().integer("limit", 0).v);
    CHECK(!badPage.ok && badPage.error.code == "VALIDATION_OUT_OF_RANGE", "limit 0 rechazado");

    auto val = exec(d, "routing.validate", json::Value::object());
    CHECK(val.ok && boolOf(val.result, "valid", false) && intOf(val.result, "errorCount") == 0, "routing.validate ok");
    auto insp = exec(d, "routing.inspect", json::Value::object());
    CHECK(insp.ok && boolOf(insp.result, "valid", false) && intOf(insp.result, "nodeCount") == 4 &&
              insp.result.find("plan") && insp.result.find("engine") && !boolOf(insp.result.find("engine"), "available", true),
          "routing.inspect plan + engine no disponible honesto");
    auto lat = exec(d, "routing.get_latency", json::Value::object());
    CHECK(lat.ok && intOf(lat.result, "sampleRate") == 48000 && intOf(lat.result, "outputLatencySamples") == 0 &&
              lat.result.find("nodes")->asArray().size() == 4 && lat.result.find("connections")->asArray().size() == 3,
          "routing.get_latency plan coherente");
    auto lv = exec(d, "routing.get_levels", json::Value::object());
    CHECK(lv.ok && boolOf(lv.result, "available", true) == false && !strOf(lv.result, "reason").empty(),
          "routing.get_levels sin motor en vivo: honesto");
    auto nodeFilter = exec(d, "routing.describe", Params().str("nodeId", "master").v);
    CHECK(nodeFilter.ok && nodeFilter.result.find("routing")->find("nodes")->asArray().size() == 1,
          "describe filtro nodeId");
}

// ---------------------------------------------------------------------------
// 2. Validacion de referencias y rangos (NaN / fuera de rango)
// ---------------------------------------------------------------------------
static void t02ConnectRejectsInvalidRefsAndRanges() {
    g_current = "t02 connect/refs-rangos";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1");
    int64_t b1 = createBus(d, "B1");
    const int64_t ver0 = d.stateVersion();
    const size_t undo0 = d.undoDepth();
    const std::string src = "track." + std::to_string(t1);
    const std::string bus = "bus." + std::to_string(b1);

    auto bad = exec(d, "routing.connect", Params().str("sourceNodeId", "track.999")
                        .str("targetNodeId", bus).str("kind", "direct").v);
    CHECK(!bad.ok && bad.error.code == "ROUTING_INVALID_REFERENCE", "referencia inexistente rechazada");
    CHECK(bad.error.details.isObject() && strOf(bad.error.details, "sourceNodeId") == "track.999" &&
              boolOf(bad.error.details, "projectChanged", true) == false, "details estructurados");
    bad = exec(d, "routing.connect", Params().str("sourceNodeId", src).str("targetNodeId", "bus.999").v);
    CHECK(!bad.ok && bad.error.code == "ROUTING_INVALID_REFERENCE", "target inexistente rechazado");
    CHECK(strOf(bad.error.details, "targetNodeId") == "bus.999", "details target");

    bad = exec(d, "routing.connect", Params().str("sourceNodeId", src).str("targetNodeId", src).v);
    CHECK(!bad.ok && bad.error.code == "ROUTING_SELF_CONNECTION", "autoconexion rechazada");
    bad = exec(d, "routing.connect", Params().str("sourceNodeId", "master").str("targetNodeId", bus).v);
    CHECK(!bad.ok && bad.error.code == "ROUTING_INVALID_SOURCE", "master origen rechazado");
    bad = exec(d, "routing.connect", Params().str("sourceNodeId", src).str("targetNodeId", bus)
                   .str("kind", "feedback").v);
    CHECK(!bad.ok && bad.error.code == "VALIDATION_OUT_OF_RANGE", "kind invalido");
    bad = exec(d, "routing.connect", Params().str("sourceNodeId", src).str("targetNodeId", bus)
                   .str("kind", "direct").num("gainDb", 12.5).v);
    CHECK(!bad.ok && bad.error.code == "VALIDATION_OUT_OF_RANGE" && bad.error.field == "gainDb", "gainDb > 12 rechazado");
    bad = exec(d, "routing.connect", Params().str("sourceNodeId", src).str("targetNodeId", bus)
                   .str("kind", "direct").num("gainDb", -61.0).v);
    CHECK(!bad.ok && bad.error.code == "VALIDATION_OUT_OF_RANGE", "gainDb < -60 rechazado");
    // NaN no representable en JSON: se inyecta directo en el Value.
    Params nanp; nanp.str("sourceNodeId", src).str("targetNodeId", bus).str("kind", "direct");
    nanp.v.set("gainDb", json::Value::number(std::numeric_limits<double>::quiet_NaN()));
    auto rnan = exec(d, "routing.connect", nanp.v);
    CHECK(!rnan.ok && rnan.error.code == "VALIDATION_OUT_OF_RANGE" && rnan.error.field == "gainDb", "NaN rechazado");
    bad = exec(d, "routing.connect", Params().str("sourceNodeId", src).str("targetNodeId", bus)
                   .str("kind", "direct").str("sendMode", "post_fader").v);
    // ruta directa post_fader con reemplazo implicito: debe rechazar por direct existente, no por mode
    CHECK(!bad.ok && bad.error.code == "ROUTING_DIRECT_OUTPUT_EXISTS", "direct existente detectado");
    CHECK(d.stateVersion() == ver0 && d.undoDepth() == undo0, "fallos no incrementan revision ni undo");
    CHECK(validateRoutingGraph(d.project()).valid, "proyecto intacto tras fallos");
    CHECK(connectionCount(d) == 2, "solo directas iniciales");
}

// ---------------------------------------------------------------------------
// 3. Target pista rechazado; direct uniqueness/replace
// ---------------------------------------------------------------------------
static void t03SelfAndTrackTargetRejected() {
    g_current = "t03 target pista/replace";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1"), t2 = createMidiTrack(d, "T2");
    int64_t b1 = createBus(d, "B1");
    const std::string s1 = "track." + std::to_string(t1);
    const std::string s2 = "track." + std::to_string(t2);
    const std::string bus = "bus." + std::to_string(b1);
    auto bad = exec(d, "routing.connect", Params().str("sourceNodeId", s1).str("targetNodeId", s2)
                        .str("kind", "direct").v);
    CHECK(!bad.ok && bad.error.code == "ROUTING_INVALID_TARGET", "pista no admite entrada directa");
    bad = exec(d, "routing.connect", Params().str("sourceNodeId", s1).str("targetNodeId", s2)
                   .str("kind", "send").v);
    CHECK(!bad.ok && bad.error.code == "ROUTING_INVALID_TARGET", "send a pista rechazado");
    bad = exec(d, "routing.connect", Params().str("sourceNodeId", s1).str("targetNodeId", "master")
                   .str("kind", "send").v);
    CHECK(!bad.ok && bad.error.code == "ROUTING_INVALID_TARGET", "send a master rechazado");

    // direct duplicada sin replaceDirect
    bad = exec(d, "routing.connect", Params().str("sourceNodeId", s1).str("targetNodeId", bus)
                   .str("kind", "direct").v);
    CHECK(!bad.ok && bad.error.code == "ROUTING_DIRECT_OUTPUT_EXISTS", "segunda directa activa rechazada");
    CHECK(!strOf(bad.error.details, "sourceNodeId").empty() && bad.error.details.isObject(), "details direct exists");
    CHECK(nodeConn(routingOf(d), "direct." + std::to_string(t1)).isObject(), "directa original conservada");

    auto ok = exec(d, "routing.connect", Params().str("sourceNodeId", s1).str("targetNodeId", bus)
                       .str("kind", "direct").boolean("replaceDirect", true).v);
    CHECK(ok.ok, "replaceDirect true reemplaza salida directa");
    auto rt = routingOf(d);
    CHECK(!nodeConn(rt, "direct." + std::to_string(t1)).isObject(), "directa legacy eliminada");
    CHECK(nodeConn(rt, "route.1").isObject() && strOf(nodeConn(rt, "route.1"), "target") == bus, "nueva ruta a bus");
    CHECK(d.project().findTrack(t1)->sends.empty(), "direct no crea send legacy");

    // directa custom id y conflicto
    auto c1 = exec(d, "routing.connect", Params().str("sourceNodeId", s2).str("targetNodeId", bus)
                       .str("kind", "direct").boolean("replaceDirect", true).str("connectionId", "route.custom1").v);
    CHECK(c1.ok && strOf(c1.result.find("connection"), "id") == "route.custom1", "connectionId custom");
    auto dup = exec(d, "routing.connect", Params().str("sourceNodeId", s2).str("targetNodeId", "master")
                        .str("kind", "direct").str("connectionId", "route.custom1").v);
    CHECK(!dup.ok && dup.error.code == "CONFLICT", "connectionId duplicado rechazado");
    // dos directas desde mismo source deshabilitando? una nueva directa no permitida
    auto d2 = exec(d, "routing.connect", Params().str("sourceNodeId", s1).str("targetNodeId", "master")
                       .str("kind", "direct").str("connectionId", "route.extra").v);
    CHECK(!d2.ok && d2.error.code == "ROUTING_DIRECT_OUTPUT_EXISTS", "bus tambien limita salida directa");
}

// ---------------------------------------------------------------------------
// 4. Sends: ganancia, duplicados, proyeccion legacy y validaciones
// ---------------------------------------------------------------------------
static void t04SendRulesAndLegacyConvergence() {
    g_current = "t04 sends/legacy";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1");
    int64_t b1 = createBus(d, "B1");
    int64_t b2 = createBus(d, "B2");
    const std::string s1 = "track." + std::to_string(t1);
    const std::string bus1 = "bus." + std::to_string(b1);
    const std::string bus2 = "bus." + std::to_string(b2);
    auto s = exec(d, "routing.connect", Params().str("sourceNodeId", s1).str("targetNodeId", bus1)
                      .str("kind", "send").num("gainDb", -3.0).str("sendMode", "pre_fader").v);
    CHECK(s.ok, "routing.connect send ok");
    const std::string newSendId = strOf(s.result.find("connection"), "id");
    CHECK(newSendId.rfind("route.", 0) == 0 && !newSendId.empty(), "conexion nueva usa id route.N");
    CHECK(strOf(s.result.find("connection"), "sendMode") == "pre_fader", "send pre_fader guardado");
    auto dup = exec(d, "routing.connect", Params().str("sourceNodeId", s1).str("targetNodeId", bus1)
                        .str("kind", "send").v);
    CHECK(!dup.ok && dup.error.code == "ROUTING_DUPLICATE_CONNECTION", "send duplicado rechazado");
    CHECK(d.project().findTrack(t1)->sends.size() == 1 &&
              d.project().findTrack(t1)->sends[0].busTrackId == b1 &&
              approx(d.project().findTrack(t1)->sends[0].gainDb, -3.0, 1e-6), "proyeccion legacy sincronizada");

    auto leg = exec(d, "mixer.list_sends", Params().integer("trackId", t1).v);
    CHECK(leg.ok && leg.result.asArray().size() == 1 && approx(leg.result.asArray()[0].find("gainDb")->asDouble(), -3.0, 1e-6),
          "mixer.list_sends lee routing autoritativo");
    auto up = exec(d, "mixer.update_send", Params().integer("trackId", t1).integer("busTrackId", b1).num("gainDb", -9.0).v);
    CHECK(up.ok, "mixer.update_send ok");
    auto rt = routingOf(d);
    const json::Value scNow = nodeConn(rt, newSendId);
    CHECK(scNow.isObject() && scNow.find("gainDb") && approx(scNow.find("gainDb")->asDouble(), -9.0, 1e-6),
          "mixer.update_send actualiza conexion");
    auto sg = exec(d, "routing.set_send_gain", Params().str("connectionId", newSendId).num("gainDb", -12.0).v);
    CHECK(sg.ok, "routing.set_send_gain ok");
    CHECK(approx(d.project().findTrack(t1)->sends[0].gainDb, -12.0, 1e-6), "set_send_gain sincroniza legacy");
    auto tg = exec(d, "routing.set_send_gain", Params().str("connectionId", "direct." + std::to_string(t1)).num("gainDb", -6.0).v);
    CHECK(!tg.ok && tg.error.code == "ROUTING_INVALID_FIELD", "set_send_gain sobre direct rechazado");
    auto sm = exec(d, "routing.set_send_mode", Params().str("connectionId", newSendId).str("sendMode", "post_fader").v);
    CHECK(sm.ok && strOf(sm.result.find("connection"), "sendMode") == "post_fader", "set_send_mode post_fader");
    auto uc = exec(d, "routing.update_connection", Params().str("connectionId", newSendId).boolean("enabled", false).v);
    CHECK(uc.ok && boolOf(uc.result.find("connection"), "enabled", true) == false, "set_connection_enabled false");
    auto rtOff = routingOf(d);
    CHECK(rtOff.find("valid") && rtOff.find("valid")->asBool(), "grafo sigue valido con send deshabilitado");
    auto en = exec(d, "routing.set_connection_enabled", Params().str("connectionId", newSendId).boolean("enabled", true).v);
    CHECK(en.ok && boolOf(en.result.find("connection"), "enabled", false) == true, "re-habilitar conexion");

    auto del = exec(d, "mixer.delete_send", Params().integer("trackId", t1).integer("busTrackId", b1).v);
    CHECK(del.ok, "mixer.delete_send ok");
    CHECK(!hasConnection(d.project(), newSendId) && d.project().findTrack(t1)->sends.empty(),
          "delete_send eliminado en routing y legacy");
    auto miss = exec(d, "mixer.delete_send", Params().integer("trackId", t1).integer("busTrackId", b1).v);
    CHECK(!miss.ok && miss.error.code == "NOT_FOUND", "delete_send inexistente rechazado");
    auto created = exec(d, "mixer.create_send", Params().integer("trackId", t1).integer("busTrackId", b2).num("gainDb", -2.5).v);
    CHECK(created.ok, "mixer.create_send crea conexion routing");
    auto rt2 = routingOf(d);
    CHECK(nodeConn(rt2, "send." + std::to_string(t1) + "." + std::to_string(b2)).isObject(),
          "mixer.create_send converge a send canonico");
    (void)s1; (void)bus2;
}

// ---------------------------------------------------------------------------
// 5. Audio: ganancia, pan, mute, solo y envio pre/post-fader
// ---------------------------------------------------------------------------
static void t05TrackGainPanMuteAudio() {
    g_current = "t05 audio gain/pan/mute";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "Tone", true, 69, 1920, 1920);
    RenderCfg cfg; cfg.endTick = 1920;
    auto base = renderOf(d, cfg);
    CHECK(base.ok && peakOf(base) > 0.05, "render base con senal real");
    const double p0 = peakOf(base);
    auto g = exec(d, "mixer.set_gain_db", Params().integer("trackId", t1).num("gainDb", -6.0).v);
    CHECK(g.ok, "set_gain -6dB");
    auto r1 = renderOf(d, cfg);
    CHECK(approx(peakOf(r1), p0 * 0.501187, 0.02), "-6 dB reduce peak ~0.501");
    auto p = exec(d, "mixer.set_pan", Params().integer("trackId", t1).num("pan", -1.0).v);
    CHECK(p.ok, "set_pan -1");
    auto rPan = renderOf(d, cfg);
    CHECK(peakOf(rPan, 0) > p0 * 0.45 && peakOf(rPan, 1) < 1e-4, "pan -1: izquierda activa, derecha silencio");
    exec(d, "mixer.set_pan", Params().integer("trackId", t1).num("pan", 0.0).v);
    exec(d, "mixer.set_gain_db", Params().integer("trackId", t1).num("gainDb", 0.0).v);
    auto m = exec(d, "mixer.set_mute", Params().integer("trackId", t1).boolean("mute", true).v);
    CHECK(m.ok, "mute");
    auto rMute = renderOf(d, cfg);
    CHECK(rMute.ok && peakOf(rMute) < 1e-6, "mute silencia la pista");
    CHECK(nodeById(routingOf(d), "track." + std::to_string(t1)).find("mute")->asBool(), "nodo routing muestra mute");
    exec(d, "mixer.set_mute", Params().integer("trackId", t1).boolean("mute", false).v);
    auto rBack = renderOf(d, cfg);
    CHECK(approx(peakOf(rBack), p0, 0.01), "unmute restaura senal");
    // Automation de ganancia de pista se conserva y aplica en el render
    auto lane = exec(d, "automation.create", Params().integer("trackId", t1).str("target", "gainDb").v);
    CHECK(lane.ok, "lane gainDb creada");
    int64_t laneId = idOf(lane, "id");
    auto pt = exec(d, "automation.add_point", Params().integer("laneId", laneId).integer("tick", 0).num("value", -12.0).v);
    CHECK(pt.ok, "punto gain -12dB");
    auto rAuto = renderOf(d, cfg);
    CHECK(peakOf(rAuto) < p0 * 0.35, "automatizacion gainDb aplicada en routing");
    exec(d, "automation.delete_lane", Params().integer("laneId", laneId).v, {}, true);
}

static void t06PrePostFaderSendAudio() {
    g_current = "t06 audio pre/post send";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "Src", true, 69, 1920, 1920);
    int64_t b1 = createBus(d, "FxBus");
    RenderCfg cfg; cfg.endTick = 1920;
    // Solo la ruta pista -> bus -> master: eliminar directa de la pista.
    auto disc = exec(d, "routing.disconnect", Params().str("connectionId", "direct." + std::to_string(t1)).v);
    CHECK(disc.ok, "desconectar directa de pista");
    auto sd = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                       .str("targetNodeId", "bus." + std::to_string(b1)).str("kind", "send")
                       .str("sendMode", "pre_fader").num("gainDb", 0.0).v);
    CHECK(sd.ok, "send pre-fader a bus");
    std::string sendId = strOf(sd.result.find("connection"), "id");
    auto base = renderOf(d, cfg);
    CHECK(base.ok && peakOf(base) > 0.05, "senal via send pre-fader");
    const double prefaderPeak = peakOf(base);

    exec(d, "mixer.set_gain_db", Params().integer("trackId", t1).num("gainDb", -24.0).v);
    auto preGain = renderOf(d, cfg);
    CHECK(approx(peakOf(preGain), prefaderPeak, 0.03), "pre-fader ignora fader de pista (-24dB)");

    auto mode = exec(d, "routing.set_send_mode", Params().str("connectionId", sendId).str("sendMode", "post_fader").v);
    CHECK(mode.ok, "cambiar a post-fader");
    auto postGain = renderOf(d, cfg);
    CHECK(peakOf(postGain) < prefaderPeak * 0.15, "post-fader afectado por gain -24dB (~0.063)");
    exec(d, "mixer.set_gain_db", Params().integer("trackId", t1).num("gainDb", 0.0).v);
    auto postBase = renderOf(d, cfg);
    const double postBasePeak = peakOf(postBase);
    CHECK(postBasePeak > 0.0 && postBasePeak < prefaderPeak, "post-fader incluye pan law (menor que pre-fader)");
    exec(d, "routing.set_send_gain", Params().str("connectionId", sendId).num("gainDb", -6.0).v);
    auto postSendGain = renderOf(d, cfg);
    CHECK(approx(peakOf(postSendGain), postBasePeak * 0.501187, 0.025), "ganancia de send -6dB aplicada");
    auto preBack = exec(d, "routing.set_send_mode", Params().str("connectionId", sendId).str("sendMode", "pre_fader").v);
    CHECK(preBack.ok, "volver a pre-fader");
    exec(d, "routing.set_send_gain", Params().str("connectionId", sendId).num("gainDb", 0.0).v);
    // mute de pista silencia tambien el envio (post-mute)
    exec(d, "mixer.set_mute", Params().integer("trackId", t1).boolean("mute", true).v);
    auto muted = renderOf(d, cfg);
    CHECK(peakOf(muted) < 1e-6, "mute de pista silencia la salida del bus");
    exec(d, "mixer.set_mute", Params().integer("trackId", t1).boolean("mute", false).v);
}

// ---------------------------------------------------------------------------
// 6. Bus-to-bus, return y solo/mute de buses
// ---------------------------------------------------------------------------
static void t07BusToBusAndReturnAudio() {
    g_current = "t07 bus-to-bus/return";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "Tone", true, 69, 1920, 1920);
    RenderCfg cfg; cfg.endTick = 1920;
    const double p0 = peakOf(renderOf(d, cfg));
    int64_t b1 = createBus(d, "BusA");
    int64_t b2 = createBus(d, "BusB");
    int64_t ret = createBus(d, "RetA", "routing.create_return");
    auto rt = routingOf(d);
    CHECK(nodeById(rt, "return." + std::to_string(ret)).isObject() &&
              strOf(nodeById(rt, "return." + std::to_string(ret)), "kind") == "return", "nodo return canonico");
    CHECK(nodeConn(rt, "busmaster." + std::to_string(ret)).isObject(), "return conectado a master");

    // pista -> BusA (reemplaza directa), BusA -> BusB (reemplaza directa a master), BusB -> master
    CHECK(exec(d, "routing.disconnect", Params().str("connectionId", "busmaster." + std::to_string(b1)).v).ok,
          "quitar BusA->master");
    CHECK(exec(d, "routing.disconnect", Params().str("connectionId", "direct." + std::to_string(t1)).v).ok,
          "quitar pista->master");
    auto c1 = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                       .str("targetNodeId", "bus." + std::to_string(b1)).str("kind", "direct").boolean("replaceDirect", true).v);
    CHECK(c1.ok, "pista->BusA direct");
    auto c2 = exec(d, "routing.connect", Params().str("sourceNodeId", "bus." + std::to_string(b1))
                       .str("targetNodeId", "bus." + std::to_string(b2)).str("kind", "direct").boolean("replaceDirect", true).v);
    CHECK(c2.ok, "BusA->BusB direct");
    // Cada bus aplica pan law constant-power en centro (-3.01 dB); compensar
    // para aislar la ganancia de la cadena bus-to-bus.
    const double centerComp = 3.0103;
    exec(d, "mixer.set_gain_db", Params().integer("trackId", b1).num("gainDb", centerComp).v);
    exec(d, "mixer.set_gain_db", Params().integer("trackId", b2).num("gainDb", centerComp).v);
    auto chain = renderOf(d, cfg);
    CHECK(approx(peakOf(chain), p0, 0.035), "cadena bus-to-bus conserva senal");
    const double chainPeak = peakOf(chain);

    exec(d, "mixer.set_gain_db", Params().integer("trackId", b2).num("gainDb", centerComp - 6.0).v);
    auto busGain = renderOf(d, cfg);
    CHECK(approx(peakOf(busGain), chainPeak * 0.501187, 0.025), "fader de bus B aplica -6dB");
    exec(d, "mixer.set_gain_db", Params().integer("trackId", b2).num("gainDb", 0.0).v);
    exec(d, "mixer.set_mute", Params().integer("trackId", b2).boolean("mute", true).v);
    CHECK(peakOf(renderOf(d, cfg)) < 1e-6, "mute de bus B silencia cadena");
    exec(d, "mixer.set_mute", Params().integer("trackId", b2).boolean("mute", false).v);

    // Return: pista -> return como send pre-fader, sin directa ni bus A.
    CHECK(exec(d, "routing.disconnect", Params().str("connectionId", "route.1").v).ok, "quitar pista->BusA");
    auto sr = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                       .str("targetNodeId", "return." + std::to_string(ret)).str("kind", "send")
                       .str("sendMode", "pre_fader").num("gainDb", 0.0).v);
    CHECK(sr.ok, "send a return");
    auto viaRet = renderOf(d, cfg);
    CHECK(approx(peakOf(viaRet), p0, 0.035), "senal via return conservada");
    exec(d, "mixer.set_mute", Params().integer("trackId", ret).boolean("mute", true).v);
    CHECK(peakOf(renderOf(d, cfg)) < 1e-6, "mute del return silencia");
    exec(d, "mixer.set_mute", Params().integer("trackId", ret).boolean("mute", false).v);

    // Sin retorno ni directa a master: la pista no suena (no hay ruta implicita)
    CHECK(exec(d, "routing.disconnect", Params().str("connectionId", strOf(sr.result.find("connection"), "id")).v).ok,
          "desconectar send a return");
    auto silent = renderOf(d, cfg);
    CHECK(silent.ok && peakOf(silent) < 1e-6, "sin ruta de salida la pista no suena");
    (void)b2;
}

static void t08SoloSemanticsAudio() {
    g_current = "t08 audio solo/mute buses";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1", true, 69, 1920, 1920);
    int64_t t2 = createMidiTrack(d, "T2", true, 81, 1920, 1920);
    RenderCfg cfg; cfg.endTick = 1920;
    RenderCfg only1 = cfg; only1.onlyTrackId = t1;
    RenderCfg only2 = cfg; only2.onlyTrackId = t2;
    const double p1 = peakOf(renderOf(d, only1));
    const double p2 = peakOf(renderOf(d, only2));
    CHECK(p1 > 0.02 && p2 > 0.02, "ambas pistas suenan");
    const double bothRms = rmsOf(renderOf(d, cfg));
    auto solo = exec(d, "mixer.set_solo", Params().integer("trackId", t1).boolean("solo", true).v);
    CHECK(solo.ok, "solo T1");
    auto rSolo = renderOf(d, cfg);
    CHECK(approx(rmsOf(rSolo), rmsOf(renderOf(d, only1)), 0.03), "solo aisla T1");
    CHECK(!approx(rmsOf(rSolo), bothRms, 0.02), "solo T1 difiere de mezcla completa");
    exec(d, "mixer.set_solo", Params().integer("trackId", t1).boolean("solo", false).v);

    // Bus solo: dos buses, solo B2 => solo suena la cadena de T2
    int64_t b1 = createBus(d, "B1"), b2 = createBus(d, "B2");
    CHECK(exec(d, "routing.disconnect", Params().str("connectionId", "direct." + std::to_string(t1)).v).ok, "quitar direct T1");
    CHECK(exec(d, "routing.disconnect", Params().str("connectionId", "direct." + std::to_string(t2)).v).ok, "quitar direct T2");
    CHECK(exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                   .str("targetNodeId", "bus." + std::to_string(b1)).str("kind", "direct").boolean("replaceDirect", true).v).ok,
          "T1->B1");
    CHECK(exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t2))
                   .str("targetNodeId", "bus." + std::to_string(b2)).str("kind", "direct").boolean("replaceDirect", true).v).ok,
          "T2->B2");
    auto busSolo = exec(d, "mixer.set_solo", Params().integer("trackId", b2).boolean("solo", true).v);
    CHECK(busSolo.ok, "solo B2");
    auto rBusSolo = renderOf(d, cfg);
    exec(d, "mixer.set_solo", Params().integer("trackId", b2).boolean("solo", false).v);
    exec(d, "mixer.set_mute", Params().integer("trackId", t1).boolean("mute", true).v);
    auto rOnlyT2ViaBus = renderOf(d, cfg);
    exec(d, "mixer.set_mute", Params().integer("trackId", t1).boolean("mute", false).v);
    exec(d, "mixer.set_solo", Params().integer("trackId", b2).boolean("solo", true).v);
    CHECK(approx(rmsOf(rBusSolo), rmsOf(rOnlyT2ViaBus), 0.04), "solo de bus filtra buses (solo T2 via B2)");
    // Solo de pista T1 mientras B2 sigue en solo: la pista T1 alimenta B1 no solo => B1 no audible; resultado silencio
    exec(d, "mixer.set_solo", Params().integer("trackId", t1).boolean("solo", true).v);
    auto rMixSolo = renderOf(d, cfg);
    CHECK(rMixSolo.ok && peakOf(rMixSolo) < 1e-6, "solo de pista no fuerza bus no solo");
    exec(d, "mixer.set_solo", Params().integer("trackId", t1).boolean("solo", false).v);
    exec(d, "mixer.set_solo", Params().integer("trackId", b2).boolean("solo", false).v);
}

// ---------------------------------------------------------------------------
// 7. Ciclos: rechazo con cyclePath y desbloqueo al desconectar
// ---------------------------------------------------------------------------
static void t09CycleRejectionWithPathDetails() {
    g_current = "t09 ciclos/path";
    Dispatcher d;
    int64_t b1 = createBus(d, "B1"), b2 = createBus(d, "B2"), b3 = createBus(d, "B3");
    const std::string s1 = "bus." + std::to_string(b1);
    const std::string s2 = "bus." + std::to_string(b2);
    const std::string s3 = "bus." + std::to_string(b3);
    // B1->B2 y B2->B3 (reemplazando busmaster)
    exec(d, "routing.disconnect", Params().str("connectionId", "busmaster." + std::to_string(b1)).v);
    exec(d, "routing.disconnect", Params().str("connectionId", "busmaster." + std::to_string(b2)).v);
    CHECK(exec(d, "routing.connect", Params().str("sourceNodeId", s1).str("targetNodeId", s2)
                   .str("kind", "direct").boolean("replaceDirect", true).v).ok, "B1->B2");
    CHECK(exec(d, "routing.connect", Params().str("sourceNodeId", s2).str("targetNodeId", s3)
                   .str("kind", "direct").boolean("replaceDirect", true).v).ok, "B2->B3");
    const int64_t ver = d.stateVersion();
    auto cyc = exec(d, "routing.connect", Params().str("sourceNodeId", s3).str("targetNodeId", s1)
                        .str("kind", "direct").boolean("replaceDirect", true).str("connectionId", "route.cycle").v);
    CHECK(!cyc.ok && cyc.error.code == "ROUTING_CYCLE_DETECTED", "ciclo de audio rechazado");
    CHECK(cyc.error.details.isObject() && boolOf(cyc.error.details, "projectChanged", true) == false,
          "details ciclo projectChanged=false");
    auto path = strArray(cyc.error.details, "cyclePath");
    CHECK(path.size() >= 4 && path.front() == path.back() && path.front() == s1, "cyclePath incluye nodo repetido");
    CHECK(std::find(path.begin(), path.end(), s2) != path.end() && std::find(path.begin(), path.end(), s3) != path.end(),
          "cyclePath completo B1->B2->B3->B1");
    CHECK(d.stateVersion() == ver && !hasConnection(d.project(), "route.cycle"), "ciclo no altera proyecto ni revision");

    // Un send que cree ciclo tambien se rechaza
    auto cyc2 = exec(d, "routing.connect", Params().str("sourceNodeId", s3).str("targetNodeId", s1)
                         .str("kind", "send").v);
    CHECK(!cyc2.ok && cyc2.error.code == "ROUTING_CYCLE_DETECTED", "ciclo via send rechazado");
    // Conexion deshabilitada no forma ciclo (pero directa deshabilitada permitida)
    auto dis = exec(d, "routing.connect", Params().str("sourceNodeId", s3).str("targetNodeId", s1)
                        .str("kind", "direct").boolean("enabled", false).str("connectionId", "route.dis").v);
    CHECK(dis.ok, "arista deshabilitada no cuenta para ciclo");
    CHECK(validateRoutingGraph(d.project()).valid, "routing valido con arista deshabilitada");
}

static void t10DisconnectUnlocksCycleAndCleanup() {
    g_current = "t10 disconnect/limpieza";
    Dispatcher d;
    int64_t b1 = createBus(d, "B1"), b2 = createBus(d, "B2");
    const std::string s1 = "bus." + std::to_string(b1), s2 = "bus." + std::to_string(b2);
    exec(d, "routing.disconnect", Params().str("connectionId", "busmaster." + std::to_string(b1)).v);
    CHECK(exec(d, "routing.connect", Params().str("sourceNodeId", s1).str("targetNodeId", s2)
                   .str("kind", "direct").boolean("replaceDirect", true).str("connectionId", "route.b12").v).ok, "B1->B2");
    auto cyc = exec(d, "routing.connect", Params().str("sourceNodeId", s2).str("targetNodeId", s1)
                        .str("kind", "direct").boolean("replaceDirect", true).str("connectionId", "route.b21").v);
    CHECK(!cyc.ok && cyc.error.code == "ROUTING_CYCLE_DETECTED", "B2->B1 rechazado");
    auto ok = exec(d, "routing.connect", Params().str("sourceNodeId", s2).str("targetNodeId", s1)
                       .str("kind", "direct").boolean("replaceDirect", true).str("connectionId", "route.b21").v);
    // replaceDirect elimina B2->master, pero B1->B2 y B2->B1 sigue siendo ciclo
    CHECK(!ok.ok && ok.error.code == "ROUTING_CYCLE_DETECTED", "replaceDirect no evita ciclo");
    auto cut = exec(d, "routing.disconnect", Params().str("connectionId", "route.b12").v);
    CHECK(cut.ok && !hasConnection(d.project(), "route.b12"), "desconectar B1->B2");
    auto ok2 = exec(d, "routing.connect", Params().str("sourceNodeId", s2).str("targetNodeId", s1)
                        .str("kind", "direct").boolean("replaceDirect", true).str("connectionId", "route.b21").v);
    CHECK(ok2.ok, "tras desconectar, B2->B1 permitido");
    CHECK(validateRoutingGraph(d.project()).valid, "routing valido tras desbloqueo");
    auto miss = exec(d, "routing.disconnect", Params().str("connectionId", "route.noexiste").v);
    CHECK(!miss.ok && miss.error.code == "NOT_FOUND", "disconnect inexistente NOT_FOUND");
}

// ---------------------------------------------------------------------------
// 8. Sidechain: validacion, compresion real y extraccion pre-fader
// ---------------------------------------------------------------------------
static void t11SidechainValidationRules() {
    g_current = "t11 sidechain/validacion";
    Dispatcher d;
    int64_t s = createMidiTrack(d, "SideSrc", false);
    int64_t t = createMidiTrack(d, "Target", false);
    int64_t eqId = 0, compId = 0;
    auto eq = exec(d, "effects.add", Params().integer("trackId", t).str("kind", "eq").v);
    CHECK(eq.ok, "eq anadido al target"); eqId = idOf(eq);
    auto comp = exec(d, "effects.add", Params().integer("trackId", t).str("kind", "compressor").v);
    CHECK(comp.ok, "compresor anadido al target"); compId = idOf(comp);
    const std::string src = "track." + std::to_string(s), dst = "track." + std::to_string(t);

    auto noEff = exec(d, "routing.connect", Params().str("sourceNodeId", src).str("targetNodeId", dst)
                          .str("kind", "sidechain").integer("targetEffectId", 0).v);
    CHECK(!noEff.ok && noEff.error.code == "ROUTING_SIDECHAIN_TARGET_NOT_FOUND", "sidechain sin efecto rechazado");
    auto badFx = exec(d, "routing.connect", Params().str("sourceNodeId", src).str("targetNodeId", dst)
                          .str("kind", "sidechain").integer("targetEffectId", 9999).v);
    CHECK(!badFx.ok && badFx.error.code == "ROUTING_SIDECHAIN_TARGET_NOT_FOUND", "efecto inexistente rechazado");
    auto nonComp = exec(d, "routing.connect", Params().str("sourceNodeId", src).str("targetNodeId", dst)
                            .str("kind", "sidechain").integer("targetEffectId", eqId).v);
    CHECK(!nonComp.ok && nonComp.error.code == "ROUTING_SIDECHAIN_UNSUPPORTED_TARGET", "solo compressor soportado");
    auto modeBad = exec(d, "routing.connect", Params().str("sourceNodeId", src).str("targetNodeId", dst)
                            .str("kind", "sidechain").integer("targetEffectId", compId).str("sendMode", "pre_fader").v);
    CHECK(!modeBad.ok && modeBad.error.code == "ROUTING_INVALID_SEND_MODE", "sidechain no admite pre_fader");
    auto fromMaster = exec(d, "routing.connect", Params().str("sourceNodeId", "master").str("targetNodeId", dst)
                               .str("kind", "sidechain").integer("targetEffectId", compId).v);
    CHECK(!fromMaster.ok && fromMaster.error.code == "ROUTING_INVALID_SOURCE", "master no origina sidechain");
    auto toMaster = exec(d, "routing.connect", Params().str("sourceNodeId", src).str("targetNodeId", "master")
                             .str("kind", "sidechain").integer("targetEffectId", compId).v);
    CHECK(!toMaster.ok && toMaster.error.code == "ROUTING_SIDECHAIN_UNSUPPORTED_TARGET", "master no admite sidechain");

    auto ok = exec(d, "routing.connect", Params().str("sourceNodeId", src).str("targetNodeId", dst)
                       .str("kind", "sidechain").integer("targetEffectId", compId).v);
    CHECK(ok.ok, "sidechain valido a compressor");
    const std::string scId = strOf(ok.result.find("connection"), "id");
    CHECK(!scId.empty() && hasConnection(d.project(), scId), "conexion sidechain creada con id estable");
    CHECK(d.project().findTrack(t)->effects[1].paramOr("sidechainTrackId", 0) == static_cast<double>(s),
          "proyeccion legacy sidechainTrackId sincronizada");
    int64_t s2 = createMidiTrack(d, "SideSrc2", false);
    auto dup = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(s2))
                        .str("targetNodeId", dst).str("kind", "sidechain").integer("targetEffectId", compId).v);
    CHECK(!dup.ok && dup.error.code == "ROUTING_SIDECHAIN_DUPLICATE_TARGET", "una sola fuente sidechain activa por efecto");
    (void)scId;
}

static void t12SidechainCompressionPreFaderAudio() {
    g_current = "t12 audio sidechain/pre-fader";
    Dispatcher d;
    // Fuente aguda fuerte con EQ +12 (post-FX/pre-fader) como sidechain.
    int64_t src = createMidiTrack(d, "SideSrc", true, 84, 1920, 1920, 127);
    int64_t tgt = createMidiTrack(d, "Target", true, 48, 1920, 1920, 20);
    auto srcEq = exec(d, "effects.add", Params().integer("trackId", src).str("kind", "eq").v);
    CHECK(srcEq.ok, "EQ en fuente sidechain");
    int64_t srcEqId = idOf(srcEq);
    exec(d, "effects.update", Params().integer("trackId", src).integer("effectId", srcEqId)
             .val("params", [] { Params q; q.num("f1", 1046.5).num("g1", 12.0).num("q1", 2.0); return q.v; }()).v);
    auto comp = exec(d, "effects.add", Params().integer("trackId", tgt).str("kind", "compressor").v);
    CHECK(comp.ok, "compresor target");
    int64_t compId = idOf(comp);
    exec(d, "effects.update", Params().integer("trackId", tgt).integer("effectId", compId)
             .val("params", [] { Params q; q.num("thresholdDb", -10.0).num("ratio", 20).num("attackMs", 1)
                                     .num("releaseMs", 50).num("kneeDb", 0).num("makeupDb", 0).num("lookaheadMs", 0); return q.v; }()).v);
    RenderCfg cfg; cfg.endTick = 1920;
    // Fuente sin salida directa (solo sidechain); target audible.
    CHECK(exec(d, "routing.disconnect", Params().str("connectionId", "direct." + std::to_string(src)).v).ok,
          "quitar directa de fuente");
    auto base = renderOf(d, cfg);
    CHECK(base.ok && peakOf(base) > 0.005, "target audible sin sidechain");
    const double basePeak = peakOf(base);
    auto sc = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(src))
                       .str("targetNodeId", "track." + std::to_string(tgt)).str("kind", "sidechain")
                       .integer("targetEffectId", compId).v);
    CHECK(sc.ok, "sidechain conectado");
    auto suppressed = renderOf(d, cfg);
    CHECK(suppressed.ok && peakOf(suppressed) < basePeak * 0.45, "sidechain activa compresor y reduce target (<45%)");

    // Extraccion post-FX/pre-fader: fader de fuente -24dB no cambia la compresion
    exec(d, "mixer.set_gain_db", Params().integer("trackId", src).num("gainDb", -24.0).v);
    auto gainLow = renderOf(d, cfg);
    CHECK(approx(rmsOf(gainLow), rmsOf(suppressed), 0.03), "sidechain es pre-fader: gain fuente no altera GR");
    exec(d, "mixer.set_pan", Params().integer("trackId", src).num("pan", -1.0).v);
    auto panMoved = renderOf(d, cfg);
    CHECK(approx(rmsOf(panMoved), rmsOf(suppressed), 0.03), "sidechain es pre-pan (pre-fader)");
    exec(d, "mixer.set_gain_db", Params().integer("trackId", src).num("gainDb", 0.0).v);
}

// ---------------------------------------------------------------------------
// 9. PDC: alineacion dry/wet, buses y sidechain; introspeccion get_latency
// ---------------------------------------------------------------------------
static void t13PdcAlignsDryAndWetTrack() {
    g_current = "t13 PDC track";
    Dispatcher d;
    int64_t dry = createMidiTrack(d, "Dry", true, 69, 960, 960);
    int64_t wet = createMidiTrack(d, "Wet", true, 69, 960, 960);
    auto comp = exec(d, "effects.add", Params().integer("trackId", wet).str("kind", "compressor").v);
    CHECK(comp.ok, "compresor wet");
    int64_t compId = idOf(comp);
    auto upd = exec(d, "effects.update", Params().integer("trackId", wet).integer("effectId", compId)
                        .val("params", [] { Params q; q.num("lookaheadMs", 50.0).num("thresholdDb", 0.0)
                                              .num("ratio", 1.0).num("kneeDb", 0); return q.v; }()).v);
    CHECK(upd.ok, "compresor lookahead 50ms (2400 samp @48k)");
    exec(d, "mixer.set_pan", Params().integer("trackId", dry).num("pan", -1.0).v);
    exec(d, "mixer.set_pan", Params().integer("trackId", wet).num("pan", 1.0).v);
    RenderCfg cfg; cfg.endTick = 960; // 24000 muestras

    cfg.pdc = false;
    auto noPdc = renderOf(d, cfg);
    CHECK(noPdc.ok, "render sin PDC");
    const int64_t onL0 = onsetSample(noPdc, 0, 0.003), onR0 = onsetSample(noPdc, 1, 0.003);
    CHECK(onL0 >= 0 && onR0 >= 0, "onsets detectados sin PDC");
    CHECK(std::llabs((onR0 - onL0) - 2400) <= 24, "sin PDC wet retrasado ~2400 muestras");

    cfg.pdc = true;
    auto withPdc = renderOf(d, cfg);
    CHECK(withPdc.ok, "render con PDC");
    const int64_t onL1 = onsetSample(withPdc, 0, 0.003), onR1 = onsetSample(withPdc, 1, 0.003);
    CHECK(onL1 >= 0 && onR1 >= 0 && std::llabs(onL1 - onR1) <= 4, "PDC alinea dry y wet (<=4 muestras)");
    CHECK(onL1 >= onL0 + 2000, "PDC retrasa dry para igualar wet");

    auto lat = exec(d, "routing.get_latency", json::Value::object());
    CHECK(lat.ok && intOf(lat.result, "outputLatencySamples") >= 2400, "get_latency output >= 2400");
    CHECK(boolOf(lat.result, "pdcEnabled", false), "get_latency pdcEnabled");
    bool wetHas2400 = false, dryEdgeComp = false;
    for (const auto& n : lat.result.find("nodes")->asArray())
        if (strOf(n, "nodeId") == "track." + std::to_string(wet) && intOf(n, "latencySamples") == 2400) wetHas2400 = true;
    for (const auto& c : lat.result.find("connections")->asArray())
        if (strOf(c, "id") == "direct." + std::to_string(dry) && intOf(c, "compensationDelaySamples") >= 2400) dryEdgeComp = true;
    CHECK(wetHas2400 && dryEdgeComp, "plan expone latencia wet y compensacion en arista dry");
}

static void t14PdcBusChainAndDisabled() {
    g_current = "t14 PDC bus";
    Dispatcher d;
    int64_t dry = createMidiTrack(d, "Dry", true, 69, 960, 960);
    int64_t via = createMidiTrack(d, "ViaBus", true, 69, 960, 960);
    int64_t bus = createBus(d, "LatencyBus");
    auto comp = exec(d, "effects.add", Params().integer("trackId", bus).str("kind", "compressor").v);
    CHECK(comp.ok, "compresor en bus");
    int64_t compId = idOf(comp);
    exec(d, "effects.update", Params().integer("trackId", bus).integer("effectId", compId)
             .val("params", [] { Params q; q.num("lookaheadMs", 30.0).num("thresholdDb", 0.0)
                                     .num("ratio", 1.0).num("kneeDb", 0); return q.v; }()).v);
    CHECK(exec(d, "routing.disconnect", Params().str("connectionId", "direct." + std::to_string(via)).v).ok, "quitar direct via");
    CHECK(exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(via))
                   .str("targetNodeId", "bus." + std::to_string(bus)).str("kind", "direct").boolean("replaceDirect", true).v).ok,
          "via->bus");
    exec(d, "mixer.set_pan", Params().integer("trackId", dry).num("pan", -1.0).v);
    exec(d, "mixer.set_pan", Params().integer("trackId", via).num("pan", 1.0).v);
    RenderCfg cfg; cfg.endTick = 960;
    auto r = renderOf(d, cfg);
    const int64_t l = onsetSample(r, 0, 0.003), rr = onsetSample(r, 1, 0.003);
    CHECK(l >= 0 && rr >= 0 && std::llabs(l - rr) <= 4, "PDC alinea ruta con latencia de bus (30ms=1440 samp)");
    auto lat = exec(d, "routing.get_latency", Params().integer("sampleRate", 48000).v);
    CHECK(lat.ok && intOf(lat.result, "outputLatencySamples") >= 1440, "outputLatency incluye bus");
    // pdcEnabled=false en proyecto elimina compensaciones del plan
    auto latOff = exec(d, "routing.inspect", json::Value::object());
    CHECK(latOff.ok && latOff.result.find("plan") && latOff.result.find("plan")->isObject(), "inspect plan");
    Project copy = d.project(); copy.pdcEnabled = false;
    auto plan = daw::audio::compileRoutingPlan(copy, 48000, 512);
    CHECK(plan.ok && plan.outputLatencySamples >= 1440, "plan sin PDC conserva latencia real");
    bool anyComp = false;
    for (const auto& c : plan.graph->connections) if (c.compensationDelaySamples > 0) anyComp = true;
    CHECK(!anyComp, "sin PDC ninguna arista lleva compensacion");
}

static void t15SidechainPdcArrivalAlignment() {
    g_current = "t15 PDC sidechain";
    Dispatcher d;
    int64_t src = createMidiTrack(d, "SideSrc", true, 84, 960, 960);
    int64_t tgt = createMidiTrack(d, "Target", true, 57, 960, 960);
    auto sc = exec(d, "effects.add", Params().integer("trackId", src).str("kind", "compressor").v);
    CHECK(sc.ok, "compresor en fuente (latencia 40ms)");
    int64_t scId = idOf(sc);
    exec(d, "effects.update", Params().integer("trackId", src).integer("effectId", scId)
             .val("params", [] { Params q; q.num("lookaheadMs", 40.0).num("thresholdDb", 0.0)
                                     .num("ratio", 1.0).num("kneeDb", 0); return q.v; }()).v);
    auto comp = exec(d, "effects.add", Params().integer("trackId", tgt).str("kind", "compressor").v);
    CHECK(comp.ok, "compresor target");
    int64_t compId = idOf(comp);
    auto link = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(src))
                         .str("targetNodeId", "track." + std::to_string(tgt)).str("kind", "sidechain")
                         .integer("targetEffectId", compId).v);
    CHECK(link.ok, "sidechain con fuente latente");
    const std::string linkId = strOf(link.result.find("connection"), "id");
    auto lat = exec(d, "routing.get_latency", json::Value::object());
    CHECK(lat.ok, "get_latency ok");
    int64_t tgtIn = -1, srcOut = -1, scComp = -1;
    for (const auto& n : lat.result.find("nodes")->asArray()) {
        if (strOf(n, "nodeId") == "track." + std::to_string(tgt)) tgtIn = intOf(n, "inputArrivalSamples");
        if (strOf(n, "nodeId") == "track." + std::to_string(src)) srcOut = intOf(n, "outputArrivalSamples");
    }
    for (const auto& c : lat.result.find("connections")->asArray())
        if (strOf(c, "id") == linkId)
            scComp = intOf(c, "compensationDelaySamples");
    CHECK(tgtIn >= 1920 && srcOut >= 1920, "inputArrival del target incluye latencia de fuente sidechain (40ms=1920)");
    CHECK(scComp == 0, "sidechain directo no requiere compensacion extra");
    // Con una segunda fuente mas rapida, su arista sidechain se compensa
    int64_t src2 = createMidiTrack(d, "FastSrc", false);
    // No permitido dos fuentes al mismo compresor; usamos segundo compresor en target
    auto comp2 = exec(d, "effects.add", Params().integer("trackId", tgt).str("kind", "compressor").v);
    CHECK(comp2.ok, "segundo compresor target");
    int64_t comp2Id = idOf(comp2);
    auto link2 = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(src2))
                          .str("targetNodeId", "track." + std::to_string(tgt)).str("kind", "sidechain")
                          .integer("targetEffectId", comp2Id).v);
    CHECK(link2.ok, "segunda fuente sidechain a otro compresor");
    const std::string link2Id = strOf(link2.result.find("connection"), "id");
    auto lat2 = exec(d, "routing.get_latency", json::Value::object());
    int64_t fastComp = -1;
    for (const auto& c : lat2.result.find("connections")->asArray())
        if (strOf(c, "id") == link2Id)
            fastComp = intOf(c, "compensationDelaySamples");
    CHECK(fastComp >= 1920, "fuente rapida compensada en arista sidechain para alinear al target");
    // El plan compila y renderiza sin errores con PDC de sidechain
    RenderCfg cfg; cfg.endTick = 960;
    auto r = renderOf(d, cfg);
    CHECK(r.ok && peakOf(r) > 0.005, "render con PDC sidechain ok");
}

// ---------------------------------------------------------------------------
// 10. Formato v8 / v7 auto / migraciones / rechazos
// ---------------------------------------------------------------------------
static fs::path tempPath(const std::string& name) { return g_tmp / name; }
static std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss; ss << in.rdbuf(); return ss.str();
}

static void t16ProjectV8RoundtripAdvanced() {
    g_current = "t16 proyecto v8 roundtrip";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    int64_t t1 = createMidiTrack(d, "Lead", true, 69, 1920, 1920);
    int64_t bus = createBus(d, "BusRet");
    int64_t ret = createBus(d, "Return1", "routing.create_return");
    auto eq = exec(d, "effects.add", Params().integer("trackId", t1).str("kind", "eq").v);
    CHECK(eq.ok, "eq en pista");
    int64_t eqId = idOf(eq);
    exec(d, "effects.update", Params().integer("trackId", t1).integer("effectId", eqId)
             .val("params", [] { Params q; q.num("f1", 440).num("g1", 12).num("q1", 2); return q.v; }()).v);
    auto comp = exec(d, "effects.add", Params().integer("trackId", t1).str("kind", "compressor").v);
    CHECK(comp.ok, "compressor en pista");
    int64_t compId = idOf(comp);
    auto sc = exec(d, "routing.connect", Params().str("sourceNodeId", "bus." + std::to_string(bus))
                       .str("targetNodeId", "track." + std::to_string(t1)).str("kind", "sidechain")
                       .integer("targetEffectId", compId).v);
    CHECK(sc.ok, "sidechain desde bus");
    int64_t bus2 = createBus(d, "BusSend");
    auto sendEnabled = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                                .str("targetNodeId", "bus." + std::to_string(bus2)).str("kind", "send")
                                .str("sendMode", "post_fader").num("gainDb", -2.0).v);
    CHECK(sendEnabled.ok, "send habilitado extra");
    auto send = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                         .str("targetNodeId", "return." + std::to_string(ret)).str("kind", "send")
                         .str("sendMode", "pre_fader").num("gainDb", -4.5).boolean("enabled", false)
                         .str("connectionId", "route.customSend").v);
    CHECK(send.ok, "send pre-fader deshabilitado custom");
    auto md = exec(d, "routing.update_node_metadata", Params().str("nodeId", "track." + std::to_string(t1))
                        .num("x", 123.5).num("y", 77.25).str("color", "#3EC4C4").str("group", "lead").v);
    CHECK(md.ok, "metadata visual de nodo");
    exec(d, "automation.create", Params().integer("trackId", t1).str("target", "fxParam")
             .integer("effectId", eqId).integer("paramId", 1).v);
    const std::string routingBefore = json::stringify(routingGraphToJson(d.project().routing));
    const std::string apiBefore = json::stringify(projectToJson(d.project()));
    RenderCfg cfg; cfg.endTick = 1920;
    auto renderBefore = renderOf(d, cfg);

    fs::path f = tempPath("advanced_v8.daw.json");
    auto sv = exec(d, "project.save", Params().str("path", f.generic_string()).boolean("pretty", true).v);
    CHECK(sv.ok && sv.result.find("formatVersion") && sv.result.find("formatVersion")->asInt() == 8,
          "proyecto avanzado se guarda v8");
    auto parsed = json::parse(readFile(f));
    CHECK(parsed.value.has_value(), "v8 JSON parseable");
    if (parsed.value) {
        const auto& doc = *parsed.value;
        CHECK(intOf(doc, "formatVersion") == 8, "documento formatVersion 8");
        const json::Value* pj = doc.find("project");
        CHECK(pj && pj->find("routing") && pj->find("routing")->isObject(), "v8 incluye routing");
        const json::Value* tracks = pj ? pj->find("tracks") : nullptr;
        bool anySends = false, anySidechainParam = false;
        if (tracks && tracks->isArray()) {
            for (const auto& t : tracks->asArray()) {
                if (t.find("sends")) anySends = true;
                const json::Value* effs = t.find("effects");
                if (effs && effs->isArray()) for (const auto& ef : effs->asArray()) {
                    const json::Value* pr = ef.find("params");
                    if (pr && pr->isArray()) for (const auto& kv : pr->asArray()) {
                        if (strOf(kv, "name") == "sidechainTrackId" || strOf(kv, "id") == "sidechainTrackId")
                            anySidechainParam = true;
                        const json::Value* k = kv.isObject() ? kv.find("key") : nullptr;
                        if (k && k->isString() && k->asString() == "sidechainTrackId") anySidechainParam = true;
                    }
                }
            }
        }
        CHECK(!anySends, "v8 omite tracks[].sends (sin duplicar estado editable)");
        CHECK(!anySidechainParam, "v8 omite sidechainTrackId en params");
        const std::string raw = readFile(f);
        CHECK(raw.find("sidechainTrackId") == std::string::npos, "v8 persistido sin cadena sidechainTrackId duplicada");
    }
    Dispatcher d2;
    d2.allowDir(g_tmp.string());
    auto ld = exec(d2, "project.load", Params().str("path", f.generic_string()).v);
    CHECK(ld.ok, "carga v8 ok");
    CHECK(json::stringify(routingGraphToJson(d2.project().routing)) == routingBefore, "routing v8 identico tras roundtrip");
    CHECK(validateRoutingGraph(d2.project()).valid, "routing recargado valido");
    if (!d2.project().findTrack(t1)) { CHECK(false, "pista t1 ausente tras load v8"); return; }
    const auto& t1r = *d2.project().findTrack(t1);
    CHECK(t1r.instrument.has_value() && t1r.effects.size() == 2, "instrumento y efectos preservados");
    CHECK(t1r.effects[0].paramOr("g1", 0) == 12.0 && t1r.effects[1].paramOr("sidechainTrackId", 0) == static_cast<double>(bus),
          "parametros de efectos y proyeccion sidechain preservados");
    CHECK(d2.project().automationLanes.size() == 1 && d2.project().automationLanes[0].target == "fxParam",
          "automatizacion preservada");
    const auto* rn = findRoutingNode(d2.project().routing, "track." + std::to_string(t1));
    CHECK(rn && rn->metadata.find("ui") && approx(rn->metadata.find("ui")->find("x")->asDouble(), 123.5, 1e-9),
          "metadatos visuales preservados en v8");
    auto renderAfter = renderOf(d2, cfg);
    CHECK(approx(peakOf(renderAfter), peakOf(renderBefore), 1e-6) && approx(rmsOf(renderAfter), rmsOf(renderBefore), 1e-6),
          "render offline identico antes/despues de roundtrip v8");
    auto pg = exec(d2, "project.get", json::Value::object());
    CHECK(pg.ok && pg.result.find("routing") && pg.result.find("tracks")->asArray().size() >= 3,
          "project.get API expone routing y pistas");
    const auto& t1api = pg.result.find("tracks")->asArray();
    bool apiSendProjection = false;
    for (const auto& t : t1api) if (intOf(t, "id") == t1 && t.find("sends") && t.find("sends")->asArray().size() >= 1) apiSendProjection = true;
    CHECK(apiSendProjection, "project.get API mantiene proyeccion legacy sends");
    (void)apiBefore;
}

static void t17AutoWriterV7AndExplicitVersions() {
    g_current = "t17 v7 auto/explicito";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    int64_t t1 = createMidiTrack(d, "Simple", true, 69, 1920, 1920);
    int64_t bus = createBus(d, "SimpleBus");
    int64_t sideSrc = createMidiTrack(d, "SideSrc", false);
    auto send = exec(d, "mixer.create_send", Params().integer("trackId", t1).integer("busTrackId", bus).num("gainDb", -3.0).v);
    CHECK(send.ok, "send legacy simple");
    auto comp = exec(d, "effects.add", Params().integer("trackId", t1).str("kind", "compressor").v);
    CHECK(comp.ok, "compressor");
    int64_t compId = idOf(comp);
    auto side = exec(d, "effects.update", Params().integer("trackId", t1).integer("effectId", compId)
                         .val("params", [&] { Params q; q.integer("sidechainTrackId", sideSrc); return q.v; }()).v);
    CHECK(side.ok, "sidechain legacy via effects.update");
    CHECK(routingIsV7Representable(d.project()), "proyecto legacy simple es v7 representable");
    fs::path f7 = tempPath("simple_v7.daw.json");
    auto sv = exec(d, "project.save", Params().str("path", f7.generic_string()).v);
    CHECK(sv.ok && intOf(sv.result, "formatVersion") == 7, "auto writer elige v7");
    auto pdoc = json::parse(readFile(f7));
    CHECK(pdoc.value && intOf(*pdoc.value, "formatVersion") == 7, "archivo v7");
    CHECK(pdoc.value && pdoc.value->find("project")->find("routing") == nullptr, "v7 sin routing explicito");
    fs::path f8 = tempPath("simple_explicit_v8.daw.json");
    auto sv8 = exec(d, "project.save", Params().str("path", f8.generic_string()).integer("formatVersion", 8).v);
    CHECK(sv8.ok && intOf(sv8.result, "formatVersion") == 8, "explicito v8 sobre proyecto simple");
    // cargar v8 explicito y v7 -> mismo routing canonico
    Dispatcher d7, d8;
    d7.allowDir(g_tmp.string()); d8.allowDir(g_tmp.string());
    CHECK(exec(d7, "project.load", Params().str("path", f7.generic_string()).v).ok, "cargar v7");
    CHECK(exec(d8, "project.load", Params().str("path", f8.generic_string()).v).ok, "cargar v8");
    CHECK(sortedRoutingKey(d7.project()) == sortedRoutingKey(d8.project()),
          "v7 y v8 convergen al mismo routing canonico (orden canonico)");
    CHECK(validateRoutingGraph(d7.project()).valid && validateRoutingGraph(d8.project()).valid, "ambos validos");
    CHECK(d7.project().findTrack(t1) != nullptr && d7.project().findTrack(t1)->sends.size() == 1 &&
              d7.project().findTrack(t1)->effects[0].paramOr("sidechainTrackId", 0) == static_cast<double>(sideSrc),
          "v7 conserva proyecciones legacy");

    // avanzado: rechazo explicito v7 sin perdida
    exec(d, "routing.create_return", Params().str("name", "Ret").v);
    fs::path bad7 = tempPath("advanced_force_v7.daw.json");
    auto bad = exec(d, "project.save", Params().str("path", bad7.generic_string()).integer("formatVersion", 7).v);
    CHECK(!bad.ok && bad.error.code == "UNSUPPORTED" && bad.error.field == "formatVersion", "v7 forzado con Return rechazado");
    CHECK(!fs::exists(bad7), "no se escribe archivo v7 con perdida");
    auto badv = exec(d, "project.save", Params().str("path", (g_tmp / "x.daw.json").generic_string()).integer("formatVersion", 6).v);
    CHECK(!badv.ok && badv.error.code == "VALIDATION_OUT_OF_RANGE", "formatVersion distinta de 7/8 rechazada");
    // deshabilitar conexion -> v8 automatico
    auto dis = exec(d, "routing.set_connection_enabled", Params().str("connectionId", "direct." + std::to_string(t1))
                        .boolean("enabled", false).v);
    CHECK(dis.ok && !routingIsV7Representable(d.project()), "conexion deshabilitada no es v7");
    // quitar return no es posible via routing.delete; usar proyecto nuevo para enviar disabled simple
    Dispatcher d3;
    d3.allowDir(g_tmp.string());
    createMidiTrack(d3, "S", false);
    auto en = exec(d3, "routing.set_connection_enabled", Params().str("connectionId", "direct.2").boolean("enabled", false).v);
    if (en.ok) {
        CHECK(!routingIsV7Representable(d3.project()), "direct deshabilitada exige v8");
        fs::path f3 = tempPath("disabled_v8.daw.json");
        auto sv3 = exec(d3, "project.save", Params().str("path", f3.generic_string()).v);
        CHECK(sv3.ok && intOf(sv3.result, "formatVersion") == 8, "direct deshabilitada escribe v8");
    }
}

static void t18LegacyV7AndV1MigrationDeterministic() {
    g_current = "t18 migracion v7/v1";
    // v1 minimo (sin routing, sin sends) -> migra a routing canonico.
    const std::string v1json = R"({
      "formatVersion": 1,
      "project": {"id":1,"name":"V1","nextId":3,"tempoBpm":120,"timeSignature":{"numerator":4,"denominator":4},
        "sampleRate":48000,"ppq":960,
        "tracks":[{"id":2,"name":"Old","kind":"midi","color":"#FF8F2B","gainDb":0,"pan":0,"mute":false,"solo":false,
          "midiClips":[],"audioClips":[]}],
        "markers":[]}
    })";
    auto parsedV1 = json::parse(v1json);
    CHECK(parsedV1.value.has_value(), "v1 fixture parseable");
    Project p1;
    auto err = projectFromDocumentJson(*parsedV1.value, p1);
    CHECK(!err.has_value(), "v1 documento migrado");
    CHECK(validateRoutingGraph(p1).valid, "routing migrado v1 valido");
    CHECK(findRoutingNode(p1.routing, "master") && findRoutingNode(p1.routing, "track.2"), "nodos canonicos v1");
    CHECK(hasConnection(p1, "direct.2"), "directa canonica v1");
    CHECK(p1.sampleRate == 48000 && p1.tracks.size() == 1 && p1.tracks[0].name == "Old", "contenido v1 preservado");

    // v7 con send legacy y sidechainTrackId (creado por Dispatcher y forzado v7)
    Dispatcher d;
    d.allowDir(g_tmp.string());
    int64_t t1 = createMidiTrack(d, "Lead", true, 69, 1920, 1920);
    int64_t bus = createBus(d, "FxBus");
    int64_t sideSrc = createMidiTrack(d, "SideSrc", false);
    CHECK(exec(d, "mixer.create_send", Params().integer("trackId", t1).integer("busTrackId", bus).num("gainDb", -6.5).v).ok,
          "send legacy para v7");
    auto comp = exec(d, "effects.add", Params().integer("trackId", t1).str("kind", "compressor").v);
    int64_t compId = idOf(comp);
    CHECK(exec(d, "effects.update", Params().integer("trackId", t1).integer("effectId", compId)
                   .val("params", [&] { Params q; q.integer("sidechainTrackId", sideSrc); return q.v; }()).v).ok,
          "sidechain legacy para v7");
    fs::path f7 = tempPath("legacy_v7.daw.json");
    auto sv = exec(d, "project.save", Params().str("path", f7.generic_string()).integer("formatVersion", 7).v);
    CHECK(sv.ok, "v7 legacy guardado");
    const std::string v7raw = readFile(f7);
    CHECK(v7raw.find("send") != std::string::npos && v7raw.find("sidechainTrackId") != std::string::npos,
          "v7 legacy contiene campos legacy");
    Dispatcher m1, m2;
    m1.allowDir(g_tmp.string()); m2.allowDir(g_tmp.string());
    CHECK(exec(m1, "project.load", Params().str("path", f7.generic_string()).v).ok, "migracion v7 #1");
    CHECK(exec(m2, "project.load", Params().str("path", f7.generic_string()).v).ok, "migracion v7 #2");
    const std::string r1 = json::stringify(routingGraphToJson(m1.project().routing));
    const std::string r2 = json::stringify(routingGraphToJson(m2.project().routing));
    CHECK(r1 == r2, "migracion v7 determinista");
    CHECK(hasConnection(m1.project(), "direct." + std::to_string(t1)) &&
              hasConnection(m1.project(), "send." + std::to_string(t1) + "." + std::to_string(bus)) &&
              hasConnection(m1.project(), "sidechain." + std::to_string(sideSrc) + "." + std::to_string(t1) + "." + std::to_string(compId)) &&
              hasConnection(m1.project(), "busmaster." + std::to_string(bus)),
          "conexiones canonicas migradas desde v7");
    auto send = findRoutingConnection(m1.project().routing, "send." + std::to_string(t1) + "." + std::to_string(bus));
    CHECK(send && approx(send->gainDb, -6.5, 1e-6) && send->kind == RoutingConnectionKind::Send, "send legacy preserva gain/kind");
    const auto* sc = findRoutingConnection(m1.project().routing, "sidechain." + std::to_string(sideSrc) + "." + std::to_string(t1) + "." + std::to_string(compId));
    CHECK(sc && sc->targetEffectId == compId && sc->kind == RoutingConnectionKind::Sidechain, "sidechain legacy preservado");
    CHECK(validateRoutingGraph(m1.project()).valid, "routing migrado v7 valido");
    CHECK(routingIsV7Representable(m1.project()), "proyecto migrado sigue siendo v7 representable");
    fs::path re = tempPath("legacy_v7_resave.daw.json");
    auto sv2 = exec(m1, "project.save", Params().str("path", re.generic_string()).v);
    CHECK(sv2.ok && intOf(sv2.result, "formatVersion") == 7, "re-guardado sin perdida sigue en v7");
}

static void t19V8RejectsDuplicatedLegacyAndMalformed() {
    g_current = "t19 v8 rechazos";
    auto base = json::parse(R"({
      "formatVersion": 8,
      "project": {"id":1,"name":"V8","nextId":3,"tempoBpm":120,"timeSignature":{"numerator":4,"denominator":4},
        "sampleRate":48000,"ppq":960,
        "tracks":[{"id":2,"name":"T","kind":"midi","color":"#FF8F2B","gainDb":0,"pan":0,"mute":false,"solo":false,
          "sends":[{"busTrackId":9,"gainDb":0}],"midiClips":[],"audioClips":[]}],
        "markers":[],"routing":{"schemaVersion":1,"graphId":"project.routing",
          "nodes":[{"id":"master","kind":"master","trackId":0,"metadata":{}},{"id":"track.2","kind":"track","trackId":2,"metadata":{}}],
          "connections":[{"id":"direct.2","source":"track.2","target":"master","kind":"direct","gainDb":0,"enabled":true,"sendMode":"post_fader","targetEffectId":0,"metadata":{}}]}}
    })");
    CHECK(base.value.has_value(), "fixture v8 base parseable");
    Project out;
    auto e1 = projectFromDocumentJson(*base.value, out);
    CHECK(e1.has_value() && e1->code == "PARSE_ERROR" && e1->field == "sends", "v8 rechaza sends duplicados");
    // Quitar sends: debe cargar
    json::Value noSends = *base.value;
    noSends.findMut("project")->findMut("tracks")->asArrayMut()[0].set("sends", json::Value::array());
    CHECK(!projectFromDocumentJson(noSends, out).has_value(), "v8 valido sin sends carga");
    // Efecto con sidechainTrackId duplicado
    json::Value withSc = noSends;
    json::Value effs = json::Value::array();
    json::Value ef = json::Value::object();
    ef.set("id", json::Value::integer(5)); ef.set("kind", json::Value::str("compressor")); ef.set("enabled", json::Value::boolean(true));
    json::Value ep = json::Value::object();
    ep.set("sidechainTrackId", json::Value::number(9));
    ef.set("params", ep);
    effs.push(ef);
    withSc.findMut("project")->findMut("tracks")->asArrayMut()[0].set("effects", effs);
    auto e2 = projectFromDocumentJson(withSc, out);
    CHECK(e2.has_value() && e2->code == "PARSE_ERROR" && e2->field == "sidechainTrackId",
          "v8 rechaza sidechainTrackId duplicado");
    // Falta routing en v8
    json::Value noRouting = noSends;
    auto& pobj = *noRouting.findMut("project");
    // reconstruir sin routing
    json::Value newP = json::Value::object();
    for (const auto& kv : pobj.asObject()) if (kv.first != "routing") newP.set(kv.first, kv.second);
    noRouting.set("project", std::move(newP));
    auto e3 = projectFromDocumentJson(noRouting, out);
    CHECK(e3.has_value() && e3->code == "VALIDATION_MISSING_FIELD" && e3->field == "routing", "v8 exige routing");
    // Routing con nodo duplicado / master ausente / conexion invalida
    Project p = out;
    RoutingGraph g; g.nodes.push_back(RoutingNode{"track.2", RoutingNodeKind::Track, 2, json::Value::object()});
    p.routing = g;
    auto vr = validateRoutingGraph(p);
    CHECK(!vr.valid && std::any_of(vr.errors.begin(), vr.errors.end(), [](auto& e){ return e.code == "ROUTING_MASTER_MISSING"; }),
          "validacion detecta master ausente");
    RoutingGraph g2 = out.routing;
    g2.nodes.push_back(g2.nodes.back());
    p.routing = g2;
    auto vr2 = validateRoutingGraph(p);
    CHECK(!vr2.valid && std::any_of(vr2.errors.begin(), vr2.errors.end(), [](auto& e){ return e.code == "ROUTING_DUPLICATE_ID"; }),
          "validacion detecta nodo duplicado");
    // routingGraphFromJson rechaza campos desconocidos
    json::Value badRouting = json::Value::object();
    badRouting.set("schemaVersion", json::Value::integer(1));
    badRouting.set("graphId", json::Value::str("project.routing"));
    badRouting.set("nodes", json::Value::array());
    badRouting.set("connections", json::Value::array());
    badRouting.set("extra", json::Value::integer(1));
    Project vp; vp.id = 1; vp.nextId = 2;
    auto gerr = routingGraphFromJson(badRouting, vp, out.routing);
    CHECK(gerr.has_value() && gerr->code == "PARSE_ERROR" && gerr->field == "extra", "routing JSON estricto rechaza campo desconocido");
}

static void t20PreservesInstrumentEffectsPluginsThroughV8() {
    g_current = "t20 preservacion plugins/efectos";
    Project p;
    p.id = 1; p.nextId = 20; p.name = "Preserve";
    Track t; t.id = 2; t.name = "Track"; t.kind = TrackKind::Midi; t.color = "#FF8F2B";
    InstrumentRef ins; ins.kind = "dawai.synth"; ins.preset = "saw"; ins.params = {std::make_pair<uint32_t, double>(1, 1234.0)};
    t.instrument = ins;
    EffectDef eq; eq.id = 3; eq.kind = "eq"; eq.params = {{"f1", 880.0}, {"g1", 4.5}};
    EffectDef clap; clap.id = 4; clap.kind = "clap"; clap.pluginPath = "C:/plugins/test.clap";
    clap.pluginStateBase64 = "c3RhdGU="; clap.pluginParams = {std::make_pair<uint32_t, double>(1, 0.25)};
    t.effects.push_back(eq); t.effects.push_back(clap);
    MidiClip clip; clip.id = 5; clip.name = "Clip"; clip.startTick = 0; clip.lengthTicks = 960;
    MidiNote n; n.id = 6; n.pitch = 60; n.startTick = 0; n.lengthTicks = 480; n.velocity = 100;
    clip.notes.push_back(n); t.midiClips.push_back(clip);
    p.tracks.push_back(t);
    AutomationLane lane; lane.id = 7; lane.trackId = 2; lane.target = "fxParam"; lane.effectId = 3; lane.paramId = 2;
    lane.points.push_back(AutomationPoint{8, 0, 0.5, "linear"});
    p.automationLanes.push_back(lane);
    normalizeRoutingGraph(p); syncLegacyProjectionsFromRouting(p);
    CHECK(validate(p).has_value() == false, "proyecto con plugin/efectos/automatizacion valido");
    auto docOpt = projectDocumentToJsonVersion(p, 8);
    CHECK(docOpt.has_value(), "serializa v8 con plugin");
    Project q;
    auto err = projectFromDocumentJson(*docOpt, q);
    CHECK(!err.has_value(), "parsea v8 con plugin");
    CHECK(q.tracks.size() == 1 && q.tracks[0].instrument && q.tracks[0].instrument->preset == "saw" &&
              q.tracks[0].instrument->params.size() == 1 && q.tracks[0].instrument->params[0].second == 1234.0,
          "instrumento nativo preservado");
    CHECK(q.tracks[0].effects.size() == 2 && q.tracks[0].effects[0].paramOr("g1", 0) == 4.5 &&
              q.tracks[0].effects[1].kind == "clap" && q.tracks[0].effects[1].pluginPath == "C:/plugins/test.clap" &&
              q.tracks[0].effects[1].pluginStateBase64 == "c3RhdGU=" && q.tracks[0].effects[1].pluginParams.size() == 1,
          "efectos y estado de plugin CLAP preservados");
    CHECK(q.tracks[0].midiClips.size() == 1 && q.tracks[0].midiClips[0].notes.size() == 1 &&
              q.tracks[0].midiClips[0].notes[0].pitch == 60, "clips/notas preservados");
    CHECK(q.automationLanes.size() == 1 && q.automationLanes[0].target == "fxParam" &&
              q.automationLanes[0].points.size() == 1, "automatizacion preservada");
}

// ---------------------------------------------------------------------------
// 11. Ciclo de vida de pistas/efectos, metadata visual, undo/batch/permisos
// ---------------------------------------------------------------------------
static void t21TrackLifecycleMaintainsRouting() {
    g_current = "t21 track lifecycle";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1");
    int64_t bus = createBus(d, "B");
    CHECK(exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                   .str("targetNodeId", "bus." + std::to_string(bus)).str("kind", "send").num("gainDb", -3.0).v).ok,
          "send T1->B");
    int64_t srcT = createMidiTrack(d, "Src");
    auto comp = exec(d, "effects.add", Params().integer("trackId", t1).str("kind", "compressor").v);
    int64_t compId = idOf(comp);
    CHECK(exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(srcT))
                   .str("targetNodeId", "track." + std::to_string(t1)).str("kind", "sidechain").integer("targetEffectId", compId).v).ok,
          "sidechain Src->T1");
    auto dup = exec(d, "track.duplicate", Params().integer("trackId", t1).v);
    CHECK(dup.ok, std::string("track.duplicate ok (") + dup.error.code + ": " + dup.error.message + ")");
    int64_t t2 = idOf(dup);
    CHECK(t2 > 0 && t2 != t1, "pista duplicada id nuevo");
    if (t2 <= 0) return;
    CHECK(nodeById(routingOf(d), "track." + std::to_string(t2)).isObject(), "nodo para pista duplicada");
    CHECK(d.project().findTrack(t2) && d.project().findTrack(t2)->sends.size() == 1, "sends duplicados y proyectados");
    CHECK(validateRoutingGraph(d.project()).valid, "routing valido tras duplicar");

    // delete pista t2 con send/efectos/sidechain (confirm)
    auto del = exec(d, "track.delete", Params().integer("trackId", t2).v, {}, true);
    CHECK(del.ok, "track.delete duplicada confirmado");
    CHECK(findRoutingNode(d.project().routing, "track." + std::to_string(t2)) == nullptr, "nodo track eliminado");
    CHECK(!findRoutingNodeByTrackId(d.project().routing, t2), "sin referencia a pista borrada");
    for (const auto& c : d.project().routing.connections) {
        CHECK(c.sourceNodeId.find("." + std::to_string(t2)) == std::string::npos ||
                  c.sourceNodeId.rfind("sidechain.", 0) != 0, "sin conexion colgante tras delete");
    }
    CHECK(validateRoutingGraph(d.project()).valid, "routing valido tras delete");
    auto undo = exec(d, "history.undo", json::Value::object());
    CHECK(undo.ok, "undo delete");
    CHECK(findRoutingNode(d.project().routing, "track." + std::to_string(t2)) != nullptr &&
              d.project().findTrack(t2) != nullptr, "undo restaura pista y nodo");
    CHECK(validateRoutingGraph(d.project()).valid, "routing valido tras undo");
    auto redo = exec(d, "history.redo", json::Value::object());
    CHECK(redo.ok && d.project().findTrack(t2) == nullptr, "redo vuelve a eliminar");
    CHECK(validateRoutingGraph(d.project()).valid, "routing valido tras redo");
}

static void t22EffectsSidechainLegacyCommandsConverge() {
    g_current = "t22 effects sidechain legacy";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "Src"), t2 = createMidiTrack(d, "Dst");
    auto comp = exec(d, "effects.add", Params().integer("trackId", t2).str("kind", "compressor").v);
    int64_t compId = idOf(comp);
    auto up = exec(d, "effects.update", Params().integer("trackId", t2).integer("effectId", compId)
                       .val("params", [&] { Params q; q.integer("sidechainTrackId", t1); return q.v; }()).v);
    CHECK(up.ok, "effects.update sidechainTrackId crea arista");
    CHECK(hasConnection(d.project(), "sidechain." + std::to_string(t1) + "." + std::to_string(t2) + "." + std::to_string(compId)),
          "arista sidechain canonica creada");
    CHECK(validateRoutingGraph(d.project()).valid, "valido tras sidechain legacy");
    auto clear = exec(d, "effects.update", Params().integer("trackId", t2).integer("effectId", compId)
                          .val("params", [&] { Params q; q.integer("sidechainTrackId", 0); return q.v; }()).v);
    CHECK(clear.ok, "sidechainTrackId 0 elimina arista");
    CHECK(!hasConnection(d.project(), "sidechain." + std::to_string(t1) + "." + std::to_string(t2) + "." + std::to_string(compId)),
          "arista sidechain eliminada");
    auto setAgain = exec(d, "effects.update", Params().integer("trackId", t2).integer("effectId", compId)
                             .val("params", [&] { Params q; q.integer("sidechainTrackId", t1); return q.v; }()).v);
    CHECK(setAgain.ok, "re-set sidechain");
    auto rm = exec(d, "effects.remove", Params().integer("trackId", t2).integer("effectId", compId).v, {}, true);
    CHECK(rm.ok, "effects.remove confirmado");
    CHECK(!hasConnection(d.project(), "sidechain." + std::to_string(t1) + "." + std::to_string(t2) + "." + std::to_string(compId)),
          "effects.remove limpia arista sidechain");
    CHECK(validateRoutingGraph(d.project()).valid, "routing valido tras effects.remove");
}

static void t23VisualOnlyMetadataSkipsPublish() {
    g_current = "t23 metadata visual-only";
    Dispatcher d;
    int publishCalls = 0;
    d.transport.publish = [&](const Project&) -> std::optional<std::string> { ++publishCalls; return std::nullopt; };
    int64_t t1 = createMidiTrack(d, "T1");
    int64_t b1 = createBus(d, "B1");
    publishCalls = 0;
    const int64_t ver0 = d.stateVersion();
    const size_t undo0 = d.undoDepth();
    auto md2 = exec(d, "routing.update_node_metadata", Params().str("nodeId", "track." + std::to_string(t1))
                         .num("x", 45.5).num("y", 60.25).str("color", "#3EC4C4").str("group", "g1").v);
    CHECK(md2.ok && boolOf(md2.result, "visualOnly", false), "metadata actualizada visualOnly=true");
    CHECK(publishCalls == 0, "metadata visual NO publica al motor");
    CHECK(d.stateVersion() == ver0 + 1 && d.undoDepth() == undo0 + 1, "metadata incrementa revision y undo");
    const auto* rn = findRoutingNode(d.project().routing, "track." + std::to_string(t1));
    CHECK(rn && rn->metadata.find("ui") && approx(rn->metadata.find("ui")->find("x")->asDouble(), 45.5, 1e-9), "x persistido");
    // batch solo metadata -> no publish, un solo undo
    const int64_t verB = d.stateVersion();
    const size_t undoB = d.undoDepth();
    json::Value cmds = json::Value::array();
    for (int i = 0; i < 3; ++i) {
        json::Value c = json::Value::object();
        c.set("command", json::Value::str("routing.update_node_metadata"));
        c.set("params", Params().str("nodeId", "track." + std::to_string(t1)).num("x", 100.0 + i).v);
        cmds.push(c);
    }
    auto batch = exec(d, "system.batch", Params().val("commands", cmds).v);
    CHECK(batch.ok && publishCalls == 0, "batch solo metadata visual no publica");
    CHECK(d.stateVersion() == verB + 1 && d.undoDepth() == undoB + 1, "batch metadata suma 1 revision/undo");
    // batch mixto -> si publica
    json::Value cmds2 = json::Value::array();
    json::Value c1 = json::Value::object(); c1.set("command", json::Value::str("routing.update_node_metadata"));
    c1.set("params", Params().str("nodeId", "track." + std::to_string(t1)).num("x", 200.0).v);
    json::Value c2 = json::Value::object(); c2.set("command", json::Value::str("routing.update_node_metadata"));
    c2.set("params", Params().str("nodeId", "bus." + std::to_string(b1)).num("y", 200.0).v);
    cmds2.push(c1); cmds2.push(c2);
    // anadir comando no visual (mixer.set_gain_db)
    json::Value c3 = json::Value::object(); c3.set("command", json::Value::str("mixer.set_gain_db"));
    c3.set("params", Params().integer("trackId", t1).num("gainDb", -1.0).v);
    cmds2.push(c3);
    auto batch2 = exec(d, "system.batch", Params().val("commands", cmds2).v);
    CHECK(batch2.ok && publishCalls == 1, "batch mixto si publica");
    // metadata invalida: NaN / string huge? x NaN -> out of range
    Params bad; bad.str("nodeId", "track." + std::to_string(t1));
    bad.v.set("x", json::Value::number(std::numeric_limits<double>::quiet_NaN()));
    auto rbad = exec(d, "routing.update_node_metadata", bad.v);
    CHECK(!rbad.ok && rbad.error.code == "VALIDATION_OUT_OF_RANGE", "metadata NaN rechazada");
}

static void t24UndoRedoRestoresRoutingAndProjections() {
    g_current = "t24 undo/redo routing";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1");
    int64_t bus = createBus(d, "Bus");
    const std::string before = json::stringify(routingGraphToJson(d.project().routing));
    const std::string beforeLegacy = json::stringify(projectToJson(d.project()));
    const int64_t ver0 = d.stateVersion();
    CHECK(exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                   .str("targetNodeId", "bus." + std::to_string(bus)).str("kind", "send").num("gainDb", -6.0)
                   .str("sendMode", "pre_fader").str("connectionId", "send.t1.b").v).ok, "send creado");
    const std::string after = json::stringify(routingGraphToJson(d.project().routing));
    const int64_t ver1 = d.stateVersion();
    auto undo = exec(d, "history.undo", json::Value::object());
    CHECK(undo.ok && d.stateVersion() > ver1, "undo valido e incrementa stateVersion");
    CHECK(json::stringify(routingGraphToJson(d.project().routing)) == before, "undo restaura routing exacto");
    CHECK(json::stringify(projectToJson(d.project())) == beforeLegacy, "undo restaura proyecciones/estado API exacto");
    auto redo = exec(d, "history.redo", json::Value::object());
    CHECK(redo.ok && json::stringify(routingGraphToJson(d.project().routing)) == after,
          "redo restaura routing exacto");
    const int64_t verAfterRedo = d.stateVersion();
    // fallo intermedio no corrompe pila
    auto fail = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                        .str("targetNodeId", "track." + std::to_string(t1)).v);
    CHECK(!fail.ok, "fallo esperado");
    CHECK(json::stringify(routingGraphToJson(d.project().routing)) == after && d.stateVersion() == verAfterRedo,
          "fallo no altera estado");
    (void)ver0;
    auto undo2 = exec(d, "history.undo", json::Value::object());
    CHECK(undo2.ok && json::stringify(routingGraphToJson(d.project().routing)) == before, "undo tras fallo sigue correcto");
}

static void t25SimulateDoesNotMutateOrPublish() {
    g_current = "t25 simulate";
    Dispatcher d;
    int publishCalls = 0;
    d.transport.publish = [&](const Project&) -> std::optional<std::string> { ++publishCalls; return std::nullopt; };
    int64_t t1 = createMidiTrack(d, "T1");
    int64_t bus = createBus(d, "Bus");
    publishCalls = 0;
    const int64_t ver = d.stateVersion(); const size_t undo = d.undoDepth();
    const std::string snap = json::stringify(projectToJson(d.project()));
    auto sim = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                        .str("targetNodeId", "bus." + std::to_string(bus)).str("kind", "send").v, {}, false, true);
    CHECK(sim.ok && boolOf(sim.result, "simulated", false), "simulate marca simulated");
    CHECK(d.stateVersion() == ver && d.undoDepth() == undo && publishCalls == 0, "simulate no muta ni publica");
    CHECK(json::stringify(projectToJson(d.project())) == snap, "simulate no altera proyecto");
    auto simBad = exec(d, "routing.connect", Params().str("sourceNodeId", "nope").str("targetNodeId", "master").v, {}, false, true);
    CHECK(!simBad.ok && simBad.error.code == "ROUTING_INVALID_REFERENCE", "simulate tambien valida");
    auto simDel = exec(d, "routing.disconnect", Params().str("connectionId", "direct." + std::to_string(t1)).v, {}, false, true);
    CHECK(simDel.ok && boolOf(simDel.result, "simulated", false) && hasConnection(d.project(), "direct." + std::to_string(t1)),
          "simulate disconnect no borra");
}

static void t26BatchAtomicSingleRevisionAndRollback() {
    g_current = "t26 batch atomico";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1");
    const int64_t ver0 = d.stateVersion(); const size_t undo0 = d.undoDepth();
    json::Value cmds = json::Value::array();
    auto add = [&](const char* cmd, json::Value p) { json::Value c = json::Value::object(); c.set("command", json::Value::str(cmd)); c.set("params", std::move(p)); cmds.push(c); };
    add("routing.create_bus", Params().str("name", "BatchBus").v);
    add("routing.create_return", Params().str("name", "BatchRet").v);
    add("routing.create_bus", Params().str("name", "BatchBus2").v);
    auto rb = exec(d, "system.batch", Params().val("commands", cmds).v);
    CHECK(rb.ok && intOf(rb.result, "count") == 3, "batch routing ok");
    CHECK(d.stateVersion() == ver0 + 1 && d.undoDepth() == undo0 + 1, "batch suma una revision y un undo");
    auto rt = routingOf(d);
    CHECK(intOf(rt, "nodeCount") == 5 && intOf(rt, "connectionCount") == 4, "batch crea nodos/conexiones");
    CHECK(validateRoutingGraph(d.project()).valid, "routing valido tras batch");
    auto undo = exec(d, "history.undo", json::Value::object());
    CHECK(undo.ok && d.project().tracks.size() == 1 && d.project().tracks[0].id == t1, "undo de batch revierte todo");
    CHECK(d.project().routing.nodes.size() == 2 && d.project().routing.connections.size() == 1, "undo batch restaura routing inicial");
    // redo
    CHECK(exec(d, "history.redo", json::Value::object()).ok && d.project().tracks.size() == 4, "redo batch restaura");

    // batch fallido: rollback completo y failedIndex
    const std::string before = json::stringify(projectToJson(d.project()));
    const int64_t ver1 = d.stateVersion(); const size_t undo1 = d.undoDepth();
    const size_t tracksBeforeBad = d.project().tracks.size();
    json::Value bad = json::Value::array();
    auto add2 = [&](const char* cmd, json::Value p) { json::Value c = json::Value::object(); c.set("command", json::Value::str(cmd)); c.set("params", std::move(p)); bad.push(c); };
    add2("routing.update_node_metadata", Params().str("nodeId", "track." + std::to_string(t1)).num("x", 77.0).v);
    add2("routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1)).str("targetNodeId", "track." + std::to_string(t1)).v);
    auto rbad = exec(d, "system.batch", Params().val("commands", bad).v);
    CHECK(!rbad.ok && rbad.failedIndex == 1 && rbad.error.code == "ROUTING_SELF_CONNECTION", "batch fallido reporta failedIndex");
    CHECK(d.stateVersion() == ver1 && d.undoDepth() == undo1 && json::stringify(projectToJson(d.project())) == before,
          "batch fallido rollback exacto");
    // batch con simulate
    json::Value simCmds = json::Value::array();
    json::Value c1 = json::Value::object(); c1.set("command", json::Value::str("routing.create_bus")); c1.set("params", json::Value::object());
    simCmds.push(c1);
    auto rsim = exec(d, "system.batch", Params().val("commands", simCmds).v, {}, false, true);
    CHECK(rsim.ok && boolOf(rsim.result, "simulated", false) && d.project().tracks.size() == tracksBeforeBad, "batch simulate no muta");
}

static void t27PermissionsAndStructuredErrors() {
    g_current = "t27 permisos/errores";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1");
    auto deny = exec(d, "routing.create_bus", Params().str("name", "Nope").v, {"read"});
    CHECK(!deny.ok && deny.error.code == "PERMISSION_DENIED", "create_bus exige edit");
    deny = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                    .str("targetNodeId", "master").v, {"read"});
    CHECK(!deny.ok && deny.error.code == "PERMISSION_DENIED", "connect exige edit");
    auto okRead = exec(d, "routing.describe", json::Value::object(), {"read"});
    CHECK(okRead.ok, "describe permite read");
    auto okVal = exec(d, "routing.validate", json::Value::object(), {"read"});
    CHECK(okVal.ok, "validate permite read");
    auto withEdit = exec(d, "routing.disconnect", Params().str("connectionId", "direct." + std::to_string(t1)).v, {"edit"});
    CHECK(withEdit.ok, "disconnect permitido con edit");
    auto readDisc = exec(d, "routing.disconnect", Params().str("connectionId", "direct." + std::to_string(t1)).v, {"read"});
    CHECK(!readDisc.ok && readDisc.error.code == "PERMISSION_DENIED", "disconnect denegado sin edit");
    // comando inexistente / campo desconocido
    auto unk = exec(d, "routing.inventado", json::Value::object());
    CHECK(!unk.ok && unk.error.code == "UNSUPPORTED", "comando routing inexistente UNSUPPORTED");
    auto field = exec(d, "routing.describe", Params().str("foo", "bar").v);
    CHECK(!field.ok && field.error.code == "VALIDATION_UNKNOWN_FIELD", "campo desconocido rechazado");
    // error de tipo estructurado
    auto type = exec(d, "routing.connect", Params().integer("sourceNodeId", 5).str("targetNodeId", "master").v);
    CHECK(!type.ok && type.error.code == "VALIDATION_INVALID_TYPE" && type.error.field == "sourceNodeId", "tipo invalido");
}

static void t28ChangeSetsReportRoutingEntities() {
    g_current = "t28 changesets routing";
    using namespace daw::core::session;
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1");
    int64_t bus = createBus(d, "Bus");
    Project before = d.project();
    auto mkSend = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                           .str("targetNodeId", "bus." + std::to_string(bus)).str("kind", "send").num("gainDb", -2.0).v);
    CHECK(mkSend.ok, "send creado para diff");
    const std::string sendId = strOf(mkSend.result.find("connection"), "id");
    auto diff = diffProjects(before, d.project());
    CHECK(std::find(diff.topics.begin(), diff.topics.end(), "routing") != diff.topics.end(), "topic routing presente");
    bool foundCreated = false;
    for (const auto& ch : diff.changes.asArray()) {
        if (strOf(ch, "topic") == "routing" && strOf(ch, "entity") == "routing_connection" &&
            strOf(ch, "kind") == "created" && strOf(ch, "routingId") == sendId) {
            foundCreated = strOf(ch.find("data"), "source") == "track." + std::to_string(t1) &&
                           strOf(ch.find("data"), "target") == "bus." + std::to_string(bus) &&
                           approx(ch.find("data")->find("gainDb")->asDouble(), -2.0, 1e-9);
        }
    }
    CHECK(foundCreated, "changeset created routing_connection con data autoritativa");
    before = d.project();
    CHECK(exec(d, "routing.set_send_gain", Params().str("connectionId", sendId).num("gainDb", -8.0).v).ok, "cambio gain send");
    auto diff2 = diffProjects(before, d.project());
    bool foundUpdated = false;
    for (const auto& ch : diff2.changes.asArray())
        if (strOf(ch, "topic") == "routing" && strOf(ch, "entity") == "routing_connection" &&
            strOf(ch, "kind") == "updated" && strOf(ch, "routingId") == sendId &&
            approx(ch.find("data")->find("gainDb")->asDouble(), -8.0, 1e-9)) foundUpdated = true;
    CHECK(foundUpdated, "changeset updated routing_connection");
    before = d.project();
    CHECK(exec(d, "routing.disconnect", Params().str("connectionId", sendId).v).ok, "disconnect send");
    auto diff3 = diffProjects(before, d.project());
    bool foundDeleted = false;
    for (const auto& ch : diff3.changes.asArray())
        if (strOf(ch, "topic") == "routing" && strOf(ch, "entity") == "routing_connection" &&
            strOf(ch, "kind") == "deleted" && strOf(ch, "routingId") == sendId) foundDeleted = true;
    CHECK(foundDeleted, "changeset deleted routing_connection");
    before = d.project();
    CHECK(exec(d, "routing.update_node_metadata", Params().str("nodeId", "track." + std::to_string(t1))
                   .num("x", 10).num("y", 20).v).ok, "metadata visual para diff");
    auto diff4 = diffProjects(before, d.project());
    bool foundNodeUpdated = false;
    for (const auto& ch : diff4.changes.asArray())
        if (strOf(ch, "topic") == "routing" && strOf(ch, "entity") == "routing_node" &&
            strOf(ch, "kind") == "updated" && strOf(ch, "routingId") == "track." + std::to_string(t1) &&
            ch.find("data")->find("metadata")->find("ui")->find("x")->asDouble() == 10.0) foundNodeUpdated = true;
    CHECK(foundNodeUpdated, "changeset updated routing_node con metadata.ui");
    // buildChangeSetJson preserva topics y requiresRefresh=false
    ChangeSetMeta meta; meta.sessionId = "ses"; meta.revision = 5; meta.command = "routing.update_node_metadata";
    json::Value csJson = buildChangeSetJson(diff4, meta);
    CHECK(!boolOf(csJson, "requiresRefresh", true) && csJson.find("changes")->isArray(), "ChangeSet JSON incremental");
}

static void t29SessionRevisionIdempotencyAndSnapshot() {
    g_current = "t29 ProjectSession routing";
    using daw::core::session::ProjectSession;
    using daw::core::session::ProjectSessionConfig;
    using daw::core::session::RequestInput;
    using daw::core::session::ClientIdentity;
    ProjectSessionConfig cfg; cfg.audio = false; cfg.name = "Routing Session";
    ProjectSession session("ses_routing_test", cfg);
    std::string err;
    CHECK(session.start(err), "ProjectSession inicia");
    auto makeId = [](std::vector<std::string> perms) {
        ClientIdentity id; id.sessionId = "ses_routing_test"; id.clientId = "cli_route"; id.label = "route";
        id.profile = "owner"; id.actor = "client:cli_route"; id.permissions = std::move(perms);
        id.canManageSession = true; id.canGrantPaths = true; return id;
    };
    auto submit = [&](const std::string& cmd, json::Value p, const ClientIdentity& id,
                      std::optional<int64_t> exp = std::nullopt, const std::string& opId = "", bool sim = false) {
        RequestInput in; in.identity = id; in.command = cmd; in.params = std::move(p);
        in.expectedRevision = exp; in.opId = opId; in.simulate = sim;
        return session.submit(in);
    };
    ClientIdentity owner = makeId({"read", "edit", "delete", "export", "file"});
    ClientIdentity reader = makeId({"read"});
    auto r0 = submit("track.create", Params().str("kind", "midi").str("name", "T1").v, owner, std::nullopt, "op_r_track1");
    CHECK(r0.ok && r0.revision == 1 && r0.eventSeq >= 1, "track.create en sesion");
    int64_t t1 = r0.result.find("id")->asInt();
    // ChangeSet de routing.describe no muta; create_bus con expectedRevision correcto
    auto r1 = submit("routing.create_bus", Params().str("name", "BusS").v, owner, 1, "op_r_bus1");
    CHECK(r1.ok && r1.revision == 2, "create_bus con expectedRevision=1");
    int64_t bus = r1.result.find("id")->asInt();
    auto events = session.pollEvents(0, 100);
    bool sawRoutingTopic = false, sawBusCreated = false;
    for (const auto& ev : events) {
        if (ev.type != "changeset") continue;
        const auto* chs = ev.changeSet.find("changes");
        if (!chs || !chs->isArray()) continue;
        for (const auto& ch : chs->asArray()) {
            if (strOf(ch, "topic") == "routing") {
                sawRoutingTopic = true;
                if (strOf(ch, "entity") == "routing_node" && strOf(ch, "kind") == "created" &&
                    strOf(ch, "routingId") == "bus." + std::to_string(bus)) sawBusCreated = true;
            }
        }
    }
    CHECK(sawRoutingTopic && sawBusCreated, "changeset de sesion incluye routing_node creado");
    // expectedRevision obsoleta
    auto stale = submit("routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                            .str("targetNodeId", "bus." + std::to_string(bus)).str("kind", "send").v, owner, 1, "op_r_stale");
    CHECK(!stale.ok && stale.error.code == "STALE_REVISION" && stale.revision == 2, "STALE_REVISION rechaza routing.connect");
    // permiso insuficiente en sesion
    auto denied = submit("routing.create_return", Params().str("name", "No").v, reader, 2, "op_r_denied");
    CHECK(!denied.ok && denied.error.code == "PERMISSION_DENIED", "perfil read no puede mutar routing");
    // opId idempotente
    auto okConn = submit("routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                             .str("targetNodeId", "bus." + std::to_string(bus)).str("kind", "send").num("gainDb", -3.0).v,
                         owner, 2, "op_r_send1");
    CHECK(okConn.ok && okConn.revision == 3, "routing.connect ok revision 3");
    const std::string sessSendId = strOf(okConn.result.find("connection"), "id");
    auto replay = submit("routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                             .str("targetNodeId", "bus." + std::to_string(bus)).str("kind", "send").num("gainDb", -3.0).v,
                         owner, 2, "op_r_send1");
    CHECK(replay.ok && replay.idempotentReplay && replay.revision == 3, "replay idempotente de routing.connect");
    auto conflict = submit("routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                               .str("targetNodeId", "bus." + std::to_string(bus)).str("kind", "send").num("gainDb", -6.0).v,
                           owner, 2, "op_r_send1");
    CHECK(!conflict.ok && conflict.error.code == "IDEMPOTENCY_CONFLICT", "mismo opId distinto payload = conflicto");
    // simulate en sesion
    auto sim = submit("routing.set_send_gain", Params().str("connectionId", sessSendId)
                          .num("gainDb", -9.0).v, owner, 3, "op_r_sim", true);
    CHECK(sim.ok && sim.revision == 3 && boolOf(sim.result, "simulated", false), "simulate no incrementa revision de sesion");
    // snapshot incluye routing canonico
    auto snap = session.submitSnapshot(0, 0);
    CHECK(snap.ok && snap.result.find("project") && snap.result.find("project")->find("routing"),
          "snapshot de sesion incluye routing");
    if (snap.ok && snap.result.find("project")) {
        const auto* rt = snap.result.find("project")->find("routing");
        CHECK(rt && rt->find("nodes") && rt->find("nodes")->isArray() && rt->find("nodes")->asArray().size() == 3 &&
                  rt->find("connections") && rt->find("connections")->isArray() && rt->find("connections")->asArray().size() == 3,
              "snapshot routing coherente");
    }
    session.stop();
}

// ---------------------------------------------------------------------------
// 12. RT: cola de parametros calientes, suavizado, medidores y cero allocs
// ---------------------------------------------------------------------------
static void t30WsapiHotPathSimulatedOnBlockRenderer() {
    g_current = "t30 BlockRenderer hot/RT";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1", true, 69, 1920, 1920);
    int64_t bus = createBus(d, "Bus");
    int64_t src = createMidiTrack(d, "Src");
    auto sendRes = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(t1))
                            .str("targetNodeId", "bus." + std::to_string(bus)).str("kind", "send").num("gainDb", -6.0).v);
    CHECK(sendRes.ok, "send para runtime");
    auto comp = exec(d, "effects.add", Params().integer("trackId", t1).str("kind", "compressor").v);
    int64_t compId = idOf(comp);
    auto scRes = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(src))
                          .str("targetNodeId", "track." + std::to_string(t1)).str("kind", "sidechain")
                          .integer("targetEffectId", compId).v);
    CHECK(scRes.ok, "sidechain para runtime");
    Project p = d.project();
    daw::audio::BlockRenderer r;
    std::string err;
    CHECK(r.init(p, 48000, 2, ".", err), "BlockRenderer init routing");
    CHECK(r.routingPlan() != nullptr && r.findTrackIndexById(t1) >= 0, "plan compilado y pista indexada");
    const int trackIdx = r.findTrackIndexById(t1);
    const std::string sendEdgeId = strOf(sendRes.result.find("connection"), "id");
    const std::string scEdgeId = strOf(scRes.result.find("connection"), "id");
    const int sendIdx = r.findRoutingEdgeIndex(sendEdgeId);
    const int scIdx = r.findRoutingEdgeIndex(scEdgeId);
    CHECK(sendIdx >= 0 && scIdx >= 0, "aristas indexadas en runtime");

    std::vector<float> block(512 * 2, 0.0f);
    auto renderOne = [&](int64_t start, int frames) {
        std::fill(block.begin(), block.end(), 0.0f);
        r.renderBlock(block.data(), frames, start);
        double pk = 0.0;
        for (size_t i = 0; i < static_cast<size_t>(frames) * 2; ++i) pk = std::max(pk, std::fabs(static_cast<double>(block[i])));
        return pk;
    };
    double basePeak = 0.0;
    for (int i = 0; i < 8; ++i) basePeak = std::max(basePeak, renderOne(i * 256, 256));
    CHECK(basePeak > 0.01, "renderBlock genera audio real");
    auto levels = r.routingLevels();
    bool nonZeroTrack = false, nonZeroMaster = false;
    for (const auto& l : levels) {
        if (l.nodeId == "master" && l.peakL > 0.001f) nonZeroMaster = true;
        if (l.nodeId == "track." + std::to_string(t1) && l.peakR > 0.001f) nonZeroTrack = true;
    }
    CHECK(levels.size() == 4 && nonZeroMaster && nonZeroTrack, "routingLevels reales por nodo tras render");

    // Hot params con cola SPSC: ganancia de pista, gain de send, pan, master
    std::vector<daw::audio::LiveParamOp> ops;
    ops.push_back({daw::audio::LiveParamOp::TrackGainDb, trackIdx, -24.0});
    ops.push_back({daw::audio::LiveParamOp::EdgeGainDb, sendIdx, -12.0});
    ops.push_back({daw::audio::LiveParamOp::MasterGainDb, 0, -6.0});
    ops.push_back({daw::audio::LiveParamOp::EdgeSendMode, sendIdx, 1.0}); // pre-fader
    CHECK(r.stageLiveOps(ops), "stageLiveOps acepta ops");
    r.seekSample(0);
    // Cero asignaciones durante el bloque RT en estado estacionario (tras drenar cola)
    uint64_t allocsBefore = 0, freesBefore = 0;
    t_allocs = 0; t_frees = 0; t_track = true;
    for (int i = 0; i < 6; ++i) renderOne(i * 256, 256);
    t_track = false;
    allocsBefore = t_allocs; freesBefore = t_frees;
    CHECK(allocsBefore == 0 && freesBefore == 0, "renderBlock RT sin asignaciones ni frees (ruta nativa)");
    CHECK(r.liveParameterOpsApplied() == ops.size(), "ops aplicadas por la cola RT");
    // Tras smoothing de 5ms (240 samp), la ganancia de pista -24dB reduce la salida (solo envia pre-fader, pero master -6 y send -12)
    r.seekSample(0);
    double afterPeak = 0.0;
    for (int i = 0; i < 8; ++i) afterPeak = std::max(afterPeak, renderOne(i * 256, 256));
    CHECK(afterPeak > 0.0 && afterPeak < basePeak, "hot params cambian la mezcla sin reconstruir");
    // Cola llena: rechaza sin bloquear ni asignar
    std::vector<daw::audio::LiveParamOp> many(1100, {daw::audio::LiveParamOp::TrackGainDb, 0, 0.0});
    CHECK(!r.stageLiveOps(many), "stageLiveOps rechaza exceso > capacidad");
}

static void t31CompiledPlanStructureAndRoutingNodesRegistry() {
    g_current = "t31 dawgraph nodos routing";
    daw::graph::NodeRegistry reg;
    size_t total = 0;
    reg.listJson(0, 100, &total);
    CHECK(total >= 27, "registry incluye 27+ tipos nativos con routing.*");
    auto doc = daw::core::routingGraphToGraphDocument([] {
        Project p; p.id = 1; p.nextId = 3; p.name = "Reg";
        Track t; t.id = 2; t.name = "T"; t.kind = TrackKind::Midi; p.tracks.push_back(t);
        normalizeRoutingGraph(p); return p;
    }(), 48000, 512);
    CHECK(doc.has_value() && doc->domain == daw::graph::GraphDomain::Routing, "GraphDocument dominio Routing");
    bool hasTrackType = false, hasMasterType = false;
    for (const auto& n : doc->graph.nodes) {
        if (n.typeId == "routing.track") hasTrackType = true;
        if (n.typeId == "routing.master") hasMasterType = true;
    }
    CHECK(hasTrackType && hasMasterType, "nodos routing.track/routing.master nativos");
    daw::graph::ValidationOptions vo;
    auto vr = daw::graph::validateGraphDocument(*doc, reg, vo);
    CHECK(vr.valid, "dawgraph valida documento routing");
    auto plan = daw::audio::compileRoutingPlan([] {
        Project p; p.id = 1; p.nextId = 3; p.name = "Reg";
        Track t; t.id = 2; t.name = "T"; t.kind = TrackKind::Midi; p.tracks.push_back(t);
        normalizeRoutingGraph(p); return p;
    }(), 48000, 512);
    CHECK(plan.ok && plan.graph && plan.outputLatencySamples == 0, "compileRoutingPlan ok");
    // Hot params diff: solo cambios parametricos son hot; topologia no
    Project before; before.id = 1; before.nextId = 3; before.name = "H";
    Track tt; tt.id = 2; tt.name = "T"; tt.kind = TrackKind::Midi; before.tracks.push_back(tt);
    buildRoutingGraphFromLegacy(before);
    Project after = before;
    after.tracks[0].gainDb = -6.0;
    after.tracks[0].pan = 0.5;
    after.masterGainDb = -3.0;
    std::vector<daw::audio::HotParamChange> ch;
    CHECK(daw::audio::diffHotRoutingParams(before, after, ch) && ch.size() >= 3, "diffHotRoutingParams detecta gain/pan/master");
    Project topo2 = before;
    normalizeRoutingGraph(topo2);
    Track bus; bus.id = 3; bus.name = "B"; bus.kind = TrackKind::Bus; topo2.tracks.push_back(bus);
    normalizeRoutingGraph(topo2);
    CHECK(!daw::audio::diffHotRoutingParams(before, topo2, ch), "cambio de topologia NO es hot");
    Project autoLane = before;
    AutomationLane l; l.id = 9; l.trackId = 2; l.target = "gainDb"; l.points.push_back({10, 0, 0.0, "linear"});
    autoLane.automationLanes.push_back(l);
    CHECK(!daw::audio::diffHotRoutingParams(before, autoLane, ch), "cambio de automatizacion NO es hot");
    Project en = before;
    en.routing.connections[0].enabled = false;
    CHECK(!daw::audio::diffHotRoutingParams(before, en, ch), "enabled de conexion NO es hot (topologia)");
}

static void t32TrackLatencyAndPdcLegacyCoherence() {
    g_current = "t32 Pdc coherencia";
    Project p;
    Track t; t.id = 2; t.name = "T"; t.kind = TrackKind::Midi;
    EffectDef c; c.id = 3; c.kind = "compressor"; c.params = {{"lookaheadMs", 10.0}};
    t.effects.push_back(c);
    p.tracks.push_back(t);
    CHECK(daw::audio::trackLatencySamples(t, 48000) == 480, "trackLatencySamples 10ms=480");
    c.enabled = false; t.effects[0] = c;
    CHECK(daw::audio::trackLatencySamples(t, 48000) == 0, "efecto bypass no cuenta latencia");
    // pdc.get existente sigue respondiendo coherente con proyecto enriquecido
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T", false);
    auto comp = exec(d, "effects.add", Params().integer("trackId", t1).str("kind", "compressor").v);
    int64_t compId = idOf(comp);
    exec(d, "effects.update", Params().integer("trackId", t1).integer("effectId", compId)
             .val("params", [] { Params q; q.num("lookaheadMs", 5.0); return q.v; }()).v);
    auto pdc = exec(d, "pdc.get", json::Value::object());
    CHECK(pdc.ok, "pdc.get sigue funcionando");
    auto lat = exec(d, "routing.get_latency", json::Value::object());
    CHECK(lat.ok && intOf(lat.result, "outputLatencySamples") >= 240, "routing.get_latency coincide en latencia base");
}

// ---------------------------------------------------------------------------
// 13. Compatibilidad de comandos historicos y no regresion de contratos
// ---------------------------------------------------------------------------
static void t33CommandContractsAndHistoricalCompatibility() {
    g_current = "t33 contratos comandos";
    Dispatcher d;
    const auto& specs = d.specs();
    CHECK(specs.size() >= 164 + 16, "specs incluyen routing.* ademas de los 164 historicos");
    std::set<std::string> names;
    for (const auto& s : specs) names.insert(s.name);
    for (const char* n : {"routing.describe", "routing.validate", "routing.list_nodes", "routing.list_connections",
                          "routing.connect", "routing.disconnect", "routing.update_connection",
                          "routing.set_send_gain", "routing.set_send_mode", "routing.set_connection_enabled",
                          "routing.create_bus", "routing.create_return", "routing.update_node_metadata",
                          "routing.inspect", "routing.get_latency", "routing.get_levels"})
        CHECK(names.count(n) == 1, std::string("spec presente: ") + n);
    // routing.list_connections paginacion
    int64_t t1 = createMidiTrack(d, "A"), t2 = createMidiTrack(d, "B");
    auto lc = exec(d, "routing.list_connections", Params().integer("offset", 0).integer("limit", 1).v);
    CHECK(lc.ok && lc.result.find("connections")->asArray().size() == 1 &&
              lc.result.find("nextOffset")->asInt() == 1, "list_connections paginacion");
    auto lcBad = exec(d, "routing.list_connections", Params().integer("offset", -1).v);
    CHECK(!lcBad.ok && lcBad.error.code == "VALIDATION_OUT_OF_RANGE", "offset negativo rechazado");
    // describe con limit excesivo rechazado
    auto dbad = exec(d, "routing.describe", Params().integer("nodeLimit", 9999).v);
    CHECK(!dbad.ok && dbad.error.code == "VALIDATION_OUT_OF_RANGE", "nodeLimit fuera de rango rechazado");
    (void)t2;
}

int main() {
    wchar_t tmpBuf[MAX_PATH + 1] = {};
    DWORD n = GetTempPathW(MAX_PATH, tmpBuf);
    fs::path base = n > 0 ? fs::path(std::wstring(tmpBuf, n)) : fs::temp_directory_path();
    g_tmp = base / ("dawai_routing_tests_" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(g_tmp, ec);
    fs::create_directories(g_tmp, ec);

    t01DescribeBaselineAndPagination();
    t02ConnectRejectsInvalidRefsAndRanges();
    t03SelfAndTrackTargetRejected();
    t04SendRulesAndLegacyConvergence();
    t05TrackGainPanMuteAudio();
    t06PrePostFaderSendAudio();
    t07BusToBusAndReturnAudio();
    t08SoloSemanticsAudio();
    t09CycleRejectionWithPathDetails();
    t10DisconnectUnlocksCycleAndCleanup();
    t11SidechainValidationRules();
    t12SidechainCompressionPreFaderAudio();
    t13PdcAlignsDryAndWetTrack();
    t14PdcBusChainAndDisabled();
    t15SidechainPdcArrivalAlignment();
    t16ProjectV8RoundtripAdvanced();
    t17AutoWriterV7AndExplicitVersions();
    t18LegacyV7AndV1MigrationDeterministic();
    t19V8RejectsDuplicatedLegacyAndMalformed();
    t20PreservesInstrumentEffectsPluginsThroughV8();
    t21TrackLifecycleMaintainsRouting();
    t22EffectsSidechainLegacyCommandsConverge();
    t23VisualOnlyMetadataSkipsPublish();
    t24UndoRedoRestoresRoutingAndProjections();
    t25SimulateDoesNotMutateOrPublish();
    t26BatchAtomicSingleRevisionAndRollback();
    t27PermissionsAndStructuredErrors();
    t28ChangeSetsReportRoutingEntities();
    t29SessionRevisionIdempotencyAndSnapshot();
    t30WsapiHotPathSimulatedOnBlockRenderer();
    t31CompiledPlanStructureAndRoutingNodesRegistry();
    t32TrackLatencyAndPdcLegacyCoherence();
    t33CommandContractsAndHistoricalCompatibility();

    fs::remove_all(g_tmp, ec);
    std::cout << "RESULTADO: " << g_pass << " ok, " << g_fail << " fallos\n";
    return g_fail == 0 ? 0 : 1;
}
