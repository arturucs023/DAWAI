#include "core/FxGridModel.hpp"
#include "core/Project.hpp"
#include "graph/FxNodes.hpp"
#include "graph/GraphSerialization.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace daw::core {
namespace {
using json::Value;

bool checkKeys(const Value& obj, const std::vector<std::string>& allowed, Error& err, const std::string& where) {
    if (!obj.isObject()) { err = validationError("PARSE_ERROR", where + " debe ser objeto"); return false; }
    for (const auto& kv : obj.asObject()) {
        if (std::find(allowed.begin(), allowed.end(), kv.first) == allowed.end()) {
            err = validationError("PARSE_ERROR", "campo desconocido '" + kv.first + "' en " + where, kv.first);
            return false;
        }
    }
    return true;
}
bool reqStr(const Value& obj, const char* key, std::string& out, Error& err, const std::string& where) {
    const Value* v = obj.find(key);
    if (!v) { err = validationError("VALIDATION_MISSING_FIELD", "falta " + std::string(key) + " en " + where, key); return false; }
    if (!v->isString()) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba texto: ") + key, key); return false; }
    out = v->asString();
    return true;
}
bool optStr(const Value& obj, const char* key, std::string& out, Error& err) {
    const Value* v = obj.find(key);
    if (!v) return true;
    if (!v->isString()) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba texto: ") + key, key); return false; }
    out = v->asString();
    return true;
}
bool optNum(const Value& obj, const char* key, double& out, Error& err) {
    const Value* v = obj.find(key);
    if (!v) return true;
    if (!v->isNumber()) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba numero: ") + key, key); return false; }
    out = v->asDouble();
    return true;
}
bool reqNum(const Value& obj, const char* key, double& out, Error& err) {
    if (!obj.find(key)) { err = validationError("VALIDATION_MISSING_FIELD", std::string("falta ") + key, key); return false; }
    return optNum(obj, key, out, err);
}
bool optBool(const Value& obj, const char* key, bool& out, Error& err) {
    const Value* v = obj.find(key);
    if (!v) return true;
    if (!v->isBool()) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba booleano: ") + key, key); return false; }
    out = v->asBool();
    return true;
}
void addIssue(FxGridValidationResult& r, const std::string& code, const std::string& msg,
              const std::string& fxId = {}, const std::string& nodeId = {}, const std::string& edgeId = {},
              const std::string& paramId = {}, const std::string& field = {}, Value details = Value::object()) {
    FxGridValidationIssue i;
    i.code = code;
    i.message = msg;
    i.instanceId = fxId;
    i.nodeId = nodeId;
    i.edgeId = edgeId;
    i.paramId = paramId;
    i.field = field;
    i.details = std::move(details);
    r.errors.push_back(std::move(i));
}

} // namespace

daw::graph::GraphDocument createDefaultFxGraph(const std::string& graphId, const std::string& name) {
    using namespace daw::graph;
    GraphDocument doc = createGraphDocument(graphId, name, GraphDomain::Fx);
    doc.graphId = graphId;
    doc.name = name;
    doc.processing.pdcEnabled = true;
    doc.processing.maxBlockFrames = 512;
    doc.processing.maxEventsPerBlock = 256;
    NodeInstance in;
    in.nodeId = "in";
    in.typeId = "fx.audio_input";
    in.typeVersion = 1;
    in.name = "Audio Input";
    doc.graph.nodes.push_back(in);
    NodeInstance out;
    out.nodeId = "out";
    out.typeId = "fx.audio_output";
    out.typeVersion = 1;
    out.name = "Audio Output";
    doc.graph.nodes.push_back(out);
    Connection c;
    c.edgeId = "route.in.out";
    c.from = {"in", "out"};
    c.to = {"out", "in"};
    doc.graph.connections.push_back(c);
    return doc;
}

FxGridInstance createDefaultFxGrid(const std::string& id, const std::string& name) {
    FxGridInstance fx;
    fx.schemaVersion = kFxGridSchemaVersion;
    fx.id = id;
    fx.name = name.empty() ? "FX Grid" : name;
    fx.graph = createDefaultFxGraph(id, fx.name);
    return fx;
}

