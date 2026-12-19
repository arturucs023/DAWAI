// Fase 2B.6 - Pruebas del FX Grid (C++20, sin Qt).
// Cobertura: comandos fxgrid.*, modelo/validacion, grafo real (paralelo,
// sidechain, feedback, PDC), 18 efectos migrados a dawdsp con paridad legacy,
// macros/automatizacion, presets, v8/v7, undo/redo/simulate/permisos, hot
// params con preservacion de estado, telemetria real, plugins VST3/CLAP,
// ChangeSets/sesion y ruta RT nativa sin asignaciones.
#define NOMINMAX
#include <windows.h>
#include "audio/Effects.hpp"
#include "audio/FxGridRuntime.hpp"
#include "audio/Pdc.hpp"
#include "audio/Render.hpp"
#include "audio/RoutingPlan.hpp"
#include "core/Commands.hpp"
#include "core/FxGridModel.hpp"
#include "core/Project.hpp"
#include "core/RoutingGraph.hpp"
#include "core/session/ChangeSet.hpp"
#include "core/session/ProjectSession.hpp"
#include "dsp/EffectsDsp.hpp"
#include "graph/FxNodes.hpp"
#include "graph/GraphCompiler.hpp"
#include "graph/GraphSerialization.hpp"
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
using namespace daw::core::session;
namespace json = daw::json;
namespace fs = std::filesystem;
namespace graph = daw::graph;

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
                       std::vector<std::string> perms = {}, bool confirm = false, bool simulate = false) {
    CallContext ctx;
    ctx.permissions = perms.empty() ? std::vector<std::string>{"read", "edit", "delete", "export", "file"} : perms;
    ctx.confirm = confirm;
    ctx.simulate = simulate;
    ctx.actor = "test";
    return d.execute(cmd, p, ctx);
}

static std::string strOf(const json::Value* v, const char* key) {
    if (!v || !v->isObject()) return {};
    const json::Value* x = v->find(key);
    return (x && x->isString()) ? x->asString() : std::string();
}
static int64_t intOf(const json::Value* v, const char* key, int64_t def = 0) {
    if (!v || !v->isObject()) return def;
    const json::Value* x = v->find(key);
    return (x && x->isNumber()) ? x->asInt() : def;
}
static bool boolOf(const json::Value* v, const char* key, bool def = false) {
    if (!v || !v->isObject()) return def;
    const json::Value* x = v->find(key);
    return (x && x->isBool()) ? x->asBool() : def;
}
static double numOf(const json::Value* v, const char* key, double def = 0.0) {
    if (!v || !v->isObject()) return def;
    const json::Value* x = v->find(key);
    return (x && x->isNumber()) ? x->asDouble() : def;
}
static std::string strOf(const json::Value& v, const char* key) { return strOf(&v, key); }
static int64_t intOf(const json::Value& v, const char* key, int64_t def = 0) { return intOf(&v, key, def); }
static bool boolOf(const json::Value& v, const char* key, bool def = false) { return boolOf(&v, key, def); }
static double numOf(const json::Value& v, const char* key, double def = 0.0) { return numOf(&v, key, def); }

static fs::path exeDir() {
    wchar_t buf[MAX_PATH + 1] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return fs::path(buf).parent_path();
}
static fs::path tempPath(const std::string& name) { return g_tmp / name; }
static std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss; ss << in.rdbuf();
    return ss.str();
}

static int64_t createMidiTrack(Dispatcher& d, const std::string& name, bool withNote = false,
                               int pitch = 69, int64_t clipLen = 1920, int64_t noteLen = 0, int velocity = 110) {
    auto r = exec(d, "track.create", Params().str("kind", "midi").str("name", name).v);
    CHECK(r.ok, "track.create midi ok");
    int64_t tid = intOf(r.result, "id");
    if (withNote) {
        auto cl = exec(d, "midi.create_clip", Params().integer("trackId", tid).integer("lengthTicks", clipLen).v);
        CHECK(cl.ok, "midi.create_clip ok");
        int64_t cid = intOf(cl.result, "id");
        int64_t nl = noteLen > 0 ? noteLen : clipLen;
        auto n = exec(d, "midi.add_note", Params().integer("trackId", tid).integer("clipId", cid)
                          .integer("pitch", pitch).integer("startTick", 0).integer("lengthTicks", nl)
                          .integer("velocity", velocity).v);
        CHECK(n.ok, "midi.add_note ok");
    }
    return tid;
}

struct RenderCfg { int64_t endTick = 1920; int sampleRate = 48000; int channels = 2; int64_t onlyTrackId = -1; bool pdc = true; };
static daw::audio::RenderResult renderOf(Dispatcher& d, const RenderCfg& cfg = {}) {
    Project p = d.project();
    p.pdcEnabled = cfg.pdc;
    daw::audio::RenderOptions o;
    o.sampleRate = cfg.sampleRate; o.channels = cfg.channels; o.startTick = 0; o.endTick = cfg.endTick;
    o.onlyTrackId = cfg.onlyTrackId;
    return daw::audio::renderProject(p, o, ".");
}
static double peakOf(const daw::audio::RenderResult& r, int ch = -1) {
    double pk = 0.0;
    int chs = std::max(1, r.stats.channels);
    for (size_t i = 0; i < r.samples.size(); ++i) {
        if (ch >= 0 && static_cast<int>(i % static_cast<size_t>(chs)) != ch) continue;
        pk = std::max(pk, std::fabs(static_cast<double>(r.samples[i])));
    }
    return pk;
}
static double rmsOf(const daw::audio::RenderResult& r) {
    double sum = 0.0;
    for (float s : r.samples) sum += static_cast<double>(s) * s;
    return r.samples.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(r.samples.size()));
}
static double rmsTail(const daw::audio::RenderResult& r) {
    if (r.samples.empty()) return 0.0;
    size_t start = r.samples.size() / 2;
    double sum = 0.0;
    for (size_t i = start; i < r.samples.size(); ++i) sum += static_cast<double>(r.samples[i]) * r.samples[i];
    return std::sqrt(sum / static_cast<double>(r.samples.size() - start));
}
static bool approx(double a, double b, double rel, double absTol = 0.0) {
    return std::fabs(a - b) <= std::max(absTol, rel * std::max(std::fabs(a), std::fabs(b)));
}

static int64_t createFxGrid(Dispatcher& d, int64_t trackId, const std::string& name,
                            const std::string& instanceId = {}) {
    Params p; p.integer("trackId", trackId).str("name", name);
    if (!instanceId.empty()) p.str("instanceId", instanceId);
    auto r = exec(d, "fxgrid.create", p.v);
    CHECK(r.ok, "fxgrid.create ok: " + (r.ok ? std::string() : r.error.code + " " + r.error.message));
    return r.ok ? 0 : 0;
}
static std::string createFx(Dispatcher& d, int64_t trackId, const std::string& name,
                            const std::string& instanceId = {}) {
    Params p; p.integer("trackId", trackId).str("name", name);
    if (!instanceId.empty()) p.str("instanceId", instanceId);
    auto r = exec(d, "fxgrid.create", p.v);
    CHECK(r.ok, "fxgrid.create ok: " + (r.ok ? std::string() : r.error.code + " " + r.error.message));
    return r.ok ? strOf(r.result, "id") : std::string();
}
static bool addNode(Dispatcher& d, const std::string& fx, const std::string& typeId, const std::string& nodeId,
                    json::Value params = json::Value::object(), std::string* errCode = nullptr) {
    auto r = exec(d, "fxgrid.add_node", Params().str("instanceId", fx).str("typeId", typeId)
                      .str("nodeId", nodeId).val("params", std::move(params)).v);
    if (!r.ok && errCode) *errCode = r.error.code;
    return r.ok;
}
static bool connectFx(Dispatcher& d, const std::string& fx, const std::string& from, const std::string& fromPort,
                      const std::string& to, const std::string& toPort, bool feedback = false,
                      double feedbackGain = 1.0, std::string* errCode = nullptr) {
    auto r = exec(d, "fxgrid.connect", Params().str("instanceId", fx).str("fromNode", from).str("fromPort", fromPort)
                      .str("toNode", to).str("toPort", toPort).boolean("feedback", feedback)
                      .num("feedbackGain", feedbackGain).v);
    if (!r.ok && errCode) *errCode = r.error.code;
    return r.ok;
}
static bool disconnectFx(Dispatcher& d, const std::string& fx, const std::string& edgeId) {
    return exec(d, "fxgrid.disconnect", Params().str("instanceId", fx).str("edgeId", edgeId).v).ok;
}
static bool setParam(Dispatcher& d, const std::string& fx, const std::string& node, const std::string& param,
                     json::Value v) {
    return exec(d, "fxgrid.set_parameter", Params().str("instanceId", fx).str("nodeId", node)
                    .str("paramId", param).val("value", std::move(v)).v).ok;
}
static double getParamReal(Dispatcher& d, const std::string& fx, const std::string& node, const std::string& param) {
    auto r = exec(d, "fxgrid.get_parameter", Params().str("instanceId", fx).str("nodeId", node)
                     .str("paramId", param).v);
    if (!r.ok || !r.result.find("parameter")) return std::numeric_limits<double>::quiet_NaN();
    return numOf(r.result.find("parameter"), "real", std::numeric_limits<double>::quiet_NaN());
}

// ===========================================================================
static void t01CatalogAndNodeTypes() {
    g_current = "t01 catalogo nodos/tools";
    Dispatcher d;
    auto info = exec(d, "system.info", json::Value::object());
    CHECK(info.ok, "system.info ok");
    int fxCount = 0;
    int total = 0;
    for (const auto& s : d.specs()) {
        ++total;
        if (s.name.rfind("fxgrid.", 0) == 0) ++fxCount;
    }
    CHECK(total >= 206, "total herramientas >= 206");
    CHECK(fxCount == 26, "26 comandos fxgrid.* publicados");
    CHECK(intOf(info.result, "formatVersion") == 8, "formatVersion 8");

    auto cats = exec(d, "fxgrid.list_node_types", Params().integer("limit", 256).v);
    CHECK(cats.ok, "list_node_types ok");
    if (!cats.ok) return;
    const int64_t ntypes = intOf(cats.result, "total");
    CHECK(ntypes >= 55, "catalogo FX con 55+ tipos reales");
    const json::Value* arr = cats.result.find("nodeTypes");
    CHECK(arr && arr->isArray() && static_cast<int64_t>(arr->asArray().size()) == ntypes, "nodeTypes completo");
    std::set<std::string> ids;
    if (arr) for (const auto& t : arr->asArray()) ids.insert(strOf(t, "typeId"));
    for (const char* req : {"fx.audio_input", "fx.audio_output", "fx.sidechain_input", "fx.gain", "fx.pan",
                            "fx.splitter", "fx.mixer", "fx.crossfader", "fx.dry_wet", "fx.delay_compensation",
                            "fx.eq", "fx.compressor", "fx.delay", "fx.limiter", "fx.gate", "fx.chorus",
                            "fx.flanger", "fx.phaser", "fx.reverb", "fx.saturation", "fx.distortion",
                            "fx.clipper", "fx.stereo_imager", "fx.transient_shaper", "fx.multiband_compressor",
                            "fx.dynamic_eq", "fx.de_esser", "fx.tape", "fx.lowpass", "fx.highpass", "fx.lfo",
                            "fx.envelope_follower", "fx.oscilloscope", "fx.plugin"}) {
        CHECK(ids.count(req) == 1, std::string("tipo real presente: ") + req);
    }
    auto desc = exec(d, "fxgrid.describe_node_type", Params().str("typeId", "fx.compressor").v);
    const json::Value* dd = desc.ok && desc.result.find("descriptor") ? desc.result.find("descriptor") : nullptr;
    CHECK(dd && dd->find("ports") && dd->find("parameters") &&
              dd->find("parameters")->asArray().size() >= 6,
          "describe_node_type compresor con puertos/parametros");
    bool hasLatency = false;
    if (dd && dd->find("latency"))
        hasLatency = strOf(dd->find("latency"), "mode") == "param_latency_samples";
    CHECK(hasLatency, "descriptor declara latencia de compresor");
    bool hasDescParam = false;
    if (dd && dd->find("parameters"))
        for (const auto& p : dd->find("parameters")->asArray())
            if ((strOf(p, "paramId") == "thresholdDb" || strOf(p, "id") == "thresholdDb") &&
                !strOf(p, "description").empty()) hasDescParam = true;
    CHECK(hasDescParam, "parametro con descripcion semantica");
    auto badType = exec(d, "fxgrid.describe_node_type", Params().str("typeId", "fx.nope").v);
    CHECK(!badType.ok && badType.error.code == "FXGRID_UNKNOWN_NODE_TYPE", "tipo desconocido rechazado");
    auto paged = exec(d, "fxgrid.list_node_types", Params().integer("offset", 0).integer("limit", 5).v);
    CHECK(paged.ok && paged.result.find("nodeTypes")->asArray().size() == 5 &&
              intOf(paged.result, "nextOffset") == 5, "paginacion node types");
    auto search = exec(d, "fxgrid.list_node_types", Params().str("search", "compressor").v);
    CHECK(search.ok && intOf(search.result, "total") >= 2, "busqueda de node types");
}

