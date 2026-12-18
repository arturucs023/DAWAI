// Fase 2B.4 - Pruebas headless de dawdsp/dawgraph (sin Qt).
// Incluye detector global de asignaciones en el camino RT del runtime.
#define NOMINMAX
#include "graph/BuiltinNodes.hpp"
#include "graph/GraphApi.hpp"
#include "graph/GraphCompiler.hpp"
#include "graph/GraphPublication.hpp"
#include "graph/GraphRuntime.hpp"
#include "graph/GraphSerialization.hpp"
#include "graph/GraphValidation.hpp"
#include "graph/NodeRegistry.hpp"
#include "dsp/DspPrimitives.hpp"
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
void operator delete(void* p, size_t, std::align_val_t al) noexcept {
    if (p && t_track) ++t_frees;
    trackedFree(p, static_cast<size_t>(al));
}
void operator delete[](void* p, size_t, std::align_val_t al) noexcept {
    if (p && t_track) ++t_frees;
    trackedFree(p, static_cast<size_t>(al));
}

using namespace daw::graph;
namespace json = daw::json;

static int g_pass = 0, g_fail = 0;
static std::string g_test;

#define CHECK(cond, msg)                                                                                              \
    do {                                                                                                              \
        if (cond) { ++g_pass; }                                                                                       \
        else { std::cerr << "FAIL [" << g_test << "] linea " << __LINE__ << ": " << msg << "\n"; ++g_fail; }          \
    } while (0)

static bool near(double a, double b, double tol = 1e-6) { return std::fabs(a - b) <= tol; }
static void checkDelayBypass(const NodeRegistry& reg, GraphDocument dd);
static bool hasCode(const std::vector<GraphError>& errs, const std::string& code) {
    for (const auto& e : errs) if (e.code == code) return true;
    return false;
}
static bool hasCode(const ValidationResult& r, const std::string& code) { return hasCode(r.errors, code); }

static GraphDocument baseDoc(const std::string& id = "test.graph") {
    GraphDocument d = createGraphDocument(id, "Test Graph");
    d.processing.maxBlockFrames = 512;
    d.processing.maxEventsPerBlock = 256;
    return d;
}

static void setParam(GraphDocument& d, const std::string& node, const std::string& param, ParamValue v) {
    if (!setNodeParameter(d, node, param, std::move(v))) std::cerr << "setNodeParameter fallo " << node << "/" << param << "\n";
}

static void connect(GraphDocument& d, const std::string& edge, const std::string& fromNode, const std::string& fromPort,
                    const std::string& toNode, const std::string& toPort, bool feedback = false, double gain = 1.0) {
    addConnection(d, edge, fromNode, fromPort, toNode, toPort, feedback, gain);
}

static std::shared_ptr<const CompiledGraph> compileOk(const GraphDocument& d, const NodeRegistry& reg,
                                                      const CompileOptions& opt = {}) {
    CompileResult r = compileGraph(d, reg, opt);
    if (!r.ok) {
        std::cerr << "compile fallo [" << d.graphId << "]: " << graphErrorsToString(r.errors) << "\n";
        ++g_fail;
        return nullptr;
    }
    return r.compiled;
}

static GraphRuntime makeRuntime(const std::shared_ptr<const CompiledGraph>& plan, const RuntimePrepareOptions& opt = {}) {
    GraphRuntime rt;
    std::string err;
    if (!rt.prepare(plan, opt, err)) {
        std::cerr << "prepare fallo: " << err << "\n";
        ++g_fail;
    }
    return rt;
}

struct Rendered {
    std::vector<float> out;
    RuntimeTelemetry telemetry;
};

static Rendered renderGraph(GraphRuntime& rt, int totalFrames, int blockFrames, const std::vector<float>& stereoIn = {},
                            const std::vector<float>& monoIn = {}, bool trackAllocs = false) {
    Rendered r;
    r.out.assign(static_cast<size_t>(totalFrames) * 2u, 0.0f);
    int pos = 0;
    while (pos < totalFrames) {
        const int n = std::min(blockFrames, totalFrames - pos);
        RuntimeBlockContext ctx;
        ctx.frames = n;
        ctx.startSample = pos;
        ctx.inputStereo = stereoIn.empty() ? nullptr : stereoIn.data() + static_cast<size_t>(pos) * 2u;
        ctx.inputMono = monoIn.empty() ? nullptr : monoIn.data() + static_cast<size_t>(pos);
        ctx.outputStereo = r.out.data() + static_cast<size_t>(pos) * 2u;
        if (trackAllocs) {
            t_track = true;
            t_allocs = 0;
            t_frees = 0;
        }
        const bool ok = rt.process(ctx);
        if (trackAllocs) t_track = false;
        if (!ok) {
            std::cerr << "process fallo en pos " << pos << "\n";
            ++g_fail;
        }
        pos += n;
    }
    r.telemetry = rt.telemetry();
    return r;
}

// ---------------- Tests ----------------

static void testDspPrimitives() {
    g_test = "dsp/primitives";
    CHECK(near(daw::dsp::dbToLinear(0.0), 1.0), "0 dB = 1");
    CHECK(near(daw::dsp::dbToLinear(-6.020599913279624), 0.5, 1e-9), "-6.0206 dB = 0.5");
    float nan = std::numeric_limits<float>::quiet_NaN();
    float inf = std::numeric_limits<float>::infinity();
    float tiny = 1e-42f;
    float ok = 2.5f;
    CHECK(daw::dsp::sanitizeSample(nan) && nan == 0.0f, "NaN sanitizado");
    CHECK(daw::dsp::sanitizeSample(inf) && inf == 0.0f, "Inf sanitizado");
    CHECK(daw::dsp::sanitizeSample(tiny) && tiny == 0.0f, "subnormal aplanado");
    CHECK(!daw::dsp::sanitizeSample(ok) && ok == 2.5f, "valor finito normal intacto (sin clipping)");
    daw::dsp::DelayLine dl;
    dl.prepare(4, 2);
    dl.reset();
    float out = -1.0f;
    for (int i = 1; i <= 6; ++i) {
        out = dl.read(0, 4);
        dl.write(0, static_cast<float>(i));
        dl.advance();
        if (i <= 4) CHECK(out == 0.0f, "delay history vacío");
        else CHECK(out == static_cast<float>(i - 4), "delay 4 exacto");
    }
    daw::dsp::SmoothedValue sm;
    sm.configure(48000.0, 5.0);
    sm.reset(0.0);
    double first = sm.process(1.0);
    CHECK(first > 0.0 && first < 0.01, "smoother no salta");
    for (int i = 0; i < 4800; ++i) sm.process(1.0);
    CHECK(near(sm.current(), 1.0, 1e-6), "smoother converge");
}

static void testRegistryDescriptorsAndParams() {
    g_test = "registry/descriptors";
    NodeRegistry reg;
    auto types = reg.list();
    CHECK(types.size() >= 23, "tipos built-in registrados");
    size_t total = 0;
    json::Value page = reg.listJson(0, 5, &total);
    CHECK(total == types.size(), "listJson total");
    CHECK(page.find("types") && page.find("types")->asArray().size() == 5, "paginación limit");
    CHECK(page.find("descriptorSchemaVersion") && page.find("descriptorSchemaVersion")->asInt() == kDescriptorSchemaVersion,
          "descriptor schema version");
    json::Value page2 = reg.listJson(5, 100, &total);
    CHECK(page2.find("types")->asArray().size() == total - 5, "paginación offset");
    bool found = false;
    json::Value desc = describeNodeTypeToJson(reg, "dsp.gain", 1, &found);
    CHECK(found && desc.find("ok")->asBool(), "describe dsp.gain");
    const json::Value* d = desc.find("descriptor");
    CHECK(d && d->find("typeId")->asString() == "dsp.gain", "typeId descriptor");
    bool hasGain = false, hasLatency = false;
    for (const auto& p : d->find("parameters")->asArray()) {
        if (p.find("paramId")->asString() == "gainDb") {
            hasGain = true;
            CHECK(p.find("unit")->asString() == "dB", "unidad dB");
            CHECK(p.find("automatable")->asBool() && p.find("modulable")->asBool(), "gainDb automatizable/modulable");
            CHECK(near(p.find("modulationDepth")->asDouble(), 12.0), "modulationDepth");
            CHECK(p.find("smoothingMs")->asDouble() == 5.0, "smoothingMs");
        }
    }
    CHECK(hasGain, "parámetro gainDb presente");
    json::Value ldesc = describeNodeTypeToJson(reg, "dsp.lookahead_gain", 1, &found);
    for (const auto& p : ldesc.find("descriptor")->find("parameters")->asArray()) {
        if (p.find("paramId")->asString() == "latencySamples") hasLatency = p.find("requiresRecompile")->asBool();
    }
    CHECK(hasLatency, "latencySamples estructural");
    json::Value unknown = describeNodeTypeToJson(reg, "no.such", 1, &found);
    CHECK(!found && !unknown.find("ok")->asBool() && unknown.find("error")->find("code")->asString() == "GRAPH_UNKNOWN_NODE_TYPE",
          "describe desconocido estructurado");
    // Compatibilidad estricta de puertos
    auto sd = reg.find("dsp.gain", 1);
    auto sm = reg.find("dsp.gain_mono", 1);
    auto si = reg.find("signal.sine", 1);
    auto mi = reg.find("event.midi_source", 1);
    auto cs = reg.find("control.source", 1);
    CHECK(sd && sm && si && mi && cs, "descriptores disponibles");
    if (sd && sm && si && mi && cs) {
        CHECK(checkPortCompatibility(*sd->findPort("out"), *sd->findPort("in")) == PortCompatibility::Compatible,
              "stereo->stereo compatible");
        CHECK(checkPortCompatibility(*si->findPort("out"), *sm->findPort("in")) == PortCompatibility::IncompatibleChannels,
              "stereo->mono incompatible (requiere adaptador)");
        CHECK(checkPortCompatibility(*mi->findPort("midi"), *sd->findPort("in")) == PortCompatibility::IncompatibleType,
              "midi->audio incompatible");
        CHECK(checkPortCompatibility(*cs->findPort("out"), *sd->findPort("gainMod")) == PortCompatibility::IncompatibleType,
              "control->modulation incompatible sin adaptador");
    }
    // AudioMulti: canales deben coincidir
    PortDescriptor multi2, multi4;
    multi2.direction = PortDirection::Output; multi2.type = SignalType::AudioMulti; multi2.channels = 2;
    multi4.direction = PortDirection::Input; multi4.type = SignalType::AudioMulti; multi4.channels = 4;
    CHECK(checkPortCompatibility(multi2, multi4) == PortCompatibility::IncompatibleChannels, "AudioMulti 2 vs 4 incompatible");
    // Normalización de parámetros universal: lineal, log, integer, bool, enum
    ParamDescriptor lin;
    lin.type = GraphParamType::Float; lin.minValue = -60; lin.maxValue = 24; lin.defaultValue = 0.0;
    CHECK(near(paramNormalize(lin, -18.0), 0.5), "normalize lineal");
    CHECK(near(paramDenormalize(lin, 0.5), -18.0), "denormalize lineal");
    ParamDescriptor logp;
    logp.type = GraphParamType::Float; logp.minValue = 20; logp.maxValue = 20000; logp.scale = ParamScale::Logarithmic;
    logp.defaultValue = 440.0;
    CHECK(near(paramDenormalize(logp, paramNormalize(logp, 440.0)), 440.0, 1e-6), "normalize/denormalize log roundtrip");
    ParamDescriptor ip;
    ip.type = GraphParamType::Integer; ip.minValue = 0; ip.maxValue = 127; ip.defaultValue = int64_t(60);
    CHECK(near(paramDenormalize(ip, 0.5), 64.0, 0.5), "integer denormalize redondea");
    ParamDescriptor bp;
    bp.type = GraphParamType::Boolean; bp.defaultValue = false;
    CHECK(paramDenormalize(bp, 0.9) == 1.0 && paramDenormalize(bp, 0.1) == 0.0, "bool denormalize");
    ParamDescriptor ep;
    ep.type = GraphParamType::Enum; ep.enumValues = {{"sine", "Sine"}, {"triangle", "Triangle"}, {"square", "Square"}};
    ep.defaultValue = std::string("sine");
    CHECK(near(paramNormalize(ep, 1.0), 0.5), "enum normalize índice");
    CHECK(std::get<std::string>(paramValueFromReal(ep, paramDenormalize(ep, 0.99))) == "square", "enum denormalize");
    GraphError perr;
    CHECK(!validateParamValue(ep, ParamValue(std::string("saw")), perr) && perr.code == "GRAPH_INVALID_ENUM_VALUE",
          "enum inválido rechazado");
    // Latencia por defecto del descriptor (sin parámetro explícito)
    NodeInstance ln; ln.nodeId = "n"; ln.typeId = "dsp.lookahead_gain"; ln.typeVersion = 1;
    const NodeDescriptor* ld = reg.find("dsp.lookahead_gain", 1);
    CHECK(ld && descriptorLatencySamples(*ld, ln, false) == 64, "latencia por defecto 64");
    CHECK(ld && descriptorLatencySamples(*ld, ln, true) == 0, "bypass elimina latencia declarada");
    // Registro personalizado: sin runtime no se acepta silenciosamente
    NodeDescriptor custom = *sd;
    custom.typeId = "custom.test";
    CHECK(reg.registerDescriptor(custom, false), "registro descriptor custom");
    CHECK(!reg.registerDescriptor(custom, false), "duplicado rechazado");
}