FxMacro* findFxMacro(FxGridInstance& fx, const std::string& id) {
    for (auto& m : fx.macros) if (m.id == id) return &m;
    return nullptr;
}
const FxMacro* findFxMacro(const FxGridInstance& fx, const std::string& id) {
    for (const auto& m : fx.macros) if (m.id == id) return &m;
    return nullptr;
}
const FxGridInstance* findFxGrid(const Project& p, const std::string& id) {
    for (const auto& fx : p.fxGrids) if (fx.id == id) return &fx;
    return nullptr;
}
FxGridInstance* findFxGrid(Project& p, const std::string& id) {
    for (auto& fx : p.fxGrids) if (fx.id == id) return &fx;
    return nullptr;
}
std::string nextFxGridId(const Project& p) {
    for (int64_t n = 1;; ++n) {
        std::string id = "fxgrid." + std::to_string(n);
        if (!findFxGrid(p, id)) return id;
    }
}

std::string fxGridParameterKey(const std::string& nodeId, const std::string& paramId) {
    return nodeId + "/" + paramId;
}

Value fxMacrosToJson(const std::vector<FxMacro>& macros) {
    Value arr = Value::array();
    for (const auto& m : macros) {
        Value j = Value::object();
        j.set("id", Value::str(m.id));
        j.set("name", Value::str(m.name));
        j.set("value", Value::number(m.value));
        j.set("minValue", Value::number(m.minValue));
        j.set("maxValue", Value::number(m.maxValue));
        j.set("defaultValue", Value::number(m.defaultValue));
        Value maps = Value::array();
        for (const auto& mp : m.mappings) {
            Value mo = Value::object();
            mo.set("nodeId", Value::str(mp.nodeId));
            mo.set("paramId", Value::str(mp.paramId));
            mo.set("minValue", Value::number(mp.minValue));
            mo.set("maxValue", Value::number(mp.maxValue));
            mo.set("invert", Value::boolean(mp.invert));
            mo.set("curve", Value::number(mp.curve));
            maps.push(std::move(mo));
        }
        j.set("mappings", std::move(maps));
        arr.push(std::move(j));
    }
    return arr;
}

std::optional<Error> fxMacrosFromJson(const Value& arr, std::vector<FxMacro>& out) {
    Error err;
    if (!arr.isArray()) return validationError("PARSE_ERROR", "macros debe ser array", "macros");
    if (arr.asArray().size() > kMaxFxMacros) return validationError("VALIDATION_OUT_OF_RANGE", "demasiados macros", "macros");
    std::vector<FxMacro> macros;
    std::set<std::string> ids;
    for (const auto& mj : arr.asArray()) {
        if (!checkKeys(mj, {"id", "name", "value", "minValue", "maxValue", "defaultValue", "mappings"}, err, "fxMacro")) return err;
        FxMacro m;
        if (!reqStr(mj, "id", m.id, err, "fxMacro") || !reqStr(mj, "name", m.name, err, "fxMacro")) return err;
        if (!daw::graph::isValidIdentifier(m.id)) return validationError("PARSE_ERROR", "macro id invalido: " + m.id, "macros.id");
        if (!ids.insert(m.id).second) return validationError("PARSE_ERROR", "macro id duplicado: " + m.id, "macros.id");
        if (!optNum(mj, "minValue", m.minValue, err) || !optNum(mj, "maxValue", m.maxValue, err) ||
            !optNum(mj, "defaultValue", m.defaultValue, err)) return err;
        m.value = m.defaultValue;
        if (!optNum(mj, "value", m.value, err)) return err;
        if (!std::isfinite(m.minValue) || !std::isfinite(m.maxValue) || !std::isfinite(m.defaultValue) ||
            !std::isfinite(m.value))
            return validationError("PARSE_ERROR", "valor de macro no finito", "macros");
        const Value* maps = mj.find("mappings");
        if (maps) {
            if (!maps->isArray()) return validationError("PARSE_ERROR", "mappings debe ser array", "macros.mappings");
            if (maps->asArray().size() > kMaxFxMacroMappings) return validationError("VALIDATION_OUT_OF_RANGE", "demasiados mappings", "macros.mappings");
            for (const auto& mpj : maps->asArray()) {
                if (!checkKeys(mpj, {"nodeId", "paramId", "minValue", "maxValue", "invert", "curve"}, err, "fxMacroMapping")) return err;
                FxMacroMapping mp;
                if (!reqStr(mpj, "nodeId", mp.nodeId, err, "fxMacroMapping") ||
                    !reqStr(mpj, "paramId", mp.paramId, err, "fxMacroMapping")) return err;
                if (!optNum(mpj, "minValue", mp.minValue, err) || !optNum(mpj, "maxValue", mp.maxValue, err)) return err;
                if (!optBool(mpj, "invert", mp.invert, err)) return err;
                if (!optNum(mpj, "curve", mp.curve, err)) return err;
                if (!std::isfinite(mp.minValue) || !std::isfinite(mp.maxValue) || !std::isfinite(mp.curve) || mp.curve < 0.05 || mp.curve > 8.0)
                    return validationError("PARSE_ERROR", "mapping de macro invalido", "macros.mappings");
                m.mappings.push_back(std::move(mp));
            }
        }
        macros.push_back(std::move(m));
    }
    out = std::move(macros);
    return std::nullopt;
}