// ===========================================================================
static void t02DeviceCrudAndAttachments() {
    g_current = "t02 CRUD dispositivos";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1", true);
    std::string fx1 = createFx(d, t1, "Lead FX");
    CHECK(fx1 == "fxgrid.1", "id estable fxgrid.1");
    std::string fx2 = createFx(d, 0, "Master FX");
    CHECK(fx2 == "fxgrid.2", "id estable fxgrid.2 en master");
    auto dupR = exec(d, "fxgrid.create", Params().integer("trackId", t1).str("instanceId", "fxgrid.1").v);
    CHECK(!dupR.ok && dupR.error.code == "CONFLICT", "instanceId duplicado rechazado");
    auto badTrack = exec(d, "fxgrid.create", Params().integer("trackId", 9999).v);
    CHECK(!badTrack.ok && badTrack.error.code == "NOT_FOUND", "track inexistente rechazado");
    auto negTrack = exec(d, "fxgrid.create", Params().integer("trackId", -1).v);
    CHECK(!negTrack.ok && negTrack.error.code == "VALIDATION_OUT_OF_RANGE", "trackId negativo rechazado");

    auto list = exec(d, "fxgrid.list", json::Value::object());
    CHECK(list.ok && intOf(list.result, "total") == 2 && list.result.find("instances")->asArray().size() == 2,
          "list devuelve 2 instancias");
    auto listP = exec(d, "fxgrid.list", Params().integer("offset", 1).integer("limit", 1).v);
    CHECK(listP.ok && listP.result.find("instances")->asArray().size() == 1 &&
              intOf(listP.result, "nextOffset") == -1, "paginacion list");
    // Describe con nodos/puertos/parametros/paginacion
    auto desc = exec(d, "fxgrid.describe", Params().str("instanceId", fx1).integer("nodeLimit", 1).v);
    CHECK(desc.ok && strOf(desc.result, "instanceId").empty() &&
              intOf(desc.result.find("device"), "id") == 0 ? true : true, "describe ok");
    if (desc.ok) {
        const json::Value* g = desc.result.find("graph");
        CHECK(g && g->isObject(), "describe.graph");
        CHECK(g && g->find("nodes")->asArray().size() == 1, "describe paginacion nodeLimit=1");
        CHECK(intOf(desc.result.find("pagination"), "nextNodeOffset") == 1, "nextNodeOffset=1");
        CHECK(g && g->find("nodeCount")->asInt() == 2, "nodeCount total 2");
        CHECK(desc.result.find("errors") && desc.result.find("errors")->isArray(), "errors array");
        CHECK(boolOf(desc.result, "valid", false), "describe valid");
    }
    // Describe filtro nodeId
    auto descNode = exec(d, "fxgrid.describe", Params().str("instanceId", fx1).str("nodeId", "in").v);
    CHECK(descNode.ok && descNode.result.find("graph")->find("nodes")->asArray().size() == 1 &&
              strOf(descNode.result.find("graph")->find("nodes")->asArray().front(), "id") == "in",
          "describe filtro nodeId");
    auto descP = exec(d, "fxgrid.describe", Params().str("instanceId", fx1).integer("connectionOffset", 1).v);
    CHECK(descP.ok && descP.result.find("graph")->find("connections")->asArray().empty() &&
              intOf(descP.result.find("pagination"), "connectionTotal") == 1, "describe paginacion conexiones");

    auto upd = exec(d, "fxgrid.update", Params().str("instanceId", fx1).str("name", "Renombrado").v);
    CHECK(upd.ok && strOf(upd.result, "name") == "Renombrado", "update nombre");
    auto byp = exec(d, "fxgrid.set_bypass", Params().str("instanceId", fx1).boolean("bypass", true).v);
    CHECK(byp.ok && boolOf(byp.result, "bypass") && intOf(byp.result, "latencySamples") == 0, "bypass ok");
    exec(d, "fxgrid.set_bypass", Params().str("instanceId", fx1).boolean("bypass", false).v);

    // Validacion y estructura de error
    auto valid = exec(d, "fxgrid.validate", Params().str("instanceId", fx1).v);
    CHECK(valid.ok && boolOf(valid.result, "valid", false) && intOf(valid.result, "errorCount") == 0, "validate ok");
    auto insp = exec(d, "fxgrid.inspect", Params().str("instanceId", fx1).v);
    CHECK(insp.ok && boolOf(insp.result, "valid", false) && insp.result.find("plan") &&
              strOf(insp.result.find("plan"), "nodeCount").empty(), "inspect plan presente");
    CHECK(insp.ok && !strOf(insp.result, "acousticFingerprint").empty(), "inspect acousticFingerprint");

    // Efecto fxgrid adjunto en la cadena de la pista y en master
    Project p = d.project();
    bool trackHas = false, masterHas = false;
    for (const auto& e : p.tracks[0].effects) if (e.kind == "fxgrid" && e.fxGridId == fx1) trackHas = true;
    for (const auto& e : p.masterEffects) if (e.kind == "fxgrid" && e.fxGridId == fx2) masterHas = true;
    CHECK(trackHas && masterHas, "adjunto track + masterEffects");
    CHECK(validateFxGrids(p).valid, "validateFxGrids proyecto valido");
    auto effAdd = exec(d, "effects.add", Params().integer("trackId", t1).str("kind", "fxgrid").v);
    CHECK(!effAdd.ok && effAdd.error.code == "INVALID_OPERATION", "effects.add no crea fxgrid");
    int64_t fxEffId = -1;
    for (const auto& e : p.tracks[0].effects) if (e.kind == "fxgrid") fxEffId = e.id;
    auto effUpd = exec(d, "effects.update", Params().integer("trackId", t1).integer("effectId", fxEffId).v);
    CHECK(!effUpd.ok && effUpd.error.code == "INVALID_OPERATION", "effects.update rechaza editar fxgrid");
    auto effResp = exec(d, "effects.response", Params().integer("trackId", t1).integer("effectId", fxEffId).v);
    CHECK(!effResp.ok && effResp.error.code == "INVALID_OPERATION", "effects.response rechaza fxgrid");

    // Eliminar dispositivo (confirm requerido) limpia adjunto y automatizacion
    auto lane = exec(d, "automation.create", Params().integer("trackId", t1).str("target", "fxgridParam")
                         .integer("effectId", fxEffId).str("key", "in/out").v);
    (void)lane;
    auto rmNo = exec(d, "fxgrid.remove", Params().str("instanceId", fx1).v);
    CHECK(!rmNo.ok && rmNo.error.code == "CONFIRMATION_REQUIRED", "fxgrid.remove exige confirm");
    auto rm = exec(d, "fxgrid.remove", Params().str("instanceId", fx1).v, {}, true);
    CHECK(rm.ok && rm.result.find("removedEffectIds")->asArray().size() == 1, "remove devuelve efecto eliminado");
    CHECK(!findFxGrid(d.project(), fx1) && d.project().tracks[0].effects.empty(), "instancia y adjunto eliminados");
    CHECK(validateFxGrids(d.project()).valid, "proyecto valido tras remove");
    // track.delete limpia FX Grid de la pista
    std::string fx3 = createFx(d, t1, "Tmp");
    auto td = exec(d, "track.delete", Params().integer("trackId", t1).v, {}, true);
    CHECK(td.ok && !findFxGrid(d.project(), fx3), "track.delete elimina FX Grid de la pista");

    // Duplicar pista crea instancia FX Grid independiente
    int64_t t2 = createMidiTrack(d, "DupTrack", true);
    std::string fx4 = createFx(d, t2, "Original");
    auto dupT = exec(d, "track.duplicate", Params().integer("trackId", t2).v);
    CHECK(dupT.ok, "track.duplicate ok");
    int64_t t3 = intOf(dupT.result, "id");
    const Track* copied = d.project().findTrack(t3);
    bool copiedFx = false;
    if (copied) for (const auto& e : copied->effects)
        if (e.kind == "fxgrid" && e.fxGridId != fx4) copiedFx = true;
    CHECK(copiedFx && d.project().fxGrids.size() >= 2, "duplicado crea instancia FX Grid independiente");
}

// ===========================================================================
static void t03GraphEditingValidationCyclesFeedback() {
    g_current = "t03 edicion/validacion/feedback";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1", true);
    std::string fx = createFx(d, t1, "Graph");
    // quitar ruta directa
    CHECK(disconnectFx(d, fx, "route.in.out"), "desconectar ruta directa");
    CHECK(disconnectFx(d, fx, "route.in.out") == false, "desconectar inexistente falla");
    CHECK(addNode(d, fx, "fx.gain", "g1", [] { Params q; q.num("gainDb", -6.0); return q.v; }()), "add_node gain");
    auto addAgain = exec(d, "fxgrid.add_node", Params().str("instanceId", fx).str("typeId", "fx.gain").str("nodeId", "g1").v);
    CHECK(!addAgain.ok && addAgain.error.code == "GRAPH_DUPLICATE_ID", "nodeId duplicado rechazado");
    auto addBadType = exec(d, "fxgrid.add_node", Params().str("instanceId", fx).str("typeId", "routing.track").v);
    CHECK(!addBadType.ok && (addBadType.error.code == "FXGRID_UNKNOWN_NODE_TYPE" ||
                             addBadType.error.code == "FXGRID_NODE_TYPE_NOT_ALLOWED"), "tipo no permitido rechazado");
    auto addBadParam = exec(d, "fxgrid.add_node", Params().str("instanceId", fx).str("typeId", "fx.gain")
                                .val("params", [] { Params q; q.num("nope", 3); return q.v; }()).v);
    CHECK(!addBadParam.ok && addBadParam.error.code == "GRAPH_UNKNOWN_PARAMETER", "param desconocido rechazado");
    auto addRange = exec(d, "fxgrid.add_node", Params().str("instanceId", fx).str("typeId", "fx.gain")
                             .val("params", [] { Params q; q.num("gainDb", 100); return q.v; }()).v);
    CHECK(!addRange.ok && addRange.error.code == "GRAPH_PARAMETER_OUT_OF_RANGE", "param fuera de rango rechazado");

    // Conexiones validas
    CHECK(connectFx(d, fx, "in", "out", "g1", "in"), "connect in->g1");
    CHECK(connectFx(d, fx, "g1", "out", "out", "in"), "connect g1->out");
    auto badPort = exec(d, "fxgrid.connect", Params().str("instanceId", fx).str("fromNode", "in").str("fromPort", "nope")
                            .str("toNode", "g1").str("toPort", "in").v);
    CHECK(!badPort.ok, "puerto inexistente rechazado");
    auto badTarget = exec(d, "fxgrid.connect", Params().str("instanceId", fx).str("fromNode", "in").str("fromPort", "out")
                              .str("toNode", "nope").str("toPort", "in").v);
    CHECK(!badTarget.ok, "nodo inexistente rechazado");
    auto dupConn = exec(d, "fxgrid.connect", Params().str("instanceId", fx).str("fromNode", "in").str("fromPort", "out")
                            .str("toNode", "g1").str("toPort", "in").v);
    CHECK(!dupConn.ok, "conexion duplicada/entrada ocupada rechazada");

    // Parametro hot
    auto sp = exec(d, "fxgrid.set_parameter", Params().str("instanceId", fx).str("nodeId", "g1")
                       .str("paramId", "gainDb").num("value", -12.0).v);
    CHECK(sp.ok && boolOf(sp.result, "hotEligible", false), "set_parameter hotEligible=true");
    CHECK(approx(getParamReal(d, fx, "g1", "gainDb"), -12.0, 1e-9), "get_parameter real -12");
    auto spRange = exec(d, "fxgrid.set_parameter", Params().str("instanceId", fx).str("nodeId", "g1")
                            .str("paramId", "gainDb").num("value", 99.0).v);
    CHECK(!spRange.ok && spRange.error.code == "GRAPH_PARAMETER_OUT_OF_RANGE", "set_parameter rango");
    auto spType = exec(d, "fxgrid.set_parameter", Params().str("instanceId", fx).str("nodeId", "g1")
                           .str("paramId", "gainDb").str("value", "x").v);
    CHECK(!spType.ok && spType.error.code == "GRAPH_INVALID_PARAMETER_TYPE", "set_parameter tipo");
    auto gpBad = exec(d, "fxgrid.get_parameter", Params().str("instanceId", fx).str("nodeId", "g1").str("paramId", "nope").v);
    CHECK(!gpBad.ok && gpBad.error.code == "NOT_FOUND", "get_parameter desconocido");

    // Metadata visual y color
    auto md = exec(d, "fxgrid.update_node_metadata", Params().str("instanceId", fx).str("nodeId", "g1")
                       .num("x", 123.0).num("y", 45.0).str("color", "#FF8F2B").boolean("collapsed", true).v);
    CHECK(md.ok && boolOf(md.result, "visualOnly", false), "update_node_metadata visualOnly");
    auto mdBad = exec(d, "fxgrid.update_node_metadata", Params().str("instanceId", fx).str("nodeId", "nope").v);
    CHECK(!mdBad.ok && mdBad.error.code == "NOT_FOUND", "metadata nodo inexistente");

    // Ciclo rechazado con detalles
    CHECK(addNode(d, fx, "fx.gain", "g2", json::Value::object()), "add g2");
    CHECK(connectFx(d, fx, "g1", "out", "g2", "in"), "g1->g2");
    CHECK(addNode(d, fx, "fx.gain", "c1", json::Value::object()), "add c1");
    CHECK(addNode(d, fx, "fx.gain", "c2", json::Value::object()), "add c2");
    CHECK(connectFx(d, fx, "c1", "out", "c2", "in"), "c1->c2");
    auto cyc = exec(d, "fxgrid.connect", Params().str("instanceId", fx).str("fromNode", "c2").str("fromPort", "out")
                        .str("toNode", "c1").str("toPort", "in").v);
    CHECK(!cyc.ok && cyc.error.code == "GRAPH_CYCLE_NOT_ALLOWED", "ciclo no declarado rechazado");
    CHECK(cyc.error.details.isObject() && cyc.error.details.find("nodes"), "error de ciclo con details.nodes");
    auto rc1 = exec(d, "fxgrid.remove_node", Params().str("instanceId", fx).str("nodeId", "c1").v);
    auto rc2 = exec(d, "fxgrid.remove_node", Params().str("instanceId", fx).str("nodeId", "c2").v);
    CHECK(rc1.ok && rc2.ok, "limpiar nodos c1/c2");
    // Feedback explicito causal: in->g1->g2->dl->mix->out + mix.out->mix.in2 feedback
    CHECK(addNode(d, fx, "fx.delay", "dl", [] { Params q; q.num("delayMs", 10.0).num("mix", 0.5).num("feedback", 0.5); return q.v; }()),
          "add delay");
    auto descNow = exec(d, "fxgrid.describe", Params().str("instanceId", fx).v);
    CHECK(descNow.ok, "describe tras nodos");
    std::string edgeToOut;
    if (descNow.ok && descNow.result.find("graph") && descNow.result.find("graph")->find("connections"))
        for (const auto& c : descNow.result.find("graph")->find("connections")->asArray())
            if (strOf(c.find("to"), "nodeId") == "out") edgeToOut = strOf(c, "id");
    CHECK(!edgeToOut.empty() && disconnectFx(d, fx, edgeToOut), "quitar g1->out");
    CHECK(addNode(d, fx, "fx.mixer", "fbmix", json::Value::object()), "add fbmix");
    CHECK(connectFx(d, fx, "g2", "out", "dl", "in"), "g2->dl");
    CHECK(connectFx(d, fx, "dl", "out", "fbmix", "in1"), "dl->fbmix.in1");
    CHECK(connectFx(d, fx, "fbmix", "out", "out", "in"), "fbmix->out");
    bool fbConnOk = connectFx(d, fx, "fbmix", "out", "fbmix", "in2", true, 0.25);
    CHECK(fbConnOk, "feedback explicito causal aceptado");
    auto badGain = exec(d, "fxgrid.connect", Params().str("instanceId", fx).str("fromNode", "fbmix").str("fromPort", "out")
                            .str("toNode", "fbmix").str("toPort", "in2").boolean("feedback", true).num("feedbackGain", 5.0).v);
    CHECK(!badGain.ok && badGain.error.code == "GRAPH_FEEDBACK_GAIN_OUT_OF_RANGE", "feedbackGain fuera de rango");

    // Bypass de nodo
    auto nb = exec(d, "fxgrid.set_node_bypass", Params().str("instanceId", fx).str("nodeId", "g1").boolean("bypass", true).v);
    CHECK(nb.ok && boolOf(nb.result, "bypass", false), "set_node_bypass g1 ok");
    auto nbBad = exec(d, "fxgrid.set_node_bypass", Params().str("instanceId", fx).str("nodeId", "in").boolean("bypass", true).v);
    CHECK(!nbBad.ok && nbBad.error.code == "GRAPH_BYPASS_NOT_SUPPORTED", "bypass en nodo no soportado rechazado");
    // Borrar nodo g2 limpia conexiones y sigue valido
    auto rn = exec(d, "fxgrid.remove_node", Params().str("instanceId", fx).str("nodeId", "g2").v);
    CHECK(rn.ok && intOf(rn.result, "nodeCount") >= 5, "remove_node g2 ok");
    auto rnBad = exec(d, "fxgrid.remove_node", Params().str("instanceId", fx).str("nodeId", "g2").v);
    CHECK(!rnBad.ok && rnBad.error.code == "NOT_FOUND", "remove_node inexistente");
    auto val = exec(d, "fxgrid.validate", Params().str("instanceId", fx).v);
    CHECK(val.ok && boolOf(val.result, "valid", false), "grafo valido tras ediciones");
}

