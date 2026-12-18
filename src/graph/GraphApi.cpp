#include "graph/GraphApi.hpp"
#include "graph/GraphSerialization.hpp"

namespace daw::graph {
namespace {

json::Value errorsArray(const std::vector<GraphError>& errors) {
    json::Value arr = json::Value::array();
    for (const auto& e : errors) arr.push(graphErrorToJson(e));
    return arr;
}

json::Value makeFutureTool(const std::string& name, const std::string& category, bool mutating,
                           const std::string& permissions, const std::string& schemaJson, const std::string& blockedUntil,
                           bool requiresExpectedRevision, bool supportsSimulation, bool supportsIdempotency) {
    json::Value o = json::Value::object();
    o.set("name", json::Value::str(name));
    o.set("category", json::Value::str(category));
    o.set("status", json::Value::str("prepared_future"));
    o.set("exposed", json::Value::boolean(false));
    o.set("mutating", json::Value::boolean(mutating));
    o.set("requiredPermission", json::Value::str(permissions));
    o.set("blockedUntil", json::Value::str(blockedUntil));
    o.set("supportsExpectedRevision", json::Value::boolean(requiresExpectedRevision));
    o.set("supportsSimulation", json::Value::boolean(supportsSimulation));
    o.set("supportsOpId", json::Value::boolean(supportsIdempotency));
    o.set("changeSetTopics", [&]() {
        json::Value a = json::Value::array();
        if (mutating) a.push(json::Value::str("graph.<graphId>"));
        return a;
    }());
    auto parsed = json::parse(schemaJson);
    o.set("inputSchema", parsed.value ? *parsed.value : json::Value::object());
    return o;
}

json::Value makeReadTool(const std::string& name, const std::string& description, const std::string& schemaJson,
                         bool requiresGraphDocument) {
    json::Value o = json::Value::object();
    o.set("name", json::Value::str(name));
    o.set("category", json::Value::str("introspection"));
    o.set("status", json::Value::str("available_library"));
    o.set("exposed", json::Value::boolean(true));
    o.set("mutating", json::Value::boolean(false));
    o.set("requiredPermission", json::Value::str("read"));
    o.set("description", json::Value::str(description));
    o.set("requiresGraphDocument", json::Value::boolean(requiresGraphDocument));
    o.set("supportsPagination", json::Value::boolean(name == "graph.list_types"));
    auto parsed = json::parse(schemaJson);
    o.set("inputSchema", parsed.value ? *parsed.value : json::Value::object());
    o.set("resultFormat", json::Value::str("json"));
    o.set("units", json::Value::str("SI + unidades musicales declaradas por parámetro (Hz, dB, ms, samples, normalized)"));
    o.set("errors", [&]() {
        json::Value a = json::Value::array();
        a.push(json::Value::str("GRAPH_UNKNOWN_NODE_TYPE"));
        a.push(json::Value::str("GRAPH_PARSE_ERROR"));
        a.push(json::Value::str("GRAPH_UNSUPPORTED_SCHEMA"));
        a.push(json::Value::str("GRAPH_INCOMPATIBLE_PORTS"));
        a.push(json::Value::str("GRAPH_LIMIT_EXCEEDED"));
        a.push(json::Value::str("GRAPH_MEMORY_LIMIT_EXCEEDED"));
        return a;
    }());
    return o;
}

} // namespace

json::Value validationResultToJson(const ValidationResult& r, const std::string& graphId) {
    json::Value o = json::Value::object();
    if (!graphId.empty()) o.set("graphId", json::Value::str(graphId));
    o.set("valid", json::Value::boolean(r.valid));
    o.set("errors", errorsArray(r.errors));
    o.set("warnings", errorsArray(r.warnings));
    return o;
}

json::Value validateGraphToJson(const GraphDocument& doc, const NodeRegistry& registry,
                                const ValidationOptions& options) {
    ValidationResult r = validateGraphDocument(doc, registry, options);
    json::Value out = validationResultToJson(r, doc.graphId);
    out.set("ok", json::Value::boolean(r.valid));
    return out;
}

json::Value describeGraphToJson(const GraphDocument& doc, const NodeRegistry& registry,
                                const ValidationOptions& options) {
    ValidationResult r = validateGraphDocument(doc, registry, options);
    json::Value o = json::Value::object();
    o.set("ok", json::Value::boolean(r.valid));
    o.set("graphId", json::Value::str(doc.graphId));
    o.set("name", json::Value::str(doc.name));
    o.set("schemaVersion", json::Value::integer(doc.schemaVersion));
    o.set("graphVersion", json::Value::integer(doc.graphVersion));
    o.set("domain", json::Value::str(toString(doc.domain)));
    o.set("nodeCount", json::Value::integer(static_cast<int64_t>(doc.graph.nodes.size())));
    o.set("connectionCount", json::Value::integer(static_cast<int64_t>(doc.graph.connections.size())));
    o.set("automationLaneCount", json::Value::integer(static_cast<int64_t>(doc.graph.automation.size())));
    o.set("subgraphCount", json::Value::integer(static_cast<int64_t>(doc.subgraphs.size())));
    o.set("validation", validationResultToJson(r, doc.graphId));
    o.set("document", graphDocumentToJson(doc));
    return o;
}

json::Value describeNodeTypeToJson(const NodeRegistry& registry, const std::string& typeId, int version,
                                   bool* found) {
    auto d = registry.describeJson(typeId, version);
    if (found) *found = d.has_value();
    if (d) {
        json::Value out = json::Value::object();
        out.set("ok", json::Value::boolean(true));
        out.set("descriptor", *d);
        return out;
    }
    json::Value out = json::Value::object();
    out.set("ok", json::Value::boolean(false));
    out.set("error", graphErrorToJson(makeGraphError("GRAPH_UNKNOWN_NODE_TYPE",
                                                     "tipo de nodo no encontrado: " + typeId + "@" +
                                                         std::to_string(version))));
    return out;
}

json::Value compileGraphToJson(const GraphDocument& doc, const NodeRegistry& registry, const CompileOptions& options) {
    CompileResult r = compileGraph(doc, registry, options);
    json::Value out = json::Value::object();
    out.set("ok", json::Value::boolean(r.ok));
    out.set("cancelled", json::Value::boolean(r.cancelled));
    out.set("errors", errorsArray(r.errors));
    out.set("warnings", errorsArray(r.warnings));
    if (r.ok && r.compiled) {
        out.set("inspection", compiledGraphDiagnosticsToJson(*r.compiled));
    } else {
        out.set("inspection", json::Value::null());
    }
    return out;
}

uint64_t graphAcousticModelHash(const GraphDocument& doc) {
    GraphDocument c = doc;
    c.name.clear();
    c.metadata = json::Value::object();
    auto stripDef = [](GraphDefinition& g) {
        for (auto& n : g.nodes) {
            n.name.clear();
            n.metadata = json::Value::object();
        }
        for (auto& e : g.connections) e.metadata = json::Value::object();
    };
    stripDef(c.graph);
    for (auto& s : c.subgraphs) {
        s.name.clear();
        s.description.clear();
        s.metadata = json::Value::object();
        stripDef(s.graph);
        for (auto& p : s.publicInputs) p.name.clear();
        for (auto& p : s.publicOutputs) p.name.clear();
        for (auto& p : s.exposedParameters) p.name.clear();
    }
    const std::string canonical = json::stringify(graphDocumentToJson(c), false);
    uint64_t h = 1469598103934665603ull;
    for (unsigned char ch : canonical) {
        h ^= static_cast<uint64_t>(ch);
        h *= 1099511628211ull;
    }
    return h;
}

json::Value graphToolContractsJson() {
    json::Value root = json::Value::object();
    root.set("contractVersion", json::Value::integer(1));
    root.set("note", json::Value::str(
                         "2B.4 expone realmente las operaciones de lectura sobre la librería dawgraph; "
                         "las mutantes sobre un grafo autoritativo de proyecto NO se registran hasta 2B.5/2B.8."));
    json::Value tools = json::Value::array();

    tools.push(makeReadTool("graph.list_types", "Lista descriptores de tipos de nodo con paginación offset/limit.",
                            R"({"type":"object","additionalProperties":false,"properties":{"offset":{"type":"integer","minimum":0,"default":0},"limit":{"type":"integer","minimum":1,"maximum":100,"default":50}}})",
                            false));
    tools.push(makeReadTool("graph.describe_type", "Describe un tipo de nodo y sus capacidades reales.",
                            R"({"type":"object","required":["typeId","typeVersion"],"additionalProperties":false,"properties":{"typeId":{"type":"string"},"typeVersion":{"type":"integer","minimum":1}}})",
                            false));
    tools.push(makeReadTool("graph.describe", "Devuelve el documento de grafo, recuentos y validación estructurada.",
                            R"({"type":"object","required":["graph"],"additionalProperties":false,"properties":{"graph":{"type":"object"}}})",
                            true));
    tools.push(makeReadTool("graph.validate", "Valida estructura, puertos, parámetros, límites, recursos, subgrafos y ciclos.",
                            R"({"type":"object","required":["graph"],"additionalProperties":false,"properties":{"graph":{"type":"object"},"options":{"type":"object"}}})",
                            true));
    tools.push(makeReadTool("graph.compile", "Compila fuera de RT y devuelve el plan/diagnóstico de buffers y latencia.",
                            R"({"type":"object","required":["graph"],"additionalProperties":false,"properties":{"graph":{"type":"object"},"sampleRate":{"type":"integer"},"maxBlockFrames":{"type":"integer"},"maxMemoryBytes":{"type":"integer"},"applyPdc":{"type":"boolean"}}})",
                            true));
    tools.push(makeReadTool("graph.inspect", "Inspecciona un plan compilado: orden, buffers, PDC, memoria y fingerprint.",
                            R"({"type":"object","required":["graph"],"additionalProperties":false,"properties":{"graph":{"type":"object"},"sampleRate":{"type":"integer"},"maxBlockFrames":{"type":"integer"}}})",
                            true));

    const std::string future = "2B.5+ (grafo autoritativo en Project) / 2B.8 (exposición MCP/API/CLI/SDK)";
    tools.push(makeFutureTool("graph.create", "mutation", true, "edit", R"({"type":"object","required":["graphId","domain"],"properties":{"graphId":{"type":"string"},"name":{"type":"string"},"domain":{"enum":["generic","routing","fx","sound"]}}})", future, true, true, true));
    tools.push(makeFutureTool("graph.add_node", "mutation", true, "edit", R"({"type":"object","required":["graphId","nodeId","typeId","typeVersion"],"properties":{"graphId":{"type":"string"},"nodeId":{"type":"string"},"typeId":{"type":"string"},"typeVersion":{"type":"integer"}}})", future, true, true, true));
    tools.push(makeFutureTool("graph.remove_node", "mutation", true, "delete", R"({"type":"object","required":["graphId","nodeId"],"properties":{"graphId":{"type":"string"},"nodeId":{"type":"string"}}})", future, true, true, true));
    tools.push(makeFutureTool("graph.connect", "mutation", true, "edit", R"({"type":"object","required":["graphId","edgeId","from","to"],"properties":{"graphId":{"type":"string"},"edgeId":{"type":"string"},"from":{"type":"object"},"to":{"type":"object"},"feedback":{"type":"boolean"}}})", future, true, true, true));
    tools.push(makeFutureTool("graph.disconnect", "mutation", true, "edit", R"({"type":"object","required":["graphId","edgeId"],"properties":{"graphId":{"type":"string"},"edgeId":{"type":"string"}}})", future, true, true, true));
    tools.push(makeFutureTool("graph.set_parameter", "mutation", true, "edit", R"({"type":"object","required":["graphId","nodeId","paramId","value"],"properties":{"graphId":{"type":"string"},"nodeId":{"type":"string"},"paramId":{"type":"string"},"value":{},"expectedRevision":{"type":"integer"}}})", future, true, true, true));
    tools.push(makeFutureTool("graph.get_parameter", "query", false, "read", R"({"type":"object","required":["graphId","nodeId","paramId"],"properties":{"graphId":{"type":"string"},"nodeId":{"type":"string"},"paramId":{"type":"string"}}})", future, false, false, false));
    tools.push(makeFutureTool("graph.expose_parameter", "mutation", true, "edit", R"({"type":"object","required":["graphId","subgraphId","paramId","innerNodeId","innerParameterId"],"properties":{"graphId":{"type":"string"},"subgraphId":{"type":"string"},"paramId":{"type":"string"},"innerNodeId":{"type":"string"},"innerParameterId":{"type":"string"}}})", future, true, true, true));
    tools.push(makeFutureTool("graph.save_preset", "preset", false, "read", R"({"type":"object","required":["presetId","name","graph"],"properties":{"presetId":{"type":"string"},"name":{"type":"string"},"description":{"type":"string"},"graph":{"type":"object"}}})", "2B.8 (presets de archivo ya operan en la librería; falta transporte MCP/API y autorización de rutas)", false, false, false));
    tools.push(makeFutureTool("graph.load_preset", "preset", false, "read", R"({"type":"object","required":["path"],"properties":{"path":{"type":"string"},"graphId":{"type":"string"},"name":{"type":"string"}}})", "2B.8 (requiere grants de ruta y exposición MCP/API)", false, false, false));
    tools.push(makeFutureTool("graph.analyze", "analysis", false, "read", R"({"type":"object","required":["graphId"],"properties":{"graphId":{"type":"string"},"graph":{"type":"object"},"sampleRate":{"type":"integer"}}})", "2B.8 (solo métricas Peak/RMS ligeras del analyzer passthrough en 2B.4; no es análisis musical completo)", false, true, false));

    root.set("tools", std::move(tools));
    root.set("transactionContract", [&]() {
        json::Value t = json::Value::object();
        t.set("expectedRevision", json::Value::str("obligatorio opcional en mutaciones futuras; rechazo STALE_REVISION sin efectos"));
        t.set("opId", json::Value::str("idempotencia futura por sesion/cliente hasta 2B.8"));
        t.set("changeSets", json::Value::str("una revision/ChangeSet por operacion confirmada; simulate no muta ni emite ChangeSet"));
        t.set("permissions", json::Value::str("derivados por servidor en daemon; nunca declarados por el cliente"));
        t.set("authoritativeGraph", json::Value::str("no existe aun grafo autoritativo de proyecto en v7; no se exponen mutantes"));
        return t;
    }());
    return root;
}

} // namespace daw::graph