Value fxGridToJson(const FxGridInstance& fx) {
    Value j = Value::object();
    j.set("schemaVersion", Value::integer(fx.schemaVersion));
    j.set("id", Value::str(fx.id));
    j.set("name", Value::str(fx.name));
    if (!fx.presetId.empty()) j.set("presetId", Value::str(fx.presetId));
    j.set("bypass", Value::boolean(fx.bypass));
    j.set("graph", daw::graph::graphDocumentToJson(fx.graph));
    j.set("macros", fxMacrosToJson(fx.macros));
    j.set("metadata", fx.metadata);
    return j;
}

std::optional<Error> fxGridFromJson(const Value& j, FxGridInstance& out) {
    Error err;
    if (!checkKeys(j, {"schemaVersion", "id", "name", "presetId", "bypass", "graph", "macros", "metadata"}, err, "fxGrid"))
        return err;
    FxGridInstance fx;
    const Value* sv = j.find("schemaVersion");
    if (!sv || sv->type() != Value::Type::Int) return validationError("PARSE_ERROR", "falta fxGrid.schemaVersion", "schemaVersion");
    if (sv->asInt() != kFxGridSchemaVersion)
        return validationError("UNSUPPORTED", "fxGrid.schemaVersion no soportada: " + std::to_string(sv->asInt()), "schemaVersion");
    fx.schemaVersion = kFxGridSchemaVersion;
    if (!reqStr(j, "id", fx.id, err, "fxGrid") || !reqStr(j, "name", fx.name, err, "fxGrid")) return err;
    if (!daw::graph::isValidIdentifier(fx.id))
        return validationError("PARSE_ERROR", "fxGrid.id invalido: " + fx.id, "id");
    if (fx.name.empty() || fx.name.size() > 128)
        return validationError("PARSE_ERROR", "fxGrid.name invalido", "name");
    if (!optStr(j, "presetId", fx.presetId, err)) return err;
    if (fx.presetId.size() > 128) return validationError("PARSE_ERROR", "presetId demasiado largo", "presetId");
    if (!optBool(j, "bypass", fx.bypass, err)) return err;
    const Value* gj = j.find("graph");
    if (!gj || !gj->isObject()) return validationError("VALIDATION_MISSING_FIELD", "falta fxGrid.graph", "graph");
    std::vector<daw::graph::GraphError> gerrs;
    if (!daw::graph::graphDocumentFromJson(*gj, fx.graph, gerrs)) {
        std::string msg = gerrs.empty() ? "grafo FX invalido" : gerrs.front().message;
        std::string code = (!gerrs.empty() && gerrs.front().code == "GRAPH_UNSUPPORTED_SCHEMA") ? "UNSUPPORTED" : "PARSE_ERROR";
        return validationError(code, msg, "graph");
    }
    if (const Value* mj = j.find("macros")) {
        if (auto e = fxMacrosFromJson(*mj, fx.macros)) return e;
    }
    if (const Value* md = j.find("metadata")) {
        std::string why;
        if (!md->isObject() || !daw::graph::isMetadataJsonAllowed(*md, &why))
            return validationError("PARSE_ERROR", "metadata de fxGrid invalida: " + why, "metadata");
        fx.metadata = *md;
    }
    out = std::move(fx);
    return std::nullopt;
}

Value fxGridPresetToJson(const FxGridPreset& preset) {
    Value j = Value::object();
    j.set("schemaVersion", Value::integer(preset.schemaVersion));
    j.set("presetId", Value::str(preset.presetId));
    j.set("name", Value::str(preset.name));
    j.set("description", Value::str(preset.description));
    j.set("category", Value::str(preset.category));
    Value tags = Value::array();
    for (const auto& t : preset.tags) tags.push(Value::str(t));
    j.set("tags", std::move(tags));
    j.set("graph", daw::graph::graphDocumentToJson(preset.graph));
    j.set("macros", fxMacrosToJson(preset.macros));
    j.set("metadata", preset.metadata);
    j.set("dependencies", preset.dependencies);
    j.set("compatibility", preset.compatibility);
    return j;
}