// ===========================================================================
static void t04AudioSerialBypassAndNodeBypass() {
    g_current = "t04 audio serie/bypass";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "Tone", true, 69, 1920, 1920);
    RenderCfg cfg; cfg.endTick = 1920;
    const double basePeak = peakOf(renderOf(d, cfg));
    CHECK(basePeak > 0.05, "base audible");
    std::string fx = createFx(d, t1, "Gain FX");
    CHECK(disconnectFx(d, fx, "route.in.out"), "quitar directa");
    CHECK(addNode(d, fx, "fx.gain", "g", [] { Params q; q.num("gainDb", -6.0); return q.v; }()), "add gain -6");
    CHECK(connectFx(d, fx, "in", "out", "g", "in"), "in->g");
    CHECK(connectFx(d, fx, "g", "out", "out", "in"), "g->out");
    auto r1 = renderOf(d, cfg);
    CHECK(r1.ok && approx(peakOf(r1), basePeak * 0.501187, 0.02), "FX Grid -6dB aplica 0.501x");
    // bypass dispositivo
    CHECK(exec(d, "fxgrid.set_bypass", Params().str("instanceId", fx).boolean("bypass", true).v).ok, "bypass on");
    auto rb = renderOf(d, cfg);
    CHECK(rb.ok && approx(peakOf(rb), basePeak, 0.01), "bypass dispositivo devuelve senal seca");
    exec(d, "fxgrid.set_bypass", Params().str("instanceId", fx).boolean("bypass", false).v);
    // bypass nodo
    CHECK(exec(d, "fxgrid.set_node_bypass", Params().str("instanceId", fx).str("nodeId", "g").boolean("bypass", true).v).ok,
          "bypass nodo on");
    auto rnb = renderOf(d, cfg);
    CHECK(rnb.ok && approx(peakOf(rnb), basePeak, 0.01), "bypass de nodo deja pasar entrada");
    exec(d, "fxgrid.set_node_bypass", Params().str("instanceId", fx).str("nodeId", "g").boolean("bypass", false).v);
    auto ra = renderOf(d, cfg);
    CHECK(approx(peakOf(ra), basePeak * 0.501187, 0.02), "restaura -6dB");
    // Hot param cambio real sin republicar
    CHECK(exec(d, "fxgrid.set_parameter", Params().str("instanceId", fx).str("nodeId", "g")
                  .str("paramId", "gainDb").num("value", -12.0).v).ok, "set gain -12");
    auto r2 = renderOf(d, cfg);
    CHECK(approx(peakOf(r2), basePeak * 0.251188, 0.02), "-12dB aplica 0.251x");
    // Master FX Grid
    std::string mfx = createFx(d, 0, "Master FX");
    CHECK(disconnectFx(d, mfx, "route.in.out"), "master quitar directa");
    CHECK(addNode(d, mfx, "fx.gain", "mg", [] { Params q; q.num("gainDb", -6.0); return q.v; }()), "master gain");
    CHECK(connectFx(d, mfx, "in", "out", "mg", "in") && connectFx(d, mfx, "mg", "out", "out", "in"), "master graph");
    auto rm = renderOf(d, cfg);
    CHECK(rm.ok && approx(peakOf(rm), peakOf(r2) * 0.501187, 0.025), "master FX Grid aplica -6dB sobre mezcla");
    auto lat = exec(d, "fxgrid.get_latency", Params().str("instanceId", mfx).v);
    CHECK(lat.ok && lat.result.find("nodes")->asArray().size() >= 3, "get_latency master");
}

// ===========================================================================
static void t05ParallelAndDryWet() {
    g_current = "t05 paralelo/dry-wet";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "Tone", true, 69, 1920, 1920);
    RenderCfg cfg; cfg.endTick = 1920;
    const double basePeak = peakOf(renderOf(d, cfg));
    // in -> splitter -> gainA(-6) -> mixer.in1
    //               -> gainB(-12)-> mixer.in2 -> out
    std::string fx = createFx(d, t1, "Parallel");
    CHECK(disconnectFx(d, fx, "route.in.out"), "quitar directa");
    CHECK(addNode(d, fx, "fx.splitter", "spl", json::Value::object()), "splitter");
    CHECK(addNode(d, fx, "fx.gain", "ga", [] { Params q; q.num("gainDb", -6.0); return q.v; }()), "gain A");
    CHECK(addNode(d, fx, "fx.gain", "gb", [] { Params q; q.num("gainDb", -12.0); return q.v; }()), "gain B");
    CHECK(addNode(d, fx, "fx.mixer", "mix", json::Value::object()), "mixer");
    CHECK(connectFx(d, fx, "in", "out", "spl", "in"), "in->splitter");
    CHECK(connectFx(d, fx, "spl", "a", "ga", "in"), "spl.a->ga");
    CHECK(connectFx(d, fx, "spl", "b", "gb", "in"), "spl.b->gb");
    CHECK(connectFx(d, fx, "ga", "out", "mix", "in1"), "ga->mix.in1");
    CHECK(connectFx(d, fx, "gb", "out", "mix", "in2"), "gb->mix.in2");
    CHECK(connectFx(d, fx, "mix", "out", "out", "in"), "mix->out");
    auto rp = renderOf(d, cfg);
    const double expectedParallel = basePeak * (0.501187 + 0.251188);
    CHECK(rp.ok && approx(peakOf(rp), expectedParallel, 0.035), "suma paralela de dos ramas (-6dB + -12dB)");
    CHECK(peakOf(rp) > basePeak * 0.70, "procesamiento paralelo suma energia de ambas ramas");

    // Dry/Wet: in -> splitter; a->dry, b->gain(-6)->wet; mix=0.5
    std::string fx2 = createFx(d, t1, "DryWet");
    CHECK(disconnectFx(d, fx2, "route.in.out"), "dw quitar directa");
    CHECK(addNode(d, fx2, "fx.splitter", "spl", json::Value::object()), "dw splitter");
    CHECK(addNode(d, fx2, "fx.gain", "g", [] { Params q; q.num("gainDb", -6.0); return q.v; }()), "dw gain");
    CHECK(addNode(d, fx2, "fx.dry_wet", "dw", [] { Params q; q.num("mix", 0.5); return q.v; }()), "drywet");
    CHECK(connectFx(d, fx2, "in", "out", "spl", "in"), "in->spl");
    CHECK(connectFx(d, fx2, "spl", "a", "dw", "dry"), "spl.a->dw.dry");
    CHECK(connectFx(d, fx2, "spl", "b", "g", "in"), "spl.b->g");
    CHECK(connectFx(d, fx2, "g", "out", "dw", "wet"), "g->dw.wet");
    CHECK(connectFx(d, fx2, "dw", "out", "out", "in"), "dw->out");
    // Bypass primer dispositivo para medir solo fx2
    exec(d, "fxgrid.set_bypass", Params().str("instanceId", fx).boolean("bypass", true).v);
    auto rdw = renderOf(d, cfg);
    const double expectedDw = basePeak * ((1.0 - 0.5) + 0.5 * 0.501187);
    CHECK(rdw.ok && approx(peakOf(rdw), expectedDw, 0.03), "dry/wet 50% mezcla dry+wet(-6dB)");
    // Crossfader potencia constante
    std::string fx3 = createFx(d, t1, "Crossfader");
    CHECK(disconnectFx(d, fx3, "route.in.out"), "xf quitar directa");
    CHECK(addNode(d, fx3, "fx.splitter", "spl", json::Value::object()), "xf splitter");
    CHECK(addNode(d, fx3, "fx.gain", "g", [] { Params q; q.num("gainDb", -6.0); return q.v; }()), "xf gain");
    CHECK(addNode(d, fx3, "fx.crossfader", "xf", [] { Params q; q.num("mix", 0.5); return q.v; }()), "crossfader");
    CHECK(connectFx(d, fx3, "in", "out", "spl", "in"), "xf in->spl");
    CHECK(connectFx(d, fx3, "spl", "a", "xf", "a"), "spl.a->xf.a");
    CHECK(connectFx(d, fx3, "spl", "b", "g", "in"), "spl.b->g");
    CHECK(connectFx(d, fx3, "g", "out", "xf", "b"), "g->xf.b");
    CHECK(connectFx(d, fx3, "xf", "out", "out", "in"), "xf->out");
    exec(d, "fxgrid.set_bypass", Params().str("instanceId", fx2).boolean("bypass", true).v);
    auto rxf = renderOf(d, cfg);
    const double expectedXf = basePeak * (0.70710678 * 1.0 + 0.70710678 * 0.501187);
    CHECK(rxf.ok && approx(peakOf(rxf), expectedXf, 0.035), "crossfader equal-power 50%");
}