static void testValidationErrors() {
    g_test = "validation/errors";
    NodeRegistry reg;
    // Grafo vacío válido
    {
        GraphDocument d = baseDoc("empty");
        ValidationResult r = validateGraphDocument(d, reg);
        CHECK(r.valid, "grafo vacío válido");
    }
    // Schema desconocido
    {
        GraphDocument d = baseDoc();
        d.schemaVersion = 2;
        ValidationResult r = validateGraphDocument(d, reg);
        CHECK(!r.valid && hasCode(r, "GRAPH_UNSUPPORTED_SCHEMA"), "schema desconocido rechazado");
    }
    // Errores de nodos/parámetros/puertos
    {
        GraphDocument d = baseDoc();
        addNode(d, "bad/id", "signal.sine");
        addNode(d, "n1", "signal.sine");
        addNode(d, "n1", "signal.sine");
        addNode(d, "n2", "no.such");
        addNode(d, "n3", "signal.sine", 9);
        addNode(d, "g", "dsp.gain");
        setNodeParameter(d, "g", "gainDb", std::numeric_limits<double>::quiet_NaN());
        setNodeParameter(d, "g", "nope", 1.0);
        addNode(d, "goor", "dsp.gain");
        setNodeParameter(d, "goor", "gainDb", 100.0);
        addNode(d, "la", "dsp.lookahead_gain");
        setNodeParameter(d, "la", "latencySamples", 4.5);
        addNode(d, "s", "signal.sine");
        findNode(d.graph, "s")->bypass = true;
        connect(d, "e1", "n1", "out", "g", "in");
        connect(d, "e2", "n1", "out", "g", "in");
        connect(d, "e3", "s", "nope", "g", "gainMod");
        connect(d, "e4", "g", "out", "g", "in");
        connect(d, "e5", "s", "out", "g", "gainMod"); // estéreo -> modulación
        connect(d, "e6", "n2", "x", "g", "in");
        connect(d, "e1", "n1", "out", "g", "in");
        ValidationResult r = validateGraphDocument(d, reg);
        CHECK(!r.valid, "grafo inválido");
        CHECK(hasCode(r, "GRAPH_INVALID_ID"), "id inválido");
        CHECK(hasCode(r, "GRAPH_DUPLICATE_ID"), "id duplicado");
        CHECK(hasCode(r, "GRAPH_UNKNOWN_NODE_TYPE"), "tipo desconocido");
        CHECK(hasCode(r, "GRAPH_UNSUPPORTED_NODE_VERSION"), "versión no soportada");
        CHECK(hasCode(r, "GRAPH_PARAMETER_OUT_OF_RANGE"), "parámetro fuera de rango");
        CHECK(hasCode(r, "GRAPH_NON_FINITE_PARAMETER"), "NaN rechazado");
        CHECK(hasCode(r, "GRAPH_UNKNOWN_PARAMETER"), "parámetro desconocido");
        CHECK(hasCode(r, "GRAPH_INVALID_PARAMETER_TYPE"), "tipo de parámetro inválido");
        CHECK(hasCode(r, "GRAPH_BYPASS_NOT_SUPPORTED"), "bypass no soportado");
        CHECK(hasCode(r, "GRAPH_INCOMPATIBLE_PORTS"), "puertos incompatibles");
        CHECK(hasCode(r, "GRAPH_PORT_NOT_FOUND"), "puerto inexistente");
        CHECK(hasCode(r, "GRAPH_INPUT_MULTIPLE_CONNECTIONS"), "múltiples conexiones no permitidas");
    }
    // Mono->estéreo sin adaptador, duplicados de endpoints, dirección inválida
    {
        GraphDocument d = baseDoc();
        addNode(d, "src", "signal.sine");
        addNode(d, "mono", "dsp.gain_mono");
        addNode(d, "out", "io.audio_output");
        connect(d, "e1", "src", "out", "mono", "in");
        connect(d, "e2", "mono", "out", "out", "in");
        connect(d, "e3", "out", "in", "src", "out");
        connect(d, "e4", "src", "out", "out", "in");
        addNode(d, "g", "dsp.gain");
        connect(d, "e5", "src", "out", "g", "in");
        connect(d, "e5", "src", "out", "g", "in");
        ValidationResult r = validateGraphDocument(d, reg);
        CHECK(hasCode(r, "GRAPH_INCOMPATIBLE_PORTS"), "mono/stereo sin adaptador rechazado");
        CHECK(hasCode(r, "GRAPH_INVALID_PORT_DIRECTION"), "dirección inválida");
        CHECK(hasCode(r, "GRAPH_DUPLICATE_CONNECTION"), "conexión duplicada");
        CHECK(hasCode(r, "GRAPH_DUPLICATE_ID"), "edgeId duplicado");
    }
    // Ciclos y feedback
    {
        GraphDocument d = baseDoc();
        addNode(d, "g1", "dsp.gain");
        addNode(d, "g2", "dsp.gain");
        connect(d, "c1", "g1", "out", "g2", "in");
        connect(d, "c2", "g2", "out", "g1", "in");
        ValidationResult r = validateGraphDocument(d, reg);
        CHECK(hasCode(r, "GRAPH_CYCLE_NOT_ALLOWED"), "ciclo algebraico rechazado");

        GraphDocument d2 = baseDoc();
        addNode(d2, "lfo", "control.lfo");
        addNode(d2, "g", "dsp.gain");
        connect(d2, "f1", "lfo", "out", "g", "gainMod", true, 0.5);
        ValidationResult r2 = validateGraphDocument(d2, reg);
        CHECK(hasCode(r2, "GRAPH_UNSUPPORTED_FEEDBACK"), "feedback de modulación no soportado en 2B.4");

        GraphDocument d3 = baseDoc();
        addNode(d3, "src", "signal.sine");
        addNode(d3, "g", "dsp.gain");
        addNode(d3, "g2", "dsp.gain");
        addNode(d3, "out", "io.audio_output");
        connect(d3, "a", "src", "out", "g", "in");
        connect(d3, "b", "g", "out", "out", "in");
        connect(d3, "fb", "g2", "out", "g", "in", true, 0.5); // no forma ciclo + segunda conexión a g.in
        ValidationResult r3 = validateGraphDocument(d3, reg);
        CHECK(hasCode(r3, "GRAPH_FEEDBACK_EDGE_NOT_IN_CYCLE"), "feedback fuera de ciclo detectado");
        CHECK(hasCode(r3, "GRAPH_INPUT_MULTIPLE_CONNECTIONS"), "múltiple conexión detectada");

        GraphDocument d4 = baseDoc();
        addNode(d4, "m", "dsp.mixer");
        addNode(d4, "out", "io.audio_output");
        connect(d4, "loop", "m", "out", "m", "in2", true, 1.5);
        connect(d4, "toout", "m", "out", "out", "in");
        ValidationResult r4 = validateGraphDocument(d4, reg);
        CHECK(hasCode(r4, "GRAPH_FEEDBACK_GAIN_OUT_OF_RANGE"), "feedbackGain > 1 rechazado");
    }
    // Automatización inválida
    {
        GraphDocument d = baseDoc();
        addNode(d, "g", "dsp.lookahead_gain");
        addNode(d, "s", "signal.sine");
        setAutomationLane(d, "l1", "g", "gainDb", {{0.0, 0.0, "linear"}, {10.0, -6.0, "linear"}});
        setAutomationLane(d, "l2", "g", "latencySamples", {{0.0, 10.0, "linear"}});
        setAutomationLane(d, "l3", "g", "gainDb", {{5.0, 999.0, "linear"}, {5.0, 1.0, "linear"}});
        // lane duplicada sobre gainDb no está en l2; l3 target misma? es otra lane distinta param latencySamples
        setAutomationLane(d, "l4", "s", "phase", {{0.0, 0.5, "linear"}});
        setAutomationLane(d, "l5", "s", "amplitude", {{0.0, 0.5, "wobble"}});
        ValidationResult r = validateGraphDocument(d, reg);
        CHECK(hasCode(r, "GRAPH_PARAM_NOT_AUTOMATABLE"), "param no automatizable");
        CHECK(hasCode(r, "GRAPH_PARAMETER_OUT_OF_RANGE"), "valor automatización fuera de rango");
        CHECK(hasCode(r, "GRAPH_AUTOMATION_TIME_ORDER"), "tiempo no creciente");
        CHECK(hasCode(r, "GRAPH_INVALID_AUTOMATION_CURVE"), "curva inválida");
    }
    // Límites: nodos, memoria, recursos, cancelación
    {
        GraphDocument d = baseDoc();
        addNode(d, "a", "signal.sine");
        addNode(d, "b", "signal.sine");
        ValidationOptions o;
        o.maxNodes = 1;
        CHECK(hasCode(validateGraphDocument(d, reg, o), "GRAPH_LIMIT_NODES"), "límite nodos");

        GraphDocument dmem = baseDoc();
        addNode(dmem, "d", "dsp.delay");
        ValidationOptions om;
        om.maxMemoryBytes = 1024;
        CHECK(hasCode(validateGraphDocument(dmem, reg, om), "GRAPH_MEMORY_LIMIT_EXCEEDED"), "límite memoria validación");
        CompileOptions co;
        co.maxMemoryBytes = 1024;
        CompileResult cr = compileGraph(dmem, reg, co);
        CHECK(!cr.ok && hasCode(cr.errors, "GRAPH_MEMORY_LIMIT_EXCEEDED"), "límite memoria compilación");

        GraphDocument dres = baseDoc();
        ResourceRef rr;
        rr.resourceId = "sample1"; rr.kind = "audio"; rr.uri = "file:///x.wav"; rr.authorized = true;
        dres.resources.push_back(rr);
        CHECK(hasCode(validateGraphDocument(dres, reg), "GRAPH_RESOURCE_NOT_AUTHORIZED"), "recurso no autorizado");
        ValidationOptions ores;
        ores.authorizedResourceIds.insert("sample1");
        CHECK(validateGraphDocument(dres, reg, ores).valid, "recurso autorizado por opciones");

        std::atomic<bool> cancel{true};
        ValidationOptions oc;
        oc.cancelRequested = &cancel;
        CHECK(hasCode(validateGraphDocument(baseDoc(), reg, oc), "GRAPH_COMPILE_CANCELLED"), "cancelación validación");
        CompileOptions cc;
        cc.cancelRequested = &cancel;
        CompileResult ccr = compileGraph(baseDoc(), reg, cc);
        CHECK(!ccr.ok && ccr.cancelled && hasCode(ccr.errors, "GRAPH_COMPILE_CANCELLED"), "cancelación compilación");
    }
    // Descriptor custom sin runtime
    {
        NodeRegistry r2;
        NodeDescriptor nd;
        nd.typeId = "custom.only"; nd.version = 1; nd.name = "Only"; nd.category = "Test"; nd.runtimeAvailable = false;
        r2.registerDescriptor(nd, false);
        GraphDocument d = baseDoc();
        addNode(d, "x", "custom.only");
        CHECK(hasCode(validateGraphDocument(d, r2), "GRAPH_RUNTIME_TYPE_UNSUPPORTED"), "descriptor sin runtime rechazado");
    }
}