std::optional<Error> fxGridPresetFromJson(const Value& j, FxGridPreset& out) {
    Error err;
    if (!checkKeys(j, {"schemaVersion", "presetId", "name", "description", "category", "tags", "graph",
                       "macros", "metadata", "dependencies", "compatibility"}, err, "fxGridPreset"))
        return err;
    const Value* sv = j.find("schemaVersion");
    if (!sv || sv->type() != Value::Type::Int) return validationError("PARSE_ERROR", "falta preset.schemaVersion", "schemaVersion");
    if (sv->asInt() != kFxGridPresetSchemaVersion)
        return validationError("UNSUPPORTED", "preset schemaVersion no soportada", "schemaVersion");
    FxGridPreset p;
    p.schemaVersion = kFxGridPresetSchemaVersion;
    if (!reqStr(j, "presetId", p.presetId, err, "fxGridPreset") || !reqStr(j, "name", p.name, err, "fxGridPreset")) return err;
    if (!daw::graph::isValidIdentifier(p.presetId))
        return validationError("PARSE_ERROR", "presetId invalido", "presetId");
    if (p.name.empty() || p.name.size() > 128) return validationError("PARSE_ERROR", "nombre de preset invalido", "name");
    if (!optStr(j, "description", p.description, err) || !optStr(j, "category", p.category, err)) return err;
    if (p.description.size() > 2048 || p.category.size() > 64)
        return validationError("PARSE_ERROR", "descripcion/categoria de preset demasiado largas", "description");
    if (const Value* tags = j.find("tags")) {
        if (!tags->isArray()) return validationError("PARSE_ERROR", "tags debe ser array", "tags");
        if (tags->asArray().size() > 32) return validationError("VALIDATION_OUT_OF_RANGE", "demasiados tags", "tags");
        for (const auto& tv : tags->asArray()) {
            if (!tv.isString() || tv.asString().size() > 64)
                return validationError("PARSE_ERROR", "tag invalido", "tags");
            p.tags.push_back(tv.asString());
        }
    }
    const Value* gj = j.find("graph");
    if (!gj || !gj->isObject()) return validationError("VALIDATION_MISSING_FIELD", "falta preset.graph", "graph");
    std::vector<daw::graph::GraphError> gerrs;
    if (!daw::graph::graphDocumentFromJson(*gj, p.graph, gerrs)) {
        std::string msg = gerrs.empty() ? "grafo de preset invalido" : gerrs.front().message;
        std::string code = (!gerrs.empty() && gerrs.front().code == "GRAPH_UNSUPPORTED_SCHEMA") ? "UNSUPPORTED" : "PARSE_ERROR";
        return validationError(code, msg, "graph");
    }
    if (const Value* mj = j.find("macros")) {
        if (auto e = fxMacrosFromJson(*mj, p.macros)) return e;
    }
    if (const Value* md = j.find("metadata")) {
        std::string why;
        if (!md->isObject() || !daw::graph::isMetadataJsonAllowed(*md, &why))
            return validationError("PARSE_ERROR", "metadata de preset invalida: " + why, "metadata");
        p.metadata = *md;
    }
    if (const Value* deps = j.find("dependencies")) {
        if (!deps->isArray()) return validationError("PARSE_ERROR", "dependencies debe ser array", "dependencies");
        if (deps->asArray().size() > 64) return validationError("VALIDATION_OUT_OF_RANGE", "demasiadas dependencies", "dependencies");
        for (const auto& dj : deps->asArray()) {
            if (!checkKeys(dj, {"type", "format", "path", "classId"}, err, "dependency")) return err;
            std::string type;
            if (!reqStr(dj, "type", type, err, "dependency")) return err;
            if (type != "plugin") return validationError("PARSE_ERROR", "dependency.type no soportado: " + type, "dependencies");
            std::string format, path, classId;
            if (!reqStr(dj, "format", format, err, "dependency") || !reqStr(dj, "path", path, err, "dependency")) return err;
            if (!optStr(dj, "classId", classId, err)) return err;
            if ((format != "vst3" && format != "clap") || path.size() > 1024)
                return validationError("PARSE_ERROR", "dependency de plugin invalida", "dependencies");
        }
        p.dependencies = *deps;
    }
    if (const Value* compat = j.find("compatibility")) {
        std::string why;
        if (!compat->isObject() || !daw::graph::isMetadataJsonAllowed(*compat, &why))
            return validationError("PARSE_ERROR", "compatibility invalida: " + why, "compatibility");
        p.compatibility = *compat;
    }
    out = std::move(p);
    return std::nullopt;
}