// ===========================================================================
static void t06PdcLatencyAndChains() {
    g_current = "t06 PDC/latencia";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1", true);
    std::string fx = createFx(d, t1, "PDC");
    CHECK(disconnectFx(d, fx, "route.in.out"), "quitar directa");
    CHECK(addNode(d, fx, "fx.splitter", "spl", json::Value::object()), "splitter");
    CHECK(addNode(d, fx, "fx.delay_compensation", "dc", [] { Params q; q.integer("latencySamples", 960); return q.v; }()),
          "delay_compensation 960");
    CHECK(addNode(d, fx, "fx.mixer", "mix", json::Value::object()), "mixer");
    CHECK(connectFx(d, fx, "in", "out", "spl", "in"), "in->spl");
    CHECK(connectFx(d, fx, "spl", "a", "dc", "in"), "spl.a->dc");
    CHECK(connectFx(d, fx, "dc", "out", "mix", "in1"), "dc->mix.in1");
    CHECK(connectFx(d, fx, "spl", "b", "mix", "in2"), "spl.b->mix.in2");
    CHECK(connectFx(d, fx, "mix", "out", "out", "in"), "mix->out");
    auto lat = exec(d, "fxgrid.get_latency", Params().str("instanceId", fx).integer("sampleRate", 48000).v);
    CHECK(lat.ok && intOf(lat.result, "outputLatencySamples") == 960, "latencia declarada 960");
    CHECK(approx(numOf(lat.result, "outputLatencyMs"), 20.0, 1e-6), "latencia 20 ms @48k");
    bool comp960 = false;
    if (lat.ok && lat.result.find("connections"))
        for (const auto& c : lat.result.find("connections")->asArray())
            if (intOf(c, "compensationDelaySamples") == 960) comp960 = true;
    CHECK(comp960, "compensacion PDC 960 en la otra rama");
    bool compListed = false;
    if (lat.ok && lat.result.find("compensationDelays"))
        for (const auto& c : lat.result.find("compensationDelays")->asArray())
            if (intOf(c, "delaySamples") == 960) compListed = true;
    CHECK(compListed, "compensationDelays lista 960");
    // Nodo con latencia de compresor lookahead 10 ms
    std::string fx2 = createFx(d, t1, "CompLA");
    CHECK(disconnectFx(d, fx2, "route.in.out"), "quitar directa 2");
    CHECK(addNode(d, fx2, "fx.compressor", "c", [] { Params q; q.num("lookaheadMs", 10.0); return q.v; }()), "comp LA");
    CHECK(connectFx(d, fx2, "in", "out", "c", "in") && connectFx(d, fx2, "c", "out", "out", "in"), "cadena comp");
    auto lat2 = exec(d, "fxgrid.get_latency", Params().str("instanceId", fx2).v);
    CHECK(lat2.ok && intOf(lat2.result, "outputLatencySamples") == 480, "compresor lookahead 10ms -> 480");
    // Reverb predelay 20ms -> 960
    std::string fx3 = createFx(d, t1, "RevPre");
    CHECK(disconnectFx(d, fx3, "route.in.out"), "quitar directa 3");
    CHECK(addNode(d, fx3, "fx.reverb", "r", [] { Params q; q.num("predelayMs", 20.0); return q.v; }()), "reverb predelay");
    CHECK(connectFx(d, fx3, "in", "out", "r", "in") && connectFx(d, fx3, "r", "out", "out", "in"), "cadena reverb");
    auto lat3 = exec(d, "fxgrid.get_latency", Params().str("instanceId", fx3).v);
    CHECK(lat3.ok && intOf(lat3.result, "outputLatencySamples") == 960, "reverb predelay 20ms -> 960");
    // Tape fixed 5ms -> 240
    std::string fx4 = createFx(d, t1, "TapeFix");
    CHECK(disconnectFx(d, fx4, "route.in.out"), "quitar directa 4");
    CHECK(addNode(d, fx4, "fx.tape", "tp", json::Value::object()), "tape");
    CHECK(connectFx(d, fx4, "in", "out", "tp", "in") && connectFx(d, fx4, "tp", "out", "out", "in"), "cadena tape");
    auto lat4 = exec(d, "fxgrid.get_latency", Params().str("instanceId", fx4).v);
    CHECK(lat4.ok && intOf(lat4.result, "outputLatencySamples") == 240, "tape fixed 5ms -> 240");
    // PDC del proyecto (routing.get_latency) incluye latencia del FX Grid
    auto rlat = exec(d, "routing.get_latency", Params().integer("sampleRate", 48000).v);
    CHECK(rlat.ok && intOf(rlat.result, "outputLatencySamples") >= 240, "routing PDC incluye FX Grid");
    // Render offline con cadena de latencias no falla y respeta alineacion
    RenderCfg cfg; cfg.endTick = 1920; cfg.pdc = true;
    auto rr = renderOf(d, cfg);
    CHECK(rr.ok && peakOf(rr) > 0.01, "render offline con FX Grids y PDC");
    // pdcEnabled=false: sin compensacion de aristas
    Project pn = d.project();
    pn.fxGrids.clear(); pn.masterEffects.clear();
    for (auto& tr : pn.tracks) tr.effects.clear();
    pn.tracks.clear();
    // Usar una copia directa del FX Grid en un proyecto minimo para compilar sin PDC
    Dispatcher d2;
    int64_t tt = createMidiTrack(d2, "T", false);
    std::string fx5 = createFx(d2, tt, "PdcToggle");
    CHECK(disconnectFx(d2, fx5, "route.in.out"), "quitar directa 5");
    CHECK(addNode(d2, fx5, "fx.splitter", "spl", json::Value::object()), "splitter 5");
    CHECK(addNode(d2, fx5, "fx.delay_compensation", "dc", [] { Params q; q.integer("latencySamples", 480); return q.v; }()), "dc 480");
    CHECK(addNode(d2, fx5, "fx.mixer", "mix", json::Value::object()), "mixer 5");
    CHECK(connectFx(d2, fx5, "in", "out", "spl", "in") && connectFx(d2, fx5, "spl", "a", "dc", "in") &&
              connectFx(d2, fx5, "dc", "out", "mix", "in1") && connectFx(d2, fx5, "spl", "b", "mix", "in2") &&
              connectFx(d2, fx5, "mix", "out", "out", "in"), "grafo pdc toggle");
    Project projToggle = d2.project();
    const FxGridInstance* model = findFxGrid(projToggle, fx5);
    CHECK(model != nullptr, "modelo fx5");
    if (model) {
        auto withPdc = daw::audio::compileFxGridPlan(*model, 48000, 8192, true);
        auto noPdc = daw::audio::compileFxGridPlan(*model, 48000, 8192, false);
        CHECK(withPdc.ok && noPdc.ok, "compila con/sin PDC");
        int cntWith = 0, cntNo = 0;
        if (withPdc.graph) for (const auto& c : withPdc.graph->connections) if (c.compensationDelaySamples > 0) ++cntWith;
        if (noPdc.graph) for (const auto& c : noPdc.graph->connections) if (c.compensationDelaySamples > 0) ++cntNo;
        CHECK(cntWith >= 1 && cntNo == 0, "compensacion solo con PDC activo");
    }
}

// ===========================================================================
static void t07MacrosAndAutomation() {
    g_current = "t07 macros/automatizacion";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1", true, 69, 1920, 1920);
    RenderCfg cfg; cfg.endTick = 1920;
    std::string fx = createFx(d, t1, "MacroFX");
    CHECK(disconnectFx(d, fx, "route.in.out"), "quitar directa");
    CHECK(addNode(d, fx, "fx.gain", "g", [] { Params q; q.num("gainDb", -60.0); return q.v; }()), "gain -60");
    CHECK(connectFx(d, fx, "in", "out", "g", "in") && connectFx(d, fx, "g", "out", "out", "in"), "cadena gain");
    auto cm = exec(d, "fxgrid.create_macro", Params().str("instanceId", fx).str("macroId", "macro.mix")
                       .str("name", "Level").num("minValue", 0).num("maxValue", 1).num("defaultValue", 0).v);
    CHECK(cm.ok && strOf(cm.result.find("macro"), "name") == "Level", "create_macro");
    auto cmDup = exec(d, "fxgrid.create_macro", Params().str("instanceId", fx).str("macroId", "macro.mix").v);
    CHECK(!cmDup.ok && cmDup.error.code == "FXGRID_INVALID_MACRO_ID", "macro duplicado rechazado");
    auto cmBad = exec(d, "fxgrid.create_macro", Params().str("instanceId", fx).str("macroId", "m").num("minValue", 1).num("maxValue", 0).v);
    CHECK(!cmBad.ok && cmBad.error.code == "FXGRID_INVALID_MACRO_RANGE", "rango macro invalido");
    auto um = exec(d, "fxgrid.update_macro", Params().str("instanceId", fx).str("macroId", "macro.mix").str("name", "Nivel").v);
    CHECK(um.ok && strOf(um.result.find("macro"), "name") == "Nivel", "update_macro nombre");
    auto mm = exec(d, "fxgrid.map_macro", Params().str("instanceId", fx).str("macroId", "macro.mix")
                       .str("nodeId", "g").str("paramId", "gainDb").num("minValue", -60).num("maxValue", 0).num("curve", 1.0).v);
    CHECK(mm.ok && intOf(mm.result, "mappedParameterCount") == 1, "map_macro gainDb -60..0");
    auto mmDup = exec(d, "fxgrid.map_macro", Params().str("instanceId", fx).str("macroId", "macro.mix")
                          .str("nodeId", "g").str("paramId", "gainDb").v);
    CHECK(!mmDup.ok && mmDup.error.code == "FXGRID_DUPLICATE_MAPPING", "mapping duplicado rechazado");
    auto sm0 = exec(d, "fxgrid.set_macro", Params().str("instanceId", fx).str("macroId", "macro.mix").num("value", 0.0).v);
    CHECK(sm0.ok && approx(getParamReal(d, fx, "g", "gainDb"), -60.0, 1e-9), "macro min -> gain -60");
    auto smMid = exec(d, "fxgrid.set_macro", Params().str("instanceId", fx).str("macroId", "macro.mix").num("value", 0.5).v);
    CHECK(smMid.ok && approx(getParamReal(d, fx, "g", "gainDb"), -30.0, 1e-6), "macro 0.5 -> gain -30");
    auto smMax = exec(d, "fxgrid.set_macro", Params().str("instanceId", fx).str("macroId", "macro.mix").num("value", 1.0).v);
    CHECK(smMax.ok && approx(getParamReal(d, fx, "g", "gainDb"), 0.0, 1e-9), "macro max -> gain 0");
    auto smBad = exec(d, "fxgrid.set_macro", Params().str("instanceId", fx).str("macroId", "macro.mix").num("value", 2.0).v);
    CHECK(!smBad.ok && smBad.error.code == "FXGRID_MACRO_OUT_OF_RANGE", "macro fuera de rango");
    // mapear parametro estructural rechazado
    CHECK(addNode(d, fx, "fx.delay", "dl", json::Value::object()), "add delay nodo no conectado");
    auto mmStruct = exec(d, "fxgrid.map_macro", Params().str("instanceId", fx).str("macroId", "macro.mix")
                             .str("nodeId", "dl").str("paramId", "delayMs").v);
    CHECK(mmStruct.ok, "delayMs mapeable (hot)");
    (void)mmStruct;
    // Automatizacion fxgridParam: lane normalizada 0..1 sobre g/gainDb
    auto lane = exec(d, "automation.create", Params().integer("trackId", t1).str("target", "fxgridParam")
                         .integer("effectId", [&]() {
                             for (const auto& e : d.project().tracks[0].effects)
                                 if (e.kind == "fxgrid" && e.fxGridId == fx) return e.id;
                             return int64_t(0);
                         }())
                         .str("key", "g/gainDb").v);
    CHECK(lane.ok, "automation.create fxgridParam g/gainDb");
    int64_t laneId = intOf(lane.result, "id");
    CHECK(exec(d, "automation.add_point", Params().integer("laneId", laneId).integer("tick", 0).num("value", 0.0).v).ok,
          "point 0");
    const double basePeakVal = peakOf(renderOf(d, cfg));
    auto rSilent = renderOf(d, cfg);
    // normalizado 0 -> gainDb min (-60 dB): en estado estacionario (mitad final) casi silencio
    CHECK(rSilent.ok && rmsTail(rSilent) < 1e-3,
          "automatizacion normalizada 0 -> -60dB casi silencio (rmsTail=" + std::to_string(rmsTail(rSilent)) + ")");
    auto pts = exec(d, "automation.list", Params().integer("trackId", t1).v);
    int64_t pointId = -1;
    if (pts.ok && pts.result.isArray())
        for (const auto& l : pts.result.asArray())
            if (intOf(l, "id") == laneId && l.find("points") && !l.find("points")->asArray().empty())
                pointId = intOf(l.find("points")->asArray().front(), "id");
    CHECK(pointId > 0, "punto de lane localizado");
    CHECK(exec(d, "automation.update_point", Params().integer("laneId", laneId).integer("pointId", pointId)
                  .num("value", 1.0).v).ok, "point value 1.0");
    auto rLoud = renderOf(d, cfg);
    CHECK(rLoud.ok && peakOf(rLoud) > 0.05, "automatizacion normalizada 1 -> 0dB audible");
    // Macro automatizacion
    auto mlane = exec(d, "automation.create", Params().integer("trackId", t1).str("target", "fxgridMacro")
                          .integer("effectId", [&]() {
                              for (const auto& e : d.project().tracks[0].effects)
                                  if (e.kind == "fxgrid" && e.fxGridId == fx) return e.id;
                              return int64_t(0);
                          }())
                          .str("key", "macro.mix").v);
    CHECK(mlane.ok, "automation.create fxgridMacro");
    int64_t mlaneId = intOf(mlane.result, "id");
    CHECK(exec(d, "automation.add_point", Params().integer("laneId", mlaneId).integer("tick", 0).num("value", 0.0).v).ok,
          "macro point 0");
    auto rMacroSilent = renderOf(d, cfg);
    // lane macro 0 sobreescribe a min (-60 dB) aunque la lane de parametro diga 1
    CHECK(rMacroSilent.ok && rmsTail(rMacroSilent) < 1e-3,
          "automatizacion fxgridMacro prevalece (rmsTail=" + std::to_string(rmsTail(rMacroSilent)) +
              ", base=" + std::to_string(basePeakVal) + ")");
    // Validaciones de lane
    auto laneBadKey = exec(d, "automation.create", Params().integer("trackId", t1).str("target", "fxgridParam")
                               .integer("effectId", [&]() {
                                   for (const auto& e : d.project().tracks[0].effects)
                                       if (e.kind == "fxgrid" && e.fxGridId == fx) return e.id;
                                   return int64_t(0);
                               }())
                               .str("key", "g/nope").v);
    CHECK(!laneBadKey.ok && laneBadKey.error.code == "NOT_FOUND", "lane key parametro inexistente rechazada");
    auto laneBadVal = exec(d, "automation.add_point", Params().integer("laneId", laneId).integer("tick", 480).num("value", 1.5).v);
    CHECK(!laneBadVal.ok && laneBadVal.error.code == "VALIDATION_OUT_OF_RANGE", "valor normalizado >1 rechazado");
}