static void testEmptyAndAudioBasics() {
    g_test = "runtime/audio-basics";
    NodeRegistry reg;
    // Grafo vacío
    {
        GraphDocument d = baseDoc("empty.graph");
        auto plan = compileOk(d, reg);
        CHECK(plan && plan->nodes.empty() && plan->outputLatencySamples == 0, "plan vacío");
        GraphRuntime rt = makeRuntime(plan);
        Rendered r = renderGraph(rt, 64, 32, {}, {}, true);
        bool allZero = true;
        for (float x : r.out) if (x != 0.0f) allZero = false;
        CHECK(allZero, "salida vacía silencio");
        CHECK(r.telemetry.bufferGrowthEvents == 0 && r.telemetry.processCalls == 2, "telemetría vacía");
    }
    // Mono: input_mono -> gain_mono -> adapter.mono_to_stereo -> output
    {
        GraphDocument d = baseDoc("mono.gain");
        addNode(d, "in", "io.audio_input_mono");
        addNode(d, "g", "dsp.gain_mono");
        setNodeParameter(d, "g", "gainDb", -6.020599913279624);
        addNode(d, "up", "adapter.mono_to_stereo");
        addNode(d, "out", "io.audio_output");
        connect(d, "e1", "in", "out", "g", "in");
        connect(d, "e2", "g", "out", "up", "in");
        connect(d, "e3", "up", "out", "out", "in");
        ValidationResult vr = validateGraphDocument(d, reg);
        CHECK(vr.valid, "grafo mono válido");
        auto plan = compileOk(d, reg);
        if (plan) {
            GraphRuntime rt2 = makeRuntime(plan);
            std::vector<float> ones(4800, 1.0f);
            Rendered r2 = renderGraph(rt2, 4800, 512, {}, ones, true);
            CHECK(near(r2.out[4799 * 2], 0.5, 1e-4) && near(r2.out[4799 * 2 + 1], 0.5, 1e-4), "ganancia mono -6.0206 dB");
        }
    }
    // Estéreo: stereo_to_mono adapter y constantes
    {
        GraphDocument d = baseDoc("adapter.down");
        addNode(d, "in", "io.audio_input");
        addNode(d, "down", "adapter.stereo_to_mono");
        addNode(d, "c", "signal.constant");
        setNodeParameter(d, "c", "value", 0.25);
        addNode(d, "g", "dsp.gain_mono");
        setNodeParameter(d, "g", "gainDb", -6.020599913279624);
        addNode(d, "mix", "dsp.mixer_mono");
        addNode(d, "up", "adapter.mono_to_stereo");
        addNode(d, "out", "io.audio_output");
        connect(d, "e1", "in", "out", "down", "in");
        connect(d, "e2", "down", "out", "mix", "in1");
        connect(d, "e3", "c", "out", "g", "in"); // incompatible intencional? constante es estéreo -> gain_mono falla
        connect(d, "e4", "g", "out", "mix", "in2");
        connect(d, "e5", "mix", "out", "up", "in");
        connect(d, "e6", "up", "out", "out", "in");
        CHECK(hasCode(validateGraphDocument(d, reg), "GRAPH_INCOMPATIBLE_PORTS"), "constant estéreo a gain_mono incompatible");
        // Corregir: stereo_to_mono extra para constante
        addNode(d, "downC", "adapter.stereo_to_mono");
        removeConnection(d, "e3");
        connect(d, "e3", "c", "out", "downC", "in");
        connect(d, "e3b", "downC", "out", "g", "in");
        CHECK(validateGraphDocument(d, reg).valid, "grafo adaptadores válido");
        auto plan = compileOk(d, reg);
        if (plan) {
            GraphRuntime rt = makeRuntime(plan);
            // 1 s para que el smoothing del gain converja
            const int frames = 4800;
            std::vector<float> stereo(static_cast<size_t>(frames) * 2, 0.0f);
            for (int f = 0; f < frames; ++f) {
                stereo[static_cast<size_t>(f) * 2] = 1.0f;      // L=1
                stereo[static_cast<size_t>(f) * 2 + 1] = 0.0f;  // R=0 -> mono 0.5
            }
            Rendered r = renderGraph(rt, frames, 512, stereo, {}, true);
            // down = 0.5; g = 0.5*0.25=0.125; suma = 0.625
            CHECK(near(r.out[4798], 0.625, 1e-4) && near(r.out[4799], 0.625, 1e-4), "adaptadores estéreo->mono y suma");
        }
    }
}

static void testSumSplitterDelayAndBypass() {
    g_test = "runtime/sum-splitter-delay";
    NodeRegistry reg;
    GraphDocument d = baseDoc("parallel");
    addNode(d, "in", "io.audio_input");
    addNode(d, "sp", "dsp.splitter");
    addNode(d, "ga", "dsp.gain");
    addNode(d, "gb", "dsp.gain");
    setNodeParameter(d, "ga", "gainDb", -6.020599913279624); // 0.5
    setNodeParameter(d, "gb", "gainDb", -6.020599913279624); // 0.5
    addNode(d, "mix", "dsp.mixer");
    addNode(d, "out", "io.audio_output");
    connect(d, "e1", "in", "out", "sp", "in");
    connect(d, "e2", "sp", "a", "ga", "in");
    connect(d, "e3", "sp", "b", "gb", "in");
    connect(d, "e4", "ga", "out", "mix", "in1");
    connect(d, "e5", "gb", "out", "mix", "in2");
    connect(d, "e6", "mix", "out", "out", "in");
    auto plan = compileOk(d, reg);
    if (plan) {
        CHECK(plan->connections.size() == 6, "6 conexiones");
        CHECK(plan->outputLatencySamples == 0, "sin latencia");
        GraphRuntime rt = makeRuntime(plan);
        const int frames = 2400;
        std::vector<float> stereo(static_cast<size_t>(frames) * 2, 0.0f);
        for (int i = 0; i < frames * 2; ++i) stereo[static_cast<size_t>(i)] = 0.5f;
        Rendered r = renderGraph(rt, frames, 256, stereo, {}, true);
        CHECK(near(r.out[2399 * 2], 0.5, 1e-4), "suma ramas paralelas 0.5*0.5+0.5*0.5=0.5");
        CHECK(r.telemetry.bufferGrowthEvents == 0, "sin crecimiento buffers");
    }
    // Delay creativo: impulso, latencia PDC 0, eco a delaySamples
    GraphDocument dd = baseDoc("delay.creative");
    addNode(dd, "in", "io.audio_input");
    addNode(dd, "del", "dsp.delay");
    setNodeParameter(dd, "del", "delayMs", 1.0); // 48 muestras a 48k
    setNodeParameter(dd, "del", "feedback", 0.0);
    setNodeParameter(dd, "del", "mix", 1.0);
    addNode(dd, "out", "io.audio_output");
    connect(dd, "e1", "in", "out", "del", "in");
    connect(dd, "e2", "del", "out", "out", "in");
    auto dplan = compileOk(dd, reg);
    if (dplan) {
        CHECK(dplan->outputLatencySamples == 0, "delay creativo no se compensa por PDC");
        GraphRuntime rt = makeRuntime(dplan);
        std::vector<float> impulse(200 * 2, 0.0f);
        impulse[0] = 1.0f;
        impulse[1] = 1.0f;
        Rendered r = renderGraph(rt, 200, 64, impulse, {}, true);
        CHECK(near(r.out[0], 0.0f, 1e-7), "dry silenciado con mix=1");
        CHECK(near(r.out[48 * 2], 1.0f, 1e-5) && near(r.out[48 * 2 + 1], 1.0f, 1e-5), "eco delay a 48 muestras");
        checkDelayBypass(reg, dd);
    }
}

// (definición auxiliar para bypass de delay)
static void checkDelayBypass(const NodeRegistry& reg, GraphDocument dd) {
    findNode(dd.graph, "del")->bypass = true;
    dd.graphId = "delay.bypass";
    CompileResult cr = compileGraph(dd, reg, {});
    CHECK(cr.ok, "compila delay bypass");
    if (cr.ok) {
        GraphRuntime rt = makeRuntime(cr.compiled);
        std::vector<float> impulse(200 * 2, 0.0f);
        impulse[0] = 1.0f;
        impulse[1] = 1.0f;
        Rendered r = renderGraph(rt, 200, 64, impulse, {}, true);
        CHECK(near(r.out[0], 1.0f, 1e-6) && near(r.out[48 * 2], 0.0f, 1e-6), "bypass delay pass-through sin eco");
    }
}

static void testPdcAndLatency() {
    g_test = "runtime/pdc-latency";
    NodeRegistry reg;
    auto buildPdc = [&](int latency, bool bypassB, bool pdcEnabled) {
        GraphDocument d = baseDoc(pdcEnabled ? "pdc.on" : "pdc.off");
        d.processing.pdcEnabled = pdcEnabled;
        addNode(d, "in", "io.audio_input");
        addNode(d, "sp", "dsp.splitter");
        addNode(d, "ga", "dsp.gain");
        setNodeParameter(d, "ga", "gainDb", -6.020599913279624); // 0.5
        addNode(d, "gb", "dsp.lookahead_gain");
        setNodeParameter(d, "gb", "gainDb", 0.0);
        setNodeParameter(d, "gb", "latencySamples", static_cast<int64_t>(latency));
        if (bypassB) findNode(d.graph, "gb")->bypass = true;
        addNode(d, "mix", "dsp.mixer");
        addNode(d, "out", "io.audio_output");
        connect(d, "e1", "in", "out", "sp", "in");
        connect(d, "e2", "sp", "a", "ga", "in");
        connect(d, "e3", "sp", "b", "gb", "in");
        connect(d, "e4", "ga", "out", "mix", "in1");
        connect(d, "e5", "gb", "out", "mix", "in2");
        connect(d, "e6", "mix", "out", "out", "in");
        return d;
    };
    GraphDocument d = buildPdc(8, false, true);
    auto plan = compileOk(d, reg);
    if (plan) {
        CHECK(plan->outputLatencySamples == 8, "latencia de salida PDC 8");
        CHECK(plan->compensationDelays.size() == 1 && plan->compensationDelays[0].delaySamples == 8,
              "un retardo de compensación de 8 muestras");
        auto lk = std::find_if(plan->nodes.begin(), plan->nodes.end(), [](const CompiledNode& n) { return n.nodeId == "gb"; });
        CHECK(lk != plan->nodes.end() && lk->declaredLatencySamples == 8, "nodo declara latencia 8");
        GraphRuntime rt = makeRuntime(plan);
        std::vector<float> impulse(64 * 2, 0.0f);
        impulse[0] = 1.0f;
        impulse[1] = 1.0f;
        Rendered r = renderGraph(rt, 64, 32, impulse, {}, true);
        for (int f = 0; f < 64; ++f) {
            const float expect = (f == 8) ? 1.5f : 0.0f; // 0.5 + 1.0 alineados en 8
            if (!near(r.out[static_cast<size_t>(f) * 2], expect, 1e-5) ||
                !near(r.out[static_cast<size_t>(f) * 2 + 1], expect, 1e-5)) {
                std::cerr << "PDC f=" << f << " got=" << r.out[static_cast<size_t>(f) * 2] << " expect=" << expect << "\n";
                CHECK(false, "PDC alinea impulso en muestra 8");
                break;
            }
        }
        CHECK(near(r.out[8 * 2], 1.5f, 1e-5), "PDC suma alineada 1.5 en muestra 8");
    }
    // Bypass del nodo con latencia: latencia efectiva 0, sin compensación
    {
        GraphDocument db = buildPdc(8, true, true);
        auto pb = compileOk(db, reg);
        if (pb) {
            CHECK(pb->outputLatencySamples == 0 && pb->compensationDelays.empty(), "bypass elimina latencia y compensación");
            GraphRuntime rt = makeRuntime(pb);
            std::vector<float> impulse(32 * 2, 0.0f);
            impulse[0] = impulse[1] = 1.0f;
            Rendered r = renderGraph(rt, 32, 32, impulse, {}, true);
            CHECK(near(r.out[0], 1.5f, 1e-5), "bypass suma en muestra 0");
        }
    }
    // PDC desactivado: no hay compensación, ramas desalineadas (0.5 en 0, 1.0 en 8)
    {
        GraphDocument doff = buildPdc(8, false, false);
        auto poff = compileOk(doff, reg);
        if (poff) {
            CHECK(poff->compensationDelays.empty(), "PDC off sin líneas de compensación");
            GraphRuntime rt = makeRuntime(poff);
            std::vector<float> impulse(32 * 2, 0.0f);
            impulse[0] = impulse[1] = 1.0f;
            Rendered r = renderGraph(rt, 32, 32, impulse, {}, true);
            CHECK(near(r.out[0], 0.5f, 1e-5) && near(r.out[8 * 2], 1.0f, 1e-5), "PDC off conserva desalineación");
        }
    }
    // Cambiar latencia en runtime se rechaza; recompilar con nueva latencia funciona
    {
        GraphRuntime rt = makeRuntime(compileOk(buildPdc(8, false, true), reg));
        GraphError e;
        CHECK(!rt.stageParameterChange("gb", "latencySamples", int64_t(4), e) &&
                  e.code == "GRAPH_PARAM_REQUIRES_RECOMPILE",
              "latencySamples requiere recompilar");
        GraphDocument d4 = buildPdc(4, false, true);
        auto p4 = compileOk(d4, reg);
        CHECK(p4 && p4->outputLatencySamples == 4 && p4->compensationDelays.size() == 1 &&
                  p4->compensationDelays[0].delaySamples == 4,
              "recompilar con latencia 4");
        // límite de latencia
        CompileOptions co;
        co.maxLatencySamples = 4;
        CompileResult cl = compileGraph(d, reg, co);
        CHECK(!cl.ok && hasCode(cl.errors, "GRAPH_LATENCY_LIMIT_EXCEEDED"), "límite de latencia");
    }
}

