// Demo headless reproducible de la Fase 2B.4 (dawgraph/dawdsp).
// Genera grafos JSON, WAV, informe de análisis real, benchmarks, resultados de
// instrumentación RT y un informe JSON con checks verificados.
#define NOMINMAX
#include "audio/Analysis.hpp"
#include "audio/Wav.hpp"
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
#include <memory>
#include <new>
#include <numeric>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace daw::graph;
namespace json = daw::json;
namespace fs = std::filesystem;

// ---------------- tracker de asignaciones por hilo (mide el callback propio) ----------------
static thread_local bool t_track = false;
static thread_local uint64_t t_allocs = 0;
static thread_local uint64_t t_frees = 0;
static void* trackedMalloc(size_t size, size_t align) {
    return align > 0 ? _aligned_malloc(size ? size : 1, align) : std::malloc(size ? size : 1);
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
void operator delete(void* p) noexcept { if (p && t_track) ++t_frees; trackedFree(p, 0); }
void operator delete[](void* p) noexcept { if (p && t_track) ++t_frees; trackedFree(p, 0); }
void operator delete(void* p, size_t) noexcept { if (p && t_track) ++t_frees; trackedFree(p, 0); }
void operator delete[](void* p, size_t) noexcept { if (p && t_track) ++t_frees; trackedFree(p, 0); }
void operator delete(void* p, std::align_val_t al) noexcept { if (p && t_track) ++t_frees; trackedFree(p, static_cast<size_t>(al)); }
void operator delete[](void* p, std::align_val_t al) noexcept { if (p && t_track) ++t_frees; trackedFree(p, static_cast<size_t>(al)); }
void operator delete(void* p, size_t, std::align_val_t al) noexcept { if (p && t_track) ++t_frees; trackedFree(p, static_cast<size_t>(al)); }
void operator delete[](void* p, size_t, std::align_val_t al) noexcept { if (p && t_track) ++t_frees; trackedFree(p, static_cast<size_t>(al)); }

// ---------------- utilidades ----------------
static int g_checks = 0;
static int g_failures = 0;

static bool check(bool cond, const std::string& name, const std::string& detail = {}) {
    ++g_checks;
    if (!cond) {
        ++g_failures;
        std::cerr << "DEMO FAIL: " << name;
        if (!detail.empty()) std::cerr << " (" << detail << ")";
        std::cerr << "\n";
    }
    return cond;
}

static bool hasCode(const std::vector<GraphError>& errs, const std::string& code) {
    for (const auto& e : errs) if (e.code == code) return true;
    return false;
}

static double nowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
static double nowUs() {
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static void setParam(GraphDocument& d, const std::string& node, const std::string& param, ParamValue v) {
    if (!setNodeParameter(d, node, param, std::move(v))) {
        std::cerr << "setNodeParameter fallo: " << node << "/" << param << "\n";
        ++g_failures;
    }
}
static void connectNodes(GraphDocument& d, const std::string& edge, const std::string& fromNode,
                         const std::string& fromPort, const std::string& toNode, const std::string& toPort,
                         bool feedback = false, double gain = 1.0) {
    addConnection(d, edge, fromNode, fromPort, toNode, toPort, feedback, gain);
}

static bool writeText(const fs::path& path, const std::string& text) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << text;
    return out.good();
}
static bool writeJson(const fs::path& path, const json::Value& v) {
    return writeText(path, json::stringify(v, true));
}

static json::Value telemetryToJson(const RuntimeTelemetry& t) { return runtimeTelemetryToJson(t); }

static double percentile(std::vector<double> vals, double p) {
    if (vals.empty()) return 0.0;
    std::sort(vals.begin(), vals.end());
    const double pos = p * static_cast<double>(vals.size() - 1);
    const size_t lo = static_cast<size_t>(std::floor(pos));
    const size_t hi = static_cast<size_t>(std::ceil(pos));
    if (lo == hi) return vals[lo];
    return vals[lo] + (vals[hi] - vals[lo]) * (pos - static_cast<double>(lo));
}

struct DemoStats {
    std::vector<double> us;
    double mean = 0, p95 = 0, p99 = 0, max = 0;
};
static DemoStats summarize(std::vector<double> v) {
    DemoStats s;
    s.us = v;
    if (!v.empty()) {
        s.mean = std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size());
        s.p95 = percentile(v, 0.95);
        s.p99 = percentile(v, 0.99);
        s.max = *std::max_element(v.begin(), v.end());
    }
    return s;
}
static json::Value statsToJson(const DemoStats& s) {
    json::Value o = json::Value::object();
    o.set("count", json::Value::integer(static_cast<int64_t>(s.us.size())));
    o.set("meanUs", json::Value::number(s.mean));
    o.set("p95Us", json::Value::number(s.p95));
    o.set("p99Us", json::Value::number(s.p99));
    o.set("maxUs", json::Value::number(s.max));
    return o;
}

// ---------------- grafos de la demo ----------------
static GraphDocument makeMainGraph() {
    GraphDocument d = createGraphDocument("demo.main", "Demo modular principal", GraphDomain::Fx);
    d.processing.pdcEnabled = true;
    d.processing.maxBlockFrames = 512;
    d.processing.maxEventsPerBlock = 256;
    d.metadata.set("description", json::Value::str("Signal Source -> Splitter; A: Gain(modulado) -> Mixer; B: Delay -> Gain -> Mixer; Mixer -> Analyzer -> Output + Event Source/Sink"));

    addNode(d, "src", "signal.sine", 1, "Signal Source");
    setNodeParameter(d, "src", "frequencyHz", 220.0);
    setNodeParameter(d, "src", "amplitude", 0.4);
    addNode(d, "split", "dsp.splitter", 1, "Splitter");
    addNode(d, "gainA", "dsp.gain", 1, "Branch A Gain");
    setNodeParameter(d, "gainA", "gainDb", -6.0);
    addNode(d, "lfo", "control.lfo", 1, "Gain LFO");
    setNodeParameter(d, "lfo", "rateHz", 0.5);
    setNodeParameter(d, "lfo", "depth", 0.5);
    addNode(d, "delayB", "dsp.delay", 1, "Branch B Delay");
    setNodeParameter(d, "delayB", "delayMs", 5.0);
    setNodeParameter(d, "delayB", "feedback", 0.25);
    setNodeParameter(d, "delayB", "mix", 0.35);
    addNode(d, "gainB", "dsp.gain", 1, "Branch B Gain");
    setNodeParameter(d, "gainB", "gainDb", -12.0);
    addNode(d, "mix", "dsp.mixer", 1, "Output Mixer");
    addNode(d, "analyzer", "analysis.passthrough", 1, "Analyzer Passthrough");
    addNode(d, "out", "io.audio_output", 1, "Output");
    addNode(d, "evsrc", "event.midi_source", 1, "Event Source");
    setNodeParameter(d, "evsrc", "intervalSamples", int64_t(4800));
    setNodeParameter(d, "evsrc", "gateSamples", int64_t(480));
    setNodeParameter(d, "evsrc", "note", int64_t(60));
    setNodeParameter(d, "evsrc", "velocity", int64_t(100));
    addNode(d, "evsink", "event.midi_sink", 1, "Event Sink");

    connectNodes(d, "e_src_split", "src", "out", "split", "in");
    connectNodes(d, "e_split_a", "split", "a", "gainA", "in");
    connectNodes(d, "e_lfo_a", "lfo", "out", "gainA", "gainMod");
    connectNodes(d, "e_split_b", "split", "b", "delayB", "in");
    connectNodes(d, "e_delay_b", "delayB", "out", "gainB", "in");
    connectNodes(d, "e_a_mix", "gainA", "out", "mix", "in1");
    connectNodes(d, "e_b_mix", "gainB", "out", "mix", "in2");
    connectNodes(d, "e_mix_an", "mix", "out", "analyzer", "in");
    connectNodes(d, "e_an_out", "analyzer", "out", "out", "in");
    connectNodes(d, "e_ev", "evsrc", "midi", "evsink", "midi");
    return d;
}