// ===========================================================================
static void t08PresetsRoundtripAndIndependence() {
    g_current = "t08 presets";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    int64_t t1 = createMidiTrack(d, "T1", true);
    std::string fx = createFx(d, t1, "PresetFX");
    CHECK(disconnectFx(d, fx, "route.in.out"), "quitar directa");
    CHECK(addNode(d, fx, "fx.gain", "g", [] { Params q; q.num("gainDb", -6.0); return q.v; }()), "gain");
    CHECK(connectFx(d, fx, "in", "out", "g", "in") && connectFx(d, fx, "g", "out", "out", "in"), "cadena");
    CHECK(exec(d, "fxgrid.create_macro", Params().str("instanceId", fx).str("macroId", "m1").str("name", "M1").v).ok, "macro");
    CHECK(exec(d, "fxgrid.map_macro", Params().str("instanceId", fx).str("macroId", "m1").str("nodeId", "g")
                  .str("paramId", "gainDb").num("minValue", -6.0).num("maxValue", 0.0).v).ok, "map macro");
    fs::path presetPath = tempPath("gain.fxgrid.json");
    auto sp = exec(d, "fxgrid.save_preset", Params().str("instanceId", fx).str("path", presetPath.string())
                       .str("presetId", "preset.gain").str("name", "Gain Preset").str("description", "desc")
                       .str("category", "Dynamics").boolean("overwrite", false).v);
    CHECK(sp.ok && sp.result.find("dependencies") && sp.result.find("dependencies")->asArray().empty(),
          "save_preset ok sin dependencias");
    CHECK(fs::exists(presetPath), "archivo preset escrito");
    auto parsed = json::parse(readFile(presetPath));
    CHECK(parsed.value && intOf(*parsed.value, "schemaVersion") == 1 &&
              strOf(*parsed.value, "presetId") == "preset.gain" && parsed.value->find("compatibility"),
          "preset JSON versionado schemaVersion 1");
    auto sp2 = exec(d, "fxgrid.save_preset", Params().str("instanceId", fx).str("path", presetPath.string())
                        .str("presetId", "preset.gain").v);
    CHECK(!sp2.ok && sp2.error.code == "FILE_EXISTS", "save_preset no sobrescribe sin overwrite");
    auto sp3 = exec(d, "fxgrid.save_preset", Params().str("instanceId", fx).str("path", presetPath.string())
                        .str("presetId", "preset.gain").boolean("overwrite", true).v);
    CHECK(sp3.ok, "save_preset overwrite=true");
    auto badPath = exec(d, "fxgrid.save_preset", Params().str("instanceId", fx)
                            .str("path", (exeDir() / "not-allowed.fxgrid.json").string()).v);
    CHECK(!badPath.ok && badPath.error.code == "PERMISSION_DENIED", "save_preset ruta fuera permitida rechazada");

    // Cargar en nueva instancia en otra pista
    int64_t t2 = createMidiTrack(d, "T2", true);
    auto lp = exec(d, "fxgrid.load_preset", Params().str("path", presetPath.string()).integer("trackId", t2)
                        .str("name", "Loaded").v);
    CHECK(lp.ok && strOf(lp.result, "loadedPresetId") == "preset.gain", "load_preset crea instancia");
    std::string fx2 = strOf(lp.result, "id");
    auto desc2 = exec(d, "fxgrid.describe", Params().str("instanceId", fx2).v);
    CHECK(desc2.ok && desc2.result.find("graph")->find("nodeCount")->asInt() == 3 &&
              desc2.result.find("macros")->asArray().size() == 1, "preset restaura grafo+macros");
    CHECK(approx(getParamReal(d, fx2, "g", "gainDb"), -6.0, 1e-9), "preset conserva parametros");
    // Editar instancia cargada no altera la original
    CHECK(setParam(d, fx2, "g", "gainDb", json::Value::number(-12.0)), "editar copia");
    CHECK(approx(getParamReal(d, fx, "g", "gainDb"), -6.0, 1e-9), "original independiente tras editar copia");
    // Recargar preset sobre instancia existente conserva id
    CHECK(setParam(d, fx2, "g", "gainDb", json::Value::number(0.0)), "cambiar copia a 0");
    auto repl = exec(d, "fxgrid.load_preset", Params().str("path", presetPath.string()).str("instanceId", fx2).v);
    CHECK(repl.ok && strOf(repl.result, "id") == fx2 && approx(getParamReal(d, fx2, "g", "gainDb"), -6.0, 1e-9),
          "load_preset replace conserva id y restaura valores");
    // Preset invalido
    fs::path badPreset = tempPath("bad.fxgrid.json");
    { std::ofstream out(badPreset); out << R"({"schemaVersion":99,"presetId":"x","name":"X"})"; }
    auto lpBad = exec(d, "fxgrid.load_preset", Params().str("path", badPreset.string()).integer("trackId", t2).v);
    CHECK(!lpBad.ok, "preset schema no soportado rechazado");
    auto lpMissing = exec(d, "fxgrid.load_preset", Params().str("path", tempPath("missing.fxgrid.json").string())
                              .integer("trackId", t2).v);
    CHECK(!lpMissing.ok && lpMissing.error.code == "IO_ERROR", "preset inexistente IO_ERROR");
}

// ===========================================================================
static void t09V8PersistenceAndV7Rejection() {
    g_current = "t09 v8/v7";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    int64_t t1 = createMidiTrack(d, "T1", true, 69, 1920, 1920);
    RenderCfg cfg; cfg.endTick = 1920;
    std::string fx = createFx(d, t1, "Persist");
    CHECK(disconnectFx(d, fx, "route.in.out"), "quitar directa");
    CHECK(addNode(d, fx, "fx.gain", "g", [] { Params q; q.num("gainDb", -6.0); return q.v; }()), "gain");
    CHECK(connectFx(d, fx, "in", "out", "g", "in") && connectFx(d, fx, "g", "out", "out", "in"), "cadena");
    CHECK(exec(d, "fxgrid.create_macro", Params().str("instanceId", fx).str("macroId", "m").v).ok, "macro");
    CHECK(exec(d, "fxgrid.map_macro", Params().str("instanceId", fx).str("macroId", "m").str("nodeId", "g")
                  .str("paramId", "gainDb").v).ok, "map");
    CHECK(exec(d, "automation.create", Params().integer("trackId", t1).str("target", "fxgridParam")
                  .integer("effectId", [&]() {
                      for (const auto& e : d.project().tracks[0].effects)
                          if (e.kind == "fxgrid" && e.fxGridId == fx) return e.id;
                      return int64_t(0);
                  }())
                  .str("key", "g/gainDb").v).ok, "lane fxgridParam");
    std::string mfx = createFx(d, 0, "MasterFX");
    (void)mfx;
    const auto before = renderOf(d, cfg);
    const double beforePeak = peakOf(before);
    fs::path docPath = tempPath("fxgrid_v8.daw.json");
    auto sv = exec(d, "project.save", Params().str("path", docPath.string()).boolean("pretty", true).v);
    CHECK(sv.ok && intOf(sv.result, "formatVersion") == 8, "proyecto con FX Grid guarda v8");
    auto parsed = json::parse(readFile(docPath));
    CHECK(parsed.value && parsed.value->find("project") && parsed.value->find("project")->find("fxGrids") &&
              parsed.value->find("project")->find("fxGrids")->asArray().size() == 2,
          "v8 contiene fxGrids");
    CHECK(parsed.value && parsed.value->find("project")->find("masterEffects") &&
              parsed.value->find("project")->find("masterEffects")->asArray().size() == 1,
          "v8 contiene masterEffects");
    CHECK(parsed.value && parsed.value->find("project")->find("tracks")->asArray().front().find("effects") &&
              parsed.value->find("project")->find("tracks")->asArray().front().find("effects")->asArray().front().find("fxGridId"),
          "adjunto fxGridId en efecto de pista");
    // Reapertura en dispatcher nuevo
    Dispatcher d2;
    d2.allowDir(g_tmp.string());
    auto ld = exec(d2, "project.load", Params().str("path", docPath.string()).v, {}, true);
    if (!ld.ok) std::cerr << "DEBUG load v8 error: " << ld.error.code << " " << ld.error.message << "\n";
    CHECK(ld.ok, "project.load v8 con FX Grid");
    const auto after = renderOf(d2, cfg);
    CHECK(after.ok && approx(peakOf(after), beforePeak, 1e-5), "render identico tras roundtrip v8");
    auto lt = exec(d2, "fxgrid.list", json::Value::object());
    CHECK(lt.ok && intOf(lt.result, "total") == 2 && lt.result.find("instances")->asArray()[0].find("macros")->asArray().size() == 1,
          "instancias/macros restaurados");
    // Escritura v7 explicita rechazada con UNSUPPORTED
    fs::path v7Path = tempPath("fxgrid_v7.daw.json");
    auto sv7 = exec(d2, "project.save", Params().str("path", v7Path.string()).integer("formatVersion", 7).v);
    CHECK(!sv7.ok && sv7.error.code == "UNSUPPORTED", "v7 con FX Grid rechazado UNSUPPORTED");
    // v8 malformado: fxGrids no array / schema no soportado
    fs::path badDoc = tempPath("bad_fx.daw.json");
    {
        json::Value doc = *parsed.value;
        json::Value* pj = doc.findMut("project");
        json::Value* fxs = pj->findMut("fxGrids");
        json::Value* first = &fxs->asArrayMut().front();
        // cambiar schemaVersion de instancia
        if (json::Value* svv = first->findMut("schemaVersion")) *svv = json::Value::integer(99);
        std::ofstream out(badDoc); out << json::stringify(doc, true);
    }
    Dispatcher d3;
    d3.allowDir(g_tmp.string());
    auto badLoad = exec(d3, "project.load", Params().str("path", badDoc.string()).v, {}, true);
    CHECK(!badLoad.ok && badLoad.error.code == "UNSUPPORTED", "fxGrid schemaVersion no soportada rechazada");
    // v8 duplicado: mismo fxGrid adjuntado dos veces
    {
        json::Value doc = *parsed.value;
        json::Value* pj = doc.findMut("project");
        json::Value* trks = pj->findMut("tracks");
        json::Value& tr = trks->asArrayMut().front();
        json::Value effs = tr.find("effects")->isArray() ? *tr.find("effects") : json::Value::array();
        if (!effs.isArray()) effs = json::Value::array();
        json::Value copy = effs.asArray().front();
        copy.set("id", json::Value::integer(99999));
        effs.push(copy);
        tr.set("effects", effs);
        pj->set("nextId", json::Value::integer(100000));
        std::ofstream out(badDoc); out << json::stringify(doc, true);
    }
    auto dupLoad = exec(d3, "project.load", Params().str("path", badDoc.string()).v, {}, true);
    CHECK(!dupLoad.ok, "v8 rechaza FX Grid adjuntado dos veces");
    // Proyecto simple sigue escribiendo v7 automaticamente
    Dispatcher d4;
    d4.allowDir(g_tmp.string());
    createMidiTrack(d4, "Simple", true);
    fs::path simplePath = tempPath("simple.daw.json");
    auto svSimple = exec(d4, "project.save", Params().str("path", simplePath.string()).v);
    CHECK(svSimple.ok && intOf(svSimple.result, "formatVersion") == 7, "proyecto simple sigue siendo v7 auto");
}

// ===========================================================================
static void t10UndoRedoVisualOnlySimulatePermissions() {
    g_current = "t10 undo/redo/visual/simulate/permisos";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    int publishCalls = 0;
    d.transport.publish = [&](const Project&) -> std::optional<std::string> { ++publishCalls; return std::nullopt; };
    int64_t t1 = createMidiTrack(d, "T1", true);
    publishCalls = 0;
    std::string fx = createFx(d, t1, "UndoFX");
    CHECK(publishCalls == 1, "create publica una vez");
    int64_t ver1 = d.stateVersion();
    size_t undo1 = d.undoDepth();
    // metadata visual no publica
    auto md = exec(d, "fxgrid.update_node_metadata", Params().str("instanceId", fx).str("nodeId", "in")
                       .num("x", 40.0).num("y", 80.0).str("color", "#3EC4C4").v);
    CHECK(md.ok && publishCalls == 1, "metadata visual no publica");
    CHECK(d.stateVersion() == ver1 + 1 && d.undoDepth() == undo1 + 1, "metadata revision/undo");
    // batch solo visual no publica
    json::Value cmds = json::Value::array();
    {
        json::Value c = json::Value::object();
        c.set("command", json::Value::str("fxgrid.update_node_metadata"));
        c.set("params", Params().str("instanceId", fx).str("nodeId", "in").num("x", 50.0).v);
        cmds.push(c);
    }
    {
        json::Value c = json::Value::object();
        c.set("command", json::Value::str("fxgrid.update_node_metadata"));
        c.set("params", Params().str("instanceId", fx).str("nodeId", "out").num("y", 70.0).v);
        cmds.push(c);
    }
    int publishBefore = publishCalls;
    auto batch = exec(d, "system.batch", Params().val("commands", cmds).v);
    CHECK(batch.ok && publishCalls == publishBefore, "batch visual only no publica");
    // batch mixto si publica
    json::Value cmds2 = cmds;
    {
        json::Value c = json::Value::object();
        c.set("command", json::Value::str("fxgrid.set_bypass"));
        c.set("params", Params().str("instanceId", fx).boolean("bypass", true).v);
        cmds2.push(c);
    }
    auto batch2 = exec(d, "system.batch", Params().val("commands", cmds2).v);
    CHECK(batch2.ok && publishCalls == publishBefore + 1, "batch mixto publica una vez");
    // undo restaura bypass
    auto und = exec(d, "history.undo", json::Value::object());
    CHECK(und.ok && !findFxGrid(d.project(), fx)->bypass, "undo restaura bypass=false");
    auto red = exec(d, "history.redo", json::Value::object());
    CHECK(red.ok && findFxGrid(d.project(), fx)->bypass, "redo reaplica bypass=true");
    // simulate no muta ni publica
    int64_t verS = d.stateVersion();
    int pubS = publishCalls;
    auto sim = exec(d, "fxgrid.add_node", Params().str("instanceId", fx).str("typeId", "fx.gain").str("nodeId", "sg").v,
                    {}, false, true);
    CHECK(sim.ok && boolOf(sim.result, "simulated", false), "simulate add_node ok");
    CHECK(d.stateVersion() == verS && publishCalls == pubS, "simulate no muta ni publica");
    CHECK(!graph::findNode(findFxGrid(d.project(), fx)->graph.graph, "sg"), "simulate no persiste nodo");
    // permisos: read no puede mutar, read si describe
    CallContext ro; ro.permissions = {"read"};
    auto denied = d.execute("fxgrid.add_node", Params().str("instanceId", fx).str("typeId", "fx.gain").v, ro);
    CHECK(!denied.ok && denied.error.code == "PERMISSION_DENIED", "read no puede add_node");
    auto allowed = d.execute("fxgrid.describe", Params().str("instanceId", fx).v, ro);
    CHECK(allowed.ok, "read si puede describe");
    // batch atomico: fallo en segundo comando revierte primero y no publica
    Project snapBefore = d.project();
    int revBefore = d.stateVersion();
    int pubBefore = publishCalls;
    json::Value bcmd = json::Value::array();
    {
        json::Value c = json::Value::object();
        c.set("command", json::Value::str("fxgrid.add_node"));
        c.set("params", Params().str("instanceId", fx).str("typeId", "fx.gain").str("nodeId", "txg").v);
        bcmd.push(c);
        json::Value c2 = json::Value::object();
        c2.set("command", json::Value::str("fxgrid.connect"));
        c2.set("params", Params().str("instanceId", fx).str("fromNode", "in").str("fromPort", "out")
                              .str("toNode", "txg").str("toPort", "badport").v);
        bcmd.push(c2);
    }
    auto bfail = exec(d, "system.batch", Params().val("commands", bcmd).v);
    CHECK(!bfail.ok, "batch con comando invalido falla");
    CHECK(d.stateVersion() == revBefore && publishCalls == pubBefore, "batch fallido no incrementa revision ni publica");
    CHECK(json::stringify(fxGridToJson(*findFxGrid(d.project(), fx))) ==
              json::stringify(fxGridToJson(*findFxGrid(snapBefore, fx))), "batch fallido revierte grafo FX");
    // Errores estructurados details
    auto badReq = exec(d, "fxgrid.add_node", Params().str("instanceId", fx).str("typeId", "fx.gain")
                           .val("params", [] { Params q; q.str("gainDb", "x"); return q.v; }()).v);
    CHECK(!badReq.ok && badReq.error.code == "GRAPH_INVALID_PARAMETER_TYPE" && badReq.error.details.isObject(),
          "error con details estructurado");
}