static void testModulationAndSmoothing() {
    g_test = "runtime/modulation";
    NodeRegistry reg;
    GraphDocument d = baseDoc("modulation");
    addNode(d, "c", "signal.constant");
    setNodeParameter(d, "c", "value", 0.1);
    addNode(d, "g", "dsp.gain");
    setNodeParameter(d, "g", "gainDb", 0.0);
    addNode(d, "ctrl", "control.source");
    setNodeParameter(d, "ctrl", "value", 1.0);
    addNode(d, "cv", "adapter.control_to_modulation");
    addNode(d, "out", "io.audio_output");
    connect(d, "e1", "c", "out", "g", "in");
    connect(d, "e2", "ctrl", "out", "cv", "in");
    connect(d, "e3", "cv", "out", "g", "gainMod");
    connect(d, "e4", "g", "out", "out", "in");
    // gain smoothingMs 5 -> tras 1 s debe converger a 0.1 * 10^(12/20)
    auto plan = compileOk(d, reg);
    if (plan) {
        GraphRuntime rt = makeRuntime(plan);
        const int frames = 8000;
        Rendered r = renderGraph(rt, frames, 256, {}, {}, true);
        const double expect = 0.1 * std::pow(10.0, 12.0 / 20.0);
        CHECK(near(r.out[static_cast<size_t>(frames - 1) * 2], expect, 1e-4), "modulación +1 aplica +12 dB");
        // Cambiar control a 0 -> modulación -1 -> -12 dB suavizada
        GraphError e;
        CHECK(rt.stageParameterChange("ctrl", "value", 0.0, e), "stage control.source=0");
        RuntimeBlockContext ctx;
        ctx.frames = 256;
        ctx.startSample = frames;
        std::vector<float> block(256 * 2, 0.0f);
        ctx.outputStereo = block.data();
        t_track = true; t_allocs = 0; t_frees = 0;
        bool ok = rt.process(ctx);
        t_track = false;
        CHECK(ok && t_allocs == 0 && t_frees == 0, "process con cambio de parámetro sin allocs");
        CHECK(block[0] > 0.05f && block[0] < static_cast<float>(expect), "transición suavizada no salta");
        // converger
        for (int k = 0; k < 10; ++k) {
            RuntimeBlockContext c2;
            c2.frames = 512;
            c2.startSample = frames + 256 + k * 512;
            std::vector<float> b2(512 * 2, 0.0f);
            c2.outputStereo = b2.data();
            rt.process(c2);
            if (k == 9) {
                const double expectLow = 0.1 * std::pow(10.0, -12.0 / 20.0);
                CHECK(near(b2[1022], expectLow, 1e-4), "modulación -1 aplica -12 dB");
            }
        }
        CHECK(near(rt.analyzerMetrics(rt.resolveNodeIndex("g")).peak, 0.0), "nodo sin analyzer devuelve 0");
    }
    // Adapter control_to_modulation sin conexión usa 0.5 => modulación 0
    {
        GraphDocument d2 = baseDoc("adapter.unconnected");
        addNode(d2, "c", "signal.constant");
        setNodeParameter(d2, "c", "value", 0.25);
        addNode(d2, "g", "dsp.gain");
        addNode(d2, "cv", "adapter.control_to_modulation");
        addNode(d2, "out", "io.audio_output");
        connect(d2, "e1", "c", "out", "g", "in");
        connect(d2, "e2", "cv", "out", "g", "gainMod");
        connect(d2, "e3", "g", "out", "out", "in");
        auto p2 = compileOk(d2, reg);
        if (p2) {
            GraphRuntime rt = makeRuntime(p2);
            Rendered r = renderGraph(rt, 2400, 256, {}, {}, true);
            CHECK(near(r.out[2399 * 2], 0.25, 1e-4), "adapter sin entrada => modulación 0");
        }
    }
    // LFO real: señal de salida varía y permanece acotada
    {
        GraphDocument d3 = baseDoc("lfo");
        addNode(d3, "c", "signal.constant");
        setNodeParameter(d3, "c", "value", 0.2);
        addNode(d3, "g", "dsp.gain");
        setNodeParameter(d3, "g", "gainDb", -12.0); // base 0.251
        addNode(d3, "lfo", "control.lfo");
        setNodeParameter(d3, "lfo", "rateHz", 20.0);
        setNodeParameter(d3, "lfo", "depth", 1.0);
        addNode(d3, "out", "io.audio_output");
        connect(d3, "e1", "c", "out", "g", "in");
        connect(d3, "e2", "lfo", "out", "g", "gainMod");
        connect(d3, "e3", "g", "out", "out", "in");
        auto p3 = compileOk(d3, reg);
        if (p3) {
            GraphRuntime rt = makeRuntime(p3);
            Rendered r = renderGraph(rt, 4800, 128, {}, {}, true);
            float mn = 1e9f, mx = -1e9f;
            for (int f = 1000; f < 4800; ++f) {
                float v = r.out[static_cast<size_t>(f) * 2];
                mn = std::min(mn, v); mx = std::max(mx, v);
            }
            CHECK(mx > mn + 0.03f, "LFO modula realmente gainDb");
            CHECK(mn > 0.0f && mx < 0.25f, "modulación acotada al rango del parámetro");
        }
    }
}

static void testAutomationDeterminism() {
    g_test = "runtime/automation";
    NodeRegistry reg;
    auto build = [&]() {
        GraphDocument d = baseDoc("automation");
        d.processing.maxBlockFrames = 512;
        addNode(d, "c", "signal.constant");
        setNodeParameter(d, "c", "value", 1.0);
        addNode(d, "g", "dsp.lookahead_gain");
        setNodeParameter(d, "g", "latencySamples", int64_t(0));
        // smoothingMs gainDb = 0 => automatización exacta por muestra
        addNode(d, "out", "io.audio_output");
        connect(d, "e1", "c", "out", "g", "in");
        connect(d, "e2", "g", "out", "out", "in");
        setAutomationLane(d, "laneGain", "g", "gainDb", {{0.0, 0.0, "linear"}, {10.0, -6.020599913279624, "linear"}});
        return d;
    };
    CompileOptions co;
    co.sampleRate = 8000; // 10 ms = 80 muestras
    co.maxBlockFrames = 256;
    GraphDocument d = build();
    auto plan = compileOk(d, reg, co);
    if (plan) {
        CHECK(plan->automation.size() == 1, "lane compilada");
        GraphRuntime rt = makeRuntime(plan);
        Rendered r = renderGraph(rt, 120, 17, {}, {}, true); // bloques irregulares + último parcial
        // Muestra 0: 0 dB -> 1.0; muestra 40: mitad -> -3.0103 dB -> ~0.7071; muestra 80: -6.0206 -> 0.5
        CHECK(near(r.out[0], 1.0, 1e-4), "automatización muestra 0");
        CHECK(near(r.out[40 * 2], std::pow(10.0, -3.010299956639812 / 20.0), 1e-4), "automatización lineal en muestra 40");
        CHECK(near(r.out[80 * 2], 0.5, 1e-4) && near(r.out[119 * 2], 0.5, 1e-4), "automatización hold tras último punto");
        // Determinismo independiente de block size + reset
        GraphRuntime rt2 = makeRuntime(plan);
        Rendered r2 = renderGraph(rt2, 120, 7, {}, {}, true);
        Rendered r3 = renderGraph(rt2, 120, 120, {}, {}, true); // reset+replay mismo runtime
        bool eq = r.out.size() == r2.out.size() && r.out.size() == r3.out.size();
        for (size_t i = 0; eq && i < r.out.size(); ++i) {
            if (!near(r.out[i], r2.out[i], 1e-6) || !near(r.out[i], r3.out[i], 1e-6)) eq = false;
        }
        CHECK(eq, "automatización determinista con distinto block size y reset");
    }
    // Curva step
    {
        GraphDocument ds = build();
        ds.graphId = "automation.step";
        ds.graph.automation.clear();
        setAutomationLane(ds, "laneStep", "g", "gainDb",
                          {{0.0, 0.0, "step"}, {10.0, -6.020599913279624, "step"}});
        auto ps = compileOk(ds, reg, co);
        if (ps) {
            GraphRuntime rt = makeRuntime(ps);
            Rendered r = renderGraph(rt, 100, 32, {}, {}, true);
            CHECK(near(r.out[79 * 2], 1.0, 1e-5), "step mantiene valor anterior");
            CHECK(near(r.out[80 * 2], 0.5, 1e-5), "step cambia en el punto");
        }
    }
    // Automatización + smoothing: gain normal suaviza escalón de parámetro
    {
        GraphDocument dg = baseDoc("smoothing");
        addNode(dg, "c", "signal.constant");
        setNodeParameter(dg, "c", "value", 1.0);
        addNode(dg, "g", "dsp.gain");
        addNode(dg, "out", "io.audio_output");
        connect(dg, "e1", "c", "out", "g", "in");
        connect(dg, "e2", "g", "out", "out", "in");
        auto pg = compileOk(dg, reg);
        if (pg) {
            GraphRuntime rt = makeRuntime(pg);
            Rendered warm = renderGraph(rt, 256, 256, {}, {}, true);
            CHECK(near(warm.out[510], 1.0, 1e-4), "gain inicial 0 dB");
            GraphError e;
            CHECK(rt.stageParameterChange("g", "gainDb", -6.020599913279624, e), "stage gainDb");
            RuntimeBlockContext ctx;
            ctx.frames = 1;
            ctx.startSample = 256;
            float one[2] = {0, 0};
            ctx.outputStereo = one;
            t_track = true; t_allocs = 0; t_frees = 0;
            rt.process(ctx);
            t_track = false;
            CHECK(t_allocs == 0 && t_frees == 0, "process smoothing sin allocs");
            CHECK(one[0] > 0.9f && one[0] < 1.0f, "primer sample tras cambio no salta");
            RuntimeBlockContext c2;
            c2.frames = 256;
            c2.startSample = 257;
            std::vector<float> block(512, 0.0f);
            c2.outputStereo = block.data();
            rt.process(c2);
            float lastValue = block[510];
            for (int k = 0; k < 40; ++k) {
                RuntimeBlockContext c3;
                c3.frames = 256;
                c3.startSample = 513 + k * 256;
                std::vector<float> b3(512, 0.0f);
                c3.outputStereo = b3.data();
                rt.process(c3);
                lastValue = b3[510];
            }
            CHECK(near(lastValue, 0.5, 1e-4), "gain smoothing converge a -6.0206 dB");
        }
    }
    // Validación de stageParameterChange: tipo/rango/desconocido
    {
        GraphRuntime rt = makeRuntime(plan);
        GraphError e;
        CHECK(!rt.stageParameterChange("nope", "gainDb", 0.0, e) && e.code == "GRAPH_NODE_NOT_FOUND", "stage nodo inexistente");
        CHECK(!rt.stageParameterChange("g", "nope", 0.0, e) && e.code == "GRAPH_UNKNOWN_PARAMETER", "stage param inexistente");
        CHECK(!rt.stageParameterChange("g", "gainDb", 100.0, e) && e.code == "GRAPH_PARAMETER_OUT_OF_RANGE", "stage fuera de rango");
        CHECK(!rt.stageParameterChange("g", "latencySamples", int64_t(3), e) && e.code == "GRAPH_PARAM_REQUIRES_RECOMPILE",
              "stage estructural rechazado");
        CHECK(!rt.stageParameterChange("g", "gainDb", std::numeric_limits<double>::quiet_NaN(), e) &&
                  e.code == "GRAPH_NON_FINITE_PARAMETER",
              "stage NaN rechazado");
    }
}