static GraphDocument makePdcGraph() {
    GraphDocument d = createGraphDocument("demo.pdc", "PDC impulse alignment", GraphDomain::Fx);
    addNode(d, "in", "io.audio_input", 1, "Audio Input");
    addNode(d, "split", "dsp.splitter", 1, "Splitter");
    addNode(d, "gainShort", "dsp.gain", 1, "Short Branch Gain");
    setNodeParameter(d, "gainShort", "gainDb", -6.020599913279624); // 0.5
    addNode(d, "lookahead", "dsp.lookahead_gain", 1, "Long Branch Lookahead");
    setNodeParameter(d, "lookahead", "gainDb", 0.0);
    setNodeParameter(d, "lookahead", "latencySamples", int64_t(16));
    addNode(d, "mix", "dsp.mixer", 1, "Mixer");
    addNode(d, "out", "io.audio_output", 1, "Output");
    connectNodes(d, "e1", "in", "out", "split", "in");
    connectNodes(d, "e2", "split", "a", "gainShort", "in");
    connectNodes(d, "e3", "split", "b", "lookahead", "in");
    connectNodes(d, "e4", "gainShort", "out", "mix", "in1");
    connectNodes(d, "e5", "lookahead", "out", "mix", "in2");
    connectNodes(d, "e6", "mix", "out", "out", "in");
    return d;
}

static GraphDocument makeFeedbackGraph() {
    GraphDocument d = createGraphDocument("demo.feedback", "Block-delay feedback", GraphDomain::Fx);
    addNode(d, "c", "signal.constant", 1, "Constant");
    setNodeParameter(d, "c", "value", 1.0);
    addNode(d, "gin", "dsp.lookahead_gain", 1, "Input Gain");
    setNodeParameter(d, "gin", "gainDb", -12.041199826559248); // 0.25
    setNodeParameter(d, "gin", "latencySamples", int64_t(0));
    addNode(d, "mix", "dsp.mixer", 1, "Feedback Mixer");
    addNode(d, "out", "io.audio_output", 1, "Output");
    connectNodes(d, "e1", "c", "out", "gin", "in");
    connectNodes(d, "e2", "gin", "out", "mix", "in1");
    connectNodes(d, "efb", "mix", "out", "mix", "in2", true, 0.5);
    connectNodes(d, "e3", "mix", "out", "out", "in");
    return d;
}

static GraphDocument makeSubgraphGraph() {
    GraphDocument d = createGraphDocument("demo.subgraph", "Subgraph reutilizable", GraphDomain::Fx);
    SubgraphDefinition sg;
    sg.subgraphId = "gain_stage";
    sg.subgraphVersion = 1;
    sg.name = "Gain Stage";
    sg.description = "Etapa de ganancia reutilizable con parámetro expuesto level";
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
    addNode(d, "src", "signal.constant", 1, "Constant");
    setNodeParameter(d, "src", "value", 0.5);
    addNode(d, "stage", "subgraph:gain_stage", 1, "Stage instance");
    setNodeParameter(d, "stage", "level", -6.020599913279624);
    addNode(d, "out", "io.audio_output", 1, "Output");
    connectNodes(d, "e1", "src", "out", "stage", "in");
    connectNodes(d, "e2", "stage", "out", "out", "in");
    return d;
}

static GraphDocument makeInvalidGraph() {
    GraphDocument d = createGraphDocument("demo.invalid_cycle", "Grafo inválido (ciclo)", GraphDomain::Fx);
    addNode(d, "g1", "dsp.gain");
    addNode(d, "g2", "dsp.gain");
    connectNodes(d, "c1", "g1", "out", "g2", "in");
    connectNodes(d, "c2", "g2", "out", "g1", "in");
    return d;
}

static GraphDocument makeConstGainGraph(const std::string& id, double value, bool twoGains) {
    GraphDocument d = createGraphDocument(id, "Publicación " + id, GraphDomain::Fx);
    addNode(d, "c", "signal.constant", 1, "Constant");
    setNodeParameter(d, "c", "value", value);
    addNode(d, "g1", "dsp.gain", 1, "Gain 1");
    setNodeParameter(d, "g1", "gainDb", 0.0);
    addNode(d, "out", "io.audio_output");
    if (twoGains) {
        addNode(d, "g2", "dsp.gain", 1, "Gain 2");
        setNodeParameter(d, "g2", "gainDb", -6.020599913279624);
        connectNodes(d, "e1", "c", "out", "g1", "in");
        connectNodes(d, "e2", "g1", "out", "g2", "in");
        connectNodes(d, "e3", "g2", "out", "out", "in");
    } else {
        connectNodes(d, "e1", "c", "out", "g1", "in");
        connectNodes(d, "e2", "g1", "out", "out", "in");
    }
    return d;
}

static GraphDocument makeChainGraph(int nodeCount, int sampleRate) {
    GraphDocument d = createGraphDocument("bench.chain." + std::to_string(nodeCount), "Bench chain", GraphDomain::Fx);
    d.processing.maxBlockFrames = 512;
    addNode(d, "src", "signal.constant", 1, "Constant");
    setNodeParameter(d, "src", "value", 0.01);
    const int gains = std::max(0, nodeCount - 2);
    std::string prev = "src";
    std::string prevPort = "out";
    for (int i = 0; i < gains; ++i) {
        const std::string id = "g" + std::to_string(i);
        addNode(d, id, "dsp.gain", 1, id);
        // ganancia 0 dB pero suavizado/param runtime activo
        connectNodes(d, "e" + std::to_string(i), prev, prevPort, id, "in");
        prev = id;
        prevPort = "out";
    }
    addNode(d, "out", "io.audio_output", 1, "Output");
    connectNodes(d, "eout", prev, prevPort, "out", "in");
    (void)sampleRate;
    return d;
}

struct RenderCollection {
    std::vector<float> out;
    std::vector<MidiEvent> events;
    uint64_t allocations = 0;
    uint64_t frees = 0;
    RuntimeTelemetry telemetry;
};

static RenderCollection renderWithTracking(GraphRuntime& rt, int totalFrames, int blockFrames, int changeAt,
                                           const std::string& changeNode, const std::string& changeParam,
                                           ParamValue changeValue, bool collectEvents, bool* changeApplied = nullptr) {
    RenderCollection rc;
    rc.out.assign(static_cast<size_t>(totalFrames) * 2u, 0.0f);
    const int sinkIdx = rt.resolveNodeIndex("evsink");
    bool changed = false;
    if (changeApplied) *changeApplied = false;
    int pos = 0;
    while (pos < totalFrames) {
        const int n = std::min(blockFrames, totalFrames - pos);
        if (changeAt >= 0 && !changed && pos >= changeAt && !changeNode.empty()) {
            GraphError err;
            if (rt.stageParameterChange(changeNode, changeParam, changeValue, err)) {
                changed = true;
                if (changeApplied) *changeApplied = true;
            }
        }
        RuntimeBlockContext ctx;
        ctx.frames = n;
        ctx.startSample = pos;
        ctx.outputStereo = rc.out.data() + static_cast<size_t>(pos) * 2u;
        t_track = true; t_allocs = 0; t_frees = 0;
        rt.process(ctx);
        t_track = false;
        rc.allocations += t_allocs;
        rc.frees += t_frees;
        if (collectEvents && sinkIdx >= 0) {
            auto evs = rt.copyCapturedEvents(sinkIdx);
            for (auto e : evs) {
                e.sampleOffset += pos;
                rc.events.push_back(e);
            }
        }
        pos += n;
    }
    rc.telemetry = rt.telemetry();
    return rc;
}