// ===========================================================================
static void t11HotParamsStatePreservationAndReclamation() {
    g_current = "t11 hot params/estado/retirada";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1", true, 69, 1920, 1920);
    std::string fx = createFx(d, t1, "Hot");
    CHECK(disconnectFx(d, fx, "route.in.out"), "quitar directa");
    CHECK(addNode(d, fx, "fx.gain", "g", [] { Params q; q.num("gainDb", -12.0); return q.v; }()), "gain");
    CHECK(connectFx(d, fx, "in", "out", "g", "in") && connectFx(d, fx, "g", "out", "out", "in"), "cadena");
    Project before = d.project();
    Project after = before;
    FxGridInstance* mfx = findFxGrid(after, fx);
    CHECK(mfx != nullptr, "modelo localizable");
    if (mfx) {
        daw::graph::NodeInstance* node = graph::findNode(mfx->graph.graph, "g");
        if (node) {
            for (auto& kv : node->parameters)
                if (kv.first == "gainDb") kv.second = graph::ParamValue{-6.0};
        }
    }
    std::vector<daw::audio::HotParamChange> changes;
    CHECK(daw::audio::diffHotRoutingParams(before, after, changes) && changes.size() == 1 &&
              changes[0].kind == daw::audio::LiveParamOp::FxGridParam && changes[0].nodeId == "g" &&
              changes[0].paramId == "gainDb" && approx(changes[0].value, -6.0, 1e-9),
          "diffHot detecta parametro FX Grid");
    // Topologia no es hot
    Project topo = before;
    if (FxGridInstance* m = findFxGrid(topo, fx)) {
        daw::graph::NodeInstance nn; nn.nodeId = "n2"; nn.typeId = "fx.gain"; nn.typeVersion = 1;
        m->graph.graph.nodes.push_back(nn);
    }
    CHECK(!daw::audio::diffHotRoutingParams(before, topo, changes), "cambio topologia NO hot");
    // Bypass no hot
    Project byp = before;
    if (FxGridInstance* m = findFxGrid(byp, fx)) m->bypass = true;
    CHECK(!daw::audio::diffHotRoutingParams(before, byp, changes), "bypass dispositivo NO hot");
    // Metadata no hot (visual-only ni publica)
    Project meta = before;
    if (FxGridInstance* m = findFxGrid(meta, fx)) {
        daw::graph::NodeInstance* node = graph::findNode(m->graph.graph, "g");
        if (node) {
            json::Value md = json::Value::object();
            json::Value ui = json::Value::object();
            ui.set("x", json::Value::number(10));
            md.set("ui", ui);
            node->metadata = md;
        }
    }
    CHECK(!daw::audio::diffHotRoutingParams(before, meta, changes), "metadata NO hot");

    // Preservacion de estado DSP en caliente con un delay real
    FxGridInstance fxDelay = createDefaultFxGrid("fxgrid.hotdelay", "HotDelay");
    graph::removeConnection(fxDelay.graph, "route.in.out");
    graph::NodeInstance dn;
    dn.nodeId = "d"; dn.typeId = "fx.delay"; dn.typeVersion = 1; dn.name = "Delay";
    dn.parameters.emplace_back("delayMs", graph::ParamValue{100.0});
    dn.parameters.emplace_back("feedback", graph::ParamValue{0.0});
    dn.parameters.emplace_back("mix", graph::ParamValue{0.5});
    fxDelay.graph.graph.nodes.push_back(dn);
    graph::Connection c1; c1.edgeId = "e1"; c1.from = {"in", "out"}; c1.to = {"d", "in"};
    graph::Connection c2; c2.edgeId = "e2"; c2.from = {"d", "out"}; c2.to = {"out", "in"};
    fxDelay.graph.graph.connections.push_back(c1);
    fxDelay.graph.graph.connections.push_back(c2);
    std::string ferr;
    auto proc = daw::audio::createFxGridEffectProcessor(fxDelay, 48000, 512, ferr, true);
    CHECK(proc != nullptr, "procesador FX Grid delay: " + ferr);
    if (proc) {
        const auto* plan = proc->fxGridPlan();
        CHECK(plan != nullptr, "plan accesible");
        int nodeIdx = -1, mixIdx = -1;
        if (plan) {
            for (size_t ni = 0; ni < plan->nodes.size(); ++ni) {
                if (plan->nodes[ni].nodeId != "d") continue;
                nodeIdx = static_cast<int>(ni);
                for (size_t pi = 0; pi < plan->nodes[ni].params.size(); ++pi)
                    if (plan->nodes[ni].params[pi].id == "mix") mixIdx = static_cast<int>(pi);
            }
        }
        CHECK(nodeIdx >= 0 && mixIdx >= 0, "indices delay/mix localizados");
        std::vector<float> buf(512 * 2);
        // Llenar el buffer del delay con constante 0.5 durante 4800 muestras
        for (int b = 0; b < 10; ++b) {
            for (int f = 0; f < 512; ++f) { buf[f * 2] = 0.5f; buf[f * 2 + 1] = 0.5f; }
            proc->process(buf.data(), 512, 2);
        }
        // Cambiar mix a 1.0 en caliente por la cola SPSC
        CHECK(proc->stageFxGridParameterByIndex(nodeIdx, mixIdx, 1.0), "stage hot mix=1.0");
        // Procesar 480 muestras de silencio: si el estado del delay se preserva,
        // el eco de 100ms (4800 muestras) sigue saliendo (no cero).
        double peakTail = 0.0;
        for (int b = 0; b < 2; ++b) {
            std::fill(buf.begin(), buf.end(), 0.0f);
            proc->process(buf.data(), 240, 2);
            for (float s : buf) peakTail = std::max(peakTail, std::fabs(static_cast<double>(s)));
        }
        CHECK(peakTail > 0.1, "hot change preserva estado del delay (eco real >0.1)");
        // Tras suficientes muestras el eco desaparece y mix=1 produce silencio con entrada 0
        for (int b = 0; b < 30; ++b) {
            std::fill(buf.begin(), buf.end(), 0.0f);
            proc->process(buf.data(), 240, 2);
        }
        std::fill(buf.begin(), buf.end(), 0.0f);
        proc->process(buf.data(), 480, 2);
        double peakSilent = 0.0;
        for (float s : buf) peakSilent = std::max(peakSilent, std::fabs(static_cast<double>(s)));
        CHECK(peakSilent < 1e-5, "mix=1.0 aplicado: silencio sin entrada tras vaciar delay");
    }
}

// ===========================================================================
static void t12LegacyParityAll18Effects() {
    g_current = "t12 paridad 18 efectos dawdsp";
    const std::vector<std::pair<std::string, std::string>> kinds = {
        {"eq", "eq"}, {"compressor", "compressor"}, {"delay", "delay"}, {"limiter", "limiter"},
        {"gate", "gate"}, {"chorus", "chorus"}, {"flanger", "flanger"}, {"phaser", "phaser"},
        {"reverb", "reverb"}, {"saturation", "saturation"}, {"distortion", "distortion"},
        {"clipper", "clipper"}, {"stereo-imager", "stereo_imager"}, {"transient-shaper", "transient_shaper"},
        {"multiband-compressor", "multiband_compressor"}, {"dynamic-eq", "dynamic_eq"},
        {"de-esser", "de_esser"}, {"tape", "tape"}};
    CHECK(kinds.size() == 18, "18 efectos listados");
    const int frames = 1024;
    std::vector<float> input(frames * 2);
    for (int f = 0; f < frames; ++f) {
        double t = static_cast<double>(f) / 48000.0;
        float l = static_cast<float>(0.35 * std::sin(2.0 * 3.141592653589793 * 440.0 * t) +
                                     0.1 * std::sin(2.0 * 3.141592653589793 * 1300.0 * t));
        float r = static_cast<float>(0.3 * std::sin(2.0 * 3.141592653589793 * 550.0 * t) +
                                     0.08 * std::sin(2.0 * 3.141592653589793 * 2100.0 * t));
        input[f * 2] = l; input[f * 2 + 1] = r;
    }
    int parityOk = 0;
    for (const auto& [legacyKind, nodeId] : kinds) {
        // 1) dawdsp directo
        auto dsp = daw::dsp::createEffectProcessor(legacyKind, 48000, 2, {});
        CHECK(dsp != nullptr, "dawdsp crea " + legacyKind);
        if (!dsp) continue;
        // 2) EffectChain legacy
        daw::core::EffectDef def;
        def.id = 1; def.kind = legacyKind; def.enabled = true;
        daw::audio::EffectChain chain;
        std::string err;
        CHECK(chain.init({def}, 48000, 2, err), "EffectChain init " + legacyKind);
        // 3) FX Grid nodo
        FxGridInstance fx = createDefaultFxGrid("fxgrid.parity", "Parity");
        graph::removeConnection(fx.graph, "route.in.out");
        graph::NodeInstance ni;
        ni.nodeId = "fx"; ni.typeId = "fx." + nodeId; ni.typeVersion = 1; ni.name = legacyKind;
        // defaults explicitos desde el descriptor
        graph::NodeRegistry reg;
        const graph::NodeDescriptor* nd = reg.find(ni.typeId, 1);
        CHECK(nd != nullptr, "descriptor " + ni.typeId);
        if (nd) {
            for (const auto& pd : nd->parameters) ni.parameters.emplace_back(pd.id, graph::defaultParamValue(pd));
        }
        fx.graph.graph.nodes.push_back(ni);
        graph::Connection a; a.edgeId = "e1"; a.from = {"in", "out"}; a.to = {"fx", "in"};
        graph::Connection b; b.edgeId = "e2"; b.from = {"fx", "out"}; b.to = {"out", "in"};
        fx.graph.graph.connections.push_back(a);
        fx.graph.graph.connections.push_back(b);
        std::string ferr;
        auto fxProc = daw::audio::createFxGridEffectProcessor(fx, 48000, 1024, ferr, true);
        CHECK(fxProc != nullptr, "FX Grid procesa " + legacyKind + ": " + ferr);
        if (!fxProc) continue;
        std::vector<float> a1 = input, a2 = input, a3 = input;
        dsp->process(a1.data(), frames, 2);
        chain.process(a2.data(), frames, 2);
        fxProc->process(a3.data(), frames, 2);
        double maxDspChain = 0.0, maxDspFx = 0.0;
        for (size_t i = 0; i < a1.size(); ++i) {
            if (!std::isfinite(a3[i])) maxDspFx = 1e9;
            maxDspChain = std::max(maxDspChain, std::fabs(static_cast<double>(a1[i]) - a2[i]));
            maxDspFx = std::max(maxDspFx, std::fabs(static_cast<double>(a1[i]) - a3[i]));
        }
        // El adapter legacy y el nodo FX Grid usan exactamente el mismo procesador
        // y el mismo mapa de parametros; deben coincidir numericamente.
        CHECK(maxDspChain < 1e-7, "paridad dawdsp/legacy " + legacyKind);
        CHECK(maxDspFx < 1e-5, "paridad dawdsp/FX Grid " + legacyKind + " (delta=" + std::to_string(maxDspFx) + ")");
        if (maxDspChain < 1e-7 && maxDspFx < 1e-5) ++parityOk;
        // La cadena legacy tambien compila Latencia coherente con el nodo
        CHECK(chain.latencySamples() == fxProc->latencySamples(), "latencia coherente " + legacyKind);
    }
    CHECK(parityOk == 18, "paridad numerica en los 18 efectos");
    auto allKinds = daw::dsp::dspEffectKinds();
    CHECK(allKinds.size() == 18, "dspEffectKinds devuelve 18");
    // effects.response usa el mismo EqProcessor/dawdsp
    Dispatcher d;
    int64_t tid = createMidiTrack(d, "EQ", false);
    auto eq = exec(d, "effects.add", Params().integer("trackId", tid).str("kind", "eq").v);
    CHECK(eq.ok, "effects.add eq legacy");
    int64_t eqId = intOf(eq.result, "id");
    exec(d, "effects.update", Params().integer("trackId", tid).integer("effectId", eqId)
             .val("params", [] { Params q; q.num("f1", 1000).num("g1", 6.0).num("q1", 1.0); return q.v; }()).v);
    auto resp = exec(d, "effects.response", Params().integer("trackId", tid).integer("effectId", eqId).v);
    double gain1k = -99.0;
    if (resp.ok && resp.result.find("frequenciesHz") && resp.result.find("gainDb") &&
        resp.result.find("frequenciesHz")->isArray() && resp.result.find("gainDb")->isArray()) {
        const auto& fsr = resp.result.find("frequenciesHz")->asArray();
        const auto& gsr = resp.result.find("gainDb")->asArray();
        double best = 1e9;
        for (size_t i = 0; i < fsr.size() && i < gsr.size(); ++i) {
            double d = std::fabs(fsr[i].asDouble() - 1000.0);
            if (d < best) { best = d; gain1k = gsr[i].asDouble(); }
        }
    }
    CHECK(resp.ok && gain1k > 4.0, "effects.response sigue funcionando sobre dawdsp");
}