static void testEventsAndOverflow() {
    g_test = "runtime/events";
    NodeRegistry reg;
    auto buildEvent = [&](const std::string& id, int interval, int gate, int maxEvents) {
        GraphDocument d = baseDoc(id);
        d.processing.maxEventsPerBlock = maxEvents;
        addNode(d, "src", "event.midi_source");
        setNodeParameter(d, "src", "intervalSamples", int64_t(interval));
        setNodeParameter(d, "src", "gateSamples", int64_t(gate));
        setNodeParameter(d, "src", "note", int64_t(60));
        setNodeParameter(d, "src", "velocity", int64_t(100));
        setNodeParameter(d, "src", "channel", int64_t(0));
        addNode(d, "sink", "event.midi_sink");
        connect(d, "e1", "src", "midi", "sink", "midi");
        return d;
    };
    {
        GraphDocument d = buildEvent("events.basic", 10, 4, 64);
        CompileOptions co;
        co.maxEventsPerBlock = 64;
        auto plan = compileOk(d, reg, co);
        if (plan) {
            GraphRuntime rt = makeRuntime(plan);
            const int sinkIdx = rt.resolveNodeIndex("sink");
            CHECK(sinkIdx >= 0, "resolver sink");
            std::vector<MidiEvent> all;
            int pos = 0;
            const int total = 50;
            const int sizes[] = {17, 17, 16};
            for (int b = 0; b < 3; ++b) {
                int n = std::min(sizes[b], total - pos);
                std::vector<float> out(static_cast<size_t>(n) * 2, 0.0f);
                RuntimeBlockContext ctx;
                ctx.frames = n; ctx.startSample = pos; ctx.outputStereo = out.data();
                t_track = true; t_allocs = 0; t_frees = 0;
                CHECK(rt.process(ctx), "process eventos");
                t_track = false;
                CHECK(t_allocs == 0 && t_frees == 0, "eventos sin allocs en RT");
                auto evs = rt.copyCapturedEvents(sinkIdx);
                for (auto e : evs) {
                    e.sampleOffset += pos;
                    all.push_back(e);
                }
                pos += n;
            }
            CHECK(all.size() == 10, "50 frames/intervalo 10 => 10 eventos (5 on + 5 off)");
            bool pattern = true;
            int on = 0, off = 0;
            for (size_t i = 0; i < all.size(); ++i) {
                const int64_t abs = all[i].sampleOffset;
                if ((all[i].kind == MidiEventKind::NoteOn)) { ++on; if (abs % 10 != 0) pattern = false; }
                else if (all[i].kind == MidiEventKind::NoteOff) { ++off; if (abs % 10 != 4) pattern = false; }
                if (all[i].data1 != 60 || all[i].channel != 0) pattern = false;
            }
            CHECK(pattern && on == 5 && off == 5, "offsets de evento exactos dentro del bloque");
            CHECK(rt.telemetry().eventOverflows == 0 && rt.sinkDroppedEvents(sinkIdx) == 0, "sin overflow básico");
            // Reset: mismo resultado
            rt.reset();
            std::vector<MidiEvent> replay;
            for (int b = 0; b < 3; ++b) {
                int n = sizes[b];
                std::vector<float> out(static_cast<size_t>(n) * 2, 0.0f);
                RuntimeBlockContext ctx;
                ctx.frames = n; ctx.startSample = (b == 0 ? 0 : (b == 1 ? 17 : 34));
                ctx.outputStereo = out.data();
                rt.process(ctx);
                for (auto e : rt.copyCapturedEvents(sinkIdx)) { e.sampleOffset += ctx.startSample; replay.push_back(e); }
            }
            CHECK(replay.size() == all.size(), "reset reproduce eventos");
        }
    }
    // Musical event source/sink
    {
        GraphDocument d = baseDoc("events.musical");
        addNode(d, "src", "event.musical_source");
        setNodeParameter(d, "src", "intervalSamples", int64_t(8));
        setNodeParameter(d, "src", "gateSamples", int64_t(3));
        addNode(d, "sink", "event.musical_sink");
        connect(d, "e1", "src", "events", "sink", "events");
        auto plan = compileOk(d, reg);
        if (plan) {
            GraphRuntime rt = makeRuntime(plan);
            Rendered r = renderGraph(rt, 24, 24, {}, {}, true);
            auto evs = rt.copyCapturedEvents(rt.resolveNodeIndex("sink"));
            CHECK(evs.size() == 6, "eventos musicales 3 on + 3 off");
        }
    }
    // Overflow de evento: source con buffer pequeño, NoteOff diferido y recuperación sin notas colgadas
    {
        GraphDocument d = buildEvent("events.overflow", 2, 1, 4);
        CompileOptions co;
        co.maxEventsPerBlock = 4;
        auto plan = compileOk(d, reg, co);
        if (plan) {
            GraphRuntime rt = makeRuntime(plan);
            const int sinkIdx = rt.resolveNodeIndex("sink");
            bool active[128] = {false};
            uint64_t delivered = 0;
            int maxDropped = 0;
            // 20 frames en bloques de 8 => 80 eventos generados, buffer 4 por bloque
            for (int pos = 0; pos < 32; pos += 8) {
                std::vector<float> out(16, 0.0f);
                RuntimeBlockContext ctx;
                ctx.frames = 8; ctx.startSample = pos; ctx.outputStereo = out.data();
                t_track = true; t_allocs = 0; t_frees = 0;
                rt.process(ctx);
                t_track = false;
                CHECK(t_allocs == 0 && t_frees == 0, "overflow eventos sin allocs");
                auto evs = rt.copyCapturedEvents(sinkIdx);
                maxDropped = std::max<int>(maxDropped, static_cast<int>(rt.sinkDroppedEvents(sinkIdx)));
                for (const auto& e : evs) {
                    ++delivered;
                    if (e.kind == MidiEventKind::NoteOn) active[e.data1] = true;
                    else if (e.kind == MidiEventKind::NoteOff) active[e.data1] = false;
                }
            }
            CHECK(rt.telemetry().eventOverflows > 0, "overflow observable");
            CHECK(delivered > 0 && delivered < 80, "entrega acotada con drops");
            CHECK(!active[60], "sin nota colgada tras overflow (recuperación NoteOff)");
            CHECK(rt.telemetry().droppedEvents > 0, "drops contabilizados");
        }
    }
    // Overflow en sink con dos fuentes multi-conexión
    {
        GraphDocument d = baseDoc("events.sink.overflow");
        d.processing.maxEventsPerBlock = 4;
        addNode(d, "a", "event.midi_source");
        setNodeParameter(d, "a", "intervalSamples", int64_t(4));
        setNodeParameter(d, "a", "gateSamples", int64_t(2));
        setNodeParameter(d, "a", "note", int64_t(60));
        addNode(d, "b", "event.midi_source");
        setNodeParameter(d, "b", "intervalSamples", int64_t(4));
        setNodeParameter(d, "b", "gateSamples", int64_t(2));
        setNodeParameter(d, "b", "note", int64_t(64));
        addNode(d, "sink", "event.midi_sink");
        connect(d, "e1", "a", "midi", "sink", "midi");
        connect(d, "e2", "b", "midi", "sink", "midi");
        CompileOptions co;
        co.maxEventsPerBlock = 4;
        auto plan = compileOk(d, reg, co);
        if (plan) {
            GraphRuntime rt = makeRuntime(plan);
            const int sinkIdx = rt.resolveNodeIndex("sink");
            bool active[128] = {false};
            for (int pos = 0; pos < 48; pos += 8) {
                std::vector<float> out(16, 0.0f);
                RuntimeBlockContext ctx;
                ctx.frames = 8; ctx.startSample = pos; ctx.outputStereo = out.data();
                rt.process(ctx);
                for (const auto& e : rt.copyCapturedEvents(sinkIdx)) {
                    if (e.kind == MidiEventKind::NoteOn) active[e.data1] = true;
                    else if (e.kind == MidiEventKind::NoteOff) active[e.data1] = false;
                }
            }
            CHECK(rt.telemetry().eventOverflows > 0 && rt.telemetry().droppedEvents > 0, "overflow en sink observable");
            CHECK(!active[60] && !active[64], "sink reprograma NoteOff y no deja notas activas");
        }
    }
}

static void testFeedbackAndInstabilityGuard() {
    g_test = "runtime/feedback";
    NodeRegistry reg;
    GraphDocument d = baseDoc("feedback");
    addNode(d, "c", "signal.constant");
    setNodeParameter(d, "c", "value", 1.0);
    addNode(d, "gin", "dsp.gain");
    setNodeParameter(d, "gin", "gainDb", -12.041199826559248); // 0.25
    addNode(d, "mix", "dsp.mixer");
    addNode(d, "out", "io.audio_output");
    connect(d, "e1", "c", "out", "gin", "in");
    connect(d, "e2", "gin", "out", "mix", "in1");
    connect(d, "fb", "mix", "out", "mix", "in2", true, 0.5);
    connect(d, "e3", "mix", "out", "out", "in");
    auto plan = compileOk(d, reg);
    if (plan) {
        CHECK(plan->hasFeedback && plan->feedbackDelays.size() == 1, "feedback planificado");
        CHECK(plan->feedbackDelays[0].bytes > 0, "buffer feedback reservado");
        GraphRuntime rt = makeRuntime(plan);
        // 3 bloques de 4 frames; salida converge 0.25 -> 0.375 -> 0.4375
        float out[3][8];
        for (int b = 0; b < 3; ++b) {
            std::fill(std::begin(out[b]), std::end(out[b]), 0.0f);
            RuntimeBlockContext ctx;
            ctx.frames = 4; ctx.startSample = b * 4; ctx.outputStereo = out[b];
            t_track = true; t_allocs = 0; t_frees = 0;
            rt.process(ctx);
            t_track = false;
            CHECK(t_allocs == 0 && t_frees == 0, "feedback sin allocs");
        }
        // Con gain suavizado, la salida crece monótonamente al sumar el bloque anterior.
        CHECK(out[0][0] > 0.0f && out[1][0] > out[0][0] && out[2][0] > out[1][0], "feedback suma bloque anterior");
    }
    // Grafo con feedbackGain=0.5 converge a estado estable (con gain 0.5 fijo)
    {
        GraphDocument d2 = baseDoc("feedback.stable");
        addNode(d2, "c", "signal.constant");
        setNodeParameter(d2, "c", "value", 1.0);
        addNode(d2, "gin", "dsp.lookahead_gain"); // smoothing 0
        setNodeParameter(d2, "gin", "gainDb", -12.041199826559248);
        setNodeParameter(d2, "gin", "latencySamples", int64_t(0));
        addNode(d2, "mix", "dsp.mixer");
        addNode(d2, "out", "io.audio_output");
        connect(d2, "e1", "c", "out", "gin", "in");
        connect(d2, "e2", "gin", "out", "mix", "in1");
        connect(d2, "fb", "mix", "out", "mix", "in2", true, 0.5);
        connect(d2, "e3", "mix", "out", "out", "in");
        auto p2 = compileOk(d2, reg);
        if (p2) {
            GraphRuntime rt = makeRuntime(p2);
            float prev = 0.0f;
            const float expected[] = {0.25f, 0.375f, 0.4375f, 0.46875f};
            for (int b = 0; b < 4; ++b) {
                float o[8] = {0};
                RuntimeBlockContext ctx;
                ctx.frames = 4; ctx.startSample = b * 4; ctx.outputStereo = o;
                rt.process(ctx);
                CHECK(near(o[0], expected[b], 1e-5), "recurrencia feedback exacta por bloque");
                prev = o[0];
            }
            (void)prev;
        }
    }
    // NaN/Inf en entrada externa se sanitiza y contabiliza; valor finito >1 no se clipea
    {
        GraphDocument d3 = baseDoc("sanitize");
        addNode(d3, "in", "io.audio_input");
        addNode(d3, "out", "io.audio_output");
        connect(d3, "e1", "in", "out", "out", "in");
        auto p3 = compileOk(d3, reg);
        if (p3) {
            GraphRuntime rt = makeRuntime(p3);
            std::vector<float> in(32, 0.0f);
            in[0] = std::numeric_limits<float>::quiet_NaN();
            in[1] = std::numeric_limits<float>::infinity();
            in[2] = 10.0f; // >1 debe permanecer
            in[3] = 10.0f;
            in[4] = 1e-42f; // subnormal
            in[5] = -5.0f;
            Rendered r = renderGraph(rt, 16, 16, in, {}, true);
            CHECK(r.out[0] == 0.0f && r.out[1] == 0.0f, "NaN/Inf sanitizados en salida");
            CHECK(r.out[2] == 10.0f && r.out[3] == 10.0f && r.out[5] == -5.0f, "señal finita >1 preservada sin clipping");
            CHECK(r.out[4] == 0.0f, "subnormal aplanado en salida");
            CHECK(r.telemetry.nonFiniteSamples >= 2, "nonFinite telemetría");
            CHECK(r.telemetry.denormalFlushes >= 1, "subnormal telemetría");
        }
    }
}