FxGridPreset makeFxGridPresetFromInstance(const FxGridInstance& fx, const std::string& presetId,
                                          const std::string& name, const std::string& description,
                                          const std::string& category) {
    FxGridPreset p;
    p.schemaVersion = kFxGridPresetSchemaVersion;
    p.presetId = presetId;
    p.name = name.empty() ? fx.name : name;
    p.description = description;
    p.category = category.empty() ? "Custom" : category;
    p.graph = fx.graph;
    p.macros = fx.macros;
    p.metadata = fx.metadata;
    p.dependencies = Value::array();
    for (const auto& n : fx.graph.graph.nodes) {
        if (n.typeId == "fx.plugin") {
            Value d = Value::object();
            d.set("type", Value::str("plugin"));
            const Value* fmt = n.state.find("pluginFormat");
            const Value* path = n.state.find("pluginPath");
            d.set("format", Value::str(fmt && fmt->isString() ? fmt->asString() : "clap"));
            d.set("path", Value::str(path && path->isString() ? path->asString() : ""));
            if (const Value* cid = n.state.find("pluginClassId"); cid && cid->isString())
                d.set("classId", Value::str(cid->asString()));
            p.dependencies.push(std::move(d));
        }
    }
    Value compat = Value::object();
    compat.set("minProjectFormat", Value::integer(kFormatVersion));
    compat.set("graphSchemaVersion", Value::integer(daw::graph::kGraphSchemaVersion));
    compat.set("fxGridSchemaVersion", Value::integer(kFxGridSchemaVersion));
    p.compatibility = std::move(compat);
    return p;
}

FxGridInstance instantiateFxGridPreset(const FxGridPreset& preset, const std::string& newId,
                                       const std::string& newName) {
    FxGridInstance fx;
    fx.schemaVersion = kFxGridSchemaVersion;
    fx.id = newId;
    fx.name = newName.empty() ? preset.name : newName;
    fx.presetId = preset.presetId;
    fx.graph = preset.graph;
    fx.graph.graphId = newId;
    fx.graph.name = fx.name;
    fx.graph.domain = daw::graph::GraphDomain::Fx;
    fx.macros = preset.macros;
    fx.metadata = preset.metadata;
    applyFxMacrosToGraph(fx);
    return fx;
}

void applyFxMacrosToGraph(FxGridInstance& fx) {
    daw::graph::NodeRegistry registry;
    for (const auto& macro : fx.macros) {
        const double span = macro.maxValue - macro.minValue;
        double t = span > 1e-12 ? (macro.value - macro.minValue) / span : 0.0;
        t = std::clamp(t, 0.0, 1.0);
        for (const auto& mp : macro.mappings) {
            daw::graph::NodeInstance* node = daw::graph::findNode(fx.graph.graph, mp.nodeId);
            if (!node) continue;
            const daw::graph::NodeDescriptor* desc = registry.find(node->typeId, node->typeVersion);
            if (!desc) continue;
            const daw::graph::ParamDescriptor* pd = desc->findParam(mp.paramId);
            if (!pd) continue;
            double shaped = mp.curve != 1.0 ? std::pow(std::max(0.0, t), mp.curve) : t;
            double value = mp.invert ? mp.maxValue - shaped * (mp.maxValue - mp.minValue)
                                     : mp.minValue + shaped * (mp.maxValue - mp.minValue);
            value = daw::graph::clampParamReal(*pd, value);
            daw::graph::ParamValue pv = daw::graph::paramValueFromReal(*pd, value);
            if (auto* existing = daw::graph::findNodeParameter(*node, mp.paramId)) *existing = std::move(pv);
            else node->parameters.emplace_back(mp.paramId, std::move(pv));
        }
    }
}