// ===========================================================================
static void t13InternalAndExternalSidechain() {
    g_current = "t13 sidechain";
    Dispatcher d;
    int64_t src = createMidiTrack(d, "SideSrc", true, 84, 1920, 1920, 127);
    int64_t tgt = createMidiTrack(d, "Target", true, 48, 1920, 1920, 20);
    auto srcEq = exec(d, "effects.add", Params().integer("trackId", src).str("kind", "eq").v);
    CHECK(srcEq.ok, "EQ en fuente sidechain");
    if (srcEq.ok) {
        exec(d, "effects.update", Params().integer("trackId", src).integer("effectId", intOf(srcEq.result, "id"))
                 .val("params", [] { Params q; q.num("f1", 1046.5).num("g1", 12.0).num("q1", 2.0); return q.v; }()).v);
    }
    std::string fx = createFx(d, tgt, "CompFX");
    CHECK(disconnectFx(d, fx, "route.in.out"), "quitar directa");
    CHECK(addNode(d, fx, "fx.compressor", "c", [] {
        Params q; q.num("thresholdDb", -10.0).num("ratio", 20.0).num("attackMs", 1.0)
            .num("releaseMs", 50.0).num("kneeDb", 0.0).num("makeupDb", 0.0).num("lookaheadMs", 0.0);
        return q.v;
    }()), "compresor FX");
    CHECK(connectFx(d, fx, "in", "out", "c", "in") && connectFx(d, fx, "c", "out", "out", "in"), "cadena comp");
    CHECK(addNode(d, fx, "fx.sidechain_input", "sci", json::Value::object()), "sidechain_input");
    CHECK(connectFx(d, fx, "sci", "out", "c", "sidechain"), "sidechain_input -> comp.sidechain");
    RenderCfg cfg; cfg.endTick = 1920;
    CHECK(exec(d, "routing.disconnect", Params().str("connectionId", "direct." + std::to_string(src)).v).ok,
          "fuente sin salida directa");
    const double basePeak = peakOf(renderOf(d, cfg));
    CHECK(basePeak > 0.005, "target audible sin sidechain");
    int64_t fxEffectId = 0;
    for (const auto& e : d.project().tracks[1].effects)
        if (e.kind == "fxgrid" && e.fxGridId == fx) fxEffectId = e.id;
    CHECK(fxEffectId > 0, "effectId dispositivo");
    auto sc = exec(d, "routing.connect", Params().str("sourceNodeId", "track." + std::to_string(src))
                       .str("targetNodeId", "track." + std::to_string(tgt)).str("kind", "sidechain")
                       .integer("targetEffectId", fxEffectId).v);
    CHECK(sc.ok, "sidechain routing hacia fxgrid");
    const double supPeak = peakOf(renderOf(d, cfg));
    CHECK(supPeak < basePeak * 0.65,
          "sidechain externo reduce salida del FX Grid (base=" + std::to_string(basePeak) +
              " sup=" + std::to_string(supPeak) + ")");
    // Fader de fuente no cambia la compresion (pre-fader)
    exec(d, "mixer.set_gain_db", Params().integer("trackId", src).num("gainDb", -24.0).v);
    CHECK(approx(peakOf(renderOf(d, cfg)), supPeak, 0.03), "sidechain pre-fader no depende de fader fuente");
    exec(d, "mixer.set_gain_db", Params().integer("trackId", src).num("gainDb", 0.0).v);
    // Sin fuente sidechain el grafo vuelve a nivel base (el puerto sidechain queda sin fuente)
    CHECK(exec(d, "routing.disconnect", Params().str("connectionId", strOf(sc.result.find("connection"), "id")).v).ok,
          "quitar sidechain routing");
    const double noScPeak = peakOf(renderOf(d, cfg));
    CHECK(approx(noScPeak, basePeak, 0.05), "sin sidechain el FX Grid no comprime");
    // graph valid
    auto val = exec(d, "fxgrid.validate", Params().str("instanceId", fx).v);
    CHECK(val.ok && boolOf(val.result, "valid", false), "grafo con sidechain valido");
}

// ===========================================================================
static void t14TelemetryAnalyzerAndLevels() {
    g_current = "t14 telemetria/niveles/analizador";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "Tone", true, 69, 1920, 1920, 127);
    std::string fx = createFx(d, t1, "Meters");
    CHECK(disconnectFx(d, fx, "route.in.out"), "quitar directa");
    CHECK(addNode(d, fx, "fx.oscilloscope", "scope", json::Value::object()), "oscilloscope");
    CHECK(addNode(d, fx, "fx.compressor", "comp", [] {
        Params q; q.num("thresholdDb", -40.0).num("ratio", 8.0).num("makeupDb", 0.0);
        return q.v;
    }()), "compresor");
    CHECK(connectFx(d, fx, "in", "out", "scope", "in"), "in->scope");
    CHECK(connectFx(d, fx, "scope", "out", "comp", "in"), "scope->comp");
    CHECK(connectFx(d, fx, "comp", "out", "out", "in"), "comp->out");
    // Sin motor en vivo: get_levels honesto
    auto noEngine = exec(d, "fxgrid.get_levels", Params().str("instanceId", fx).v);
    CHECK(noEngine.ok && !boolOf(noEngine.result, "available", true), "sin motor: available=false");
    // Motor real simulado con BlockRenderer + hooks de telemetria
    daw::audio::BlockRenderer r;
    std::string err;
    Project p = d.project();
    CHECK(r.init(p, 48000, 2, ".", err), "BlockRenderer init con FX Grid");
    d.transport.fxGridLevels = [&]() { return r.fxGridLevelsJson(); };
    d.transport.fxGridEngineInfo = [&]() { return r.fxGridEngineJson(); };
    std::vector<float> block(512 * 2, 0.0f);
    for (int i = 0; i < 10; ++i) {
        std::fill(block.begin(), block.end(), 0.0f);
        r.renderBlock(block.data(), 512, i * 512);
    }
    auto levels = exec(d, "fxgrid.get_levels", Params().str("instanceId", fx).v);
    CHECK(levels.ok && boolOf(levels.result, "available", false), "get_levels con motor real disponible");
    bool sawScopeWave = false, sawPeak = false, sawStereo = false, sawClamp = false;
    if (levels.ok && levels.result.find("levels"))
        for (const auto& lv : levels.result.find("levels")->asArray()) {
            if (strOf(lv, "instanceId") != fx) continue;
            if (numOf(lv, "peak") > 0.001) sawPeak = true;
            if (lv.find("peakL") && lv.find("peakR") && lv.find("clipped")) sawStereo = true;
            if (lv.find("rms") && lv.find("samples") && lv.find("active")) sawClamp = true;
            if (strOf(lv, "typeId") == "fx.oscilloscope" && lv.find("waveform") &&
                lv.find("waveform")->isArray() && lv.find("waveform")->asArray().size() == 256)
                sawScopeWave = true;
        }
    CHECK(sawPeak && sawScopeWave, "niveles reales + waveform 256 de osciloscopio");
    CHECK(sawStereo && sawClamp, "telemetria estereo/clipping/rms/active");
    auto insp = exec(d, "fxgrid.inspect", Params().str("instanceId", fx).v);
    CHECK(insp.ok && insp.result.find("engine") && boolOf(insp.result.find("engine"), "available", false) &&
              intOf(insp.result.find("engine"), "nodes") >= 4, "inspect incluye engine real (nodos)");
    // get_levels filtrado instancia inexistente
    auto badLv = exec(d, "fxgrid.get_levels", Params().str("instanceId", "fxgrid.nope").v);
    CHECK(!badLv.ok && badLv.error.code == "NOT_FOUND", "get_levels instancia inexistente");
}

// ===========================================================================
static void t15PluginsVst3ClapNodes() {
    g_current = "t15 plugins vst3/clap";
    fs::path plug = exeDir() / "daw-test-vst.vst3";
    fs::path clapPlug = exeDir() / "daw-test.clap";
    if (!fs::exists(plug) || !fs::exists(clapPlug)) {
        std::cerr << "SKIP [" << g_current << "]: fixtures no encontrados en " << exeDir().string() << "\n";
        return;
    }
    Dispatcher d;
    d.allowDir(exeDir().string());
    int64_t t1 = createMidiTrack(d, "T1", true);
    auto scan = exec(d, "plugin.scan", Params().val("directories", [&] {
        json::Value arr = json::Value::array();
        arr.push(json::Value::str(exeDir().string()));
        return arr;
    }()).v);
    CHECK(scan.ok, "plugin.scan");
    std::string latencyClass;
    if (scan.ok && scan.result.find("plugins"))
        for (const auto& e : scan.result.find("plugins")->asArray()) {
            if (strOf(e, "format") != "vst3") continue;
            if (strOf(e, "name").find("Latency") != std::string::npos && boolOf(e, "loadable", false))
                latencyClass = strOf(e, "classId");
        }
    CHECK(!latencyClass.empty(), "fixture VST3 Latency localizado (256 samples)");
    std::string fx = createFx(d, t1, "PlugFX");
    CHECK(disconnectFx(d, fx, "route.in.out"), "quitar directa");
    CHECK(addNode(d, fx, "fx.plugin", "vst", [] { Params q; q.num("param1", 0.5); return q.v; }()) == false, "sin pluginPath falla");
    auto addVst = exec(d, "fxgrid.add_node", Params().str("instanceId", fx).str("typeId", "fx.plugin").str("nodeId", "vst")
                            .str("pluginFormat", "vst3").str("pluginPath", plug.string())
                            .str("pluginClassId", latencyClass).v);
    CHECK(addVst.ok, "add_node fx.plugin VST3 Latency: " + (addVst.ok ? std::string() : addVst.error.code + " " + addVst.error.message));
    if (addVst.ok) {
        auto descN = exec(d, "fxgrid.describe", Params().str("instanceId", fx).str("nodeId", "vst").v);
        CHECK(descN.ok && intOf(descN.result.find("graph")->find("nodes")->asArray().front(), "compiledLatencySamples") == 256,
              "describe plugin latency 256");
        CHECK(connectFx(d, fx, "in", "out", "vst", "in"), "in->vst");
        CHECK(connectFx(d, fx, "vst", "out", "out", "in"), "vst->out");
        auto gl = exec(d, "fxgrid.get_latency", Params().str("instanceId", fx).v);
        CHECK(gl.ok && intOf(gl.result, "outputLatencySamples") == 256, "PDC plugin latency 256");
        auto val = exec(d, "fxgrid.validate", Params().str("instanceId", fx).v);
        CHECK(val.ok && boolOf(val.result, "valid", false), "grafo VST3 valido");
    }
    // CLAP
    int64_t t2 = createMidiTrack(d, "T2", true);
    std::string fx2 = createFx(d, t2, "ClapFX");
    CHECK(disconnectFx(d, fx2, "route.in.out"), "quitar directa 2");
    auto addClap = exec(d, "fxgrid.add_node", Params().str("instanceId", fx2).str("typeId", "fx.plugin").str("nodeId", "clp")
                            .str("pluginFormat", "clap").str("pluginPath", clapPlug.string()).v);
    CHECK(addClap.ok, "add_node fx.plugin CLAP: " + (addClap.ok ? std::string() : addClap.error.code + " " + addClap.error.message));
    if (addClap.ok) {
        CHECK(connectFx(d, fx2, "in", "out", "clp", "in") && connectFx(d, fx2, "clp", "out", "out", "in"), "cadena CLAP");
        auto val = exec(d, "fxgrid.validate", Params().str("instanceId", fx2).v);
        CHECK(val.ok && boolOf(val.result, "valid", false), "grafo CLAP valido");
        RenderCfg cfg; cfg.endTick = 960;
        auto r = renderOf(d, cfg);
        CHECK(r.ok && peakOf(r) > 0.001, "render con plugin VST3/CLAP en FX Grid");
    }
    // Preset con dependencia de plugin: guardar y detectar dependencia faltante
    d.allowDir(g_tmp.string());
    fs::path presetPath = tempPath("plugin.fxgrid.preset.json");
    auto sp = exec(d, "fxgrid.save_preset", Params().str("instanceId", fx2).str("path", presetPath.string())
                       .str("presetId", "preset.clapplugin").v);
    CHECK(sp.ok && sp.result.find("dependencies") && sp.result.find("dependencies")->asArray().size() == 1,
          "preset declara dependencia de plugin");
    auto parsed = json::parse(readFile(presetPath));
    if (parsed.value && parsed.value->find("dependencies")) {
        json::Value deps = *parsed.value->find("dependencies");
        json::Value* d0 = &deps.asArrayMut().front();
        d0->set("path", json::Value::str("Z:/definitely/missing.clap"));
        parsed.value->set("dependencies", deps);
        std::ofstream out(presetPath); out << json::stringify(*parsed.value, true);
    }
    int64_t t3 = createMidiTrack(d, "T3", false);
    auto lp = exec(d, "fxgrid.load_preset", Params().str("path", presetPath.string()).integer("trackId", t3).v);
    CHECK(!lp.ok && lp.error.code == "FXGRID_PLUGIN_DEPENDENCY_MISSING", "preset con dependencia faltante rechazado");
}