static void testAnalyzerAndTelemetry() {
    g_test = "runtime/analyzer";
    NodeRegistry reg;
    GraphDocument d = baseDoc("analyzer");
    addNode(d, "s", "signal.sine");
    setNodeParameter(d, "s", "frequencyHz", 440.0);
    setNodeParameter(d, "s", "amplitude", 0.5);
    addNode(d, "an", "analysis.passthrough");
    addNode(d, "out", "io.audio_output");
    connect(d, "e1", "s", "out", "an", "in");
    connect(d, "e2", "an", "out", "out", "in");
    auto plan = compileOk(d, reg);
    if (plan) {
        GraphRuntime rt = makeRuntime(plan);
        const int frames = 48000;
        Rendered r = renderGraph(rt, frames, 512, {}, {}, true);
        const int anIdx = rt.resolveNodeIndex("an");
        AnalyzerMetrics m = rt.analyzerMetrics(anIdx);
        CHECK(near(m.peak, 0.5, 1e-3), "analyzer peak real ~0.5");
        CHECK(near(m.rms, 0.5 / std::sqrt(2.0), 5e-3), "analyzer RMS real ~0.3535");
        CHECK(m.samples == static_cast<uint64_t>(frames) * 2, "analyzer samples contados");
        // Passthrough: salida idéntica a analytical sine (primeras muestras)
        double maxErr = 0.0;
        for (int f = 0; f < frames; ++f) {
            const double exp = 0.5 * std::sin(2.0 * daw::dsp::kPi * 440.0 * static_cast<double>(f) / 48000.0);
            maxErr = std::max(maxErr, std::fabs(static_cast<double>(r.out[static_cast<size_t>(f) * 2]) - exp));
        }
        CHECK(maxErr < 1e-4, "analyzer passthrough no altera la señal");
        CHECK(r.telemetry.bufferGrowthEvents == 0 && r.telemetry.maxProcessNs >= 0, "telemetría instrumentada");
        rt.reset();
        AnalyzerMetrics m0 = rt.analyzerMetrics(anIdx);
        CHECK(m0.peak == 0.0 && m0.rms == 0.0 && m0.samples == 0, "reset limpia analyzer");
    }
}

static void testSubgraphs() {
    g_test = "subgraphs/expansion";
    NodeRegistry reg;
    auto makeSubgraphDoc = [&]() {
        GraphDocument d = baseDoc("subgraph.top");
        SubgraphDefinition sg;
        sg.subgraphId = "gain_stage";
        sg.subgraphVersion = 1;
        sg.name = "Gain Stage";
        NodeInstance inner;
        inner.nodeId = "g";
        inner.typeId = "dsp.gain";
        inner.typeVersion = 1;
        inner.name = "Inner Gain";
        sg.graph.nodes.push_back(inner);
        sg.publicInputs = {{"in", "In", "g", "in"}};
        sg.publicOutputs = {{"out", "Out", "g", "out"}};
        sg.exposedParameters = {{"level", "Level", "g", "gainDb"}};
        d.subgraphs.push_back(sg);
        addNode(d, "src", "signal.constant");
        setNodeParameter(d, "src", "value", 0.5);
        addNode(d, "sub1", "subgraph:gain_stage", 1, "Stage 1");
        setNodeParameter(d, "sub1", "level", -6.020599913279624);
        addNode(d, "out", "io.audio_output");
        connect(d, "e1", "src", "out", "sub1", "in");
        connect(d, "e2", "sub1", "out", "out", "in");
        return d;
    };
    {
        GraphDocument d = makeSubgraphDoc();
        ValidationResult vr = validateGraphDocument(d, reg);
        CHECK(vr.valid, "grafo con subgrafo válido");
        auto plan = compileOk(d, reg);
        if (plan) {
            CHECK(plan->nodes.size() == 3, "expansión: src + sub1/g + out");
            const CompiledNode* inner = nullptr;
            for (const auto& n : plan->nodes) if (n.nodeId == "sub1/g") inner = &n;
            CHECK(inner && inner->typeId == "dsp.gain", "nodo interno namespaced");
            bool levelApplied = false;
            if (inner) {
                for (const auto& p : inner->params) {
                    if (p.id == "gainDb" && near(p.initialReal, -6.020599913279624)) levelApplied = true;
                }
            }
            CHECK(levelApplied, "parámetro expuesto aplicado a nodo interno");
            GraphRuntime rt = makeRuntime(plan);
            Rendered r = renderGraph(rt, 4800, 512, {}, {}, true);
            CHECK(near(r.out[4799 * 2], 0.25, 1e-4), "subgrafo procesa audio real 0.5*0.5");
        }
    }
    // Roundtrip de serialización con subgrafo
    {
        GraphDocument d = makeSubgraphDoc();
        json::Value j = graphDocumentToJson(d);
        GraphDocument loaded;
        std::vector<GraphError> errs;
        CHECK(graphDocumentFromJson(j, loaded, errs), "subgrafo parse roundtrip");
        CHECK(loaded.subgraphs.size() == 1 && loaded.subgraphs[0].publicInputs.size() == 1 &&
                  loaded.subgraphs[0].exposedParameters.size() == 1,
              "interfaz de subgrafo conservada");
        CHECK(validateGraphDocument(loaded, reg).valid, "subgrafo cargado válido");
    }
    // Subgrafo anidado y override a través de dos niveles
    {
        GraphDocument d = baseDoc("nested.top");
        SubgraphDefinition core;
        core.subgraphId = "core_gain";
        core.name = "Core";
        NodeInstance g; g.nodeId = "g"; g.typeId = "dsp.gain"; g.typeVersion = 1;
        core.graph.nodes.push_back(g);
        core.publicInputs = {{"in", "In", "g", "in"}};
        core.publicOutputs = {{"out", "Out", "g", "out"}};
        core.exposedParameters = {{"level", "Level", "g", "gainDb"}};
        d.subgraphs.push_back(core);
        SubgraphDefinition wrapped;
        wrapped.subgraphId = "wrapped_gain";
        wrapped.name = "Wrapped";
        NodeInstance inner; inner.nodeId = "inner"; inner.typeId = "subgraph:core_gain"; inner.typeVersion = 1;
        wrapped.graph.nodes.push_back(inner);
        wrapped.publicInputs = {{"in", "In", "inner", "in"}};
        wrapped.publicOutputs = {{"out", "Out", "inner", "out"}};
        wrapped.exposedParameters = {{"level", "Level", "inner", "level"}};
        d.subgraphs.push_back(wrapped);
        addNode(d, "src", "signal.constant");
        setNodeParameter(d, "src", "value", 0.5);
        addNode(d, "w", "subgraph:wrapped_gain", 1);
        setNodeParameter(d, "w", "level", -12.041199826559248); // 0.25
        addNode(d, "out", "io.audio_output");
        connect(d, "e1", "src", "out", "w", "in");
        connect(d, "e2", "w", "out", "out", "in");
        ValidationResult vr = validateGraphDocument(d, reg);
        CHECK(vr.valid, "subgrafo anidado válido");
        auto plan = compileOk(d, reg);
        if (plan) {
            CHECK(plan->maxSubgraphDepthUsed == 2, "profundidad usada 2");
            bool found = false;
            for (const auto& n : plan->nodes) if (n.nodeId == "w/inner/g") found = true;
            CHECK(found, "expansión anidada w/inner/g");
            GraphRuntime rt = makeRuntime(plan);
            Rendered r = renderGraph(rt, 4800, 512, {}, {}, true);
            CHECK(near(r.out[4799 * 2], 0.125, 1e-4), "override anidado 0.5*0.25=0.125");
        }
    }
    // Automatización sobre parámetro expuesto de subgrafo
    {
        GraphDocument d = makeSubgraphDoc();
        setAutomationLane(d, "laneSub", "sub1", "level", {{0.0, 0.0, "linear"}, {10.0, -6.020599913279624, "linear"}});
        CompileOptions co;
        co.sampleRate = 8000;
        auto plan = compileOk(d, reg, co);
        if (plan) {
            CHECK(plan->automation.size() == 1 && plan->automation[0].nodeId == "sub1/g" &&
                      plan->automation[0].paramId == "gainDb",
                  "automatización sobre parámetro expuesto resuelta al nodo interno");
        }
    }
    // Errores de subgrafos: inexistente, versión, interfaz inválida, recursión, profundidad
    {
        GraphDocument d = baseDoc("sub.missing");
        addNode(d, "x", "subgraph:nope", 1);
        CHECK(hasCode(validateGraphDocument(d, reg), "GRAPH_SUBGRAPH_NOT_FOUND"), "subgrafo inexistente");

        GraphDocument dv = makeSubgraphDoc();
        findNode(dv.graph, "sub1")->typeVersion = 2;
        CHECK(hasCode(validateGraphDocument(dv, reg), "GRAPH_SUBGRAPH_UNSUPPORTED_VERSION"), "versión de subgrafo no soportada");

        GraphDocument di = makeSubgraphDoc();
        di.subgraphs[0].publicInputs[0].innerNodeId = "no_inner";
        CHECK(hasCode(validateGraphDocument(di, reg), "GRAPH_SUBGRAPH_INTERFACE_INVALID"), "interfaz de subgrafo inválida");

        GraphDocument dr = baseDoc("sub.recursive");
        SubgraphDefinition a; a.subgraphId = "A"; a.name = "A";
        NodeInstance ab; ab.nodeId = "b"; ab.typeId = "subgraph:B"; ab.typeVersion = 1;
        a.graph.nodes.push_back(ab);
        a.publicInputs = {{"in", "In", "b", "in"}};
        a.publicOutputs = {{"out", "Out", "b", "out"}};
        SubgraphDefinition b; b.subgraphId = "B"; b.name = "B";
        NodeInstance ba; ba.nodeId = "a"; ba.typeId = "subgraph:A"; ba.typeVersion = 1;
        b.graph.nodes.push_back(ba);
        b.publicInputs = {{"in", "In", "a", "in"}};
        b.publicOutputs = {{"out", "Out", "a", "out"}};
        dr.subgraphs = {a, b};
        addNode(dr, "top", "subgraph:A", 1);
        CHECK(hasCode(validateGraphDocument(dr, reg), "GRAPH_SUBGRAPH_RECURSION"), "recursión de subgrafos detectada");

        GraphDocument dd = makeSubgraphDoc();
        // Añadir un segundo nivel real: wrapped -> gain_stage
        SubgraphDefinition wrapped;
        wrapped.subgraphId = "wrap";
        wrapped.name = "Wrap";
        NodeInstance inner; inner.nodeId = "s"; inner.typeId = "subgraph:gain_stage"; inner.typeVersion = 1;
        wrapped.graph.nodes.push_back(inner);
        wrapped.publicInputs = {{"in", "In", "s", "in"}};
        wrapped.publicOutputs = {{"out", "Out", "s", "out"}};
        wrapped.exposedParameters = {{"level", "Level", "s", "level"}};
        dd.subgraphs.push_back(wrapped);
        findNode(dd.graph, "sub1")->typeId = "subgraph:wrap";
        ValidationOptions od;
        od.maxSubgraphDepth = 1;
        CHECK(hasCode(validateGraphDocument(dd, reg, od), "GRAPH_SUBGRAPH_DEPTH_EXCEEDED"), "límite profundidad subgrafos");

        // Frontera con doble excitación (conexión interna + pública) detectada al expandir
        GraphDocument dbl = baseDoc("sub.double");
        SubgraphDefinition s; s.subgraphId = "double_in"; s.name = "Double";
        NodeInstance g; g.nodeId = "g"; g.typeId = "dsp.gain"; g.typeVersion = 1;
        NodeInstance c; c.nodeId = "c"; c.typeId = "signal.constant"; c.typeVersion = 1;
        s.graph.nodes = {g, c};
        s.graph.connections.push_back({"inner", {"c", "out"}, {"g", "in"}, false, 1.0, json::Value::object()});
        s.publicInputs = {{"in", "In", "g", "in"}};
        s.publicOutputs = {{"out", "Out", "g", "out"}};
        dbl.subgraphs.push_back(s);
        addNode(dbl, "x", "signal.constant");
        addNode(dbl, "inst", "subgraph:double_in", 1);
        addNode(dbl, "out", "io.audio_output");
        connect(dbl, "e1", "x", "out", "inst", "in");
        connect(dbl, "e2", "inst", "out", "out", "in");
        CompileResult cr = compileGraph(dbl, reg, {});
        CHECK(!cr.ok && hasCode(cr.errors, "GRAPH_INPUT_MULTIPLE_CONNECTIONS"), "conflicto de excitación en frontera de subgrafo");
    }
}

static GraphDocument buildSerializationGraph() {
    GraphDocument d = baseDoc("serial.graph");
    d.name = "Serialización";
    d.domain = GraphDomain::Sound;
    d.metadata.set("author", json::Value::str("test"));
    NodeInstance& src = addNode(d, "src", "signal.sine", 1, "Sine");
    src.metadata.set("ui", json::Value::object());
    src.metadata.findMut("ui")->set("x", json::Value::number(10.0));
    src.metadata.findMut("ui")->set("y", json::Value::number(20.0));
    NodeInstance& s = src;
    (void)s;
    setNodeParameter(d, "src", "frequencyHz", 100.0);
    setNodeParameter(d, "src", "amplitude", 0.4);
    addNode(d, "g", "dsp.gain");
    setNodeParameter(d, "g", "gainDb", -6.020599913279624);
    addNode(d, "del", "dsp.delay");
    setNodeParameter(d, "del", "delayMs", 1.0);
    setNodeParameter(d, "del", "feedback", 0.25);
    setNodeParameter(d, "del", "mix", 0.3);
    addNode(d, "an", "analysis.passthrough");
    addNode(d, "out", "io.audio_output");
    addNode(d, "evsrc", "event.midi_source");
    addNode(d, "evsink", "event.midi_sink");
    connect(d, "e1", "src", "out", "g", "in");
    connect(d, "e2", "g", "out", "del", "in");
    connect(d, "e3", "del", "out", "an", "in");
    connect(d, "e4", "an", "out", "out", "in");
    connect(d, "e5", "evsrc", "midi", "evsink", "midi");
    return d;
}