namespace {

void validateGraphAndMacros(const std::string& instanceId, const std::string& name,
                            const daw::graph::GraphDocument& graph, const std::vector<FxMacro>& macros,
                            const json::Value& metadata, int sampleRate, FxGridValidationResult& r) {
    if (!daw::graph::isValidIdentifier(instanceId))
        addIssue(r, "FXGRID_INVALID_ID", "id de instancia invalido", instanceId, {}, {}, {}, "id");
    if (name.empty() || name.size() > 128)
        addIssue(r, "FXGRID_INVALID_NAME", "nombre de dispositivo invalido", instanceId, {}, {}, {}, "name");
    std::string why;
    if (!metadata.isObject() || !daw::graph::isMetadataJsonAllowed(metadata, &why))
        addIssue(r, "FXGRID_INVALID_METADATA", "metadata invalida: " + why, instanceId, {}, {}, {}, "metadata");
    if (graph.schemaVersion != daw::graph::kGraphSchemaVersion)
        addIssue(r, "FXGRID_UNSUPPORTED_SCHEMA", "graph.schemaVersion no soportado", instanceId, {}, {}, {}, "graph.schemaVersion");
    if (graph.domain != daw::graph::GraphDomain::Fx)
        addIssue(r, "FXGRID_DOMAIN_MISMATCH", "el grafo de FX Grid debe tener domain=fx", instanceId, {}, {}, {}, "graph.domain");
    if (graph.graphId != instanceId)
        addIssue(r, "FXGRID_GRAPH_ID_MISMATCH", "graph.graphId debe coincidir con la instancia", instanceId, {}, {}, {}, "graph.graphId");
    if (graph.graph.nodes.empty())
        addIssue(r, "FXGRID_EMPTY_GRAPH", "el grafo FX no contiene nodos", instanceId, {}, {}, {}, "graph.nodes");
    int inputCount = 0, outputCount = 0;
    for (const auto& n : graph.graph.nodes) {
        if (n.typeId == "fx.audio_input" || n.typeId == "io.audio_input" || n.typeId == "io.audio_input_mono") ++inputCount;
        if (n.typeId == "fx.audio_output" || n.typeId == "io.audio_output") ++outputCount;
    }
    if (graph.graph.nodes.size() > 0) {
        if (inputCount == 0)
            addIssue(r, "FXGRID_MISSING_INPUT", "el grafo FX requiere al menos un nodo Audio Input", instanceId, {}, {}, {}, "graph.nodes");
        if (outputCount == 0)
            addIssue(r, "FXGRID_MISSING_OUTPUT", "el grafo FX requiere al menos un nodo Audio Output", instanceId, {}, {}, {}, "graph.nodes");
    }
    daw::graph::NodeRegistry registry;
    daw::graph::ValidationOptions opt;
    opt.sampleRate = sampleRate > 0 ? sampleRate : 48000;
    opt.maxBlockFrames = 512;
    opt.maxEventsPerBlock = 256;
    opt.maxMemoryBytes = 128u * 1024u * 1024u;
    auto vr = daw::graph::validateGraphDocument(graph, registry, opt);
    for (const auto& e : vr.errors) {
        FxGridValidationIssue i;
        i.code = e.code;
        i.message = e.message;
        i.instanceId = instanceId;
        i.nodeId = e.nodeId;
        i.edgeId = e.edgeId;
        i.paramId = e.paramId;
        i.field = !e.paramId.empty() ? e.paramId : (!e.portId.empty() ? e.portId : (!e.nodeId.empty() ? e.nodeId : "graph"));
        i.details = e.details;
        r.errors.push_back(std::move(i));
    }
    for (const auto& e : vr.warnings) {
        FxGridValidationIssue i;
        i.code = e.code; i.message = e.message; i.instanceId = instanceId;
        r.warnings.push_back(std::move(i));
    }
    // Validacion de dependencias de plugins.
    for (const auto& n : graph.graph.nodes) {
        if (n.typeId != "fx.plugin") continue;
        if (!n.state.isObject()) {
            addIssue(r, "FXGRID_PLUGIN_STATE_INVALID", "fx.plugin requiere state con pluginFormat/pluginPath", instanceId, n.nodeId, {}, {}, "state");
            continue;
        }
        for (const auto& kv : n.state.asObject()) {
            if (kv.first != "pluginFormat" && kv.first != "pluginPath" && kv.first != "pluginClassId" && kv.first != "pluginStateBase64")
                addIssue(r, "FXGRID_PLUGIN_STATE_INVALID", "campo de state no permitido en fx.plugin: " + kv.first, instanceId, n.nodeId, {}, {}, "state");
        }
        const Value* fmt = n.state.find("pluginFormat");
        const Value* path = n.state.find("pluginPath");
        if (!fmt || !fmt->isString() || (fmt->asString() != "vst3" && fmt->asString() != "clap"))
            addIssue(r, "FXGRID_PLUGIN_STATE_INVALID", "pluginFormat debe ser vst3|clap", instanceId, n.nodeId, {}, {}, "state");
        if (!path || !path->isString() || path->asString().empty() || path->asString().size() > 1024)
            addIssue(r, "FXGRID_PLUGIN_STATE_INVALID", "pluginPath requerido (1..1024 chars)", instanceId, n.nodeId, {}, {}, "state");
    }
    // Macros y mappings a parametros reales.
    if (macros.size() > kMaxFxMacros)
        addIssue(r, "FXGRID_LIMIT_MACROS", "demasiados macros", instanceId, {}, {}, {}, "macros");
    std::set<std::string> macroIds;
    for (const auto& m : macros) {
        if (!daw::graph::isValidIdentifier(m.id) || !macroIds.insert(m.id).second)
            addIssue(r, "FXGRID_INVALID_MACRO_ID", "macro id invalido o duplicado: " + m.id, instanceId, {}, {}, {}, "macros");
        if (m.name.empty() || m.name.size() > 64)
            addIssue(r, "FXGRID_INVALID_MACRO_NAME", "nombre de macro invalido", instanceId, {}, {}, {}, "macros");
        if (!std::isfinite(m.minValue) || !std::isfinite(m.maxValue) || !std::isfinite(m.defaultValue) ||
            !std::isfinite(m.value) || !(m.maxValue > m.minValue))
            addIssue(r, "FXGRID_INVALID_MACRO_RANGE", "rango de macro invalido", instanceId, {}, {}, {}, "macros");
        else if (m.value < m.minValue || m.value > m.maxValue || m.defaultValue < m.minValue || m.defaultValue > m.maxValue)
            addIssue(r, "FXGRID_MACRO_OUT_OF_RANGE", "valor/default de macro fuera de rango", instanceId, {}, {}, {}, "macros");
        std::set<std::string> mapped;
        for (const auto& mp : m.mappings) {
            const std::string key = mp.nodeId + "/" + mp.paramId;
            if (!mapped.insert(key).second)
                addIssue(r, "FXGRID_DUPLICATE_MAPPING", "mapping duplicado en macro " + m.id + ": " + key, instanceId, mp.nodeId, {}, mp.paramId, "mappings");
            const daw::graph::NodeInstance* node = daw::graph::findNode(graph.graph, mp.nodeId);
            if (!node) {
                addIssue(r, "FXGRID_MAPPING_NODE_NOT_FOUND", "macro referencia nodo inexistente: " + mp.nodeId, instanceId, mp.nodeId, {}, mp.paramId, "mappings");
                continue;
            }
            const daw::graph::NodeDescriptor* desc = registry.find(node->typeId, node->typeVersion);
            const daw::graph::ParamDescriptor* pd = desc ? desc->findParam(mp.paramId) : nullptr;
            if (!pd) {
                addIssue(r, "FXGRID_MAPPING_PARAM_NOT_FOUND", "macro referencia parametro inexistente: " + mp.paramId, instanceId, mp.nodeId, {}, mp.paramId, "mappings");
                continue;
            }
            if (pd->type != daw::graph::GraphParamType::Float && pd->type != daw::graph::GraphParamType::Integer) {
                addIssue(r, "FXGRID_MAPPING_UNSUPPORTED_PARAM", "macro solo puede controlar parametros Float/Integer: " + mp.paramId, instanceId, mp.nodeId, {}, mp.paramId, "mappings");
                continue;
            }
            if (pd->requiresRecompile)
                addIssue(r, "FXGRID_MAPPING_STRUCTURAL_PARAM", "macro no puede controlar un parametro estructural: " + mp.paramId, instanceId, mp.nodeId, {}, mp.paramId, "mappings");
            if (!std::isfinite(mp.minValue) || !std::isfinite(mp.maxValue) || !std::isfinite(mp.curve) ||
                mp.curve < 0.05 || mp.curve > 8.0 ||
                mp.minValue < pd->minValue || mp.minValue > pd->maxValue ||
                mp.maxValue < pd->minValue || mp.maxValue > pd->maxValue)
                addIssue(r, "FXGRID_INVALID_MAPPING", "mapping fuera del rango del parametro o curva invalida", instanceId, mp.nodeId, {}, mp.paramId, "mappings");
        }
    }
}
} // namespace