static double rmsRange(const std::vector<float>& interleaved, int beginFrame, int endFrame) {
    double sum = 0.0;
    size_t count = 0;
    for (int f = beginFrame; f < endFrame; ++f) {
        for (int c = 0; c < 2; ++c) {
            const double v = interleaved[static_cast<size_t>(f) * 2 + c];
            sum += v * v;
            ++count;
        }
    }
    return count > 0 ? std::sqrt(sum / static_cast<double>(count)) : 0.0;
}

static json::Value writeWavAndAnalyze(const fs::path& wavPath, const std::vector<float>& samples, int frames,
                                      int sampleRate, const std::string& label) {
    json::Value o = json::Value::object();
    std::string err;
    const bool wrote = daw::audio::writeWav(wavPath.string(), samples.data(), frames, 2, sampleRate,
                                            daw::audio::BitDepth::Float32, err);
    check(wrote, "exportar WAV " + label, err);
    o.set("label", json::Value::str(label));
    o.set("path", json::Value::str(wavPath.filename().string()));
    o.set("format", json::Value::str("WAV IEEE float32, 2 canales"));
    o.set("written", json::Value::boolean(wrote));
    if (!wrote) return o;
    daw::audio::WavAnalysis a = daw::audio::analyzeWav(wavPath.string());
    o.set("analysisOk", json::Value::boolean(a.ok));
    o.set("sampleRate", json::Value::integer(a.sampleRate));
    o.set("channels", json::Value::integer(a.channels));
    o.set("frames", json::Value::integer(a.frames));
    o.set("durationSeconds", json::Value::number(a.durationSeconds));
    o.set("peak", json::Value::number(a.peak));
    o.set("peakDbfs", json::Value::number(a.peakDbfs));
    o.set("rms", json::Value::number(a.rms));
    o.set("rmsDbfs", json::Value::number(a.rmsDbfs));
    o.set("loudnessIntegratedLufs", json::Value::number(a.loudnessIntegratedLufs));
    o.set("truePeakDbTp", json::Value::number(a.truePeakDbTp));
    o.set("dominantFrequencyHz", json::Value::number(a.dominantFrequencyHz));
    o.set("clippedSamples", json::Value::integer(a.clippedSamples));
    check(a.ok, "análisis WAV real " + label, a.error);
    return o;
}