static void testSerializationPresetsFiles() {
    g_test = "serialization/presets";
    NodeRegistry reg;
    GraphDocument d = buildSerializationGraph();
    // Compilar/procesar original
    auto planA = compileOk(d, reg);
    Rendered ra;
    if (planA) {
        GraphRuntime rt = makeRuntime(planA);
        ra = renderGraph(rt, 1024, 256, {}, {}, true);
    }
    // Roundtrip JSON string
    const std::string text = serializeGraphDocument(d, true);
    GraphLoadResult load = loadGraphDocumentFromString(text, reg);
    CHECK(load.ok, "carga string JSON válida");
    if (load.ok) {
        CHECK(load.document.graphId == d.graphId && load.document.name == d.name, "metadatos raíz roundtrip");
        CHECK(load.document.graph.nodes.size() == d.graph.nodes.size(), "nodos roundtrip");
        CHECK(load.document.graph.connections.size() == d.graph.connections.size(), "conexiones roundtrip");
        const NodeInstance* src = findNode(load.document.graph, "src");
        CHECK(src && src->metadata.find("ui") && near(src->metadata.find("ui")->find("x")->asDouble(), 10.0),
              "metadata UI separada preservada");
        auto planB = compileOk(load.document, reg);
        if (planB && planA) {
            CHECK(planA->acousticFingerprint == planB->acousticFingerprint, "fingerprint acústico estable");
            GraphRuntime rtB = makeRuntime(planB);
            Rendered rb = renderGraph(rtB, 1024, 256, {}, {}, true);
            bool eq = ra.out.size() == rb.out.size();
            for (size_t i = 0; eq && i < ra.out.size(); ++i) if (!near(ra.out[i], rb.out[i], 1e-6)) eq = false;
            CHECK(eq, "misma salida tras roundtrip");
        }
    }
    // Mover metadata visual no cambia fingerprint ni salida acústica
    {
        GraphDocument moved = d;
        findNode(moved.graph, "src")->metadata.findMut("ui")->set("x", json::Value::number(999.0));
        moved.metadata.set("position", json::Value::str("changed"));
        auto pMoved = compileOk(moved, reg);
        CHECK(pMoved && planA && pMoved->acousticFingerprint == planA->acousticFingerprint,
              "mover nodo no cambia fingerprint acústico");
        if (pMoved) {
            GraphRuntime rt = makeRuntime(pMoved);
            Rendered rm = renderGraph(rt, 1024, 256, {}, {}, true);
            bool eq = ra.out.size() == rm.out.size();
            for (size_t i = 0; eq && i < ra.out.size(); ++i) if (!near(ra.out[i], rm.out[i], 1e-6)) eq = false;
            CHECK(eq, "mover nodo no cambia acústica");
        }
    }
    // Errores estrictos de parseo/esquema
    {
        json::Value bad = graphDocumentToJson(d);
        bad.set("extra", json::Value::integer(1));
        GraphDocument out;
        std::vector<GraphError> errs;
        CHECK(!graphDocumentFromJson(bad, out, errs) && hasCode(errs, "GRAPH_UNKNOWN_FIELD"), "campo desconocido rechazado");

        json::Value future = graphDocumentToJson(d);
        future.set("schemaVersion", json::Value::integer(2));
        errs.clear();
        CHECK(!graphDocumentFromJson(future, out, errs) && hasCode(errs, "GRAPH_UNSUPPORTED_SCHEMA"),
              "schema futuro rechazado");
        std::vector<GraphError> merrs;
        CHECK(!migrateGraphJson(future, merrs) && hasCode(merrs, "GRAPH_UNSUPPORTED_SCHEMA"), "migrate rechaza futuro");

        GraphLoadResult badLoad = loadGraphDocumentFromString("{no json", reg);
        CHECK(!badLoad.ok && hasCode(badLoad.validation.errors, "GRAPH_PARSE_ERROR"), "JSON inválido rechazado");
        GraphLoadResult badSchema = loadGraphDocumentFromString(R"({"schemaVersion":9})", reg);
        CHECK(!badSchema.ok && hasCode(badSchema.validation.errors, "GRAPH_UNSUPPORTED_SCHEMA"),
              "load rechaza schema desconocido");
    }
    // Ficheros y límites de tamaño
    {
        const auto dir = std::filesystem::temp_directory_path() / "dawai_2b4_tst_graph";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const std::string path = (dir / "graph_roundtrip.json").string();
        std::vector<GraphError> errs;
        CHECK(saveGraphDocumentToFile(path, d, true, errs), "guardar archivo de grafo");
        GraphLoadResult load = loadGraphDocumentFromFile(path, reg);
        CHECK(load.ok && load.document.graphId == d.graphId, "cargar archivo de grafo");
        GraphLoadResult tooBig = loadGraphDocumentFromFile(path, reg, {}, 16);
        CHECK(!tooBig.ok && hasCode(tooBig.validation.errors, "GRAPH_FILE_TOO_LARGE"), "archivo demasiado grande rechazado");
        GraphLoadResult missing = loadGraphDocumentFromFile((dir / "no_existe.json").string(), reg);
        CHECK(!missing.ok && hasCode(missing.validation.errors, "GRAPH_IO_ERROR"), "archivo inexistente");
        std::filesystem::remove(path, ec);
    }
    // Presets
    {
        GraphPreset preset = makePresetFromGraph(d, "preset.serial", "Preset Serial", "roundtrip");
        json::Value pj = graphPresetToJson(preset);
        GraphPreset parsed;
        std::vector<GraphError> errs;
        CHECK(graphPresetFromJson(pj, parsed, errs), "preset parse roundtrip");
        CHECK(parsed.presetId == "preset.serial" && validateGraphDocument(parsed.graph, reg).valid, "preset válido");
        GraphDocument inst = instantiatePreset(parsed, "preset.instance", "Instancia");
        CHECK(inst.graphId == "preset.instance" && inst.name == "Instancia" && validateGraphDocument(inst, reg).valid,
              "instanciar preset");
        const auto dir = std::filesystem::temp_directory_path() / "dawai_2b4_tst_graph";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const std::string ppath = (dir / "preset.json").string();
        errs.clear();
        CHECK(saveGraphPresetToFile(ppath, preset, true, errs), "guardar preset");
        GraphPreset loaded;
        errs.clear();
        CHECK(loadGraphPresetFromFile(ppath, reg, loaded, errs), "cargar preset");
        CHECK(loaded.presetId == "preset.serial" && errs.empty(), "preset cargado correcto");
        json::Value badPreset = graphPresetToJson(preset);
        badPreset.set("schemaVersion", json::Value::integer(99));
        GraphPreset tmp;
        errs.clear();
        CHECK(!graphPresetFromJson(badPreset, tmp, errs) && hasCode(errs, "GRAPH_UNSUPPORTED_SCHEMA"),
              "preset schema desconocido rechazado");
        std::filesystem::remove(ppath, ec);
    }
}

static void testPublicationConcurrent() {
    g_test = "publication/concurrent";
    NodeRegistry reg;
    const uint64_t mainHash = static_cast<uint64_t>(std::hash<std::thread::id>{}(std::this_thread::get_id()));
    GraphPublicationManager manager;
    GraphRenderPort port(manager.channel());
    std::atomic<uint64_t> destroyedMainCount{0};
    std::atomic<uint64_t> destroyThreadHash{0};
    auto makeConstPlan = [&](double value, const std::string& id) -> std::unique_ptr<PublishedGraph> {
        GraphDocument d = baseDoc(id);
        addNode(d, "c", "signal.constant");
        setNodeParameter(d, "c", "value", value);
        addNode(d, "out", "io.audio_output");
        connect(d, "e1", "c", "out", "out", "in");
        CompileOptions co;
        co.sampleRate = 48000;
        co.maxBlockFrames = 64;
        auto plan = compileOk(d, reg, co);
        if (!plan) return nullptr;
        std::string err;
        auto pg = preparePublishedGraph(plan, RuntimePrepareOptions{false}, err);
        if (!pg) std::cerr << "preparePublishedGraph: " << err << "\n";
        if (pg) {
            pg->destructionObserver = [&]() {
                destroyedMainCount.fetch_add(1, std::memory_order_relaxed);
                destroyThreadHash.store(static_cast<uint64_t>(std::hash<std::thread::id>{}(std::this_thread::get_id())),
                                        std::memory_order_relaxed);
            };
        }
        return pg;
    };

    std::atomic<bool> stop{false};
    std::atomic<uint64_t> rtAllocs{0}, rtFrees{0};
    std::atomic<uint64_t> blockCount{0};
    std::atomic<uint64_t> rtThreadHash{0};
    std::atomic<uint64_t> rtProcessErrors{0};
    constexpr size_t kMaxSamples = 1u << 20;
    std::vector<float> samples(kMaxSamples, 0.0f);

    std::thread rt([&]() {
        rtThreadHash.store(static_cast<uint64_t>(std::hash<std::thread::id>{}(std::this_thread::get_id())));
        std::vector<float> out(128, 0.0f);
        int64_t samplePos = 0;
        while (!stop.load(std::memory_order_acquire)) {
            t_track = true; t_allocs = 0; t_frees = 0;
            port.poll();
            RuntimeBlockContext ctx;
            ctx.frames = 64;
            ctx.startSample = samplePos;
            ctx.outputStereo = out.data();
            bool ok = port.processBlock(ctx);
            t_track = false;
            if (!ok && port.active()) rtProcessErrors.fetch_add(1, std::memory_order_relaxed);
            rtAllocs.fetch_add(t_allocs, std::memory_order_relaxed);
            rtFrees.fetch_add(t_frees, std::memory_order_relaxed);
            const uint64_t idx = blockCount.load(std::memory_order_relaxed);
            if (idx < kMaxSamples) samples[static_cast<size_t>(idx)] = out[0];
            blockCount.fetch_add(1, std::memory_order_acq_rel);
            samplePos += 64;
            std::this_thread::yield();
        }
        port.exit();
    });
    // Publicar plan inicial A (0.25)
    auto pa = makeConstPlan(0.25, "pub.a");
    CHECK(pa != nullptr, "preparar plan A");
    if (!pa) { stop = true; rt.join(); return; }
    std::string err;
    std::unique_ptr<PublishedGraph> retired;
    CHECK(manager.publish(std::move(pa), 2000, retired, err), "publicar plan A adoptado");
    CHECK(!retired, "primer publish sin plan retirado");

    auto waitBlocks = [&](uint64_t target) {
        for (int i = 0; i < 200000 && blockCount.load(std::memory_order_acquire) < target; ++i) std::this_thread::yield();
    };
    uint64_t base = blockCount.load(std::memory_order_acquire);
    waitBlocks(base + 10);
    CHECK(near(samples[static_cast<size_t>(blockCount.load() - 1)], 0.25, 1e-5), "salida plan A 0.25");

    // Publicar plan B (0.5) y retirar A en hilo de control (main)
    auto pb = makeConstPlan(0.5, "pub.b");
    CHECK(pb != nullptr, "preparar plan B");
    GraphRuntime* bRuntime = pb ? pb->runtime.get() : nullptr;
    uint64_t mainDestroyedBefore = destroyedMainCount.load();
    retired.reset();
    CHECK(manager.publish(std::move(pb), 2000, retired, err), "publicar plan B adoptado");
    CHECK(retired != nullptr, "plan A retirado");
    if (retired) {
        CHECK(destroyedMainCount.load() == mainDestroyedBefore, "plan retirado aún no destruido en RT");
        retired.reset(); // destrucción en hilo de control (main)
        CHECK(destroyedMainCount.load() == mainDestroyedBefore + 1, "plan A destruido en hilo de control");
        CHECK(destroyThreadHash.load() == mainHash && destroyThreadHash.load() != rtThreadHash.load(),
              "destrucción fuera del hilo RT");
    }
    base = blockCount.load(std::memory_order_acquire);
    waitBlocks(base + 10);
    CHECK(near(samples[static_cast<size_t>(blockCount.load() - 1)], 0.5, 1e-5), "salida plan B 0.5");

    // Cambio de parámetro durante reproducción (SPSC control -> RT) sobre plan activo B
    if (bRuntime) {
        GraphError pe;
        const uint64_t beforeChange = blockCount.load(std::memory_order_acquire);
        CHECK(bRuntime->stageParameterChange("c", "value", 0.75, pe), "stage parámetro durante playback");
        waitBlocks(beforeChange + 10);
        CHECK(near(samples[static_cast<size_t>(blockCount.load() - 1)], 0.75, 1e-5), "parámetro aplicado en frontera de bloque");
    }

    // Publicaciones consecutivas rápidas
    const int rapid = 8;
    int rapidOk = 0;
    for (int i = 0; i < rapid; ++i) {
        auto p = makeConstPlan(0.1 + 0.1 * i, "pub.rapid." + std::to_string(i));
        if (!p) continue;
        std::unique_ptr<PublishedGraph> old;
        if (manager.publish(std::move(p), 2000, old, err)) {
            ++rapidOk;
            if (old) old.reset(); // retirada y destrucción en hilo de control
        }
    }
    CHECK(rapidOk == rapid, "publicaciones consecutivas adoptadas");
    CHECK(manager.stats().succeeded == static_cast<uint64_t>(2 + rapid), "stats publicaciones exitosas");
    CHECK(manager.stats().retiredDelivered == static_cast<uint64_t>(1 + rapid), "stats planes retirados");
    base = blockCount.load(std::memory_order_acquire);
    waitBlocks(base + 10);
    const double expectLast = 0.1 + 0.1 * (rapid - 1);
    CHECK(near(samples[static_cast<size_t>(blockCount.load() - 1)], expectLast, 1e-5), "última publicación activa");

    // Rechazo tras cerrar: no sustituye el plan activo
    manager.close();
    auto pRejected = makeConstPlan(0.9, "pub.rejected");
    std::unique_ptr<PublishedGraph> oldRejected;
    err.clear();
    CHECK(!manager.publish(std::move(pRejected), 100, oldRejected, err) && err.find("cerrado") != std::string::npos,
          "publish rechazado tras close");
    CHECK(manager.stats().rejected >= 1, "stats rejected");
    base = blockCount.load(std::memory_order_acquire);
    waitBlocks(base + 10);
    CHECK(near(samples[static_cast<size_t>(blockCount.load() - 1)], expectLast, 1e-5), "plan activo conservado tras rechazo");

    stop.store(true, std::memory_order_release);
    rt.join();
    CHECK(rtProcessErrors.load() == 0, "sin errores de process en hilo RT");
    CHECK(rtAllocs.load() == 0, "cero allocations en hilo RT (poll+process+adopción)");
    CHECK(rtFrees.load() == 0, "cero deallocations en hilo RT");
    auto reclaimed = manager.reclaimAfterConsumerExit();
    CHECK(reclaimed.size() == 1, "reclamación diferida entrega plan activo al hilo de control");
    for (auto& r : reclaimed) r.reset(); // destrucción en main
    CHECK(destroyedMainCount.load() >= 3, "planes retirados/reclamados destruidos fuera de RT");

    // Timeout sin consumidor: la oferta se retira y el llamador conserva ownership
    {
        GraphPublicationManager m2;
        auto p1 = makeConstPlan(0.3, "pub.timeout1");
        auto p2 = makeConstPlan(0.4, "pub.timeout2");
        std::unique_ptr<PublishedGraph> r;
        err.clear();
        CHECK(!m2.publish(std::move(p1), 15, r, err) && err.find("tiempo de espera") != std::string::npos,
              "timeout de publicación sin consumidor");
        CHECK(m2.stats().timeouts == 1 && m2.stats().rejected == 1, "stats timeout");
        CHECK(m2.reclaimAfterConsumerExit().empty(), "sin ofertas pendientes tras timeout");
        // nulo/no preparado
        CHECK(!m2.publish(nullptr, 10, r, err), "publish nulo rechazado");
        (void)p2;
    }
}