FxGridValidationResult validateFxGridInstance(const Project* project, const FxGridInstance& fx, int sampleRate) {
    FxGridValidationResult r;
    if (fx.schemaVersion != kFxGridSchemaVersion) {
        addIssue(r, "FXGRID_UNSUPPORTED_SCHEMA", "fxGrid.schemaVersion no soportada", fx.id, {}, {}, {}, "schemaVersion");
        return r;
    }
    (void)project;
    validateGraphAndMacros(fx.id, fx.name, fx.graph, fx.macros, fx.metadata, sampleRate, r);
    r.valid = r.errors.empty();
    return r;
}

FxGridValidationResult validateFxGridPreset(const FxGridPreset& preset, int sampleRate) {
    FxGridValidationResult r;
    if (preset.schemaVersion != kFxGridPresetSchemaVersion) {
        addIssue(r, "UNSUPPORTED", "preset.schemaVersion no soportada", preset.presetId, {}, {}, {}, "schemaVersion");
        return r;
    }
    if (!daw::graph::isValidIdentifier(preset.presetId))
        addIssue(r, "FXGRID_INVALID_ID", "presetId invalido", preset.presetId, {}, {}, {}, "presetId");
    if (preset.name.empty() || preset.name.size() > 128)
        addIssue(r, "FXGRID_INVALID_NAME", "nombre de preset invalido", preset.presetId, {}, {}, {}, "name");
    // Validar grafo/macros usando un id sintetico valido y graphId del preset.
    daw::graph::GraphDocument g = preset.graph;
    std::string hostId = g.graphId.empty() ? preset.presetId : g.graphId;
    g.domain = daw::graph::GraphDomain::Fx;
    validateGraphAndMacros(hostId, preset.name, g, preset.macros, preset.metadata, sampleRate, r);
    // Dependencias declaradas deben coincidir con plugins del grafo.
    for (const auto& dep : preset.dependencies.asArray()) {
        std::string fmt, path;
        if (const Value* f = dep.find("format"); f && f->isString()) fmt = f->asString();
        if (const Value* p = dep.find("path"); p && p->isString()) path = p->asString();
        if (fmt.empty() || path.empty())
            addIssue(r, "FXGRID_PLUGIN_DEPENDENCY_INVALID", "dependencia de plugin incompleta", preset.presetId, {}, {}, {}, "dependencies");
    }
    r.valid = r.errors.empty();
    return r;
}