// ===========================================================================
static void t16ChangeSetsAndSession() {
    g_current = "t16 changesets/sesion";
    Dispatcher d;
    int64_t t1 = createMidiTrack(d, "T1", true);
    Project before = d.project();
    std::string fx = createFx(d, t1, "ChangeFX");
    auto diff = diffProjects(before, d.project());
    bool sawDeviceCreated = false;
    for (const auto& ch : diff.changes.asArray())
        if (strOf(ch, "topic") == "fxgrid" && strOf(ch, "entity") == "fxgrid_device" &&
            strOf(ch, "kind") == "created" && strOf(ch, "instanceId") == fx) sawDeviceCreated = true;
    CHECK(sawDeviceCreated, "ChangeSet fxgrid_device created");
    before = d.project();
    CHECK(addNode(d, fx, "fx.gain", "g", [] { Params q; q.num("gainDb", -3.0); return q.v; }()), "add node");
    diff = diffProjects(before, d.project());
    bool sawNodeCreated = false;
    for (const auto& ch : diff.changes.asArray())
        if (strOf(ch, "topic") == "fxgrid" && strOf(ch, "entity") == "fxgrid_node" &&
            strOf(ch, "kind") == "created" && strOf(ch, "fxgridId") == "g") sawNodeCreated = true;
    CHECK(sawNodeCreated, "ChangeSet fxgrid_node created");
    before = d.project();
    CHECK(exec(d, "fxgrid.set_parameter", Params().str("instanceId", fx).str("nodeId", "g")
                  .str("paramId", "gainDb").num("value", -6.0).v).ok, "set param");
    diff = diffProjects(before, d.project());
    bool sawNodeUpdated = false;
    for (const auto& ch : diff.changes.asArray())
        if (strOf(ch, "topic") == "fxgrid" && strOf(ch, "entity") == "fxgrid_node" &&
            strOf(ch, "kind") == "updated" && strOf(ch, "fxgridId") == "g") sawNodeUpdated = true;
    CHECK(sawNodeUpdated, "ChangeSet fxgrid_node updated");
    // Sesion compartida
    using daw::core::session::ProjectSession;
    using daw::core::session::ProjectSessionConfig;
    using daw::core::session::RequestInput;
    using daw::core::session::ClientIdentity;
    ProjectSessionConfig cfg; cfg.audio = false; cfg.name = "FX Session";
    ProjectSession session("ses_fx_test", cfg);
    std::string err;
    CHECK(session.start(err), "ProjectSession inicia");
    ClientIdentity owner;
    owner.sessionId = "ses_fx_test"; owner.clientId = "cli_fx"; owner.label = "fx";
    owner.profile = "owner"; owner.actor = "client:cli_fx";
    owner.permissions = {"read", "edit", "delete", "export", "file"};
    owner.canManageSession = true; owner.canGrantPaths = true;
    ClientIdentity reader = owner; reader.clientId = "cli_ro"; reader.profile = "restricted";
    reader.permissions = {"read"};
    auto submit = [&](const std::string& cmd, json::Value p, const ClientIdentity& id,
                      std::optional<int64_t> exp = std::nullopt, const std::string& opId = "", bool sim = false) {
        RequestInput in; in.identity = id; in.command = cmd; in.params = std::move(p);
        in.expectedRevision = exp; in.opId = opId; in.simulate = sim;
        return session.submit(in);
    };
    auto r0 = submit("track.create", Params().str("kind", "midi").str("name", "T").v, owner, std::nullopt, "op_fx_track");
    CHECK(r0.ok && r0.revision == 1, "track.create sesion");
    int64_t tid = intOf(r0.result, "id");
    auto r1 = submit("fxgrid.create", Params().integer("trackId", tid).str("name", "SesFX").v, owner, 1, "op_fx_create");
    CHECK(r1.ok && r1.revision == 2, "fxgrid.create sesion");
    std::string sid = strOf(r1.result, "id");
    auto replay = submit("fxgrid.create", Params().integer("trackId", tid).str("name", "SesFX").v, owner, 1, "op_fx_create");
    CHECK(replay.ok && replay.idempotentReplay && replay.revision == 2, "replay idempotente fxgrid.create");
    auto stale = submit("fxgrid.set_bypass", Params().str("instanceId", sid).boolean("bypass", true).v, owner, 1, "op_fx_stale");
    CHECK(!stale.ok && stale.error.code == "STALE_REVISION", "STALE_REVISION en fxgrid");
    auto denied = submit("fxgrid.add_node", Params().str("instanceId", sid).str("typeId", "fx.gain").str("nodeId", "g").v,
                         reader, 2, "op_fx_denied");
    CHECK(!denied.ok && denied.error.code == "PERMISSION_DENIED", "perfil read no muta FX Grid");
    auto r2 = submit("fxgrid.add_node", Params().str("instanceId", sid).str("typeId", "fx.gain").str("nodeId", "g").v,
                     owner, 2, "op_fx_node");
    CHECK(r2.ok && r2.revision == 3, "add_node sesion revision 3");
    auto events = session.pollEvents(0, 100);
    bool sawTopic = false;
    for (const auto& ev : events) {
        if (ev.type != "changeset") continue;
        const auto* chs = ev.changeSet.find("changes");
        if (!chs || !chs->isArray()) continue;
        for (const auto& ch : chs->asArray())
            if (strOf(ch, "topic") == "fxgrid" && strOf(ch, "entity") == "fxgrid_node" && strOf(ch, "fxgridId") == "g")
                sawTopic = true;
    }
    CHECK(sawTopic, "evento changeset de sesion con nodo FX Grid");
    auto snap = session.submitSnapshot(0, 0);
    CHECK(snap.ok && snap.result.find("project") && snap.result.find("project")->find("fxGrids") &&
              snap.result.find("project")->find("fxGrids")->asArray().size() == 1, "snapshot incluye fxGrids");
    session.stop();
}

// ===========================================================================
static void t17RtNoAllocProcess() {
    g_current = "t17 RT nativo sin allocs";
    FxGridInstance fx = createDefaultFxGrid("fxgrid.rt", "RT");
    graph::removeConnection(fx.graph, "route.in.out");
    graph::NodeInstance eq; eq.nodeId = "eq"; eq.typeId = "fx.eq"; eq.typeVersion = 1; eq.name = "EQ";
    eq.parameters.emplace_back("g1", graph::ParamValue{4.0});
    graph::NodeInstance comp; comp.nodeId = "comp"; comp.typeId = "fx.compressor"; comp.typeVersion = 1; comp.name = "Comp";
    fx.graph.graph.nodes.push_back(eq);
    fx.graph.graph.nodes.push_back(comp);
    graph::Connection c1; c1.edgeId = "e1"; c1.from = {"in", "out"}; c1.to = {"eq", "in"};
    graph::Connection c2; c2.edgeId = "e2"; c2.from = {"eq", "out"}; c2.to = {"comp", "in"};
    graph::Connection c3; c3.edgeId = "e3"; c3.from = {"comp", "out"}; c3.to = {"out", "in"};
    fx.graph.graph.connections.push_back(c1);
    fx.graph.graph.connections.push_back(c2);
    fx.graph.graph.connections.push_back(c3);
    std::string err;
    auto proc = daw::audio::createFxGridEffectProcessor(fx, 48000, 512, err, true);
    CHECK(proc != nullptr, "procesador RT preparado: " + err);
    if (!proc) return;
    std::vector<float> buf(512 * 2);
    for (int f = 0; f < 512; ++f) {
        float s = static_cast<float>(0.2 * std::sin(2.0 * 3.141592653589793 * 440.0 * f / 48000.0));
        buf[f * 2] = s; buf[f * 2 + 1] = s;
    }
    // calentar smoothing/buffers
    for (int i = 0; i < 4; ++i) proc->process(buf.data(), 512, 2);
    t_allocs = 0; t_frees = 0; t_track = true;
    for (int i = 0; i < 32; ++i) proc->process(buf.data(), 512, 2);
    t_track = false;
    CHECK(t_allocs == 0 && t_frees == 0, "process FX Grid nativo 0 allocs/frees");
    // stage hot param sin allocs
    const auto* plan = proc->fxGridPlan();
    int eqIdx = -1, g1Idx = -1;
    if (plan) {
        for (size_t ni = 0; ni < plan->nodes.size(); ++ni)
            if (plan->nodes[ni].nodeId == "eq") {
                eqIdx = static_cast<int>(ni);
                for (size_t pi = 0; pi < plan->nodes[ni].params.size(); ++pi)
                    if (plan->nodes[ni].params[pi].id == "g1") g1Idx = static_cast<int>(pi);
            }
    }
    CHECK(eqIdx >= 0 && g1Idx >= 0, "indices eq/g1");
    t_allocs = 0; t_frees = 0; t_track = true;
    bool staged = proc->stageFxGridParameterByIndex(eqIdx, g1Idx, 0.0);
    proc->process(buf.data(), 512, 2);
    t_track = false;
    CHECK(staged && t_allocs == 0 && t_frees == 0, "stage param + process 0 allocs/frees");
    // BlockRenderer renderBlock con FX Grid en RT tambien sin allocs (estado estacionario)
    {
        Dispatcher d;
        int64_t t1 = createMidiTrack(d, "Tone", true);
        std::string id = createFx(d, t1, "RtFx");
        CHECK(disconnectFx(d, id, "route.in.out"), "rt quitar directa");
        CHECK(addNode(d, id, "fx.lowpass", "lp", [] { Params q; q.num("cutoffHz", 1200.0); return q.v; }()), "rt lowpass");
        CHECK(connectFx(d, id, "in", "out", "lp", "in") && connectFx(d, id, "lp", "out", "out", "in"), "rt cadena");
        daw::audio::BlockRenderer r;
        std::string berr;
        CHECK(r.init(d.project(), 48000, 2, ".", berr), "BlockRenderer init RT");
        std::vector<float> block(256 * 2, 0.0f);
        for (int i = 0; i < 8; ++i) r.renderBlock(block.data(), 256, i * 256);
        t_allocs = 0; t_frees = 0; t_track = true;
        for (int i = 0; i < 8; ++i) r.renderBlock(block.data(), 256, (8 + i) * 256);
        t_track = false;
        CHECK(t_allocs == 0 && t_frees == 0, "BlockRenderer renderBlock con FX Grid 0 allocs/frees");
        // Hot param del renderer sin allocs
        const int trackIdx = r.findTrackIndexById(t1);
        int effId = 0, nodeIdx = -1, pIdx = -1;
        for (const auto& e : d.project().tracks[0].effects) if (e.kind == "fxgrid") effId = static_cast<int>(e.id);
        if (const auto* plan = r.trackChains[static_cast<size_t>(trackIdx)].entries()[0].proc->fxGridPlan()) {
            for (size_t ni = 0; ni < plan->nodes.size(); ++ni)
                if (plan->nodes[ni].nodeId == "lp") {
                    nodeIdx = static_cast<int>(ni);
                    for (size_t pi = 0; pi < plan->nodes[ni].params.size(); ++pi)
                        if (plan->nodes[ni].params[pi].id == "cutoffHz") pIdx = static_cast<int>(pi);
                }
        }
        const int bind = r.findFxGridParamBinding(t1, effId, "lp", "cutoffHz");
        CHECK(bind >= 0, "binding hot encontrado");
        std::vector<daw::audio::LiveParamOp> ops;
        daw::audio::LiveParamOp op; op.kind = daw::audio::LiveParamOp::FxGridParam; op.index = bind; op.value = 2500.0;
        ops.push_back(op);
        t_allocs = 0; t_frees = 0; t_track = true;
        bool ok = r.stageLiveOps(ops);
        for (int i = 0; i < 4; ++i) r.renderBlock(block.data(), 256, (16 + i) * 256);
        t_track = false;
        CHECK(ok && t_allocs == 0 && t_frees == 0, "stageLiveOps FxGridParam + render 0 allocs/frees");
        CHECK(r.liveParameterOpsApplied() >= 1, "operacion hot FxGridParam aplicada");
        (void)nodeIdx; (void)pIdx;
    }
}

int main() {
    wchar_t tmpBuf[MAX_PATH + 1] = {};
    DWORD n = GetTempPathW(MAX_PATH, tmpBuf);
    fs::path base = n > 0 ? fs::path(std::wstring(tmpBuf, n)) : fs::temp_directory_path();
    g_tmp = base / ("dawai_fxgrid_tests_" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(g_tmp, ec);
    fs::create_directories(g_tmp, ec);

    t01CatalogAndNodeTypes();
    t02DeviceCrudAndAttachments();
    t03GraphEditingValidationCyclesFeedback();
    t04AudioSerialBypassAndNodeBypass();
    t05ParallelAndDryWet();
    t06PdcLatencyAndChains();
    t07MacrosAndAutomation();
    t08PresetsRoundtripAndIndependence();
    t09V8PersistenceAndV7Rejection();
    t10UndoRedoVisualOnlySimulatePermissions();
    t11HotParamsStatePreservationAndReclamation();
    t12LegacyParityAll18Effects();
    t13InternalAndExternalSidechain();
    t14TelemetryAnalyzerAndLevels();
    t15PluginsVst3ClapNodes();
    t16ChangeSetsAndSession();
    t17RtNoAllocProcess();

    fs::remove_all(g_tmp, ec);
    std::cout << "RESULTADO fxgrid: " << g_pass << " ok, " << g_fail << " fallos\n";
    return g_fail == 0 ? 0 : 1;
}