static void testRuntimeLimitsAndQueue() {
    g_test = "runtime/limits-queue";
    NodeRegistry reg;
    GraphDocument d = baseDoc("limits");
    addNode(d, "c", "signal.constant");
    setNodeParameter(d, "c", "value", 0.1);
    addNode(d, "out", "io.audio_output");
    connect(d, "e1", "c", "out", "out", "in");
    CompileOptions co;
    co.maxBlockFrames = 64;
    auto plan = compileOk(d, reg, co);
    if (!plan) return;
    GraphRuntime rt = makeRuntime(plan);
    std::vector<float> out(256, 0.0f);
    RuntimeBlockContext bad;
    bad.frames = 65; bad.startSample = 0; bad.outputStereo = out.data();
    CHECK(!rt.process(bad), "frames > maxBlockFrames rechazado");
    bad.frames = 16; bad.startSample = -1;
    CHECK(!rt.process(bad), "startSample negativo rechazado");
    bad.frames = 16; bad.startSample = 0; bad.outputStereo = nullptr;
    CHECK(!rt.process(bad), "output nulo rechazado");
    RuntimeBlockContext zero;
    zero.frames = 0; zero.startSample = 0; zero.outputStereo = out.data();
    CHECK(rt.process(zero), "bloque cero válido");
    CHECK(rt.telemetry().blockSizeViolations == 3, "violaciones contabilizadas");

    // Overflow de cola SPSC de parámetros
    int okCount = 0, failCount = 0;
    for (int i = 0; i < static_cast<int>(kParameterQueueCapacity) + 20; ++i) {
        GraphError e;
        const double v = 0.05 + 0.0001 * i;
        if (rt.stageParameterChange("c", "value", v, e)) ++okCount;
        else {
            ++failCount;
            if (e.code != "GRAPH_PARAMETER_QUEUE_FULL") CHECK(false, "código de cola llena");
        }
    }
    CHECK(okCount == static_cast<int>(kParameterQueueCapacity), "cola SPSC acotada a 256");
    CHECK(failCount == 20, "rechazos de cola contabilizados");
    RuntimeBlockContext blk;
    blk.frames = 16; blk.startSample = 0; blk.outputStereo = out.data();
    t_track = true; t_allocs = 0; t_frees = 0;
    CHECK(rt.process(blk), "process tras llenar cola");
    t_track = false;
    CHECK(t_allocs == 0 && t_frees == 0, "drenado de cola SPSC sin allocs");
    CHECK(rt.telemetry().parameterChangesApplied == kParameterQueueCapacity, "cambios aplicados drenados");
    CHECK(rt.telemetry().parameterQueueOverflows == 20, "overflow de cola observable");
    GraphError e2;
    CHECK(rt.stageParameterChange("c", "value", 0.123, e2), "cola vuelve a aceptar tras drenar");
    blk.startSample = 16;
    rt.process(blk);
    CHECK(near(out[0], 0.123, 1e-5), "último cambio aplicado");

    // Sample rates y block sizes distintos: seno analítico, último bloque parcial
    for (int sr : {44100, 48000, 96000}) {
        GraphDocument ds = baseDoc("sine.sr");
        addNode(ds, "s", "signal.sine");
        setNodeParameter(ds, "s", "frequencyHz", 1000.0);
        setNodeParameter(ds, "s", "amplitude", 0.5);
        addNode(ds, "out", "io.audio_output");
        connect(ds, "e1", "s", "out", "out", "in");
        CompileOptions csr;
        csr.sampleRate = sr;
        csr.maxBlockFrames = 128;
        auto ps = compileOk(ds, reg, csr);
        if (!ps) continue;
        for (int block : {17, 64, 128}) {
            GraphRuntime rts = makeRuntime(ps);
            const int total = 200;
            std::vector<float> o(static_cast<size_t>(total) * 2, 0.0f);
            int pos = 0;
            while (pos < total) {
                const int n = std::min(block, total - pos);
                RuntimeBlockContext c;
                c.frames = n; c.startSample = pos; c.outputStereo = o.data() + static_cast<size_t>(pos) * 2;
                t_track = true; t_allocs = 0; t_frees = 0;
                if (!rts.process(c)) CHECK(false, "process sr/block");
                t_track = false;
                if (t_allocs != 0 || t_frees != 0) CHECK(false, "allocs en process sr/block");
                pos += n;
            }
            double maxErr = 0.0;
            for (int f = 0; f < total; ++f) {
                const double exp = 0.5 * std::sin(2.0 * daw::dsp::kPi * 1000.0 * static_cast<double>(f) / sr);
                maxErr = std::max(maxErr, std::fabs(static_cast<double>(o[static_cast<size_t>(f) * 2]) - exp));
            }
            CHECK(maxErr < 1e-3, "seno exacto a distinto sample rate/block size con bloque parcial");
        }
    }

    // Reutilización de buffers por liveness en cadena
    {
        GraphDocument dc = baseDoc("chain.reuse");
        addNode(dc, "c", "signal.constant");
        setNodeParameter(dc, "c", "value", 0.5);
        addNode(dc, "g1", "dsp.gain");
        addNode(dc, "g2", "dsp.gain");
        addNode(dc, "g3", "dsp.gain");
        addNode(dc, "g4", "dsp.gain");
        addNode(dc, "out", "io.audio_output");
        connect(dc, "e1", "c", "out", "g1", "in");
        connect(dc, "e2", "g1", "out", "g2", "in");
        connect(dc, "e3", "g2", "out", "g3", "in");
        connect(dc, "e4", "g3", "out", "g4", "in");
        connect(dc, "e5", "g4", "out", "out", "in");
        auto pc = compileOk(dc, reg);
        if (pc) {
            CHECK(pc->buffersReusedCount > 0, "buffer planner reutiliza slots por liveness");
            bool okAlign = true;
            for (const auto& s : pc->bufferSlots) if (s.alignmentBytes != 64) okAlign = false;
            CHECK(okAlign, "alineación de buffers 64 bytes");
            CHECK(pc->memoryEstimateBytes > 0, "memoria diagnosticada");
        }
    }
}

static void testToolContracts() {
    g_test = "api/contracts";
    NodeRegistry reg;
    GraphDocument d = buildSerializationGraph();
    json::Value validate = validateGraphToJson(d, reg);
    CHECK(validate.find("ok")->asBool() && validate.find("valid")->asBool(), "graph.validate JSON real");
    json::Value describe = describeGraphToJson(d, reg);
    CHECK(describe.find("ok")->asBool() && describe.find("nodeCount")->asInt() == 7, "graph.describe JSON real");
    CompileOptions co;
    co.sampleRate = 48000;
    co.maxBlockFrames = 256;
    json::Value comp = compileGraphToJson(d, reg, co);
    CHECK(comp.find("ok")->asBool() && comp.find("inspection")->isObject(), "graph.compile JSON real");
    const json::Value* insp = comp.find("inspection");
    CHECK(insp->find("outputLatencySamples")->asInt() == 0 && insp->find("memoryEstimateBytes")->asInt() > 0,
          "inspección incluye latencia y memoria");
    json::Value badDoc = validateGraphToJson(baseDoc("bad"), reg);
    CHECK(badDoc.find("ok")->asBool(), "grafo vacío validate ok");
    // Contratos de herramientas: lectura expuestas, mutantes NO expuestas
    json::Value contracts = graphToolContractsJson();
    CHECK(contracts.find("contractVersion")->asInt() == 1 && contracts.find("tools")->isArray(), "contratos versión 1");
    std::set<std::string> exposed, hidden;
    for (const auto& t : contracts.find("tools")->asArray()) {
        if (t.find("exposed")->asBool()) exposed.insert(t.find("name")->asString());
        else hidden.insert(t.find("name")->asString());
        if (t.find("status")->asString() == "available_library") {
            CHECK(!t.find("mutating")->asBool(), "ninguna herramienta mutante expuesta en 2B.4");
        }
        CHECK(t.find("inputSchema") && t.find("inputSchema")->isObject(), "cada contrato tiene JSON schema");
    }
    CHECK(exposed.count("graph.list_types") && exposed.count("graph.describe_type") && exposed.count("graph.describe") &&
              exposed.count("graph.validate") && exposed.count("graph.compile") && exposed.count("graph.inspect"),
          "operaciones de lectura expuestas");
    CHECK(hidden.count("graph.create") && hidden.count("graph.add_node") && hidden.count("graph.connect") &&
              hidden.count("graph.set_parameter"),
          "mutantes preparadas pero no expuestas");
    // listJson paginado y describeType
    size_t total = 0;
    json::Value catalog = reg.listJson(0, 100, &total);
    CHECK(catalog.find("types")->asArray().size() == total && total >= 23, "catálogo programático de tipos");
}

int main() {
    testDspPrimitives();
    testRegistryDescriptorsAndParams();
    testValidationErrors();
    testEmptyAndAudioBasics();
    testSumSplitterDelayAndBypass();
    testPdcAndLatency();
    testModulationAndSmoothing();
    testAutomationDeterminism();
    testEventsAndOverflow();
    testFeedbackAndInstabilityGuard();
    testAnalyzerAndTelemetry();
    testSubgraphs();
    testSerializationPresetsFiles();
    testPublicationConcurrent();
    testRuntimeLimitsAndQueue();
    testToolContracts();
    std::cout << "RESULTADO: " << g_pass << " ok, " << g_fail << " fallos\n";
    return g_fail == 0 ? 0 : 1;
}