bool fxGridIsAttached(const Project& p, const std::string& instanceId) {
    for (const auto& t : p.tracks)
        for (const auto& e : t.effects)
            if (e.kind == "fxgrid" && e.fxGridId == instanceId) return true;
    for (const auto& e : p.masterEffects)
        if (e.kind == "fxgrid" && e.fxGridId == instanceId) return true;
    return false;
}

FxGridValidationResult validateFxGrids(const Project& p) {
    FxGridValidationResult r;
    if (p.fxGrids.size() > kMaxFxGrids)
        addIssue(r, "FXGRID_LIMIT_INSTANCES", "demasiadas instancias FX Grid", {}, {}, {}, {}, "fxGrids");
    std::set<std::string> ids;
    for (const auto& fx : p.fxGrids) {
        if (!ids.insert(fx.id).second)
            addIssue(r, "FXGRID_DUPLICATE_ID", "id de FX Grid duplicado: " + fx.id, fx.id, {}, {}, {}, "fxGrids");
        auto vr = validateFxGridInstance(&p, fx, p.sampleRate > 0 ? p.sampleRate : 48000);
        for (auto& e : vr.errors) r.errors.push_back(std::move(e));
        for (auto& w : vr.warnings) r.warnings.push_back(std::move(w));
    }
    std::set<std::string> attached;
    auto checkEffects = [&](const std::vector<EffectDef>& defs, const std::string& where) {
        for (const auto& e : defs) {
            if (e.kind == "fxgrid") {
                if (e.fxGridId.empty())
                    addIssue(r, "FXGRID_DEVICE_REFERENCE_MISSING", "efecto fxgrid sin fxGridId en " + where, {}, {}, {}, {}, "fxGridId");
                else {
                    if (!findFxGrid(p, e.fxGridId))
                        addIssue(r, "FXGRID_INSTANCE_NOT_FOUND", "efecto fxgrid referencia instancia inexistente: " + e.fxGridId, e.fxGridId, {}, {}, {}, "fxGridId");
                    if (!attached.insert(e.fxGridId).second)
                        addIssue(r, "FXGRID_INSTANCE_ALREADY_ATTACHED", "instancia FX Grid adjuntada mas de una vez: " + e.fxGridId, e.fxGridId, {}, {}, {}, "fxGridId");
                }
            } else if (!e.fxGridId.empty()) {
                addIssue(r, "FXGRID_INVALID_FIELD", "solo kind=fxgrid puede tener fxGridId en " + where, {}, {}, {}, {}, "fxGridId");
            }
        }
    };
    checkEffects(p.masterEffects, "masterEffects");
    for (const auto& t : p.tracks) checkEffects(t.effects, "track " + std::to_string(t.id));
    r.valid = r.errors.empty();
    return r;
}

} // namespace daw::core
