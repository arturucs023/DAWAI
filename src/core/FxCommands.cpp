// Comandos FX Grid (Fase 2B.6). Implementacion separada de Commands.cpp para
// mantener el frame de pila pequeno en Debug (mismo criterio que handleRouting).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "core/Commands.hpp"
#include "core/FxGridModel.hpp"
#include "audio/FxGridRuntime.hpp"
#include "graph/FxNodes.hpp"
#include "graph/GraphApi.hpp"
#include "graph/GraphCompiler.hpp"
#include "graph/GraphSerialization.hpp"
#include "graph/NodeRegistry.hpp"
#include "plugins/ClapHost.hpp"
#include "plugins/Vst3Host.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>

namespace daw::core {
namespace {
using json::Value;
namespace fs = std::filesystem;

CommandOutcome okOut(Value v) { CommandOutcome o; o.ok = true; o.result = std::move(v); return o; }
CommandOutcome errOut(Error e) { CommandOutcome o; o.ok = false; o.error = std::move(e); return o; }
CommandOutcome errOut(const std::string& code, const std::string& msg, const std::string& field = "") {
    return errOut(validationError(code, msg, field));
}

// Helpers con semantica "true = error" (err queda poblado), usados como
// `if (auto e = req...(...)) return errOut(err);`.
bool optInt(const Value& p, const char* name, int64_t& out, Error& err) {
    const Value* v = p.find(name);
    if (!v) return false;
    if (v->type() != Value::Type::Int) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba entero: ") + name, name); return true; }
    out = v->asInt();
    return false;
}
bool reqInt(const Value& p, const char* name, int64_t& out, Error& err) {
    if (!p.find(name)) { err = validationError("VALIDATION_MISSING_FIELD", std::string("falta ") + name, name); return true; }
    return optInt(p, name, out, err);
}
bool optNum(const Value& p, const char* name, double& out, Error& err) {
    const Value* v = p.find(name);
    if (!v) return false;
    if (!v->isNumber() || !std::isfinite(v->asDouble())) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba numero finito: ") + name, name); return true; }
    out = v->asDouble();
    return false;
}
bool reqNum(const Value& p, const char* name, double& out, Error& err) {
    if (!p.find(name)) { err = validationError("VALIDATION_MISSING_FIELD", std::string("falta ") + name, name); return true; }
    return optNum(p, name, out, err);
}
bool reqStr(const Value& p, const char* name, std::string& out, Error& err) {
    const Value* v = p.find(name);
    if (!v) { err = validationError("VALIDATION_MISSING_FIELD", std::string("falta ") + name, name); return true; }
    if (!v->isString()) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba texto: ") + name, name); return true; }
    out = v->asString();
    return false;
}
bool optStr(const Value& p, const char* name, std::string& out, Error& err) {
    const Value* v = p.find(name);
    if (!v) return false;
    if (!v->isString()) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba texto: ") + name, name); return true; }
    out = v->asString();
    return false;
}
bool optBool(const Value& p, const char* name, bool& out, Error& err) {
    const Value* v = p.find(name);
    if (!v) return false;
    if (!v->isBool()) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba booleano: ") + name, name); return true; }
    out = v->asBool();
    return false;
}

std::string pluginTempJson(const daw::plugins::PluginInfo& info) {
    Value j = Value::object();
    j.set("format", Value::str(info.format));
    j.set("name", Value::str(info.name));
    j.set("vendor", Value::str(info.vendor));
    j.set("pluginId", Value::str(info.pluginId));
    j.set("classId", Value::str(info.classId));
    j.set("latencySamples", Value::integer(info.latencySamples));
    j.set("hasEditor", Value::boolean(info.hasEditor));
    j.set("isInstrument", Value::boolean(info.isInstrument));
    Value ps = Value::array();
    for (size_t i = 0; i < info.params.size() && i < 8; ++i) {
        Value p = Value::object();
        p.set("slot", Value::integer(static_cast<int64_t>(i + 1)));
        p.set("id", Value::integer(info.params[i].id));
        p.set("name", Value::str(info.params[i].name));
        p.set("minValue", Value::number(info.params[i].minValue));
        p.set("maxValue", Value::number(info.params[i].maxValue));
        p.set("defaultValue", Value::number(info.params[i].defaultValue));
        ps.push(std::move(p));
    }
    j.set("params", std::move(ps));
    return json::stringify(j);
}

std::wstring widePath(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
bool readFileText(const std::string& path, std::string& out, std::string& error) {
    std::wstring w = widePath(path);
    if (w.empty()) { error = "ruta invalida"; return false; }
    HANDLE h = CreateFileW(w.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { error = "no se puede abrir: " + path; return false; }
    out.clear();
    char buf[64 * 1024];
    while (true) {
        DWORD got = 0;
        if (!ReadFile(h, buf, sizeof(buf), &got, nullptr)) { CloseHandle(h); error = "error leyendo: " + path; return false; }
        if (got == 0) break;
        out.append(buf, got);
        if (out.size() > 16u * 1024u * 1024u) { CloseHandle(h); error = "archivo demasiado grande"; return false; }
    }
    CloseHandle(h);
    return true;
}
bool writeFileAtomic(const std::string& path, const std::string& content, std::string& error) {
    std::wstring w = widePath(path);
    if (w.empty()) { error = "ruta invalida"; return false; }
    std::wstring tmp = w + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { error = "no se puede escribir: " + path; return false; }
    bool ok = true;
    size_t done = 0;
    while (done < content.size()) {
        DWORD wrote = 0;
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(content.size() - done, 1u << 20));
        if (!WriteFile(h, content.data() + done, chunk, &wrote, nullptr) || wrote == 0) { ok = false; break; }
        done += wrote;
    }
    if (ok) FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) { DeleteFileW(tmp.c_str()); error = "error escribiendo preset"; return false; }
    if (!MoveFileExW(tmp.c_str(), w.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        error = "no se pudo publicar el preset";
        return false;
    }
    return true;
}
bool pathExists(const std::string& path) {
    std::error_code ec;
    return fs::exists(fs::path(widePath(path)), ec);
}

Error issueError(const FxGridValidationIssue& i) {
    Error e = validationError(i.code, i.message, i.field);
    Value det = i.details.isObject() ? i.details : Value::object();
    if (!i.instanceId.empty()) det.set("instanceId", Value::str(i.instanceId));
    if (!i.nodeId.empty()) det.set("nodeId", Value::str(i.nodeId));
    if (!i.edgeId.empty()) det.set("edgeId", Value::str(i.edgeId));
    if (!i.paramId.empty()) det.set("paramId", Value::str(i.paramId));
    det.set("projectChanged", Value::boolean(false));
    e.details = std::move(det);
    return e;
}
CommandOutcome failIssues(const FxGridValidationResult& vr) {
    if (vr.errors.empty()) return errOut("FXGRID_INVALID", "FX Grid invalido");
    return errOut(issueError(vr.errors.front()));
}
std::optional<CommandOutcome> validateFxOrFail(const Project& p, const FxGridInstance& fx, FxGridValidationResult* out = nullptr) {
    auto vr = validateFxGridInstance(&p, fx, p.sampleRate > 0 ? p.sampleRate : 48000);
    if (out) *out = vr;
    if (!vr.valid) return failIssues(vr);
    return std::nullopt;
}

Value paramValueJson(const daw::graph::NodeInstance& node, const daw::graph::ParamDescriptor& pd) {
    const daw::graph::ParamValue* v = daw::graph::findNodeParameter(node, pd.id);
    daw::graph::ParamValue eff = v ? *v : daw::graph::defaultParamValue(pd);
    double real = 0.0;
    daw::graph::paramValueToReal(pd, eff, real);
    Value j = Value::object();
    j.set("id", Value::str(pd.id));
    j.set("name", Value::str(pd.name));
    j.set("value", daw::graph::paramValueToJson(eff));
    j.set("real", Value::number(real));
    j.set("normalized", Value::number(daw::graph::paramNormalize(pd, real)));
    j.set("type", Value::str(daw::graph::toString(pd.type)));
    j.set("unit", Value::str(pd.unit));
    j.set("minValue", Value::number(pd.minValue));
    j.set("maxValue", Value::number(pd.maxValue));
    j.set("defaultValue", daw::graph::paramValueToJson(daw::graph::defaultParamValue(pd)));
    j.set("scale", Value::str(daw::graph::toString(pd.scale)));
    j.set("automatable", Value::boolean(pd.automatable));
    j.set("modulable", Value::boolean(pd.modulable));
    j.set("modulationDepth", Value::number(pd.modulationDepth));
    j.set("smoothingMs", Value::number(pd.smoothingMs));
    j.set("requiresRecompile", Value::boolean(pd.requiresRecompile));
    j.set("description", Value::str(pd.description));
    if (!pd.enumValues.empty()) {
        Value opts = Value::array();
        for (const auto& ev : pd.enumValues) {
            Value o = Value::object();
            o.set("value", Value::str(ev.value));
            o.set("label", Value::str(ev.label));
            opts.push(std::move(o));
        }
        j.set("enumValues", std::move(opts));
    }
    return j;
}

Value nodeApiJson(const FxGridInstance& fx, const daw::graph::NodeInstance& n, bool includeMetadata,
                  const daw::graph::CompiledGraph* plan = nullptr) {
    daw::graph::NodeRegistry registry;
    const daw::graph::NodeDescriptor* d = registry.find(n.typeId, n.typeVersion);
    Value j = Value::object();
    j.set("id", Value::str(n.nodeId));
    j.set("typeId", Value::str(n.typeId));
    j.set("typeVersion", Value::integer(n.typeVersion));
    j.set("name", Value::str(n.name));
    j.set("bypass", Value::boolean(n.bypass));
    if (d) {
        j.set("category", Value::str(d->category));
        j.set("description", Value::str(d->description));
        j.set("runtimeAvailable", Value::boolean(d->runtimeAvailable));
        json::Value descJson = daw::graph::nodeDescriptorToJson(*d);
        if (const Value* ports = descJson.find("ports")) j.set("ports", *ports);
        if (const Value* caps = descJson.find("capabilities")) j.set("capabilities", *caps);
        if (const Value* lat = descJson.find("latency")) j.set("latency", *lat);
        Value params = Value::array();
        for (const auto& pd : d->parameters) params.push(paramValueJson(n, pd));
        j.set("parameters", std::move(params));
    }
    if (n.typeId == "fx.plugin") {
        Value st = Value::object();
        for (const char* key : {"pluginFormat", "pluginPath", "pluginClassId"}) {
            if (const Value* v = n.state.find(key); v && v->isString()) st.set(key, *v);
        }
        j.set("plugin", std::move(st));
    }
    if (plan) {
        for (const auto& cn : plan->nodes) {
            if (cn.nodeId == n.nodeId) {
                j.set("compiledLatencySamples", Value::integer(cn.declaredLatencySamples));
                j.set("inputArrivalSamples", Value::integer(cn.inputArrivalSamples));
                j.set("outputArrivalSamples", Value::integer(cn.outputArrivalSamples));
                break;
            }
        }
    }
    if (includeMetadata) j.set("metadata", n.metadata);
    return j;
}

Value connectionApiJson(const daw::graph::Connection& c, const daw::graph::CompiledGraph* plan = nullptr) {
    Value j = Value::object();
    j.set("id", Value::str(c.edgeId));
    Value from = Value::object();
    from.set("nodeId", Value::str(c.from.nodeId));
    from.set("portId", Value::str(c.from.portId));
    j.set("from", std::move(from));
    Value to = Value::object();
    to.set("nodeId", Value::str(c.to.nodeId));
    to.set("portId", Value::str(c.to.portId));
    j.set("to", std::move(to));
    j.set("feedback", Value::boolean(c.feedback));
    j.set("feedbackGain", Value::number(c.feedbackGain));
    j.set("metadata", c.metadata);
    if (plan) {
        for (const auto& cc : plan->connections) {
            if (cc.edgeId == c.edgeId) {
                j.set("compensationDelaySamples", Value::integer(cc.compensationDelaySamples));
                break;
            }
        }
    }
    return j;
}

Value instanceSummaryJson(const Project& p, const FxGridInstance& fx) {
    Value j = Value::object();
    j.set("id", Value::str(fx.id));
    j.set("name", Value::str(fx.name));
    j.set("presetId", Value::str(fx.presetId));
    j.set("bypass", Value::boolean(fx.bypass));
    j.set("nodeCount", Value::integer(static_cast<int64_t>(fx.graph.graph.nodes.size())));
    j.set("connectionCount", Value::integer(static_cast<int64_t>(fx.graph.graph.connections.size())));
    j.set("macroCount", Value::integer(static_cast<int64_t>(fx.macros.size())));
    j.set("valid", Value::boolean(validateFxGridInstance(&p, fx, p.sampleRate > 0 ? p.sampleRate : 48000).valid));
    audio::FxGridPlanResult plan = audio::compileFxGridPlan(fx, p.sampleRate > 0 ? p.sampleRate : 48000, 8192, p.pdcEnabled);
    j.set("latencySamples", Value::integer(fx.bypass ? 0 : (plan.ok ? plan.outputLatencySamples : 0)));
    int64_t scopeTrack = -1, effectId = 0;
    bool attached = false;
    for (const auto& t : p.tracks) {
        for (const auto& e : t.effects) {
            if (e.kind == "fxgrid" && e.fxGridId == fx.id) {
                scopeTrack = t.id; effectId = e.id; attached = true; j.set("scope", Value::str("track"));
            }
        }
    }
    for (const auto& e : p.masterEffects) {
        if (e.kind == "fxgrid" && e.fxGridId == fx.id) {
            scopeTrack = 0; effectId = e.id; attached = true; j.set("scope", Value::str("master"));
        }
    }
    j.set("attached", Value::boolean(attached));
    j.set("trackId", Value::integer(scopeTrack));
    j.set("effectId", Value::integer(effectId));
    j.set("macros", fxMacrosToJson(fx.macros));
    return j;
}

bool parseNodeParam(const daw::graph::ParamDescriptor& pd, const Value& v, daw::graph::ParamValue& out, Error& err) {
    using namespace daw::graph;
    if (pd.type == GraphParamType::Float) {
        if (!v.isNumber() || !std::isfinite(v.asDouble())) {
            err = validationError("GRAPH_INVALID_PARAMETER_TYPE", "se esperaba numero finito para " + pd.id, pd.id);
            return false;
        }
        double d = v.asDouble();
        if (d < pd.minValue || d > pd.maxValue) {
            err = validationError("GRAPH_PARAMETER_OUT_OF_RANGE", "parametro fuera de rango: " + pd.id, pd.id);
            return false;
        }
        out = d;
        return true;
    }
    if (pd.type == GraphParamType::Integer) {
        if (!v.isNumber() || !std::isfinite(v.asDouble())) {
            err = validationError("GRAPH_INVALID_PARAMETER_TYPE", "se esperaba entero para " + pd.id, pd.id);
            return false;
        }
        double d = v.asDouble();
        int64_t iv = static_cast<int64_t>(std::llround(d));
        if (iv < static_cast<int64_t>(pd.minValue) || iv > static_cast<int64_t>(pd.maxValue)) {
            err = validationError("GRAPH_PARAMETER_OUT_OF_RANGE", "parametro fuera de rango: " + pd.id, pd.id);
            return false;
        }
        out = iv;
        return true;
    }
    if (pd.type == GraphParamType::Boolean) {
        if (!v.isBool()) {
            err = validationError("GRAPH_INVALID_PARAMETER_TYPE", "se esperaba booleano para " + pd.id, pd.id);
            return false;
        }
        out = v.asBool();
        return true;
    }
    if (pd.type == GraphParamType::Enum) {
        if (v.isString()) {
            for (const auto& opt : pd.enumValues) if (opt.value == v.asString()) { out = opt.value; return true; }
            err = validationError("GRAPH_INVALID_ENUM_VALUE", "valor enum invalido para " + pd.id, pd.id);
            return false;
        }
        if (v.isNumber()) {
            int64_t idx = static_cast<int64_t>(std::llround(v.asDouble()));
            if (idx < 0 || idx >= static_cast<int64_t>(pd.enumValues.size())) {
                err = validationError("GRAPH_INVALID_ENUM_VALUE", "indice enum fuera de rango para " + pd.id, pd.id);
                return false;
            }
            out = pd.enumValues[static_cast<size_t>(idx)].value;
            return true;
        }
        err = validationError("GRAPH_INVALID_PARAMETER_TYPE", "enum requiere texto o indice: " + pd.id, pd.id);
        return false;
    }
    err = validationError("GRAPH_INVALID_PARAMETER_TYPE", "tipo de parametro no soportado", pd.id);
    return false;
}

bool allowedNodeType(const std::string& typeId) {
    return typeId.rfind("fx.", 0) == 0 || typeId.rfind("io.", 0) == 0 || typeId.rfind("dsp.", 0) == 0 ||
           typeId.rfind("adapter.", 0) == 0 || typeId.rfind("control.", 0) == 0 || typeId.rfind("analysis.", 0) == 0;
}

std::string statusForErrorCode(const std::string&) { return {}; }

} // namespace

Dispatcher::Outcome Dispatcher::handleFxGrid(const std::string& name, const json::Value& params, const CallContext& ctx) {
    Project& p = project_;
    Error err;
    const CommandSpec* spec = findSpec(name);
    if (!spec) return errOut("UNSUPPORTED", "comando no disponible: " + name);

    auto getInstance = [&](FxGridInstance*& out, const std::string& id) -> std::optional<Outcome> {
        out = findFxGrid(p, id);
        if (!out) return errOut("NOT_FOUND", "dispositivo FX Grid no encontrado: " + id, "instanceId");
        return std::nullopt;
    };
    auto attach = [&](FxGridInstance& fx, int64_t trackId) -> std::optional<Outcome> {
        EffectDef dev;
        dev.id = p.allocId();
        dev.kind = "fxgrid";
        dev.fxGridId = fx.id;
        dev.enabled = true;
        if (trackId == 0) {
            p.masterEffects.push_back(std::move(dev));
        } else {
            Track* t = p.findTrack(trackId);
            if (!t) return errOut("NOT_FOUND", "pista destino no encontrada", "trackId");
            t->effects.push_back(std::move(dev));
        }
        return std::nullopt;
    };

    if (name == "fxgrid.create") {
        int64_t trackId = -1;
        if (auto e = reqInt(params, "trackId", trackId, err)) return errOut(err);
        if (trackId < 0) return errOut("VALIDATION_OUT_OF_RANGE", "trackId debe ser >= 0 (0=master)", "trackId");
        if (trackId > 0 && !p.findTrack(trackId)) return errOut("NOT_FOUND", "pista destino no encontrada", "trackId");
        std::string nm, id;
        if (auto e = optStr(params, "name", nm, err)) return errOut(err);
        if (auto e = optStr(params, "instanceId", id, err)) return errOut(err);
        if (id.empty()) id = nextFxGridId(p);
        if (!daw::graph::isValidIdentifier(id)) return errOut("VALIDATION_OUT_OF_RANGE", "instanceId invalido", "instanceId");
        if (findFxGrid(p, id)) return errOut("CONFLICT", "instanceId ya existe: " + id, "instanceId");
        if (p.fxGrids.size() >= kMaxFxGrids) return errOut("VALIDATION_OUT_OF_RANGE", "maximo de instancias FX Grid alcanzado", "fxGrids");
        if (nm.size() > 128) return errOut("VALIDATION_OUT_OF_RANGE", "name demasiado largo", "name");
        if (nm.empty()) nm = "FX Grid " + std::to_string(p.fxGrids.size() + 1);
        FxGridInstance fx = createDefaultFxGrid(id, nm);
        if (auto vr = validateFxGridInstance(&p, fx, p.sampleRate); !vr.valid) return failIssues(vr);
        p.fxGrids.push_back(std::move(fx));
        if (auto e = attach(p.fxGrids.back(), trackId)) { p.fxGrids.pop_back(); return *e; }
        auto vr = validateFxGrids(p);
        if (!vr.valid) return failIssues(vr);
        Value j = instanceSummaryJson(p, p.fxGrids.back());
        j.set("schemaVersion", Value::integer(1));
        j.set("visualOnly", Value::boolean(false));
        return okOut(std::move(j));
    }
    if (name == "fxgrid.list") {
        int64_t off = 0, lim = 64;
        if (auto e = optInt(params, "offset", off, err)) return errOut(err);
        if (auto e = optInt(params, "limit", lim, err)) return errOut(err);
        if (off < 0 || lim < 1 || lim > 256) return errOut("VALIDATION_OUT_OF_RANGE", "offset/limit fuera de rango", "limit");
        Value arr = Value::array();
        int64_t total = static_cast<int64_t>(p.fxGrids.size());
        for (int64_t i = off; i < total && i < off + lim; ++i) arr.push(instanceSummaryJson(p, p.fxGrids[static_cast<size_t>(i)]));
        Value j = Value::object();
        j.set("schemaVersion", Value::integer(1));
        j.set("projectRevision", Value::integer(stateVersion_));
        j.set("total", Value::integer(total));
        j.set("offset", Value::integer(off));
        j.set("limit", Value::integer(lim));
        j.set("nextOffset", Value::integer(off + lim < total ? off + lim : -1));
        j.set("instances", std::move(arr));
        return okOut(std::move(j));
    }
    if (name == "fxgrid.list_node_types") {
        int64_t off = 0, lim = 64;
        if (auto e = optInt(params, "offset", off, err)) return errOut(err);
        if (auto e = optInt(params, "limit", lim, err)) return errOut(err);
        if (off < 0 || lim < 1 || lim > 256) return errOut("VALIDATION_OUT_OF_RANGE", "offset/limit fuera de rango", "limit");
        std::string category, search;
        if (auto e = optStr(params, "category", category, err)) return errOut(err);
        if (auto e = optStr(params, "search", search, err)) return errOut(err);
        std::string q = search;
        for (char& ch : q) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        daw::graph::NodeRegistry registry;
        auto all = registry.list();
        std::vector<const daw::graph::NodeDescriptor*> matches;
        for (const auto* d : all) {
            if (!d || !d->runtimeAvailable) continue;
            if (!allowedNodeType(d->typeId)) continue;
            if (!category.empty() && d->category != category) continue;
            if (!q.empty()) {
                std::string hay = d->typeId + " " + d->name + " " + d->category + " " + d->description;
                for (char& ch : hay) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (hay.find(q) == std::string::npos) continue;
            }
            matches.push_back(d);
        }
        std::sort(matches.begin(), matches.end(), [](const auto* a, const auto* b) { return a->typeId < b->typeId; });
        Value types = Value::array();
        for (int64_t i = off; i < static_cast<int64_t>(matches.size()) && i < off + lim; ++i) {
            Value o = Value::object();
            o.set("typeId", Value::str(matches[static_cast<size_t>(i)]->typeId));
            o.set("typeVersion", Value::integer(matches[static_cast<size_t>(i)]->version));
            o.set("name", Value::str(matches[static_cast<size_t>(i)]->name));
            o.set("category", Value::str(matches[static_cast<size_t>(i)]->category));
            o.set("description", Value::str(matches[static_cast<size_t>(i)]->description));
            o.set("runtimeAvailable", Value::boolean(matches[static_cast<size_t>(i)]->runtimeAvailable));
            o.set("parameterCount", Value::integer(static_cast<int64_t>(matches[static_cast<size_t>(i)]->parameters.size())));
            types.push(std::move(o));
        }
        Value j = Value::object();
        j.set("schemaVersion", Value::integer(1));
        j.set("total", Value::integer(static_cast<int64_t>(matches.size())));
        j.set("offset", Value::integer(off));
        j.set("limit", Value::integer(lim));
        j.set("nextOffset", Value::integer(off + lim < static_cast<int64_t>(matches.size()) ? off + lim : -1));
        j.set("nodeTypes", std::move(types));
        return okOut(std::move(j));
    }
    if (name == "fxgrid.describe_node_type") {
        std::string typeId;
        if (auto e = reqStr(params, "typeId", typeId, err)) return errOut(err);
        int64_t ver = 1;
        if (auto e = optInt(params, "typeVersion", ver, err)) return errOut(err);
        daw::graph::NodeRegistry registry;
        bool found = false;
        Value j = daw::graph::describeNodeTypeToJson(registry, typeId, static_cast<int>(ver), &found);
        if (!found) return errOut("FXGRID_UNKNOWN_NODE_TYPE", "tipo de nodo desconocido: " + typeId, "typeId");
        return okOut(std::move(j));
    }
    if (name == "fxgrid.describe") {
        std::string id;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        bool includeMetadata = true;
        if (auto e = optBool(params, "includeMetadata", includeMetadata, err)) return errOut(err);
        std::string nodeFilter;
        if (auto e = optStr(params, "nodeId", nodeFilter, err)) return errOut(err);
        int64_t no = 0, nl = 256, co = 0, cl = 512;
        if (auto e = optInt(params, "nodeOffset", no, err)) return errOut(err);
        if (auto e = optInt(params, "nodeLimit", nl, err)) return errOut(err);
        if (auto e = optInt(params, "connectionOffset", co, err)) return errOut(err);
        if (auto e = optInt(params, "connectionLimit", cl, err)) return errOut(err);
        if (no < 0 || nl < 1 || nl > 500 || co < 0 || cl < 1 || cl > 1000)
            return errOut("VALIDATION_OUT_OF_RANGE", "paginacion fuera de rango", "nodeLimit");
        FxGridValidationResult vr;
        if (auto e = validateFxOrFail(p, *fx, &vr)) return *e;
        audio::FxGridPlanResult plan = audio::compileFxGridPlan(*fx, p.sampleRate, 8192, p.pdcEnabled);
        Value root = Value::object();
        root.set("schemaVersion", Value::integer(kFxGridSchemaVersion));
        root.set("projectRevision", Value::integer(stateVersion_));
        root.set("stateVersion", Value::integer(stateVersion_));
        root.set("sampleRate", Value::integer(p.sampleRate));
        root.set("device", instanceSummaryJson(p, *fx));
        Value graph = Value::object();
        graph.set("schemaVersion", Value::integer(fx->graph.schemaVersion));
        graph.set("graphId", Value::str(fx->graph.graphId));
        graph.set("name", Value::str(fx->graph.name));
        graph.set("domain", Value::str(daw::graph::toString(fx->graph.domain)));
        graph.set("pdcEnabled", Value::boolean(fx->graph.processing.pdcEnabled));
        graph.set("nodeCount", Value::integer(static_cast<int64_t>(fx->graph.graph.nodes.size())));
        graph.set("connectionCount", Value::integer(static_cast<int64_t>(fx->graph.graph.connections.size())));
        graph.set("valid", Value::boolean(vr.valid));
        Value nodes = Value::array();
        int64_t totalNodes = 0, emittedNodes = 0;
        for (const auto& n : fx->graph.graph.nodes) {
            if (!nodeFilter.empty() && n.nodeId != nodeFilter) continue;
            if (totalNodes >= no && emittedNodes < nl) {
                nodes.push(nodeApiJson(*fx, n, includeMetadata, plan.ok ? plan.graph.get() : nullptr));
                ++emittedNodes;
            }
            ++totalNodes;
        }
        graph.set("nodes", std::move(nodes));
        Value conns = Value::array();
        int64_t totalConns = 0, emittedConns = 0;
        for (const auto& c : fx->graph.graph.connections) {
            if (totalConns >= co && emittedConns < cl) {
                conns.push(connectionApiJson(c, plan.ok ? plan.graph.get() : nullptr));
                ++emittedConns;
            }
            ++totalConns;
        }
        graph.set("connections", std::move(conns));
        Value autos = Value::array();
        for (const auto& lane : fx->graph.graph.automation) {
            Value l = Value::object();
            l.set("laneId", Value::str(lane.laneId));
            l.set("nodeId", Value::str(lane.nodeId));
            l.set("paramId", Value::str(lane.paramId));
            l.set("pointCount", Value::integer(static_cast<int64_t>(lane.points.size())));
            autos.push(std::move(l));
        }
        graph.set("automationLanes", std::move(autos));
        root.set("graph", std::move(graph));
        root.set("macros", fxMacrosToJson(fx->macros));
        root.set("bypass", Value::boolean(fx->bypass));
        root.set("latencySamples", Value::integer(fx->bypass ? 0 : (plan.ok ? plan.outputLatencySamples : 0)));
        root.set("valid", Value::boolean(vr.valid));
        Value errs = Value::array();
        for (const auto& i : vr.errors) {
            Value ej = Value::object();
            ej.set("code", Value::str(i.code));
            ej.set("message", Value::str(i.message));
            if (!i.nodeId.empty()) ej.set("nodeId", Value::str(i.nodeId));
            if (!i.edgeId.empty()) ej.set("edgeId", Value::str(i.edgeId));
            if (!i.paramId.empty()) ej.set("paramId", Value::str(i.paramId));
            if (!i.field.empty()) ej.set("field", Value::str(i.field));
            if (i.details.isObject() && !i.details.asObject().empty()) ej.set("details", i.details);
            errs.push(std::move(ej));
        }
        root.set("errors", std::move(errs));
        Value pg = Value::object();
        pg.set("nodeOffset", Value::integer(no));
        pg.set("nodeLimit", Value::integer(nl));
        pg.set("nodeTotal", Value::integer(totalNodes));
        pg.set("nextNodeOffset", Value::integer(no + emittedNodes < totalNodes ? no + emittedNodes : -1));
        pg.set("connectionOffset", Value::integer(co));
        pg.set("connectionLimit", Value::integer(cl));
        pg.set("connectionTotal", Value::integer(static_cast<int64_t>(fx->graph.graph.connections.size())));
        pg.set("nextConnectionOffset", Value::integer(co + emittedConns < static_cast<int64_t>(fx->graph.graph.connections.size()) ? co + emittedConns : -1));
        root.set("pagination", std::move(pg));
        return okOut(std::move(root));
    }
    if (name == "fxgrid.validate") {
        std::string id;
        if (auto e = optStr(params, "instanceId", id, err)) return errOut(err);
        FxGridValidationResult vr;
        if (!id.empty()) {
            FxGridInstance* fx = nullptr;
            if (auto e = getInstance(fx, id)) return *e;
            vr = validateFxGridInstance(&p, *fx, p.sampleRate);
        } else {
            vr = validateFxGrids(p);
        }
        Value j = Value::object();
        j.set("schemaVersion", Value::integer(1));
        j.set("projectRevision", Value::integer(stateVersion_));
        j.set("valid", Value::boolean(vr.valid));
        Value errs = Value::array();
        for (const auto& i : vr.errors) {
            Value ej = Value::object();
            ej.set("code", Value::str(i.code));
            ej.set("message", Value::str(i.message));
            if (!i.instanceId.empty()) ej.set("instanceId", Value::str(i.instanceId));
            if (!i.nodeId.empty()) ej.set("nodeId", Value::str(i.nodeId));
            if (!i.edgeId.empty()) ej.set("edgeId", Value::str(i.edgeId));
            if (!i.paramId.empty()) ej.set("paramId", Value::str(i.paramId));
            if (!i.field.empty()) ej.set("field", Value::str(i.field));
            if (i.details.isObject() && !i.details.asObject().empty()) ej.set("details", i.details);
            errs.push(std::move(ej));
        }
        j.set("errorCount", Value::integer(static_cast<int64_t>(vr.errors.size())));
        j.set("errors", std::move(errs));
        return okOut(std::move(j));
    }
    if (name == "fxgrid.add_node") {
        std::string id, typeId, nodeId, nm;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        if (auto e = reqStr(params, "typeId", typeId, err)) return errOut(err);
        if (auto e = optStr(params, "nodeId", nodeId, err)) return errOut(err);
        if (auto e = optStr(params, "name", nm, err)) return errOut(err);
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        FxGridInstance backup = *fx;
        daw::graph::NodeRegistry registry;
        const daw::graph::NodeDescriptor* desc = registry.find(typeId, 1);
        if (!desc || !desc->runtimeAvailable) return errOut("FXGRID_UNKNOWN_NODE_TYPE", "tipo de nodo FX desconocido: " + typeId, "typeId");
        if (!allowedNodeType(typeId)) return errOut("FXGRID_NODE_TYPE_NOT_ALLOWED", "tipo no permitido en FX Grid: " + typeId, "typeId");
        if (nodeId.empty()) {
            for (int n = 1;; ++n) {
                std::string cand = "n" + std::to_string(n);
                if (!daw::graph::findNode(fx->graph.graph, cand)) { nodeId = cand; break; }
            }
        }
        if (!daw::graph::isValidIdentifier(nodeId)) return errOut("GRAPH_INVALID_ID", "nodeId invalido: " + nodeId, "nodeId");
        if (daw::graph::findNode(fx->graph.graph, nodeId)) return errOut("GRAPH_DUPLICATE_ID", "nodeId ya existe: " + nodeId, "nodeId");
        if (fx->graph.graph.nodes.size() >= static_cast<size_t>(daw::graph::kMaxGraphNodes))
            return errOut("GRAPH_LIMIT_NODES", "limite de nodos del grafo alcanzado", "nodeId");
        daw::graph::NodeInstance ni;
        ni.nodeId = nodeId;
        ni.typeId = typeId;
        ni.typeVersion = desc->version;
        ni.name = nm.empty() ? desc->name : nm;
        if (ni.name.empty() || ni.name.size() > 128) return errOut("VALIDATION_OUT_OF_RANGE", "nombre de nodo invalido", "name");
        if (typeId == "fx.plugin") {
            std::string fmt, path, classId;
            if (auto e = reqStr(params, "pluginFormat", fmt, err)) return errOut(err);
            if (auto e = reqStr(params, "pluginPath", path, err)) return errOut(err);
            if (auto e = optStr(params, "pluginClassId", classId, err)) return errOut(err);
            if (fmt != "vst3" && fmt != "clap") return errOut("FXGRID_PLUGIN_STATE_INVALID", "pluginFormat debe ser vst3|clap", "pluginFormat");
            if (path.empty() || path.size() > 1024) return errOut("FXGRID_PLUGIN_STATE_INVALID", "pluginPath invalido", "pluginPath");
            daw::plugins::PluginInfo pinfo;
            std::string perr;
            bool okScan = fmt == "vst3" ? daw::plugins::scanVst3Plugin(path, classId, pinfo, perr)
                                        : daw::plugins::scanClapPlugin(path, pinfo, perr);
            if (!okScan) return errOut("PLUGIN_LOAD_FAILED", "no se pudo cargar plugin " + fmt + ": " + perr, "pluginPath");
            ni.state = Value::object();
            ni.state.set("pluginFormat", Value::str(fmt));
            ni.state.set("pluginPath", Value::str(path));
            if (!classId.empty()) ni.state.set("pluginClassId", Value::str(classId));
            ni.parameters.emplace_back("latencySamples", pinfo.latencySamples);
        }
        if (const Value* ps = params.find("params")) {
            if (!ps->isObject()) return errOut("VALIDATION_INVALID_TYPE", "params debe ser objeto", "params");
            for (const auto& kv : ps->asObject()) {
                const daw::graph::ParamDescriptor* pd = desc->findParam(kv.first);
                if (!pd) { *fx = backup; return errOut("GRAPH_UNKNOWN_PARAMETER", "parametro desconocido: " + kv.first, kv.first); }
                daw::graph::ParamValue pv;
                if (!parseNodeParam(*pd, kv.second, pv, err)) { *fx = backup; return errOut(err); }
                ni.parameters.emplace_back(kv.first, std::move(pv));
            }
        }
        Value md = Value::object();
        Value ui = Value::object();
        double x = 60.0, y = 60.0;
        if (auto e = optNum(params, "x", x, err)) return errOut(err);
        if (auto e = optNum(params, "y", y, err)) return errOut(err);
        ui.set("x", Value::number(x));
        ui.set("y", Value::number(y));
        std::string color;
        if (auto e = optStr(params, "color", color, err)) return errOut(err);
        if (!color.empty()) ui.set("color", Value::str(color));
        md.set("ui", std::move(ui));
        if (!daw::graph::isMetadataJsonAllowed(md)) return errOut("GRAPH_METADATA_LIMIT", "metadata invalida", "metadata");
        ni.metadata = std::move(md);
        fx->graph.graph.nodes.push_back(std::move(ni));
        if (auto e = validateFxOrFail(p, *fx)) { *fx = backup; return *e; }
        Value j = Value::object();
        j.set("schemaVersion", Value::integer(1));
        j.set("instanceId", Value::str(fx->id));
        j.set("node", nodeApiJson(*fx, fx->graph.graph.nodes.back(), true));
        if (typeId == "fx.plugin") {
            Value info = Value::object();
            info.set("note", Value::str("plugin cargado por hosts VST3/CLAP; editor nativo no disponible desde FX Grid en 2B.6"));
            j.set("plugin", std::move(info));
        }
        return okOut(std::move(j));
    }
    if (name == "fxgrid.remove_node") {
        std::string id, nodeId;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        if (auto e = reqStr(params, "nodeId", nodeId, err)) return errOut(err);
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        FxGridInstance backup = *fx;
        if (!daw::graph::findNode(fx->graph.graph, nodeId)) return errOut("NOT_FOUND", "nodo no encontrado: " + nodeId, "nodeId");
        daw::graph::removeNode(fx->graph, nodeId);
        for (auto& lane : fx->macros) {
            lane.mappings.erase(std::remove_if(lane.mappings.begin(), lane.mappings.end(),
                                               [&](const FxMacroMapping& mp) { return mp.nodeId == nodeId; }),
                                lane.mappings.end());
        }
        for (auto& lane : fx->graph.graph.automation) {
            if (lane.nodeId == nodeId) { /* se eliminan lanes del nodo */ }
        }
        fx->graph.graph.automation.erase(std::remove_if(fx->graph.graph.automation.begin(), fx->graph.graph.automation.end(),
                                                       [&](const daw::graph::AutomationLane& l) { return l.nodeId == nodeId; }),
                                        fx->graph.graph.automation.end());
        if (auto e = validateFxOrFail(p, *fx)) { *fx = backup; return *e; }
        // Limpiar lanes del proyecto que apuntaban a parametros del nodo eliminado.
        std::vector<int64_t> attachedEffects;
        for (const auto& t : p.tracks)
            for (const auto& e : t.effects)
                if (e.kind == "fxgrid" && e.fxGridId == fx->id) attachedEffects.push_back(e.id);
        for (const auto& e : p.masterEffects)
            if (e.kind == "fxgrid" && e.fxGridId == fx->id) attachedEffects.push_back(e.id);
        const std::string prefix = nodeId + "/";
        p.automationLanes.erase(std::remove_if(p.automationLanes.begin(), p.automationLanes.end(),
                                               [&](const AutomationLane& l) {
                                                   if (l.target != "fxgridParam") return false;
                                                   if (std::find(attachedEffects.begin(), attachedEffects.end(), l.effectId) == attachedEffects.end())
                                                       return false;
                                                   return l.key.rfind(prefix, 0) == 0;
                                               }), p.automationLanes.end());
        Value j = Value::object();
        j.set("instanceId", Value::str(id));
        j.set("removedNodeId", Value::str(nodeId));
        j.set("nodeCount", Value::integer(static_cast<int64_t>(fx->graph.graph.nodes.size())));
        return okOut(std::move(j));
    }
    if (name == "fxgrid.connect") {
        std::string id, fromNode, fromPort, toNode, toPort, edgeId;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        if (auto e = reqStr(params, "fromNode", fromNode, err)) return errOut(err);
        if (auto e = reqStr(params, "fromPort", fromPort, err)) return errOut(err);
        if (auto e = reqStr(params, "toNode", toNode, err)) return errOut(err);
        if (auto e = reqStr(params, "toPort", toPort, err)) return errOut(err);
        if (auto e = optStr(params, "edgeId", edgeId, err)) return errOut(err);
        bool feedback = false;
        if (auto e = optBool(params, "feedback", feedback, err)) return errOut(err);
        double fgain = 1.0;
        if (auto e = optNum(params, "feedbackGain", fgain, err)) return errOut(err);
        if (!std::isfinite(fgain) || fgain < -1.0 || fgain > 1.0) return errOut("GRAPH_FEEDBACK_GAIN_OUT_OF_RANGE", "feedbackGain debe estar en [-1,1]", "feedbackGain");
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        FxGridInstance backup = *fx;
        if (edgeId.empty()) {
            for (int n = 1;; ++n) {
                std::string cand = "e." + std::to_string(n);
                if (!daw::graph::findConnection(fx->graph.graph, cand)) { edgeId = cand; break; }
            }
        }
        if (!daw::graph::isValidIdentifier(edgeId)) return errOut("GRAPH_INVALID_ID", "edgeId invalido", "edgeId");
        if (daw::graph::findConnection(fx->graph.graph, edgeId)) return errOut("GRAPH_DUPLICATE_ID", "edgeId ya existe", "edgeId");
        if (fx->graph.graph.connections.size() >= static_cast<size_t>(daw::graph::kMaxGraphConnections))
            return errOut("GRAPH_LIMIT_CONNECTIONS", "limite de conexiones alcanzado", "edgeId");
        daw::graph::Connection c;
        c.edgeId = edgeId;
        c.from = {fromNode, fromPort};
        c.to = {toNode, toPort};
        c.feedback = feedback;
        c.feedbackGain = fgain;
        fx->graph.graph.connections.push_back(c);
        if (auto e = validateFxOrFail(p, *fx)) { *fx = backup; return *e; }
        Value j = Value::object();
        j.set("schemaVersion", Value::integer(1));
        j.set("instanceId", Value::str(id));
        j.set("connection", connectionApiJson(c));
        j.set("connectionCount", Value::integer(static_cast<int64_t>(fx->graph.graph.connections.size())));
        return okOut(std::move(j));
    }
    if (name == "fxgrid.disconnect") {
        std::string id, edgeId;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        if (auto e = reqStr(params, "edgeId", edgeId, err)) return errOut(err);
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        FxGridInstance backup = *fx;
        if (!daw::graph::removeConnection(fx->graph, edgeId)) return errOut("NOT_FOUND", "conexion no encontrada: " + edgeId, "edgeId");
        if (auto e = validateFxOrFail(p, *fx)) { *fx = backup; return *e; }
        Value j = Value::object();
        j.set("instanceId", Value::str(id));
        j.set("removedEdgeId", Value::str(edgeId));
        j.set("connectionCount", Value::integer(static_cast<int64_t>(fx->graph.graph.connections.size())));
        return okOut(std::move(j));
    }
    if (name == "fxgrid.set_parameter") {
        std::string id, nodeId, paramId;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        if (auto e = reqStr(params, "nodeId", nodeId, err)) return errOut(err);
        if (auto e = reqStr(params, "paramId", paramId, err)) return errOut(err);
        const Value* vv = params.find("value");
        if (!vv) return errOut("VALIDATION_MISSING_FIELD", "falta value", "value");
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        FxGridInstance backup = *fx;
        daw::graph::NodeInstance* node = daw::graph::findNode(fx->graph.graph, nodeId);
        if (!node) return errOut("GRAPH_NODE_NOT_FOUND", "nodo no encontrado: " + nodeId, "nodeId");
        daw::graph::NodeRegistry registry;
        const daw::graph::NodeDescriptor* desc = registry.find(node->typeId, node->typeVersion);
        const daw::graph::ParamDescriptor* pd = desc ? desc->findParam(paramId) : nullptr;
        if (!pd) return errOut("GRAPH_UNKNOWN_PARAMETER", "parametro desconocido: " + paramId, "paramId");
        daw::graph::ParamValue pv;
        if (!parseNodeParam(*pd, *vv, pv, err)) return errOut(err);
        daw::graph::setNodeParameter(fx->graph, nodeId, paramId, pv);
        if (auto e = validateFxOrFail(p, *fx)) { *fx = backup; return *e; }
        Value j = Value::object();
        j.set("schemaVersion", Value::integer(1));
        j.set("instanceId", Value::str(id));
        j.set("nodeId", Value::str(nodeId));
        j.set("paramId", Value::str(paramId));
        j.set("value", daw::graph::paramValueToJson(pv));
        double real = 0.0;
        daw::graph::paramValueToReal(*pd, pv, real);
        j.set("real", Value::number(real));
        j.set("normalized", Value::number(daw::graph::paramNormalize(*pd, real)));
        j.set("hotEligible", Value::boolean(!pd->requiresRecompile && pd->type != daw::graph::GraphParamType::Enum));
        j.set("requiresRecompile", Value::boolean(pd->requiresRecompile));
        return okOut(std::move(j));
    }
    if (name == "fxgrid.get_parameter") {
        std::string id, nodeId, paramId;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        if (auto e = reqStr(params, "nodeId", nodeId, err)) return errOut(err);
        if (auto e = reqStr(params, "paramId", paramId, err)) return errOut(err);
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        const daw::graph::NodeInstance* node = daw::graph::findNode(fx->graph.graph, nodeId);
        if (!node) return errOut("NOT_FOUND", "nodo no encontrado: " + nodeId, "nodeId");
        daw::graph::NodeRegistry registry;
        const daw::graph::NodeDescriptor* desc = registry.find(node->typeId, node->typeVersion);
        const daw::graph::ParamDescriptor* pd = desc ? desc->findParam(paramId) : nullptr;
        if (!pd) return errOut("NOT_FOUND", "parametro no encontrado: " + paramId, "paramId");
        Value j = Value::object();
        j.set("schemaVersion", Value::integer(1));
        j.set("instanceId", Value::str(id));
        j.set("nodeId", Value::str(nodeId));
        j.set("parameter", paramValueJson(*node, *pd));
        return okOut(std::move(j));
    }
    if (name == "fxgrid.set_bypass" || name == "fxgrid.update" || name == "fxgrid.set_node_bypass") {
        std::string id;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        FxGridInstance backup = *fx;
        if (name == "fxgrid.set_node_bypass") {
            std::string nodeId;
            if (auto e = reqStr(params, "nodeId", nodeId, err)) return errOut(err);
            bool bypass = false;
            if (auto e = optBool(params, "bypass", bypass, err)) return errOut(err);
            if (!params.has("bypass")) return errOut("VALIDATION_MISSING_FIELD", "falta bypass", "bypass");
            daw::graph::NodeInstance* node = daw::graph::findNode(fx->graph.graph, nodeId);
            if (!node) return errOut("NOT_FOUND", "nodo no encontrado: " + nodeId, "nodeId");
            bool supportsBypass = false;
            {
                daw::graph::NodeRegistry registry;
                const daw::graph::NodeDescriptor* desc = registry.find(node->typeId, node->typeVersion);
                supportsBypass = desc && desc->supportsBypass;
            }
            if (!supportsBypass) { *fx = backup; return errOut("GRAPH_BYPASS_NOT_SUPPORTED", "el nodo no soporta bypass", "nodeId"); }
            node->bypass = bypass;
            if (auto e = validateFxOrFail(p, *fx)) { *fx = backup; return *e; }
            Value j = Value::object();
            j.set("instanceId", Value::str(id));
            j.set("nodeId", Value::str(nodeId));
            j.set("bypass", Value::boolean(bypass));
            return okOut(std::move(j));
        }
        if (name == "fxgrid.set_bypass") {
            bool bypass = false;
            if (auto e = optBool(params, "bypass", bypass, err)) return errOut(err);
            if (!params.has("bypass")) return errOut("VALIDATION_MISSING_FIELD", "falta bypass", "bypass");
            fx->bypass = bypass;
            if (auto e = validateFxOrFail(p, *fx)) { *fx = backup; return *e; }
            Value j = Value::object();
            j.set("instanceId", Value::str(id));
            j.set("bypass", Value::boolean(bypass));
            j.set("latencySamples", Value::integer(bypass ? 0 : audio::fxGridLatencySamples(*fx, p.sampleRate)));
            return okOut(std::move(j));
        }
        // update: name/bypass
        if (params.has("name")) {
            std::string nm;
            if (auto e = optStr(params, "name", nm, err)) return errOut(err);
            if (nm.empty() || nm.size() > 128) { *fx = backup; return errOut("VALIDATION_OUT_OF_RANGE", "nombre invalido", "name"); }
            fx->name = nm;
            fx->graph.name = nm;
        }
        if (params.has("bypass")) {
            bool bypass = false;
            if (auto e = optBool(params, "bypass", bypass, err)) { *fx = backup; return errOut(err); }
            fx->bypass = bypass;
        }
        if (auto e = validateFxOrFail(p, *fx)) { *fx = backup; return *e; }
        return okOut(instanceSummaryJson(p, *fx));
    }
    if (name == "fxgrid.update_node_metadata") {
        std::string id, nodeId;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        if (auto e = reqStr(params, "nodeId", nodeId, err)) return errOut(err);
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        daw::graph::NodeInstance* node = daw::graph::findNode(fx->graph.graph, nodeId);
        if (!node) return errOut("NOT_FOUND", "nodo no encontrado: " + nodeId, "nodeId");
        Value md = node->metadata.isObject() ? node->metadata : Value::object();
        Value ui = md.find("ui") && md.find("ui")->isObject() ? *md.find("ui") : Value::object();
        auto setNum = [&](const char* key) -> std::optional<Error> {
            double v = 0.0;
            if (optNum(params, key, v, err)) return err;
            if (params.has(key)) ui.set(key, Value::number(v));
            return std::nullopt;
        };
        if (auto e = setNum("x")) return errOut(*e);
        if (auto e = setNum("y")) return errOut(*e);
        std::string color, group;
        if (auto e = optStr(params, "color", color, err)) return errOut(err);
        if (auto e = optStr(params, "group", group, err)) return errOut(err);
        if (params.has("color")) ui.set("color", Value::str(color));
        if (params.has("group")) ui.set("group", Value::str(group));
        bool collapsed = false;
        if (auto e = optBool(params, "collapsed", collapsed, err)) return errOut(err);
        if (params.has("collapsed")) ui.set("collapsed", Value::boolean(collapsed));
        md.set("ui", std::move(ui));
        std::string why;
        if (!daw::graph::isMetadataJsonAllowed(md, &why)) return errOut("VALIDATION_OUT_OF_RANGE", "metadata invalida: " + why, "metadata");
        node->metadata = std::move(md);
        if (auto e = validateFxOrFail(p, *fx)) return *e;
        Value j = Value::object();
        j.set("schemaVersion", Value::integer(1));
        j.set("visualOnly", Value::boolean(true));
        j.set("instanceId", Value::str(id));
        j.set("node", nodeApiJson(*fx, *node, true));
        return okOut(std::move(j));
    }
    if (name == "fxgrid.create_macro") {
        std::string id, macroId, nm;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        if (auto e = optStr(params, "macroId", macroId, err)) return errOut(err);
        if (auto e = optStr(params, "name", nm, err)) return errOut(err);
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        FxGridInstance backup = *fx;
        if (fx->macros.size() >= kMaxFxMacros) return errOut("FXGRID_LIMIT_MACROS", "maximo de macros alcanzado", "macros");
        if (macroId.empty()) {
            for (int n = 1;; ++n) {
                std::string cand = "macro." + std::to_string(n);
                if (!findFxMacro(*fx, cand)) { macroId = cand; break; }
            }
        }
        if (!daw::graph::isValidIdentifier(macroId)) return errOut("FXGRID_INVALID_MACRO_ID", "macroId invalido", "macroId");
        if (findFxMacro(*fx, macroId)) return errOut("FXGRID_INVALID_MACRO_ID", "macroId duplicado: " + macroId, "macroId");
        if (nm.empty()) nm = "Macro " + std::to_string(fx->macros.size() + 1);
        if (nm.size() > 64) return errOut("VALIDATION_OUT_OF_RANGE", "nombre de macro demasiado largo", "name");
        FxMacro m;
        m.id = macroId;
        m.name = nm;
        m.minValue = 0.0;
        m.maxValue = 1.0;
        if (auto e = optNum(params, "minValue", m.minValue, err)) return errOut(err);
        if (auto e = optNum(params, "maxValue", m.maxValue, err)) return errOut(err);
        m.defaultValue = m.minValue;
        if (auto e = optNum(params, "defaultValue", m.defaultValue, err)) return errOut(err);
        m.value = m.defaultValue;
        if (!(m.maxValue > m.minValue) || m.defaultValue < m.minValue || m.defaultValue > m.maxValue)
            return errOut("FXGRID_INVALID_MACRO_RANGE", "rango/default de macro invalido", "macroId");
        fx->macros.push_back(std::move(m));
        if (auto e = validateFxOrFail(p, *fx)) { *fx = backup; return *e; }
        Value j = Value::object();
        j.set("instanceId", Value::str(id));
        j.set("macro", fxMacrosToJson({fx->macros.back()}).asArray().front());
        return okOut(std::move(j));
    }
    if (name == "fxgrid.update_macro") {
        std::string id, macroId, nm;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        if (auto e = reqStr(params, "macroId", macroId, err)) return errOut(err);
        if (auto e = optStr(params, "name", nm, err)) return errOut(err);
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        FxGridInstance backup = *fx;
        FxMacro* m = findFxMacro(*fx, macroId);
        if (!m) return errOut("NOT_FOUND", "macro no encontrado", "macroId");
        bool any = false;
        if (params.has("name")) {
            if (nm.empty() || nm.size() > 64) { *fx = backup; return errOut("VALIDATION_OUT_OF_RANGE", "nombre de macro invalido", "name"); }
            m->name = nm;
            any = true;
        }
        if (params.has("defaultValue")) {
            double dv = 0.0;
            if (auto e = optNum(params, "defaultValue", dv, err)) { *fx = backup; return errOut(err); }
            if (dv < m->minValue || dv > m->maxValue) { *fx = backup; return errOut("FXGRID_MACRO_OUT_OF_RANGE", "defaultValue fuera de rango", "defaultValue"); }
            m->defaultValue = dv;
            any = true;
        }
        if (!any) { *fx = backup; return errOut("VALIDATION_MISSING_FIELD", "indique name o defaultValue", "name"); }
        if (auto e = validateFxOrFail(p, *fx)) { *fx = backup; return *e; }
        Value j = Value::object();
        j.set("instanceId", Value::str(id));
        j.set("macro", fxMacrosToJson({*m}).asArray().front());
        return okOut(std::move(j));
    }
    if (name == "fxgrid.map_macro") {
        std::string id, macroId, nodeId, paramId;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        if (auto e = reqStr(params, "macroId", macroId, err)) return errOut(err);
        if (auto e = reqStr(params, "nodeId", nodeId, err)) return errOut(err);
        if (auto e = reqStr(params, "paramId", paramId, err)) return errOut(err);
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        FxGridInstance backup = *fx;
        FxMacro* m = findFxMacro(*fx, macroId);
        if (!m) return errOut("NOT_FOUND", "macro no encontrado", "macroId");
        const daw::graph::NodeInstance* node = daw::graph::findNode(fx->graph.graph, nodeId);
        if (!node) return errOut("NOT_FOUND", "nodo no encontrado: " + nodeId, "nodeId");
        daw::graph::NodeRegistry registry;
        const daw::graph::NodeDescriptor* desc = registry.find(node->typeId, node->typeVersion);
        const daw::graph::ParamDescriptor* pd = desc ? desc->findParam(paramId) : nullptr;
        if (!pd) return errOut("GRAPH_UNKNOWN_PARAMETER", "parametro desconocido: " + paramId, "paramId");
        if (pd->type != daw::graph::GraphParamType::Float && pd->type != daw::graph::GraphParamType::Integer)
            return errOut("FXGRID_MAPPING_UNSUPPORTED_PARAM", "solo se pueden mapear parametros Float/Integer", "paramId");
        if (pd->requiresRecompile) return errOut("FXGRID_MAPPING_STRUCTURAL_PARAM", "no se puede mapear un parametro estructural", "paramId");
        for (const auto& mp : m->mappings)
            if (mp.nodeId == nodeId && mp.paramId == paramId)
                return errOut("FXGRID_DUPLICATE_MAPPING", "el macro ya controla ese parametro", "paramId");
        FxMacroMapping mp;
        mp.nodeId = nodeId;
        mp.paramId = paramId;
        mp.minValue = pd->minValue;
        mp.maxValue = pd->maxValue;
        if (auto e = optNum(params, "minValue", mp.minValue, err)) return errOut(err);
        if (auto e = optNum(params, "maxValue", mp.maxValue, err)) return errOut(err);
        if (auto e = optBool(params, "invert", mp.invert, err)) return errOut(err);
        if (auto e = optNum(params, "curve", mp.curve, err)) return errOut(err);
        if (mp.minValue < pd->minValue || mp.minValue > pd->maxValue || mp.maxValue < pd->minValue || mp.maxValue > pd->maxValue)
            return errOut("FXGRID_INVALID_MAPPING", "rango de mapping fuera del rango del parametro", "minValue");
        if (mp.curve < 0.05 || mp.curve > 8.0) return errOut("FXGRID_INVALID_MAPPING", "curve fuera de 0.05..8", "curve");
        if (m->mappings.size() >= kMaxFxMacroMappings) return errOut("FXGRID_LIMIT_MAPPINGS", "maximo de mappings por macro alcanzado", "macroId");
        m->mappings.push_back(mp);
        applyFxMacrosToGraph(*fx);
        if (auto e = validateFxOrFail(p, *fx)) { *fx = backup; return *e; }
        Value j = Value::object();
        j.set("instanceId", Value::str(id));
        j.set("macroId", Value::str(macroId));
        j.set("mappedParameterCount", Value::integer(static_cast<int64_t>(m->mappings.size())));
        return okOut(std::move(j));
    }
    if (name == "fxgrid.set_macro") {
        std::string id, macroId;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        if (auto e = reqStr(params, "macroId", macroId, err)) return errOut(err);
        double value = 0.0;
        if (auto e = reqNum(params, "value", value, err)) return errOut(err);
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        FxGridInstance backup = *fx;
        FxMacro* m = findFxMacro(*fx, macroId);
        if (!m) return errOut("NOT_FOUND", "macro no encontrado", "macroId");
        if (!std::isfinite(value) || value < m->minValue || value > m->maxValue)
            return errOut("FXGRID_MACRO_OUT_OF_RANGE", "valor de macro fuera de rango", "value");
        m->value = value;
        applyFxMacrosToGraph(*fx);
        if (auto e = validateFxOrFail(p, *fx)) { *fx = backup; return *e; }
        Value j = Value::object();
        j.set("instanceId", Value::str(id));
        j.set("macroId", Value::str(macroId));
        j.set("value", Value::number(m->value));
        j.set("mappedParameterCount", Value::integer(static_cast<int64_t>(m->mappings.size())));
        j.set("macro", fxMacrosToJson({*m}).asArray().front());
        return okOut(std::move(j));
    }
    if (name == "fxgrid.inspect") {
        std::string id;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        FxGridValidationResult vr = validateFxGridInstance(&p, *fx, p.sampleRate);
        audio::FxGridPlanResult plan = audio::compileFxGridPlan(*fx, p.sampleRate, 8192, p.pdcEnabled);
        Value j = Value::object();
        j.set("schemaVersion", Value::integer(1));
        j.set("projectRevision", Value::integer(stateVersion_));
        j.set("sampleRate", Value::integer(p.sampleRate));
        j.set("valid", Value::boolean(vr.valid && plan.ok));
        j.set("bypass", Value::boolean(fx->bypass));
        j.set("nodeCount", Value::integer(static_cast<int64_t>(fx->graph.graph.nodes.size())));
        j.set("connectionCount", Value::integer(static_cast<int64_t>(fx->graph.graph.connections.size())));
        j.set("outputLatencySamples", Value::integer(fx->bypass ? 0 : (plan.ok ? plan.outputLatencySamples : 0)));
        j.set("declaredOutputLatencySamples", Value::integer(plan.ok ? plan.outputLatencySamples : 0));
        j.set("outputLatencyMs", Value::number(p.sampleRate > 0 ? (fx->bypass ? 0 : (plan.ok ? plan.outputLatencySamples : 0)) * 1000.0 / p.sampleRate : 0.0));
        Value errs = Value::array();
        for (const auto& i : vr.errors) {
            Value ej = Value::object();
            ej.set("code", Value::str(i.code));
            ej.set("message", Value::str(i.message));
            if (!i.nodeId.empty()) ej.set("nodeId", Value::str(i.nodeId));
            if (!i.edgeId.empty()) ej.set("edgeId", Value::str(i.edgeId));
            if (!i.paramId.empty()) ej.set("paramId", Value::str(i.paramId));
            errs.push(std::move(ej));
        }
        for (const auto& e : plan.compileErrors) {
            Value ej = Value::object();
            ej.set("code", Value::str(e.code));
            ej.set("message", Value::str(e.message));
            if (!e.nodeId.empty()) ej.set("nodeId", Value::str(e.nodeId));
            if (!e.edgeId.empty()) ej.set("edgeId", Value::str(e.edgeId));
            errs.push(std::move(ej));
        }
        j.set("errors", std::move(errs));
        if (plan.ok && plan.graph) {
            j.set("plan", daw::graph::compiledGraphDiagnosticsToJson(*plan.graph));
            j.set("acousticFingerprint", [&]() {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(plan.graph->acousticFingerprint));
                return Value::str(buf);
            }());
        }
        if (transport.fxGridEngineInfo) {
            std::string raw = transport.fxGridEngineInfo();
            if (!raw.empty()) {
                auto parsed = json::parse(raw);
                if (parsed.value) j.set("engine", *parsed.value);
            }
        }
        if (!j.find("engine")) {
            Value en = Value::object();
            en.set("available", Value::boolean(false));
            en.set("reason", Value::str("sin motor de audio en vivo"));
            j.set("engine", std::move(en));
        }
        return okOut(std::move(j));
    }
    if (name == "fxgrid.get_latency") {
        std::string id;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        int64_t sr = p.sampleRate;
        if (auto e = optInt(params, "sampleRate", sr, err)) return errOut(err);
        if (sr < 8000 || sr > 384000) return errOut("VALIDATION_OUT_OF_RANGE", "sampleRate fuera de rango", "sampleRate");
        audio::FxGridPlanResult plan = audio::compileFxGridPlan(*fx, static_cast<int>(sr), 8192, p.pdcEnabled);
        if (!plan.ok || !plan.graph) {
            if (!plan.fxErrors.empty()) return failIssues(FxGridValidationResult{false, plan.fxErrors, {}});
            return errOut("GRAPH_COMPILE_ERROR", plan.message.empty() ? "no se pudo compilar FX Grid" : plan.message);
        }
        const auto& g = *plan.graph;
        Value j = Value::object();
        j.set("schemaVersion", Value::integer(1));
        j.set("instanceId", Value::str(id));
        j.set("sampleRate", Value::integer(sr));
        j.set("bypass", Value::boolean(fx->bypass));
        j.set("pdcEnabled", Value::boolean(g.pdcEnabled));
        j.set("outputLatencySamples", Value::integer(fx->bypass ? 0 : plan.outputLatencySamples));
        j.set("declaredLatencySamples", Value::integer(plan.outputLatencySamples));
        j.set("outputLatencyMs", Value::number(sr > 0 ? (fx->bypass ? 0 : plan.outputLatencySamples) * 1000.0 / sr : 0.0));
        Value nodes = Value::array();
        for (size_t i = 0; i < g.nodes.size(); ++i) {
            const auto& n = g.nodes[i];
            Value o = Value::object();
            o.set("order", Value::integer(static_cast<int64_t>(i)));
            o.set("nodeId", Value::str(n.nodeId));
            o.set("typeId", Value::str(n.typeId));
            o.set("latencySamples", Value::integer(n.declaredLatencySamples));
            o.set("inputArrivalSamples", Value::integer(n.inputArrivalSamples));
            o.set("outputArrivalSamples", Value::integer(n.outputArrivalSamples));
            nodes.push(std::move(o));
        }
        j.set("nodes", std::move(nodes));
        Value conns = Value::array();
        for (const auto& c : g.connections) {
            Value o = Value::object();
            o.set("id", Value::str(c.edgeId));
            o.set("source", Value::str(c.fromNodeId));
            o.set("sourcePort", Value::str(c.fromPortId));
            o.set("target", Value::str(c.toNodeId));
            o.set("targetPort", Value::str(c.toPortId));
            o.set("feedback", Value::boolean(c.feedback));
            o.set("compensationDelaySamples", Value::integer(c.compensationDelaySamples));
            conns.push(std::move(o));
        }
        j.set("connections", std::move(conns));
        Value comps = Value::array();
        for (const auto& c : g.connections) {
            if (c.compensationDelaySamples <= 0) continue;
            Value co = Value::object();
            co.set("edgeId", Value::str(c.edgeId));
            co.set("delaySamples", Value::integer(c.compensationDelaySamples));
            comps.push(std::move(co));
        }
        j.set("compensationDelays", std::move(comps));
        Value notes = Value::array();
        notes.push(Value::str("PDC compensa latencias declaradas de procesos (compresor lookahead, reverb predelay, delay_compensation, tape, plugins)"));
        notes.push(Value::str("delays creativos (delay/stereo_delay) no se compensan"));
        notes.push(Value::str("el feedback explicito tiene retardo causal de un bloque y no se compensa"));
        j.set("notes", std::move(notes));
        return okOut(std::move(j));
    }
    if (name == "fxgrid.get_levels") {
        std::string id;
        if (auto e = optStr(params, "instanceId", id, err)) return errOut(err);
        Value j = Value::object();
        bool got = false;
        if (transport.fxGridLevels) {
            std::string raw = transport.fxGridLevels();
            if (!raw.empty()) {
                auto parsed = json::parse(raw);
                if (parsed.value && parsed.value->isObject()) {
                    j = *parsed.value;
                    got = true;
                }
            }
        }
        if (!got) {
            j.set("available", Value::boolean(false));
            j.set("reason", Value::str("sin motor de audio en vivo"));
            j.set("levels", Value::array());
        }
        j.set("schemaVersion", Value::integer(1));
        j.set("projectRevision", Value::integer(stateVersion_));
        if (!id.empty()) {
            if (!findFxGrid(p, id)) return errOut("NOT_FOUND", "dispositivo FX Grid no encontrado", "instanceId");
            j.set("instanceId", Value::str(id));
            if (const Value* levels = j.find("levels"); levels && levels->isArray()) {
                Value filtered = Value::array();
                for (const auto& lv : levels->asArray()) {
                    if (const Value* iid = lv.find("instanceId"); iid && iid->isString() && iid->asString() == id)
                        filtered.push(lv);
                    else if (!lv.find("instanceId")) filtered.push(lv);
                }
                j.set("levels", std::move(filtered));
            }
        }
        return okOut(std::move(j));
    }
    if (name == "fxgrid.save_preset") {
        std::string id, path, presetId, nm, desc, category;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        if (auto e = reqStr(params, "path", path, err)) return errOut(err);
        if (auto e = optStr(params, "presetId", presetId, err)) return errOut(err);
        if (auto e = optStr(params, "name", nm, err)) return errOut(err);
        if (auto e = optStr(params, "description", desc, err)) return errOut(err);
        if (auto e = optStr(params, "category", category, err)) return errOut(err);
        bool overwrite = false;
        if (auto e = optBool(params, "overwrite", overwrite, err)) return errOut(err);
        FxGridInstance* fx = nullptr;
        if (auto e = getInstance(fx, id)) return *e;
        if (auto e = validateFxOrFail(p, *fx)) return *e;
        std::string canon;
        if (!pathAllowed(path, canon)) return errOut("PERMISSION_DENIED", "ruta fuera de directorios permitidos: " + path, "path");
        if (presetId.empty()) presetId = fx->id;
        if (!daw::graph::isValidIdentifier(presetId))
            return errOut("VALIDATION_OUT_OF_RANGE", "presetId invalido (use letras/numeros/._-): " + presetId, "presetId");
        FxGridPreset preset = makeFxGridPresetFromInstance(*fx, presetId, nm.empty() ? fx->name : nm, desc, category);
        if (const Value* tags = params.find("tags")) {
            if (!tags->isArray()) return errOut("VALIDATION_INVALID_TYPE", "tags debe ser array", "tags");
            for (const auto& tv : tags->asArray()) {
                if (!tv.isString() || tv.asString().size() > 64) return errOut("PARSE_ERROR", "tag invalido", "tags");
                preset.tags.push_back(tv.asString());
            }
        }
        FxGridValidationResult pvr = validateFxGridPreset(preset, p.sampleRate);
        if (!pvr.valid) return failIssues(pvr);
        std::string content = json::stringify(fxGridPresetToJson(preset), true);
        if (!ctx.simulate) {
            std::error_code ec;
            if (!overwrite && fs::exists(fs::path(widePath(canon)), ec))
                return errOut("FILE_EXISTS", "el preset ya existe; use overwrite:true para reemplazarlo", "path");
            std::string werr;
            if (!writeFileAtomic(canon, content, werr)) return errOut("IO_ERROR", werr, "path");
        }
        Value j = Value::object();
        j.set("path", Value::str(canon));
        j.set("bytes", Value::integer(static_cast<int64_t>(content.size())));
        j.set("presetId", Value::str(preset.presetId));
        j.set("dependencies", preset.dependencies);
        j.set("simulated", Value::boolean(ctx.simulate));
        return okOut(std::move(j));
    }
    if (name == "fxgrid.load_preset") {
        std::string path, targetId, nm;
        if (auto e = reqStr(params, "path", path, err)) return errOut(err);
        if (auto e = optStr(params, "instanceId", targetId, err)) return errOut(err);
        if (auto e = optStr(params, "name", nm, err)) return errOut(err);
        int64_t trackId = -1;
        if (auto e = optInt(params, "trackId", trackId, err)) return errOut(err);
        std::string canon;
        if (!pathAllowed(path, canon)) return errOut("PERMISSION_DENIED", "ruta fuera de directorios permitidos: " + path, "path");
        std::string content, rerr;
        if (!readFileText(canon, content, rerr)) return errOut("IO_ERROR", rerr, "path");
        auto parsed = json::parse(content);
        if (!parsed.value) return errOut("PARSE_ERROR", "JSON de preset invalido: " + parsed.error);
        FxGridPreset preset;
        if (auto e = fxGridPresetFromJson(*parsed.value, preset)) return errOut(*e);
        FxGridValidationResult pvr = validateFxGridPreset(preset, p.sampleRate);
        if (!pvr.valid) return failIssues(pvr);
        for (const auto& dep : preset.dependencies.asArray()) {
            std::string fmt, dpath;
            if (const Value* f = dep.find("format"); f && f->isString()) fmt = f->asString();
            if (const Value* pp = dep.find("path"); pp && pp->isString()) dpath = pp->asString();
            if (!pathExists(dpath)) {
                Error e = validationError("FXGRID_PLUGIN_DEPENDENCY_MISSING",
                                          "dependencia de plugin no encontrada: " + dpath, "dependencies");
                e.details = Value::object();
                e.details.set("format", Value::str(fmt));
                e.details.set("path", Value::str(dpath));
                e.details.set("projectChanged", Value::boolean(false));
                return errOut(std::move(e));
            }
        }
        if (!targetId.empty()) {
            FxGridInstance* fx = nullptr;
            if (auto e = getInstance(fx, targetId)) return *e;
            FxGridInstance backup = *fx;
            FxGridInstance next = instantiateFxGridPreset(preset, fx->id, nm.empty() ? preset.name : nm);
            next.bypass = false;
            next.metadata = fx->metadata; // conservar layout del dispositivo al recargar preset
            if (auto e = validateFxOrFail(p, next)) { *fx = backup; return *e; }
            *fx = std::move(next);
            // Lanes de automatizacion del proyecto hacia nodos/macros del preset anterior:
            // se eliminan para no dejar referencias colgantes tras recargar.
            std::vector<int64_t> attachedEffects;
            for (auto& t : p.tracks)
                for (const auto& e : t.effects)
                    if (e.kind == "fxgrid" && e.fxGridId == fx->id) attachedEffects.push_back(e.id);
            for (const auto& e : p.masterEffects)
                if (e.kind == "fxgrid" && e.fxGridId == fx->id) attachedEffects.push_back(e.id);
            p.automationLanes.erase(std::remove_if(p.automationLanes.begin(), p.automationLanes.end(),
                                                   [&](const AutomationLane& l) {
                                                       if (l.target != "fxgridParam" && l.target != "fxgridMacro") return false;
                                                       return std::find(attachedEffects.begin(), attachedEffects.end(), l.effectId) != attachedEffects.end();
                                                   }), p.automationLanes.end());
            Value j = instanceSummaryJson(p, *fx);
            j.set("loadedPresetId", Value::str(preset.presetId));
            return okOut(std::move(j));
        }
        if (trackId < 0) return errOut("VALIDATION_MISSING_FIELD", "trackId requerido para crear dispositivo desde preset (0=master)", "trackId");
        if (trackId > 0 && !p.findTrack(trackId)) return errOut("NOT_FOUND", "pista destino no encontrada", "trackId");
        if (p.fxGrids.size() >= kMaxFxGrids) return errOut("VALIDATION_OUT_OF_RANGE", "maximo de instancias FX Grid alcanzado", "fxGrids");
        std::string newId = nextFxGridId(p);
        FxGridInstance fx = instantiateFxGridPreset(preset, newId, nm.empty() ? preset.name : nm);
        if (auto e = validateFxOrFail(p, fx)) return *e;
        p.fxGrids.push_back(std::move(fx));
        if (auto e = attach(p.fxGrids.back(), trackId)) { p.fxGrids.pop_back(); return *e; }
        Value j = instanceSummaryJson(p, p.fxGrids.back());
        j.set("loadedPresetId", Value::str(preset.presetId));
        j.set("trackId", Value::integer(trackId));
        return okOut(std::move(j));
    }
    if (name == "fxgrid.remove") {
        std::string id;
        if (auto e = reqStr(params, "instanceId", id, err)) return errOut(err);
        if (!findFxGrid(p, id)) return errOut("NOT_FOUND", "dispositivo FX Grid no encontrado", "instanceId");
        std::vector<int64_t> removedEffects;
        for (auto& t : p.tracks) {
            for (const auto& e : t.effects) if (e.kind == "fxgrid" && e.fxGridId == id) removedEffects.push_back(e.id);
            t.effects.erase(std::remove_if(t.effects.begin(), t.effects.end(),
                                           [&](const EffectDef& e) { return e.kind == "fxgrid" && e.fxGridId == id; }),
                            t.effects.end());
        }
        for (const auto& e : p.masterEffects) if (e.kind == "fxgrid" && e.fxGridId == id) removedEffects.push_back(e.id);
        p.masterEffects.erase(std::remove_if(p.masterEffects.begin(), p.masterEffects.end(),
                                             [&](const EffectDef& e) { return e.kind == "fxgrid" && e.fxGridId == id; }),
                              p.masterEffects.end());
        p.automationLanes.erase(std::remove_if(p.automationLanes.begin(), p.automationLanes.end(),
                                               [&](const AutomationLane& l) {
                                                   if (l.target != "fxgridParam" && l.target != "fxgridMacro") return false;
                                                   return std::find(removedEffects.begin(), removedEffects.end(), l.effectId) != removedEffects.end();
                                               }),
                                 p.automationLanes.end());
        p.fxGrids.erase(std::remove_if(p.fxGrids.begin(), p.fxGrids.end(),
                                       [&](const FxGridInstance& fx) { return fx.id == id; }),
                        p.fxGrids.end());
        Value j = Value::object();
        j.set("removedInstanceId", Value::str(id));
        Value effs = Value::array();
        for (int64_t eid : removedEffects) effs.push(Value::integer(eid));
        j.set("removedEffectIds", std::move(effs));
        return okOut(std::move(j));
    }
    return errOut("UNSUPPORTED", "comando fxgrid no disponible: " + name);
}

} // namespace daw::core
