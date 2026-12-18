#include "graph/GraphSerialization.hpp"
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace daw::graph {
namespace {

void addParseError(std::vector<GraphError>& errors, const std::string& code, const std::string& msg) {
    errors.push_back(makeGraphError(code, msg));
}

bool expectObject(const json::Value& v, const std::string& ctx, std::vector<GraphError>& errors) {
    if (v.isObject()) return true;
    addParseError(errors, "GRAPH_PARSE_ERROR", ctx + " debe ser un objeto JSON");
    return false;
}

bool checkAllowedKeys(const json::Value& obj, const std::set<std::string>& allowed, const std::string& ctx,
                      std::vector<GraphError>& errors) {
    bool ok = true;
    for (const auto& kv : obj.asObject()) {
        if (allowed.find(kv.first) == allowed.end()) {
            errors.push_back(makeGraphError("GRAPH_UNKNOWN_FIELD", "campo desconocido en " + ctx + ": '" + kv.first + "'"));
            ok = false;
        }
    }
    return ok;
}

bool readString(const json::Value& obj, const char* key, const std::string& ctx, bool required, std::string& out,
                std::vector<GraphError>& errors, size_t maxLen = 4096) {
    const json::Value* v = obj.find(key);
    if (!v) {
        if (required) {
            addParseError(errors, "GRAPH_PARSE_ERROR", "falta campo requerido " + ctx + "." + key);
            return false;
        }
        out.clear();
        return true;
    }
    if (!v->isString()) {
        addParseError(errors, "GRAPH_PARSE_ERROR", ctx + "." + key + " debe ser string");
        return false;
    }
    if (v->asString().size() > maxLen) {
        addParseError(errors, "GRAPH_LIMIT_STRING", ctx + "." + key + " excede longitud máxima");
        return false;
    }
    out = v->asString();
    return true;
}

bool readInt(const json::Value& obj, const char* key, const std::string& ctx, bool required, int64_t& out,
             std::vector<GraphError>& errors, bool* present = nullptr) {
    const json::Value* v = obj.find(key);
    if (present) *present = (v != nullptr);
    if (!v) {
        if (required) {
            addParseError(errors, "GRAPH_PARSE_ERROR", "falta campo requerido " + ctx + "." + key);
            return false;
        }
        return true;
    }
    if (v->type() != json::Value::Type::Int) {
        addParseError(errors, "GRAPH_PARSE_ERROR", ctx + "." + key + " debe ser entero");
        return false;
    }
    out = v->asInt();
    return true;
}

bool readDouble(const json::Value& obj, const char* key, const std::string& ctx, bool required, double& out,
                std::vector<GraphError>& errors) {
    const json::Value* v = obj.find(key);
    if (!v) {
        if (required) {
            addParseError(errors, "GRAPH_PARSE_ERROR", "falta campo requerido " + ctx + "." + key);
            return false;
        }
        return true;
    }
    if (!v->isNumber()) {
        addParseError(errors, "GRAPH_PARSE_ERROR", ctx + "." + key + " debe ser número");
        return false;
    }
    out = v->asDouble();
    if (!std::isfinite(out)) {
        addParseError(errors, "GRAPH_NON_FINITE_PARAMETER", ctx + "." + key + " no finito");
        return false;
    }
    return true;
}

bool readBool(const json::Value& obj, const char* key, const std::string& ctx, bool required, bool& out,
              std::vector<GraphError>& errors) {
    const json::Value* v = obj.find(key);
    if (!v) {
        if (required) {
            addParseError(errors, "GRAPH_PARSE_ERROR", "falta campo requerido " + ctx + "." + key);
            return false;
        }
        return true;
    }
    if (!v->isBool()) {
        addParseError(errors, "GRAPH_PARSE_ERROR", ctx + "." + key + " debe ser booleano");
        return false;
    }
    out = v->asBool();
    return true;
}

bool readMetadata(const json::Value& obj, const char* key, const std::string& ctx, json::Value& out,
                  std::vector<GraphError>& errors) {
    const json::Value* v = obj.find(key);
    if (!v) {
        out = json::Value::object();
        return true;
    }
    if (!v->isObject()) {
        addParseError(errors, "GRAPH_PARSE_ERROR", ctx + "." + key + " debe ser objeto JSON");
        return false;
    }
    if (!isMetadataJsonAllowed(*v)) {
        addParseError(errors, "GRAPH_METADATA_LIMIT", ctx + "." + key + " excede límites de metadata");
        return false;
    }
    out = *v;
    return true;
}

json::Value parseJsonEndpoint(const PortEndpoint& ep) {
    json::Value o = json::Value::object();
    o.set("nodeId", json::Value::str(ep.nodeId));
    o.set("portId", json::Value::str(ep.portId));
    return o;
}

bool parseEndpoint(const json::Value& v, const std::string& ctx, PortEndpoint& out, std::vector<GraphError>& errors) {
    if (!expectObject(v, ctx, errors)) return false;
    checkAllowedKeys(v, {"nodeId", "portId"}, ctx, errors);
    bool ok = readString(v, "nodeId", ctx, true, out.nodeId, errors, 128);
    ok = readString(v, "portId", ctx, true, out.portId, errors, 128) && ok;
    return ok;
}

bool parseParamValue(const json::Value& v, const std::string& ctx, ParamValue& out, std::vector<GraphError>& errors) {
    switch (v.type()) {
        case json::Value::Type::Double:
            if (!std::isfinite(v.asDouble())) {
                addParseError(errors, "GRAPH_NON_FINITE_PARAMETER", ctx + " no finito");
                return false;
            }
            out = v.asDouble();
            return true;
        case json::Value::Type::Int:
            out = static_cast<int64_t>(v.asInt());
            return true;
        case json::Value::Type::Bool:
            out = v.asBool();
            return true;
        case json::Value::Type::String:
            out = v.asString();
            return true;
        default:
            addParseError(errors, "GRAPH_PARSE_ERROR", ctx + " debe ser número, entero, booleano o string");
            return false;
    }
}

json::Value nodeToJson(const NodeInstance& n) {
    json::Value o = json::Value::object();
    o.set("nodeId", json::Value::str(n.nodeId));
    o.set("typeId", json::Value::str(n.typeId));
    o.set("typeVersion", json::Value::integer(n.typeVersion));
    o.set("name", json::Value::str(n.name));
    o.set("bypass", json::Value::boolean(n.bypass));
    json::Value params = json::Value::object();
    for (const auto& kv : n.parameters) params.set(kv.first, paramValueToJson(kv.second));
    o.set("parameters", std::move(params));
    o.set("state", n.state);
    o.set("metadata", n.metadata);
    return o;
}

bool nodeFromJson(const json::Value& v, const std::string& ctx, NodeInstance& n, std::vector<GraphError>& errors) {
    if (!expectObject(v, ctx, errors)) return false;
    checkAllowedKeys(v, {"nodeId", "typeId", "typeVersion", "name", "bypass", "parameters", "state", "metadata"}, ctx, errors);
    bool ok = true;
    ok = readString(v, "nodeId", ctx, true, n.nodeId, errors, 128) && ok;
    ok = readString(v, "typeId", ctx, true, n.typeId, errors, 256) && ok;
    int64_t ver = 1;
    if (v.find("typeVersion")) {
        if (readInt(v, "typeVersion", ctx, true, ver, errors)) n.typeVersion = static_cast<int>(ver);
        else ok = false;
    } else {
        n.typeVersion = 1;
    }
    ok = readString(v, "name", ctx, false, n.name, errors, 256) && ok;
    ok = readBool(v, "bypass", ctx, false, n.bypass, errors) && ok;
    n.parameters.clear();
    const json::Value* params = v.find("parameters");
    if (params) {
        if (!expectObject(*params, ctx + ".parameters", errors)) {
            ok = false;
        } else {
            std::set<std::string> seen;
            for (const auto& kv : params->asObject()) {
                if (!seen.insert(kv.first).second) {
                    addParseError(errors, "GRAPH_DUPLICATE_ID", "parámetro duplicado en " + ctx + ": " + kv.first);
                    ok = false;
                    continue;
                }
                if (kv.first.empty() || kv.first.size() > 80) {
                    addParseError(errors, "GRAPH_INVALID_ID", "id de parámetro inválido en " + ctx);
                    ok = false;
                    continue;
                }
                ParamValue pv;
                if (parseParamValue(kv.second, ctx + ".parameters." + kv.first, pv, errors)) {
                    n.parameters.emplace_back(kv.first, std::move(pv));
                } else {
                    ok = false;
                }
            }
        }
    }
    ok = readMetadata(v, "state", ctx, n.state, errors) && ok;
    ok = readMetadata(v, "metadata", ctx, n.metadata, errors) && ok;
    return ok;
}

json::Value connectionToJson(const Connection& c) {
    json::Value o = json::Value::object();
    o.set("edgeId", json::Value::str(c.edgeId));
    o.set("from", parseJsonEndpoint(c.from));
    o.set("to", parseJsonEndpoint(c.to));
    o.set("feedback", json::Value::boolean(c.feedback));
    o.set("feedbackGain", json::Value::number(c.feedbackGain));
    o.set("metadata", c.metadata);
    return o;
}

bool connectionFromJson(const json::Value& v, const std::string& ctx, Connection& c, std::vector<GraphError>& errors) {
    if (!expectObject(v, ctx, errors)) return false;
    checkAllowedKeys(v, {"edgeId", "from", "to", "feedback", "feedbackGain", "metadata"}, ctx, errors);
    bool ok = true;
    ok = readString(v, "edgeId", ctx, true, c.edgeId, errors, 128) && ok;
    const json::Value* from = v.find("from");
    const json::Value* to = v.find("to");
    if (!from) { addParseError(errors, "GRAPH_PARSE_ERROR", "falta " + ctx + ".from"); ok = false; }
    else if (!parseEndpoint(*from, ctx + ".from", c.from, errors)) ok = false;
    if (!to) { addParseError(errors, "GRAPH_PARSE_ERROR", "falta " + ctx + ".to"); ok = false; }
    else if (!parseEndpoint(*to, ctx + ".to", c.to, errors)) ok = false;
    ok = readBool(v, "feedback", ctx, false, c.feedback, errors) && ok;
    if (v.find("feedbackGain")) {
        ok = readDouble(v, "feedbackGain", ctx, true, c.feedbackGain, errors) && ok;
    } else {
        c.feedbackGain = 1.0;
    }
    ok = readMetadata(v, "metadata", ctx, c.metadata, errors) && ok;
    return ok;
}

json::Value automationToJson(const std::vector<AutomationLane>& lanes) {
    json::Value arr = json::Value::array();
    for (const auto& l : lanes) {
        json::Value lo = json::Value::object();
        lo.set("laneId", json::Value::str(l.laneId));
        lo.set("nodeId", json::Value::str(l.nodeId));
        lo.set("paramId", json::Value::str(l.paramId));
        json::Value pts = json::Value::array();
        for (const auto& p : l.points) {
            json::Value po = json::Value::object();
            po.set("timeMs", json::Value::number(p.timeMs));
            po.set("value", json::Value::number(p.value));
            po.set("curve", json::Value::str(p.curve));
            pts.push(std::move(po));
        }
        lo.set("points", std::move(pts));
        arr.push(std::move(lo));
    }
    return arr;
}

bool automationFromJson(const json::Value& arr, const std::string& ctx, std::vector<AutomationLane>& lanes,
                        std::vector<GraphError>& errors) {
    if (!arr.isArray()) {
        addParseError(errors, "GRAPH_PARSE_ERROR", ctx + " debe ser array");
        return false;
    }
    if (arr.asArray().size() > 4096) {
        addParseError(errors, "GRAPH_LIMIT_CONNECTIONS", ctx + " excede tamaño máximo");
        return false;
    }
    bool ok = true;
    lanes.clear();
    size_t idx = 0;
    for (const auto& v : arr.asArray()) {
        const std::string lctx = ctx + "[" + std::to_string(idx++) + "]";
        if (!expectObject(v, lctx, errors)) { ok = false; continue; }
        checkAllowedKeys(v, {"laneId", "nodeId", "paramId", "points"}, lctx, errors);
        AutomationLane lane;
        ok = readString(v, "laneId", lctx, true, lane.laneId, errors, 128) && ok;
        ok = readString(v, "nodeId", lctx, true, lane.nodeId, errors, 128) && ok;
        ok = readString(v, "paramId", lctx, true, lane.paramId, errors, 128) && ok;
        const json::Value* pts = v.find("points");
        if (!pts || !pts->isArray()) {
            addParseError(errors, "GRAPH_PARSE_ERROR", "falta " + lctx + ".points (array)");
            ok = false;
        } else {
            if (pts->asArray().size() > 65536) {
                addParseError(errors, "GRAPH_LIMIT_EVENTS", lctx + ".points excede tamaño máximo");
                ok = false;
            }
            size_t pidx = 0;
            for (const auto& pv : pts->asArray()) {
                const std::string pctx = lctx + ".points[" + std::to_string(pidx++) + "]";
                if (!expectObject(pv, pctx, errors)) { ok = false; continue; }
                checkAllowedKeys(pv, {"timeMs", "value", "curve"}, pctx, errors);
                AutomationPoint pt;
                ok = readDouble(pv, "timeMs", pctx, true, pt.timeMs, errors) && ok;
                ok = readDouble(pv, "value", pctx, true, pt.value, errors) && ok;
                if (pv.find("curve")) ok = readString(pv, "curve", pctx, true, pt.curve, errors, 32) && ok;
                else pt.curve = "linear";
                lane.points.push_back(std::move(pt));
            }
        }
        lanes.push_back(std::move(lane));
    }
    return ok;
}

json::Value definitionToJson(const GraphDefinition& g, bool includeAutomation = true) {
    json::Value o = json::Value::object();
    json::Value nodes = json::Value::array();
    for (const auto& n : g.nodes) nodes.push(nodeToJson(n));
    o.set("nodes", std::move(nodes));
    json::Value conns = json::Value::array();
    for (const auto& c : g.connections) conns.push(connectionToJson(c));
    o.set("connections", std::move(conns));
    if (includeAutomation) o.set("automation", automationToJson(g.automation));
    return o;
}

bool definitionFromJson(const json::Value& v, const std::string& ctx, GraphDefinition& g, bool allowAutomation,
                        std::vector<GraphError>& errors) {
    if (!expectObject(v, ctx, errors)) return false;
    if (allowAutomation) checkAllowedKeys(v, {"nodes", "connections", "automation"}, ctx, errors);
    else checkAllowedKeys(v, {"nodes", "connections"}, ctx, errors);
    bool ok = true;
    g = GraphDefinition{};
    const json::Value* nodes = v.find("nodes");
    if (!nodes || !nodes->isArray()) {
        addParseError(errors, "GRAPH_PARSE_ERROR", "falta " + ctx + ".nodes (array)");
        return false;
    }
    if (nodes->asArray().size() > static_cast<size_t>(kMaxGraphNodes) * 2) {
        addParseError(errors, "GRAPH_LIMIT_NODES", ctx + ".nodes excede tamaño máximo del parser");
        return false;
    }
    size_t i = 0;
    for (const auto& nv : nodes->asArray()) {
        NodeInstance n;
        if (nodeFromJson(nv, ctx + ".nodes[" + std::to_string(i++) + "]", n, errors)) g.nodes.push_back(std::move(n));
        else ok = false;
    }
    const json::Value* conns = v.find("connections");
    if (!conns || !conns->isArray()) {
        addParseError(errors, "GRAPH_PARSE_ERROR", "falta " + ctx + ".connections (array)");
        return false;
    }
    if (conns->asArray().size() > static_cast<size_t>(kMaxGraphConnections) * 2) {
        addParseError(errors, "GRAPH_LIMIT_CONNECTIONS", ctx + ".connections excede tamaño máximo del parser");
        return false;
    }
    i = 0;
    for (const auto& cv : conns->asArray()) {
        Connection c;
        if (connectionFromJson(cv, ctx + ".connections[" + std::to_string(i++) + "]", c, errors)) g.connections.push_back(std::move(c));
        else ok = false;
    }
    if (allowAutomation && v.find("automation")) {
        ok = automationFromJson(*v.find("automation"), ctx + ".automation", g.automation, errors) && ok;
    }
    return ok;
}

bool readPublicPorts(const json::Value& v, const std::string& key, const std::string& ctx,
                     std::vector<SubgraphPublicPort>& out, std::vector<GraphError>& errors) {
    const json::Value* arr = v.find(key);
    if (!arr) return true;
    if (!arr->isArray()) {
        addParseError(errors, "GRAPH_PARSE_ERROR", ctx + "." + key + " debe ser array");
        return false;
    }
    bool ok = true;
    size_t i = 0;
    for (const auto& pv : arr->asArray()) {
        const std::string pctx = ctx + "." + key + "[" + std::to_string(i++) + "]";
        if (!expectObject(pv, pctx, errors)) { ok = false; continue; }
        checkAllowedKeys(pv, {"portId", "name", "innerNodeId", "innerPortId"}, pctx, errors);
        SubgraphPublicPort p;
        ok = readString(pv, "portId", pctx, true, p.portId, errors, 128) && ok;
        ok = readString(pv, "name", pctx, false, p.name, errors, 256) && ok;
        ok = readString(pv, "innerNodeId", pctx, true, p.innerNodeId, errors, 128) && ok;
        ok = readString(pv, "innerPortId", pctx, true, p.innerPortId, errors, 128) && ok;
        out.push_back(std::move(p));
    }
    return ok;
}

json::Value publicPortsToJson(const std::vector<SubgraphPublicPort>& ports) {
    json::Value arr = json::Value::array();
    for (const auto& p : ports) {
        json::Value o = json::Value::object();
        o.set("portId", json::Value::str(p.portId));
        o.set("name", json::Value::str(p.name));
        o.set("innerNodeId", json::Value::str(p.innerNodeId));
        o.set("innerPortId", json::Value::str(p.innerPortId));
        arr.push(std::move(o));
    }
    return arr;
}

json::Value exposedParamsToJson(const std::vector<SubgraphExposedParameter>& params) {
    json::Value arr = json::Value::array();
    for (const auto& p : params) {
        json::Value o = json::Value::object();
        o.set("paramId", json::Value::str(p.paramId));
        o.set("name", json::Value::str(p.name));
        o.set("innerNodeId", json::Value::str(p.innerNodeId));
        o.set("innerParameterId", json::Value::str(p.innerParameterId));
        arr.push(std::move(o));
    }
    return arr;
}

bool readExposedParams(const json::Value& v, const std::string& ctx, std::vector<SubgraphExposedParameter>& out,
                       std::vector<GraphError>& errors) {
    const json::Value* arr = v.find("exposedParameters");
    if (!arr) return true;
    if (!arr->isArray()) {
        addParseError(errors, "GRAPH_PARSE_ERROR", ctx + ".exposedParameters debe ser array");
        return false;
    }
    bool ok = true;
    size_t i = 0;
    for (const auto& pv : arr->asArray()) {
        const std::string pctx = ctx + ".exposedParameters[" + std::to_string(i++) + "]";
        if (!expectObject(pv, pctx, errors)) { ok = false; continue; }
        checkAllowedKeys(pv, {"paramId", "name", "innerNodeId", "innerParameterId"}, pctx, errors);
        SubgraphExposedParameter p;
        ok = readString(pv, "paramId", pctx, true, p.paramId, errors, 128) && ok;
        ok = readString(pv, "name", pctx, false, p.name, errors, 256) && ok;
        ok = readString(pv, "innerNodeId", pctx, true, p.innerNodeId, errors, 128) && ok;
        ok = readString(pv, "innerParameterId", pctx, true, p.innerParameterId, errors, 128) && ok;
        out.push_back(std::move(p));
    }
    return ok;
}

json::Value subgraphToJson(const SubgraphDefinition& s) {
    json::Value o = json::Value::object();
    o.set("subgraphId", json::Value::str(s.subgraphId));
    o.set("subgraphVersion", json::Value::integer(s.subgraphVersion));
    o.set("name", json::Value::str(s.name));
    o.set("description", json::Value::str(s.description));
    o.set("metadata", s.metadata);
    o.set("graph", definitionToJson(s.graph, true));
    o.set("publicInputs", publicPortsToJson(s.publicInputs));
    o.set("publicOutputs", publicPortsToJson(s.publicOutputs));
    o.set("exposedParameters", exposedParamsToJson(s.exposedParameters));
    return o;
}

bool subgraphFromJson(const json::Value& v, const std::string& ctx, SubgraphDefinition& s,
                      std::vector<GraphError>& errors) {
    if (!expectObject(v, ctx, errors)) return false;
    checkAllowedKeys(v, {"subgraphId", "subgraphVersion", "name", "description", "metadata", "graph", "publicInputs",
                         "publicOutputs", "exposedParameters"}, ctx, errors);
    bool ok = true;
    ok = readString(v, "subgraphId", ctx, true, s.subgraphId, errors, 128) && ok;
    int64_t ver = 1;
    if (v.find("subgraphVersion")) {
        if (readInt(v, "subgraphVersion", ctx, true, ver, errors)) s.subgraphVersion = static_cast<int>(ver);
        else ok = false;
    }
    ok = readString(v, "name", ctx, false, s.name, errors, 256) && ok;
    ok = readString(v, "description", ctx, false, s.description, errors, 2048) && ok;
    ok = readMetadata(v, "metadata", ctx, s.metadata, errors) && ok;
    const json::Value* g = v.find("graph");
    if (!g) { addParseError(errors, "GRAPH_PARSE_ERROR", "falta " + ctx + ".graph"); ok = false; }
    else ok = definitionFromJson(*g, ctx + ".graph", s.graph, true, errors) && ok;
    ok = readPublicPorts(v, "publicInputs", ctx, s.publicInputs, errors) && ok;
    ok = readPublicPorts(v, "publicOutputs", ctx, s.publicOutputs, errors) && ok;
    ok = readExposedParams(v, ctx, s.exposedParameters, errors) && ok;
    return ok;
}

bool readFileLimited(const std::string& path, size_t maxBytes, std::string& out, std::vector<GraphError>& errors) {
    std::error_code ec;
    const auto p = std::filesystem::path(path);
    if (!std::filesystem::exists(p, ec)) {
        addParseError(errors, "GRAPH_IO_ERROR", "archivo inexistente: " + path);
        return false;
    }
    const auto sz = std::filesystem::file_size(p, ec);
    if (ec) {
        addParseError(errors, "GRAPH_IO_ERROR", "no se pudo leer tamaño de archivo: " + path);
        return false;
    }
    if (sz > maxBytes) {
        addParseError(errors, "GRAPH_FILE_TOO_LARGE", "archivo excede el límite de bytes: " + path);
        return false;
    }
    std::ifstream in(p, std::ios::binary);
    if (!in) {
        addParseError(errors, "GRAPH_IO_ERROR", "no se pudo abrir archivo: " + path);
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (out.size() > maxBytes) {
        addParseError(errors, "GRAPH_FILE_TOO_LARGE", "archivo excede el límite de bytes: " + path);
        return false;
    }
    return true;
}

bool writeFileLimited(const std::string& path, const std::string& text, size_t maxBytes,
                      std::vector<GraphError>& errors) {
    if (text.size() > maxBytes) {
        addParseError(errors, "GRAPH_FILE_TOO_LARGE", "contenido serializado excede el límite de bytes");
        return false;
    }
    std::ofstream out(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
    if (!out) {
        addParseError(errors, "GRAPH_IO_ERROR", "no se pudo abrir archivo para escritura: " + path);
        return false;
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.flush();
    if (!out.good()) {
        addParseError(errors, "GRAPH_IO_ERROR", "error de escritura en: " + path);
        return false;
    }
    return true;
}

} // namespace

bool migrateGraphJson(json::Value& root, std::vector<GraphError>& errors) {
    if (!root.isObject()) {
        addParseError(errors, "GRAPH_PARSE_ERROR", "documento de grafo debe ser objeto JSON");
        return false;
    }
    const json::Value* sv = root.find("schemaVersion");
    if (!sv || sv->type() != json::Value::Type::Int) {
        addParseError(errors, "GRAPH_UNSUPPORTED_SCHEMA", "schemaVersion ausente o no entero");
        return false;
    }
    const int version = static_cast<int>(sv->asInt());
    if (version != kGraphSchemaVersion) {
        addParseError(errors, "GRAPH_UNSUPPORTED_SCHEMA",
                      "schemaVersion de grafo no soportado: " + std::to_string(version));
        return false;
    }
    // Futuras migraciones puras vN->vN+1 se encadenarán aquí antes de validar.
    return true;
}

json::Value graphDocumentToJson(const GraphDocument& doc) {
    json::Value root = json::Value::object();
    root.set("schemaVersion", json::Value::integer(doc.schemaVersion));
    root.set("graphId", json::Value::str(doc.graphId));
    root.set("name", json::Value::str(doc.name));
    root.set("graphVersion", json::Value::integer(doc.graphVersion));
    root.set("domain", json::Value::str(toString(doc.domain)));
    json::Value proc = json::Value::object();
    proc.set("pdcEnabled", json::Value::boolean(doc.processing.pdcEnabled));
    proc.set("maxBlockFrames", json::Value::integer(doc.processing.maxBlockFrames));
    proc.set("maxEventsPerBlock", json::Value::integer(doc.processing.maxEventsPerBlock));
    root.set("processing", std::move(proc));
    json::Value nodes = json::Value::array();
    for (const auto& n : doc.graph.nodes) nodes.push(nodeToJson(n));
    root.set("nodes", std::move(nodes));
    json::Value conns = json::Value::array();
    for (const auto& c : doc.graph.connections) conns.push(connectionToJson(c));
    root.set("connections", std::move(conns));
    root.set("automation", automationToJson(doc.graph.automation));
    json::Value subs = json::Value::array();
    for (const auto& s : doc.subgraphs) subs.push(subgraphToJson(s));
    root.set("subgraphs", std::move(subs));
    json::Value resources = json::Value::array();
    for (const auto& r : doc.resources) {
        json::Value ro = json::Value::object();
        ro.set("resourceId", json::Value::str(r.resourceId));
        ro.set("kind", json::Value::str(r.kind));
        ro.set("uri", json::Value::str(r.uri));
        ro.set("authorized", json::Value::boolean(r.authorized));
        resources.push(std::move(ro));
    }
    root.set("resources", std::move(resources));
    root.set("metadata", doc.metadata);
    return root;
}

std::string serializeGraphDocument(const GraphDocument& doc, bool pretty) {
    return json::stringify(graphDocumentToJson(doc), pretty);
}

bool graphDocumentFromJson(const json::Value& root, GraphDocument& out, std::vector<GraphError>& errors) {
    if (!expectObject(root, "graph", errors)) return false;
    // migrateGraphJson requiere copia no-const; validamos versión directamente aquí.
    const json::Value* sv = root.find("schemaVersion");
    if (!sv || sv->type() != json::Value::Type::Int) {
        addParseError(errors, "GRAPH_UNSUPPORTED_SCHEMA", "schemaVersion ausente o no entero");
        return false;
    }
    if (sv->asInt() != kGraphSchemaVersion) {
        addParseError(errors, "GRAPH_UNSUPPORTED_SCHEMA", "schemaVersion de grafo no soportado");
        return false;
    }
    checkAllowedKeys(root, {"schemaVersion", "graphId", "name", "graphVersion", "domain", "processing", "nodes",
                            "connections", "automation", "subgraphs", "resources", "metadata"}, "graph", errors);
    GraphDocument doc;
    doc.schemaVersion = kGraphSchemaVersion;
    bool ok = true;
    ok = readString(root, "graphId", "graph", true, doc.graphId, errors, 128) && ok;
    ok = readString(root, "name", "graph", false, doc.name, errors, 256) && ok;
    int64_t gv = 1;
    if (root.find("graphVersion")) {
        if (readInt(root, "graphVersion", "graph", true, gv, errors)) doc.graphVersion = static_cast<int>(gv);
        else ok = false;
    }
    std::string domStr = "generic";
    ok = readString(root, "domain", "graph", false, domStr, errors, 32) && ok;
    auto dom = parseGraphDomain(domStr);
    if (!dom) {
        addParseError(errors, "GRAPH_PARSE_ERROR", "domain inválido: " + domStr);
        ok = false;
    } else {
        doc.domain = *dom;
    }
    const json::Value* proc = root.find("processing");
    if (proc) {
        if (!expectObject(*proc, "graph.processing", errors)) {
            ok = false;
        } else {
            checkAllowedKeys(*proc, {"pdcEnabled", "maxBlockFrames", "maxEventsPerBlock"}, "graph.processing", errors);
            ok = readBool(*proc, "pdcEnabled", "graph.processing", false, doc.processing.pdcEnabled, errors) && ok;
            int64_t mb = doc.processing.maxBlockFrames, me = doc.processing.maxEventsPerBlock;
            if (readInt(*proc, "maxBlockFrames", "graph.processing", false, mb, errors)) doc.processing.maxBlockFrames = static_cast<int>(mb);
            else ok = false;
            if (readInt(*proc, "maxEventsPerBlock", "graph.processing", false, me, errors)) doc.processing.maxEventsPerBlock = static_cast<int>(me);
            else ok = false;
        }
    }
    GraphDefinition def;
    // nodes/connections/automation se leen del propio root (no existe subobjeto graph).
    GraphDefinition wrapper;
    json::Value wrapperVal = json::Value::object();
    if (const json::Value* n = root.find("nodes")) wrapperVal.set("nodes", *n);
    else wrapperVal.set("nodes", json::Value::array());
    if (const json::Value* c = root.find("connections")) wrapperVal.set("connections", *c);
    else wrapperVal.set("connections", json::Value::array());
    if (const json::Value* a = root.find("automation")) wrapperVal.set("automation", *a);
    ok = definitionFromJson(wrapperVal, "graph", def, true, errors) && ok;
    doc.graph = std::move(def);
    const json::Value* subs = root.find("subgraphs");
    if (subs) {
        if (!subs->isArray()) {
            addParseError(errors, "GRAPH_PARSE_ERROR", "graph.subgraphs debe ser array");
            ok = false;
        } else if (subs->asArray().size() > static_cast<size_t>(kMaxGraphSubgraphs) * 2) {
            addParseError(errors, "GRAPH_LIMIT_SUBGRAPHS", "graph.subgraphs excede tamaño máximo");
            ok = false;
        } else {
            size_t i = 0;
            for (const auto& sv2 : subs->asArray()) {
                SubgraphDefinition s;
                if (subgraphFromJson(sv2, "graph.subgraphs[" + std::to_string(i++) + "]", s, errors)) doc.subgraphs.push_back(std::move(s));
                else ok = false;
            }
        }
    }
    const json::Value* resources = root.find("resources");
    if (resources) {
        if (!resources->isArray()) {
            addParseError(errors, "GRAPH_PARSE_ERROR", "graph.resources debe ser array");
            ok = false;
        } else if (resources->asArray().size() > 2048) {
            addParseError(errors, "GRAPH_LIMIT_RESOURCES", "graph.resources excede tamaño máximo");
            ok = false;
        } else {
            size_t i = 0;
            for (const auto& rv : resources->asArray()) {
                const std::string rctx = "graph.resources[" + std::to_string(i++) + "]";
                if (!expectObject(rv, rctx, errors)) { ok = false; continue; }
                checkAllowedKeys(rv, {"resourceId", "kind", "uri", "authorized"}, rctx, errors);
                ResourceRef r;
                ok = readString(rv, "resourceId", rctx, true, r.resourceId, errors, 128) && ok;
                ok = readString(rv, "kind", rctx, true, r.kind, errors, 128) && ok;
                ok = readString(rv, "uri", rctx, true, r.uri, errors, 2048) && ok;
                ok = readBool(rv, "authorized", rctx, false, r.authorized, errors) && ok;
                doc.resources.push_back(std::move(r));
            }
        }
    }
    ok = readMetadata(root, "metadata", "graph", doc.metadata, errors) && ok;
    if (ok) out = std::move(doc);
    else out = std::move(doc);
    return ok && errors.empty();
}

bool saveGraphDocumentToFile(const std::string& path, const GraphDocument& doc, bool pretty,
                             std::vector<GraphError>& errors, size_t maxBytes) {
    const std::string text = serializeGraphDocument(doc, pretty);
    return writeFileLimited(path, text, maxBytes, errors);
}

GraphLoadResult loadGraphDocumentFromString(const std::string& text, const NodeRegistry& registry,
                                            const ValidationOptions& options, size_t maxBytes) {
    GraphLoadResult result;
    if (text.size() > maxBytes) {
        addParseError(result.validation.errors, "GRAPH_FILE_TOO_LARGE", "contenido excede límite de bytes");
        return result;
    }
    auto parsed = json::parse(text);
    if (!parsed.value) {
        addParseError(result.validation.errors, "GRAPH_PARSE_ERROR",
                      "JSON inválido en posición " + std::to_string(parsed.errorPos) + ": " + parsed.error);
        return result;
    }
    GraphDocument doc;
    std::vector<GraphError> perrors;
    if (!graphDocumentFromJson(*parsed.value, doc, perrors)) {
        result.validation.errors = std::move(perrors);
        return result;
    }
    result.document = std::move(doc);
    result.validation = validateGraphDocument(result.document, registry, options);
    result.ok = result.validation.valid;
    return result;
}

GraphLoadResult loadGraphDocument(const json::Value& root, const NodeRegistry& registry,
                                  const ValidationOptions& options) {
    GraphLoadResult result;
    GraphDocument doc;
    std::vector<GraphError> perrors;
    if (!graphDocumentFromJson(root, doc, perrors)) {
        result.validation.errors = std::move(perrors);
        return result;
    }
    result.document = std::move(doc);
    result.validation = validateGraphDocument(result.document, registry, options);
    result.ok = result.validation.valid;
    return result;
}

GraphLoadResult loadGraphDocumentFromFile(const std::string& path, const NodeRegistry& registry,
                                          const ValidationOptions& options, size_t maxBytes) {
    GraphLoadResult result;
    std::string text;
    std::vector<GraphError> ioErrors;
    if (!readFileLimited(path, maxBytes, text, ioErrors)) {
        result.validation.errors = std::move(ioErrors);
        return result;
    }
    return loadGraphDocumentFromString(text, registry, options, maxBytes);
}

GraphPreset makePresetFromGraph(const GraphDocument& graph, const std::string& presetId, const std::string& name,
                                const std::string& description) {
    GraphPreset p;
    p.schemaVersion = kGraphPresetSchemaVersion;
    p.presetId = presetId;
    p.name = name;
    p.description = description;
    p.graph = graph;
    p.metadata = json::Value::object();
    return p;
}

GraphDocument instantiatePreset(const GraphPreset& preset, const std::string& graphId, const std::string& name) {
    GraphDocument doc = preset.graph;
    doc.graphId = graphId;
    doc.name = name;
    return doc;
}

json::Value graphPresetToJson(const GraphPreset& preset) {
    json::Value root = json::Value::object();
    root.set("schemaVersion", json::Value::integer(preset.schemaVersion));
    root.set("presetId", json::Value::str(preset.presetId));
    root.set("name", json::Value::str(preset.name));
    root.set("description", json::Value::str(preset.description));
    root.set("metadata", preset.metadata);
    root.set("graph", graphDocumentToJson(preset.graph));
    return root;
}

bool graphPresetFromJson(const json::Value& root, GraphPreset& out, std::vector<GraphError>& errors) {
    if (!expectObject(root, "preset", errors)) return false;
    checkAllowedKeys(root, {"schemaVersion", "presetId", "name", "description", "metadata", "graph"}, "preset", errors);
    const json::Value* sv = root.find("schemaVersion");
    if (!sv || sv->type() != json::Value::Type::Int || sv->asInt() != kGraphPresetSchemaVersion) {
        addParseError(errors, "GRAPH_UNSUPPORTED_SCHEMA", "schemaVersion de preset no soportado");
        return false;
    }
    GraphPreset p;
    p.schemaVersion = kGraphPresetSchemaVersion;
    bool ok = true;
    ok = readString(root, "presetId", "preset", true, p.presetId, errors, 128) && ok;
    ok = readString(root, "name", "preset", false, p.name, errors, 256) && ok;
    ok = readString(root, "description", "preset", false, p.description, errors, 2048) && ok;
    ok = readMetadata(root, "metadata", "preset", p.metadata, errors) && ok;
    const json::Value* g = root.find("graph");
    if (!g) {
        addParseError(errors, "GRAPH_PARSE_ERROR", "falta preset.graph");
        return false;
    }
    ok = graphDocumentFromJson(*g, p.graph, errors) && ok;
    if (ok) out = std::move(p);
    return ok && errors.empty();
}

bool saveGraphPresetToFile(const std::string& path, const GraphPreset& preset, bool pretty,
                           std::vector<GraphError>& errors, size_t maxBytes) {
    const std::string text = json::stringify(graphPresetToJson(preset), pretty);
    return writeFileLimited(path, text, maxBytes, errors);
}

bool loadGraphPresetFromFile(const std::string& path, const NodeRegistry& registry, GraphPreset& out,
                             std::vector<GraphError>& errors, const ValidationOptions& options, size_t maxBytes) {
    std::string text;
    if (!readFileLimited(path, maxBytes, text, errors)) return false;
    auto parsed = json::parse(text);
    if (!parsed.value) {
        addParseError(errors, "GRAPH_PARSE_ERROR", "JSON de preset inválido en posición " + std::to_string(parsed.errorPos));
        return false;
    }
    GraphPreset preset;
    if (!graphPresetFromJson(*parsed.value, preset, errors)) return false;
    ValidationResult vr = validateGraphDocument(preset.graph, registry, options);
    if (!vr.valid) {
        for (auto& e : vr.errors) errors.push_back(std::move(e));
        return false;
    }
    out = std::move(preset);
    return errors.empty();
}

} // namespace daw::graph