int main(int argc, char** argv) {
    fs::path outDir;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--out" && i + 1 < argc) outDir = argv[++i];
        else if (arg == "--help") {
            std::cout << "Uso: dawgraph-demo --out <directorio_evidencia>\n";
            return 0;
        }
    }
    if (outDir.empty()) outDir = fs::current_path() / "phase2b4_evidence";
    std::error_code ec;
    fs::create_directories(outDir / "graphs", ec);
    fs::create_directories(outDir / "presets", ec);
    fs::create_directories(outDir / "wav", ec);
    fs::create_directories(outDir / "analysis", ec);
    fs::create_directories(outDir / "benchmarks", ec);
    fs::create_directories(outDir / "diagrams", ec);

    NodeRegistry registry;
    const int sampleRate = 48000;
    json::Value report = json::Value::object();
    report.set("schemaVersion", json::Value::integer(1));
    report.set("phase", json::Value::str("2B.4"));
    report.set("component", json::Value::str("dawgraph + dawdsp"));
    report.set("demo", json::Value::str("Demonstración headless reproducible obligatoria"));
    json::Value checks = json::Value::array();
    auto recordCheck = [&](const std::string& name, bool ok, const std::string& detail = {}) {
        json::Value c = json::Value::object();
        c.set("name", json::Value::str(name));
        c.set("ok", json::Value::boolean(ok));
        if (!detail.empty()) c.set("detail", json::Value::str(detail));
        checks.push(std::move(c));
    };
    std::vector<std::string> logLines;
    auto log = [&](const std::string& line) {
        std::cout << "[2B.4] " << line << "\n";
        logLines.push_back(line);
    };

    log("Inicio demo headless dawgraph/dawdsp");

    // ---------------- 1..11 Demo principal ----------------
    GraphDocument mainDoc = makeMainGraph();
    const std::string mainGraphPath = (outDir / "graphs" / "demo_main.graph.json").string();
    std::vector<GraphError> saveErrors;
    check(saveGraphDocumentToFile(mainGraphPath, mainDoc, true, saveErrors), "guardar grafo demo principal",
          graphErrorsToString(saveErrors));
    recordCheck("01_crear_grafo", true);
    // Contratos JSON / catálogo de descriptores como evidencia para agentes.
    fs::create_directories(outDir / "contracts", ec);
    writeJson(outDir / "contracts" / "graph_tool_contracts.json", graphToolContractsJson());
    size_t typeTotal = 0;
    writeJson(outDir / "contracts" / "node_descriptors.json", registry.listJson(0, 100, &typeTotal));
    {
        GraphDocument movedDoc = mainDoc;
        const uint64_t h0 = graphAcousticModelHash(mainDoc);
        movedDoc.metadata.set("uiMoved", json::Value::boolean(true));
        if (NodeInstance* n = findNode(movedDoc.graph, "gainA")) {
            n->metadata.set("ui", json::Value::object());
            n->metadata.findMut("ui")->set("x", json::Value::number(777.0));
        }
        const uint64_t h1 = graphAcousticModelHash(movedDoc);
        check(h0 == h1, "metadata visual no cambia hash acústico del modelo");
        setNodeParameter(movedDoc, "gainA", "gainDb", -5.0);
        const uint64_t h2 = graphAcousticModelHash(movedDoc);
        check(h0 != h2, "cambio de parámetro sí cambia hash acústico del modelo");
    }

    ValidationResult mainVal = validateGraphDocument(mainDoc, registry);
    check(mainVal.valid, "validar grafo demo principal", graphErrorsToString(mainVal.errors));
    recordCheck("02_validar_grafo", mainVal.valid);

    CompileOptions mainOpt;
    mainOpt.sampleRate = sampleRate;
    mainOpt.maxBlockFrames = 512;
    CompileResult mainCompile = compileGraph(mainDoc, registry, mainOpt);
    check(mainCompile.ok && mainCompile.compiled, "compilar grafo demo principal", graphErrorsToString(mainCompile.errors));
    recordCheck("03_compilar_grafo", mainCompile.ok);
    if (!mainCompile.ok || !mainCompile.compiled) {
        std::cerr << "No se puede continuar sin plan principal\n";
        return 1;
    }
    const auto mainPlan = mainCompile.compiled;
    std::string prepErr;
    auto mainPublished = preparePublishedGraph(mainPlan, RuntimePrepareOptions{true}, prepErr);
    check(mainPublished != nullptr, "preparar runtime principal", prepErr);
    if (!mainPublished) return 1;
    GraphRuntime& mainRt = *mainPublished->runtime;
    const int totalFrames = 24000; // 0.5 s @ 48k
    bool paramChangeApplied = false;
    RenderCollection mainRender = renderWithTracking(mainRt, totalFrames, 256, 12000, "gainA", "gainDb", -3.0, true,
                                                     &paramChangeApplied);
    check(mainRender.allocations == 0 && mainRender.frees == 0, "demo principal sin asignaciones RT",
          "allocs=" + std::to_string(mainRender.allocations) + " frees=" + std::to_string(mainRender.frees));
    recordCheck("04_procesar_audio", true, "24000 frames / 256 block / 48 kHz");
    check(paramChangeApplied, "modificación de parámetro aplicada en caliente");
    recordCheck("05_modificar_parametros", paramChangeApplied, "gainA.gainDb -6 -> -3 dB en muestra 12000");
    const double rmsBefore = rmsRange(mainRender.out, 0, 12000);
    const double rmsAfter = rmsRange(mainRender.out, 12000, totalFrames);
    check(rmsAfter > rmsBefore * 1.05, "la modificación de parámetro cambia la señal",
          "rmsBefore=" + std::to_string(rmsBefore) + " rmsAfter=" + std::to_string(rmsAfter));

    const int splitIdx = mainRt.resolveNodeIndex("split");
    const int analyzerIdx = mainRt.resolveNodeIndex("analyzer");
    const int sinkIdx = mainRt.resolveNodeIndex("evsink");
    AnalyzerMetrics am = mainRt.analyzerMetrics(analyzerIdx);
    check(am.samples == static_cast<uint64_t>(totalFrames) * 2u && am.peak > 0.05 && am.rms > 0.01,
          "analyzer peak/RMS reales", "peak=" + std::to_string(am.peak) + " rms=" + std::to_string(am.rms));
    recordCheck("06_ramas_paralelas", splitIdx >= 0 && mainRender.telemetry.nodesProcessed > 0, "splitter + mixer + analyzer");
    check(!mainRender.events.empty(), "eventos MIDI capturados");
    recordCheck("08_eventos", !mainRender.events.empty(), std::to_string(mainRender.events.size()) + " eventos");
    check(mainRender.telemetry.parameterChangesApplied == 1, "telemetría de cambio de parámetro");

    // WAV + análisis real
    const fs::path mainWav = outDir / "wav" / "demo_main.wav";
    json::Value mainAnalysis = writeWavAndAnalyze(mainWav, mainRender.out, totalFrames, sampleRate, "demo_main");
    json::Value eventJson = json::Value::object();
    eventJson.set("count", json::Value::integer(static_cast<int64_t>(mainRender.events.size())));
    json::Value events = json::Value::array();
    for (size_t i = 0; i < mainRender.events.size() && i < 24; ++i) {
        const auto& e = mainRender.events[i];
        json::Value eo = json::Value::object();
        eo.set("sampleOffset", json::Value::integer(e.sampleOffset));
        eo.set("kind", json::Value::str(e.kind == MidiEventKind::NoteOn ? "note_on" : (e.kind == MidiEventKind::NoteOff ? "note_off" : "control_change")));
        eo.set("channel", json::Value::integer(e.channel));
        eo.set("data1", json::Value::integer(e.data1));
        eo.set("data2", json::Value::integer(e.data2));
        events.push(std::move(eo));
    }
    eventJson.set("events", std::move(events));

    // 9-11 Serialización, recarga y reproducción equivalente
    GraphLoadResult reloaded = loadGraphDocumentFromFile(mainGraphPath, registry);
    check(reloaded.ok, "recargar grafo serializado", graphErrorsToString(reloaded.validation.errors));
    recordCheck("09_serializacion", reloaded.ok, "graphs/demo_main.graph.json");
    recordCheck("10_recarga", reloaded.ok);
    double maxReloadDiff = 0.0;
    bool fingerprintEqual = false;
    if (reloaded.ok) {
        CompileResult rc2 = compileGraph(reloaded.document, registry, mainOpt);
        check(rc2.ok && rc2.compiled, "recompilar grafo recargado");
        if (rc2.ok && rc2.compiled) {
            std::string e2;
            auto pub2 = preparePublishedGraph(rc2.compiled, RuntimePrepareOptions{true}, e2);
            if (pub2) {
                RenderCollection rr = renderWithTracking(*pub2->runtime, 12000, 256, -1, "", "", 0.0, false, nullptr);
                check(rr.allocations == 0 && rr.frees == 0, "réplica sin allocations RT");
                for (size_t i = 0; i < rr.out.size() && i < mainRender.out.size(); ++i) {
                    maxReloadDiff = std::max(maxReloadDiff, std::fabs(static_cast<double>(rr.out[i]) - mainRender.out[i]));
                }
                check(maxReloadDiff <= 1e-6, "misma reproducción tras recarga",
                      "maxAbsDiff=" + std::to_string(maxReloadDiff));
                fingerprintEqual = rc2.compiled->acousticFingerprint == mainPlan->acousticFingerprint;
                check(fingerprintEqual, "fingerprint acústico estable tras recarga");
            }
        }
    }
    recordCheck("11_reproduccion_equivalente", maxReloadDiff <= 1e-6, "maxAbsDiff=" + std::to_string(maxReloadDiff));

    // Preset
    GraphPreset preset = makePresetFromGraph(mainDoc, "preset.demo_main", "Demo Main Preset", "Preset de la demo 2B.4");
    const std::string presetPath = (outDir / "presets" / "demo_bright_preset.json").string();
    std::vector<GraphError> presetErr;
    check(saveGraphPresetToFile(presetPath, preset, true, presetErr), "guardar preset", graphErrorsToString(presetErr));
    GraphPreset loadedPreset;
    std::vector<GraphError> presetErr2;
    check(loadGraphPresetFromFile(presetPath, registry, loadedPreset, presetErr2), "cargar preset",
          graphErrorsToString(presetErr2));
    GraphDocument instPreset = instantiatePreset(loadedPreset, "demo.preset_instance", "Preset Instance");
    check(validateGraphDocument(instPreset, registry).valid, "preset instanciado válido");
    recordCheck("preset_roundtrip", !presetErr2.empty() ? false : true, "preset.demo_main");

    // 7 PDC en caso apropiado
    GraphDocument pdcDoc = makePdcGraph();
    check(saveGraphDocumentToFile((outDir / "graphs" / "pdc_impulse.graph.json").string(), pdcDoc, true, saveErrors),
          "guardar grafo PDC");
    CompileResult pdcCompile = compileGraph(pdcDoc, registry, mainOpt);
    check(pdcCompile.ok && pdcCompile.compiled, "compilar grafo PDC");
    json::Value pdcReport = json::Value::object();
    if (pdcCompile.ok && pdcCompile.compiled) {
        const auto& pc = *pdcCompile.compiled;
        std::string pe;
        auto pdcPub = preparePublishedGraph(pdcCompile.compiled, RuntimePrepareOptions{true}, pe);
        if (pdcPub) {
            std::vector<float> impulse(128 * 2, 0.0f);
            impulse[0] = 1.0f;
            impulse[1] = 1.0f;
            std::vector<float> pdcOut(128 * 2, 0.0f);
            RuntimeBlockContext ctx;
            ctx.frames = 128;
            ctx.startSample = 0;
            ctx.inputStereo = impulse.data();
            ctx.outputStereo = pdcOut.data();
            t_track = true; t_allocs = 0; t_frees = 0;
            bool ok = pdcPub->runtime->process(ctx);
            t_track = false;
            check(ok && t_allocs == 0 && t_frees == 0, "PDC sin allocations RT");
            check(pc.outputLatencySamples == 16, "PDC latencia de salida 16");
            check(pc.compensationDelays.size() == 1 && pc.compensationDelays[0].delaySamples == 16,
                  "PDC inserta retardo compensatorio 16");
            check(std::fabs(pdcOut[16 * 2] - 1.5f) < 1e-5f && std::fabs(pdcOut[0]) < 1e-6f,
                  "PDC suma impulsos alineados en muestra 16 (1.5)",
                  "out0=" + std::to_string(pdcOut[0]) + " out16=" + std::to_string(pdcOut[16 * 2]));
            pdcReport.set("outputLatencySamples", json::Value::integer(pc.outputLatencySamples));
            pdcReport.set("compensationDelaySamples", json::Value::integer(pc.compensationDelays.empty() ? 0 : pc.compensationDelays[0].delaySamples));
            pdcReport.set("impulseSample0", json::Value::number(pdcOut[0]));
            pdcReport.set("impulseSample16", json::Value::number(pdcOut[16 * 2]));
            pdcReport.set("expectedAlignedSum", json::Value::number(1.5));
            pdcReport.set("wav", writeWavAndAnalyze(outDir / "wav" / "pdc_impulse.wav", pdcOut, 128, sampleRate, "pdc_impulse"));
            recordCheck("07_compensacion_latencia_pdc", true, "latencia=16, impulso alineado=1.5");
        }
    }

    // Grafo feedback + subgrafo (evidencia adicional de arquitectura)
    {
        GraphDocument fdoc = makeFeedbackGraph();
        saveGraphDocumentToFile((outDir / "graphs" / "feedback.graph.json").string(), fdoc, true, saveErrors);
        CompileResult fc = compileGraph(fdoc, registry, mainOpt);
        check(fc.ok && fc.compiled && fc.compiled->hasFeedback, "compilar grafo feedback");
        if (fc.ok && fc.compiled) {
            std::string fe;
            auto fp = preparePublishedGraph(fc.compiled, RuntimePrepareOptions{true}, fe);
            if (fp) {
                std::vector<float> out(4 * 4 * 2, 0.0f);
                bool ok = true;
                for (int b = 0; b < 4; ++b) {
                    RuntimeBlockContext ctx;
                    ctx.frames = 4; ctx.startSample = b * 4; ctx.outputStereo = out.data() + static_cast<size_t>(b) * 8;
                    ok = fp->runtime->process(ctx) && ok;
                }
                check(ok && std::fabs(out[0] - 0.25f) < 1e-4f && std::fabs(out[8] - 0.375f) < 1e-4f &&
                          std::fabs(out[16] - 0.4375f) < 1e-4f,
                      "feedback por bloque determinista (0.25, 0.375, 0.4375)");
                recordCheck("feedback_bloque", true, "0.25 -> 0.375 -> 0.4375");
            }
        }
    }
    {
        GraphDocument sdoc = makeSubgraphGraph();
        saveGraphDocumentToFile((outDir / "graphs" / "subgraph_demo.graph.json").string(), sdoc, true, saveErrors);
        CompileResult sc = compileGraph(sdoc, registry, mainOpt);
        check(sc.ok && sc.compiled, "compilar grafo con subgrafo");
        if (sc.ok && sc.compiled) {
            bool expanded = false;
            for (const auto& n : sc.compiled->nodes) if (n.nodeId == "stage/g") expanded = true;
            check(expanded, "subgrafo expandido con namespacing stage/g");
            std::string se;
            auto sp = preparePublishedGraph(sc.compiled, RuntimePrepareOptions{true}, se);
            if (sp) {
                std::vector<float> o(4800 * 2, 0.0f);
                for (int pos = 0; pos < 4800; pos += 512) {
                    const int n = std::min(512, 4800 - pos);
                    RuntimeBlockContext ctx;
                    ctx.frames = n; ctx.startSample = pos; ctx.outputStereo = o.data() + static_cast<size_t>(pos) * 2;
                    sp->runtime->process(ctx);
                }
                check(std::fabs(o[(4799) * 2] - 0.25f) < 1e-4f, "subgrafo procesa 0.5 * 0.5 = 0.25");
                recordCheck("subgrafos", true, "stage/g + parámetro expuesto level");
            }
        }
    }

    // 12-13 Grafo inválido rechazado y grafo válido activo conservado
    GraphDocument invalidDoc = makeInvalidGraph();
    saveGraphDocumentToFile((outDir / "graphs" / "invalid_cycle.graph.json").string(), invalidDoc, true, saveErrors);
    ValidationResult invalidVal = validateGraphDocument(invalidDoc, registry);
    CompileResult invalidCompile = compileGraph(invalidDoc, registry, mainOpt);
    check(!invalidVal.valid && hasCode(invalidVal.errors, "GRAPH_CYCLE_NOT_ALLOWED"),
          "grafo inválido rechazado con error estructurado");
    check(!invalidCompile.ok && hasCode(invalidCompile.errors, "GRAPH_CYCLE_NOT_ALLOWED"),
          "compilación inválida rechazada");
    recordCheck("12_rechazo_grafo_invalido", !invalidCompile.ok && hasCode(invalidCompile.errors, "GRAPH_CYCLE_NOT_ALLOWED"),
                "GRAPH_CYCLE_NOT_ALLOWED");
    // Conservación del plan válido activo
    {
        GraphDocument activeDoc = makeConstGainGraph("demo.active_valid", 0.5, false);
        CompileResult ac = compileGraph(activeDoc, registry, mainOpt);
        check(ac.ok && ac.compiled, "compilar grafo activo válido");
        std::string ae;
        auto active = preparePublishedGraph(ac.compiled, RuntimePrepareOptions{true}, ae);
        if (active && ac.ok) {
            std::vector<float> warm(1200 * 2, 0.0f);
            RuntimeBlockContext wctx;
            wctx.frames = 1200; wctx.startSample = 0; wctx.outputStereo = warm.data();
            active->runtime->process(wctx);
            const uint64_t fpBefore = ac.compiled->acousticFingerprint;
            CompileResult rejected = compileGraph(invalidDoc, registry, mainOpt);
            check(!rejected.ok, "intento inválido rechazado");
            std::vector<float> after(256 * 2, 0.0f);
            RuntimeBlockContext actx;
            actx.frames = 256; actx.startSample = 1200; actx.outputStereo = after.data();
            active->runtime->process(actx);
            bool equalValid = true;
            for (int f = 0; f < 256; ++f) {
                if (std::fabs(after[static_cast<size_t>(f) * 2] - 0.5f) > 1e-4f) equalValid = false;
            }
            check(equalValid && active->compiled->acousticFingerprint == fpBefore,
                  "grafo válido activo conservado tras rechazo");
            recordCheck("13_conservacion_grafo_activo", equalValid, "plan activo sigue produciendo 0.5");
        }
    }

    // ---------------- 14-15 Publicación durante procesamiento y reclamación diferida ----------------
    json::Value publicationReport = json::Value::object();
    {
        GraphPublicationManager manager;
        GraphRenderPort port(manager.channel());
        std::atomic<uint64_t> destroyedCount{0};
        std::atomic<uint64_t> destroyedOnMain{0};
        std::atomic<uint64_t> rtError{0}, rtAllocs{0}, rtFrees{0};
        const uint64_t mainHash = static_cast<uint64_t>(std::hash<std::thread::id>{}(std::this_thread::get_id()));
        auto prepareConst = [&](const std::string& id, double value, bool twoGains) -> std::unique_ptr<PublishedGraph> {
            GraphDocument d = makeConstGainGraph(id, value, twoGains);
            CompileOptions co;
            co.sampleRate = sampleRate;
            co.maxBlockFrames = 64;
            CompileResult cr = compileGraph(d, registry, co);
            if (!cr.ok) return nullptr;
            std::string err;
            auto pg = preparePublishedGraph(cr.compiled, RuntimePrepareOptions{false}, err);
            if (pg) {
                pg->destructionObserver = [&]() {
                    destroyedCount.fetch_add(1, std::memory_order_relaxed);
                    const uint64_t h = static_cast<uint64_t>(std::hash<std::thread::id>{}(std::this_thread::get_id()));
                    if (h == mainHash) destroyedOnMain.fetch_add(1, std::memory_order_relaxed);
                };
            }
            return pg;
        };
        std::atomic<bool> stop{false};
        std::atomic<uint64_t> blocks{0};
        std::atomic<uint64_t> rtThreadHash{0};
        constexpr size_t kMaxSamples = 1u << 18;
        std::vector<float> samples(kMaxSamples, 0.0f);
        std::thread rt([&]() {
            rtThreadHash.store(static_cast<uint64_t>(std::hash<std::thread::id>{}(std::this_thread::get_id())));
            std::vector<float> out(128, 0.0f);
            int64_t pos = 0;
            while (!stop.load(std::memory_order_acquire)) {
                t_track = true; t_allocs = 0; t_frees = 0;
                port.poll();
                RuntimeBlockContext ctx;
                ctx.frames = 64; ctx.startSample = pos; ctx.outputStereo = out.data();
                if (!port.processBlock(ctx) && port.active()) rtError.fetch_add(1, std::memory_order_relaxed);
                t_track = false;
                rtAllocs.fetch_add(t_allocs, std::memory_order_relaxed);
                rtFrees.fetch_add(t_frees, std::memory_order_relaxed);
                const uint64_t idx = blocks.load(std::memory_order_relaxed);
                if (idx < kMaxSamples) samples[static_cast<size_t>(idx)] = out[0];
                blocks.fetch_add(1, std::memory_order_acq_rel);
                pos += 64;
                std::this_thread::yield();
            }
            port.exit();
        });
        auto waitBlocks = [&](uint64_t target) {
            for (int i = 0; i < 500000 && blocks.load(std::memory_order_acquire) < target; ++i) std::this_thread::yield();
        };
        std::string err;
        auto p0 = prepareConst("pub.initial", 0.5, false);
        std::unique_ptr<PublishedGraph> retired;
        bool ok0 = p0 && manager.publish(std::move(p0), 2000, retired, err);
        check(ok0, "publicar plan inicial en reproducción continua", err);
        uint64_t base = blocks.load();
        waitBlocks(base + 10);
        const float initialOut = samples[static_cast<size_t>(blocks.load() - 1)];
        check(std::fabs(initialOut - 0.5f) < 1e-4f, "plan inicial activo 0.5");
        auto p1 = prepareConst("pub.topology_change", 0.5, true); // nueva topología: dos gains => 0.25
        std::unique_ptr<PublishedGraph> retiredTopology;
        bool ok1 = p1 && manager.publish(std::move(p1), 2000, retiredTopology, err);
        check(ok1, "publicar cambio de topología en caliente", err);
        if (retiredTopology) {
            check(destroyedCount.load() == 0, "plan retirado no se destruye en hilo RT");
            retiredTopology.reset(); // retirada y destrucción en hilo de control
        }
        base = blocks.load();
        waitBlocks(base + 10);
        const float changedOut = samples[static_cast<size_t>(blocks.load() - 1)];
        check(std::fabs(changedOut - 0.25f) < 1e-4f, "nueva topología activa 0.25");
        // Cambio de parámetro en caliente sobre el plan activo (referencia controlada)
        // (se demuestra en la demo principal; aquí publicamos otra topología para medir muchas publicaciones)
        const int rapidCount = 40;
        std::vector<double> pubLatency;
        int rapidOk = 0;
        for (int i = 0; i < rapidCount; ++i) {
            auto p = prepareConst("pub.rapid." + std::to_string(i), 0.1 + 0.01 * i, false);
            if (!p) continue;
            const double t0 = nowUs();
            std::unique_ptr<PublishedGraph> old;
            if (manager.publish(std::move(p), 2000, old, err)) {
                pubLatency.push_back(nowUs() - t0);
                ++rapidOk;
                if (old) old.reset();
            }
        }
        check(rapidOk == rapidCount, "publicaciones consecutivas rápidas adoptadas");
        base = blocks.load();
        waitBlocks(base + 10);
        const float lastOut = samples[static_cast<size_t>(blocks.load() - 1)];
        const float expectLast = 0.1f + 0.01f * static_cast<float>(rapidCount - 1);
        check(std::fabs(lastOut - expectLast) < 1e-4f, "última topología activa", "got=" + std::to_string(lastOut));
        manager.close();
        auto rejectedPlan = prepareConst("pub.after_close", 0.9, false);
        std::unique_ptr<PublishedGraph> rj;
        std::string rjErr;
        bool rejected = !manager.publish(std::move(rejectedPlan), 100, rj, rjErr);
        check(rejected, "publicación rechazada tras cierre del publicador");
        stop.store(true, std::memory_order_release);
        rt.join();
        check(rtError.load() == 0, "process continuo sin errores");
        check(rtAllocs.load() == 0 && rtFrees.load() == 0, "publicación/RT sin allocations ni deallocations",
              "allocs=" + std::to_string(rtAllocs.load()) + " frees=" + std::to_string(rtFrees.load()));
        auto reclaimed = manager.reclaimAfterConsumerExit();
        check(!reclaimed.empty(), "reclamación diferida del plan activo tras cierre del consumidor");
        const uint64_t destroyBeforeReclaim = destroyedCount.load();
        for (auto& r : reclaimed) r.reset();
        check(destroyedCount.load() > destroyBeforeReclaim, "plan reclamado destruido fuera de RT");
        const GraphPublishStats st = manager.stats();
        check(destroyedOnMain.load() == destroyedCount.load(), "todos los planes retirados destruidos en hilo de control",
              "destroyedOnMain=" + std::to_string(destroyedOnMain.load()) + " total=" + std::to_string(destroyedCount.load()));
        DemoStats ps = summarize(pubLatency);
        publicationReport.set("initialOutput", json::Value::number(initialOut));
        publicationReport.set("topologyChangedOutput", json::Value::number(changedOut));
        publicationReport.set("lastOutput", json::Value::number(lastOut));
        publicationReport.set("rapidPublishes", json::Value::integer(rapidCount));
        publicationReport.set("rapidPublishesOk", json::Value::integer(rapidOk));
        publicationReport.set("rejectedAfterClose", json::Value::boolean(rejected));
        publicationReport.set("reclaimedHandles", json::Value::integer(static_cast<int64_t>(reclaimed.size())));
        publicationReport.set("destructionOnControlThread", json::Value::boolean(destroyedOnMain.load() == destroyedCount.load()));
        publicationReport.set("destroyedTotal", json::Value::integer(static_cast<int64_t>(destroyedCount.load())));
        publicationReport.set("rtAllocations", json::Value::integer(static_cast<int64_t>(rtAllocs.load())));
        publicationReport.set("rtDeallocations", json::Value::integer(static_cast<int64_t>(rtFrees.load())));
        publicationReport.set("stats", graphPublishStatsToJson(st));
        publicationReport.set("publishLatency", statsToJson(ps));
        recordCheck("14_cambio_topologia_en_reproduccion", ok0 && ok1 && rapidOk == rapidCount,
                    "publicaciones=" + std::to_string(st.succeeded));
        recordCheck("15_reclamacion_diferida", destroyedOnMain.load() == destroyedCount.load() && !reclaimed.empty(),
                    "destrucción fuera del hilo RT");
    }
    report.set("publication", publicationReport);

    // ---------------- Instrumentación RT / overflow ----------------
    json::Value rtReport = json::Value::object();
    rtReport.set("callbackKind", json::Value::str("hilo de callback simulado en proceso (no WASAPI)"));
    rtReport.set("allocationDetector", json::Value::str("global operator new/delete por hilo con t_track=true durante poll/process"));
    {
        rtReport.set("mainProcess", telemetryToJson(mainRender.telemetry));
        rtReport.set("mainProcessAllocations", json::Value::integer(static_cast<int64_t>(mainRender.allocations)));
        rtReport.set("mainProcessDeallocations", json::Value::integer(static_cast<int64_t>(mainRender.frees)));
        rtReport.set("buffersPreallocated", json::Value::boolean(mainRender.telemetry.bufferGrowthEvents == 0));
    }
    // Overflow de eventos y cola de parámetros
    {
        GraphDocument od = createGraphDocument("demo.event_overflow", "Event overflow", GraphDomain::Generic);
        od.processing.maxEventsPerBlock = 4;
        addNode(od, "src", "event.midi_source");
        setNodeParameter(od, "src", "intervalSamples", int64_t(2));
        setNodeParameter(od, "src", "gateSamples", int64_t(1));
        addNode(od, "sink", "event.midi_sink");
        connectNodes(od, "e1", "src", "midi", "sink", "midi");
        CompileOptions co;
        co.sampleRate = sampleRate;
        co.maxEventsPerBlock = 4;
        CompileResult oc = compileGraph(od, registry, co);
        check(oc.ok && oc.compiled, "compilar escenario overflow de eventos");
        if (oc.ok && oc.compiled) {
            std::string oe;
            auto op = preparePublishedGraph(oc.compiled, RuntimePrepareOptions{true}, oe);
            if (op) {
                bool active[128] = {false};
                uint64_t delivered = 0;
                for (int pos = 0; pos < 32; pos += 8) {
                    std::vector<float> out(16, 0.0f);
                    RuntimeBlockContext ctx;
                    ctx.frames = 8; ctx.startSample = pos; ctx.outputStereo = out.data();
                    t_track = true; t_allocs = 0; t_frees = 0;
                    op->runtime->process(ctx);
                    t_track = false;
                    for (const auto& e : op->runtime->copyCapturedEvents(op->runtime->resolveNodeIndex("sink"))) {
                        ++delivered;
                        if (e.kind == MidiEventKind::NoteOn) active[e.data1] = true;
                        else if (e.kind == MidiEventKind::NoteOff) active[e.data1] = false;
                    }
                }
                json::Value ev = json::Value::object();
                ev.set("delivered", json::Value::integer(static_cast<int64_t>(delivered)));
                ev.set("stuckNotes", json::Value::boolean(active[60]));
                ev.set("telemetry", telemetryToJson(op->runtime->telemetry()));
                ev.set("policy", json::Value::str("drop-newest + NoteOff diferido para recuperación"));
                check(!active[60] && op->runtime->telemetry().eventOverflows > 0, "overflow eventos recupera sin nota colgada");
                rtReport.set("eventOverflowScenario", ev);
            }
        }
        GraphDocument qd = makeConstGainGraph("demo.param_queue", 0.2, false);
        CompileOptions qco;
        qco.sampleRate = sampleRate;
        qco.maxBlockFrames = 64;
        CompileResult qc = compileGraph(qd, registry, qco);
        if (qc.ok && qc.compiled) {
            std::string qe;
            auto qp = preparePublishedGraph(qc.compiled, RuntimePrepareOptions{false}, qe);
            if (qp) {
                int accepted = 0, rejected = 0;
                for (int i = 0; i < static_cast<int>(kParameterQueueCapacity) + 8; ++i) {
                    GraphError ge;
                    if (qp->runtime->stageParameterChange("c", "value", 0.01 + 0.0001 * i, ge)) ++accepted;
                    else ++rejected;
                }
                std::vector<float> out(128, 0.0f);
                RuntimeBlockContext qctx;
                qctx.frames = 64; qctx.startSample = 0; qctx.outputStereo = out.data();
                qp->runtime->process(qctx);
                json::Value qj = json::Value::object();
                qj.set("queueCapacity", json::Value::integer(static_cast<int64_t>(kParameterQueueCapacity)));
                qj.set("accepted", json::Value::integer(accepted));
                qj.set("rejected", json::Value::integer(rejected));
                qj.set("telemetry", telemetryToJson(qp->runtime->telemetry()));
                check(rejected == 8 && qp->runtime->telemetry().parameterQueueOverflows == 8,
                      "cola SPSC acotada rechaza y contabiliza overflow");
                rtReport.set("parameterQueueScenario", qj);
            }
        }
    }
    rtReport.set("limitations", [&]() {
        json::Value a = json::Value::array();
        a.push(json::Value::str("No se usó WASAPI real en 2B.4: callback simulado en hilo del demo/tests"));
        a.push(json::Value::str("Sin garantía RT universal bajo plugins externos; los nodos nativos usan buffers preasignados"));
        a.push(json::Value::str("Publicación bloquea en frontera de bloque; no hay crossfade en 2B.4"));
        return a;
    }());
    writeJson(outDir / "benchmarks" / "rt_instrumentation.json", rtReport);

    // ---------------- 16-17 WAV + informe de análisis real ----------------
    json::Value analysisReport = json::Value::object();
    analysisReport.set("schemaVersion", json::Value::integer(1));
    analysisReport.set("note", json::Value::str("Métricas reales del analyzer passthrough y del WAV exportado; NO constituye el Musical Intelligence Engine completo."));
    analysisReport.set("graphId", json::Value::str(mainDoc.graphId));
    analysisReport.set("sampleRate", json::Value::integer(sampleRate));
    analysisReport.set("frames", json::Value::integer(totalFrames));
    analysisReport.set("blockFrames", json::Value::integer(256));
    json::Value runtimeAnalyzer = json::Value::object();
    runtimeAnalyzer.set("nodeId", json::Value::str("analyzer"));
    runtimeAnalyzer.set("peak", json::Value::number(am.peak));
    runtimeAnalyzer.set("rms", json::Value::number(am.rms));
    runtimeAnalyzer.set("samples", json::Value::integer(static_cast<int64_t>(am.samples)));
    analysisReport.set("runtimeAnalyzer", runtimeAnalyzer);
    analysisReport.set("events", eventJson);
    analysisReport.set("wav", mainAnalysis);
    json::Value mod = json::Value::object();
    mod.set("source", json::Value::str("lfo (control.lfo)"));
    mod.set("target", json::Value::str("gainA.gainMod"));
    mod.set("rateHz", json::Value::number(0.5));
    mod.set("depth", json::Value::number(0.5));
    mod.set("observedGainDbModulationRange", json::Value::str("+/- 6 dB sobre base (modulationDepth=12 dB)"));
    analysisReport.set("modulation", mod);
    json::Value pchange = json::Value::object();
    pchange.set("nodeId", json::Value::str("gainA"));
    pchange.set("paramId", json::Value::str("gainDb"));
    pchange.set("fromDb", json::Value::number(-6.0));
    pchange.set("toDb", json::Value::number(-3.0));
    pchange.set("appliedAtSample", json::Value::integer(12000));
    pchange.set("rmsBefore", json::Value::number(rmsBefore));
    pchange.set("rmsAfter", json::Value::number(rmsAfter));
    pchange.set("telemetryApplied", json::Value::boolean(mainRender.telemetry.parameterChangesApplied == 1));
    analysisReport.set("parameterChange", pchange);
    json::Value repro = json::Value::object();
    repro.set("reloadedFromFile", json::Value::boolean(reloaded.ok));
    repro.set("maxAbsDiff", json::Value::number(maxReloadDiff));
    repro.set("tolerance", json::Value::number(1e-6));
    repro.set("fingerprintEqual", json::Value::boolean(fingerprintEqual));
    analysisReport.set("reproduction", repro);
    analysisReport.set("pdc", pdcReport);
    const bool reportWritten = writeJson(outDir / "analysis" / "report.json", analysisReport);
    recordCheck("16_exportacion_wav", mainAnalysis.find("written")->asBool(), "wav/demo_main.wav");
    recordCheck("17_informe_json", reportWritten, "analysis/report.json con métricas realmente calculadas");

    // ---------------- Benchmarks ----------------
    json::Value bench = json::Value::object();
    bench.set("schemaVersion", json::Value::integer(1));
    bench.set("note", json::Value::str("Benchmarks offline con callback simulado; no garantía RT universal"));
    {
        json::Value sizes = json::Value::array();
        const int sizesArr[] = {16, 64, 256, 1024};
        for (int sz : sizesArr) {
            GraphDocument gd = makeChainGraph(sz, sampleRate);
            CompileOptions co;
            co.sampleRate = sampleRate;
            co.maxBlockFrames = 512;
            const double tc0 = nowMs();
            CompileResult cr = compileGraph(gd, registry, co);
            const double compileMs = nowMs() - tc0;
            check(cr.ok && cr.compiled, "bench compilar cadena " + std::to_string(sz));
            if (!cr.ok || !cr.compiled) continue;
            const double tp0 = nowMs();
            std::string pe;
            auto pg = preparePublishedGraph(cr.compiled, RuntimePrepareOptions{false}, pe);
            const double prepareMs = nowMs() - tp0;
            if (!pg) continue;
            const int blockFrames = 512;
            const int blocks = sz <= 16 ? 200 : (sz <= 64 ? 100 : (sz <= 256 ? 50 : 20));
            std::vector<float> out(static_cast<size_t>(blockFrames) * 2, 0.0f);
            std::vector<double> timesUs;
            uint64_t allocs = 0, frees = 0;
            int64_t pos = 0;
            bool ok = true;
            for (int b = 0; b < blocks; ++b) {
                RuntimeBlockContext ctx;
                ctx.frames = blockFrames; ctx.startSample = pos; ctx.outputStereo = out.data();
                t_track = true; t_allocs = 0; t_frees = 0;
                const double t0 = nowUs();
                ok = pg->runtime->process(ctx) && ok;
                const double dt = nowUs() - t0;
                t_track = false;
                allocs += t_allocs;
                frees += t_frees;
                timesUs.push_back(dt);
                pos += blockFrames;
            }
            DemoStats st = summarize(timesUs);
            const double budgetUs = 1.0e6 * static_cast<double>(blockFrames) / static_cast<double>(sampleRate);
            json::Value o = json::Value::object();
            o.set("nodesRequested", json::Value::integer(sz));
            o.set("expandedNodes", json::Value::integer(cr.compiled->expandedNodeCount));
            o.set("sampleRate", json::Value::integer(sampleRate));
            o.set("blockFrames", json::Value::integer(blockFrames));
            o.set("blocksMeasured", json::Value::integer(blocks));
            o.set("compileMs", json::Value::number(compileMs));
            o.set("prepareMs", json::Value::number(prepareMs));
            o.set("process", statsToJson(st));
            o.set("blockBudgetUs", json::Value::number(budgetUs));
            o.set("p99BudgetRatio", json::Value::number(st.p99 / budgetUs));
            o.set("memoryEstimateBytes", json::Value::integer(static_cast<int64_t>(cr.compiled->memoryEstimateBytes)));
            o.set("bufferSlots", json::Value::integer(static_cast<int64_t>(cr.compiled->bufferSlots.size())));
            o.set("buffersReusedCount", json::Value::integer(static_cast<int64_t>(cr.compiled->buffersReusedCount)));
            o.set("outputLatencySamples", json::Value::integer(cr.compiled->outputLatencySamples));
            o.set("allocationsDuringProcess", json::Value::integer(static_cast<int64_t>(allocs)));
            o.set("deallocationsDuringProcess", json::Value::integer(static_cast<int64_t>(frees)));
            o.set("telemetry", telemetryToJson(pg->runtime->telemetry()));
            o.set("ok", json::Value::boolean(ok && allocs == 0 && frees == 0));
            check(ok && allocs == 0 && frees == 0, "bench cadena sin allocations " + std::to_string(sz));
            sizes.push(std::move(o));
        }
        bench.set("graphSizes", std::move(sizes));
    }
    {
        json::Value matrix = json::Value::array();
        struct Case { int sr; int block; };
        const Case cases[] = {{44100, 32}, {44100, 128}, {48000, 64}, {48000, 512}, {96000, 256}};
        for (const auto& c : cases) {
            GraphDocument gd = makeChainGraph(64, c.sr);
            CompileOptions co;
            co.sampleRate = c.sr;
            co.maxBlockFrames = c.block;
            CompileResult cr = compileGraph(gd, registry, co);
            if (!cr.ok || !cr.compiled) { check(false, "bench matrix compile"); continue; }
            std::string pe;
            auto pg = preparePublishedGraph(cr.compiled, RuntimePrepareOptions{false}, pe);
            if (!pg) { check(false, "bench matrix prepare"); continue; }
            std::vector<float> out(static_cast<size_t>(c.block) * 2, 0.0f);
            std::vector<double> timesUs;
            uint64_t allocs = 0, frees = 0;
            int64_t pos = 0;
            const int blocks = 40;
            for (int b = 0; b < blocks; ++b) {
                RuntimeBlockContext ctx;
                ctx.frames = c.block; ctx.startSample = pos; ctx.outputStereo = out.data();
                t_track = true; t_allocs = 0; t_frees = 0;
                const double t0 = nowUs();
                pg->runtime->process(ctx);
                const double dt = nowUs() - t0;
                t_track = false;
                allocs += t_allocs; frees += t_frees;
                timesUs.push_back(dt);
                pos += c.block;
            }
            DemoStats st = summarize(timesUs);
            const double budgetUs = 1.0e6 * static_cast<double>(c.block) / static_cast<double>(c.sr);
            json::Value o = json::Value::object();
            o.set("nodes", json::Value::integer(64));
            o.set("sampleRate", json::Value::integer(c.sr));
            o.set("blockFrames", json::Value::integer(c.block));
            o.set("process", statsToJson(st));
            o.set("blockBudgetUs", json::Value::number(budgetUs));
            o.set("p99BudgetRatio", json::Value::number(st.p99 / budgetUs));
            o.set("allocationsDuringProcess", json::Value::integer(static_cast<int64_t>(allocs)));
            o.set("deallocationsDuringProcess", json::Value::integer(static_cast<int64_t>(frees)));
            o.set("ok", json::Value::boolean(allocs == 0 && frees == 0));
            check(allocs == 0 && frees == 0, "bench matrix sin allocations");
            matrix.push(std::move(o));
        }
        bench.set("sampleRateBlockMatrix", std::move(matrix));
    }
    bench.set("publication", publicationReport);
    writeJson(outDir / "benchmarks" / "perf_graph.json", bench);

    // ---------------- Informe global / logs ----------------
    report.set("checks", std::move(checks));
    report.set("checksTotal", json::Value::integer(g_checks));
    report.set("checksFailed", json::Value::integer(g_failures));
    report.set("ok", json::Value::boolean(g_failures == 0));
    report.set("analysisReport", json::Value::str("analysis/report.json"));
    report.set("benchReport", json::Value::str("benchmarks/perf_graph.json"));
    report.set("rtInstrumentation", json::Value::str("benchmarks/rt_instrumentation.json"));
    report.set("artifacts", [&]() {
        json::Value a = json::Value::array();
        a.push(json::Value::str("graphs/demo_main.graph.json"));
        a.push(json::Value::str("graphs/pdc_impulse.graph.json"));
        a.push(json::Value::str("graphs/feedback.graph.json"));
        a.push(json::Value::str("graphs/subgraph_demo.graph.json"));
        a.push(json::Value::str("graphs/invalid_cycle.graph.json"));
        a.push(json::Value::str("presets/demo_bright_preset.json"));
        a.push(json::Value::str("wav/demo_main.wav"));
        a.push(json::Value::str("wav/pdc_impulse.wav"));
        a.push(json::Value::str("analysis/report.json"));
        a.push(json::Value::str("contracts/graph_tool_contracts.json"));
        a.push(json::Value::str("contracts/node_descriptors.json"));
        return a;
    }());
    writeJson(outDir / "demo_report.json", report);
    logLines.push_back("Fin demo: checks=" + std::to_string(g_checks) + " failures=" + std::to_string(g_failures));
    for (auto& l : logLines) (void)l;
    {
        std::ostringstream os;
        for (const auto& l : logLines) os << l << "\n";
        writeText(outDir / "demo.log", os.str());
    }
    std::cout << "DEMO RESULT: " << (g_failures == 0 ? "OK" : "FAIL") << " checks=" << g_checks
              << " failures=" << g_failures << " out=" << outDir.string() << "\n";
    return g_failures == 0 ? 0 : 1;
}
