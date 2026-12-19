#include "core/RoutingGraph.hpp"
#include "audio/Pdc.hpp"
#include "graph/GraphCompiler.hpp"
#include "graph/GraphTypes.hpp"
#include "graph/GraphValidation.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <sstream>

namespace daw::core {
namespace {

using json::Value;

void addIssue(RoutingValidationResult& r, const std::string& code, const std::string& msg,
              const std::string& nodeId = {}, const std::string& connectionId = {},
              const std::string& field = {}, Value details = Value::object()) {
    RoutingValidationIssue i;
    i.code = code;
    i.message = msg;
    i.nodeId = nodeId;
    i.connectionId = connectionId;
    i.field = field;
    i.details = std::move(details);
    r.errors.push_back(std::move(i));
}

bool isEmptyMeta(const Value& v) {
    return !v.isObject() || v.asObject().empty();
}

bool sameGain(double a, double b) { return std::fabs(a - b) <= 1e-9; }

bool checkKeys(const Value& obj, const std::vector<std::string>& allowed, Error& err, const std::string& where) {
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
bool reqInt(const Value& obj, const char* key, int64_t& out, Error& err) {
    const Value* v = obj.find(key);
    if (!v) { err = validationError("VALIDATION_MISSING_FIELD", std::string("falta ") + key, key); return false; }
    if (v->type() != Value::Type::Int) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba entero: ") + key, key); return false; }
    out = v->asInt();
    return true;
}
bool optInt(const Value& obj, const char* key, int64_t& out, Error& err) {
    const Value* v = obj.find(key);
    if (!v) return true;
    if (v->type() != Value::Type::Int) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba entero: ") + key, key); return false; }
    out = v->asInt();
    return true;
}
bool optNum(const Value& obj, const char* key, double& out, Error& err) {
    const Value* v = obj.find(key);
    if (!v) return true;
    if (!v->isNumber()) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba numero: ") + key, key); return false; }
    out = v->asDouble();
    return true;
}
bool optBool(const Value& obj, const char* key, bool& out, Error& err) {
    const Value* v = obj.find(key);
    if (!v) return true;
    if (!v->isBool()) { err = validationError("VALIDATION_INVALID_TYPE", std::string("se esperaba booleano: ") + key, key); return false; }
    out = v->asBool();
    return true;
}

} // namespace

std::string canonicalNodeId(RoutingNodeKind kind, Id trackId) {
    switch (kind) {
        case RoutingNodeKind::Track: return "track." + std::to_string(trackId);
        case RoutingNodeKind::Bus: return "bus." + std::to_string(trackId);
        case RoutingNodeKind::Return: return "return." + std::to_string(trackId);
        case RoutingNodeKind::Master: return kRoutingMasterNodeId;
    }
    return "track." + std::to_string(trackId);
}

const RoutingNode* findRoutingNode(const RoutingGraph& g, const std::string& nodeId) {
    for (const auto& n : g.nodes) if (n.id == nodeId) return &n;
    return nullptr;
}
RoutingNode* findRoutingNode(RoutingGraph& g, const std::string& nodeId) {
    for (auto& n : g.nodes) if (n.id == nodeId) return &n;
    return nullptr;
}
const RoutingNode* findRoutingNodeByTrackId(const RoutingGraph& g, Id trackId) {
    if (trackId == kInvalidId) return nullptr;
    for (const auto& n : g.nodes) if (n.kind != RoutingNodeKind::Master && n.trackId == trackId) return &n;
    return nullptr;
}
RoutingNode* findRoutingNodeByTrackId(RoutingGraph& g, Id trackId) {
    if (trackId == kInvalidId) return nullptr;
    for (auto& n : g.nodes) if (n.kind != RoutingNodeKind::Master && n.trackId == trackId) return &n;
    return nullptr;
}
const RoutingConnection* findRoutingConnection(const RoutingGraph& g, const std::string& id) {
    for (const auto& c : g.connections) if (c.id == id) return &c;
    return nullptr;
}
RoutingConnection* findRoutingConnection(RoutingGraph& g, const std::string& id) {
    for (auto& c : g.connections) if (c.id == id) return &c;
    return nullptr;
}
std::string trackNodeIdFor(const Project& p, Id trackId) {
    if (const RoutingNode* n = findRoutingNodeByTrackId(p.routing, trackId)) return n->id;
    const Track* t = p.findTrack(trackId);
    return canonicalNodeId(t && t->kind == TrackKind::Bus ? RoutingNodeKind::Bus : RoutingNodeKind::Track, trackId);
}

void normalizeRoutingGraph(Project& p) {
    RoutingGraph& g = p.routing;
    if (g.schemaVersion <= 0) g.schemaVersion = kRoutingSchemaVersion;
    if (g.graphId.empty()) g.graphId = "project.routing";
    std::vector<RoutingNode> next;
    std::map<std::string, std::string> idRemap;
    std::set<std::string> usedIds;
    std::set<Id> usedTracks;
    // Master unico (se conserva su metadata si existe).
    for (const auto& n : g.nodes) {
        if (n.kind != RoutingNodeKind::Master) continue;
        RoutingNode m = n;
        m.id = kRoutingMasterNodeId;
        m.trackId = 0;
        next.push_back(std::move(m));
        usedIds.insert(kRoutingMasterNodeId);
        break;
    }
    if (next.empty()) {
        RoutingNode m;
        m.id = kRoutingMasterNodeId;
        m.kind = RoutingNodeKind::Master;
        m.trackId = 0;
        next.push_back(std::move(m));
        usedIds.insert(kRoutingMasterNodeId);
    }
    // Preservar nodos existentes de pista/bus/return, corrigiendo kind/ids
    // invalidos sin perder metadata ni el resto del grafo.
    for (const auto& n : g.nodes) {
        if (n.kind == RoutingNodeKind::Master) continue;
        const Track* t = p.findTrack(n.trackId);
        if (!t) continue;
        if (!usedTracks.insert(n.trackId).second) continue; // duplicado: se conserva el primero
        RoutingNode nn = n;
        if (t->kind == TrackKind::Bus) {
            if (nn.kind == RoutingNodeKind::Track) nn.kind = RoutingNodeKind::Bus;
        } else {
            if (nn.kind != RoutingNodeKind::Track) nn.kind = RoutingNodeKind::Track;
        }
        const std::string origId = nn.id;
        const std::string kindPrefix = nn.kind == RoutingNodeKind::Return ? "return."
                                       : (nn.kind == RoutingNodeKind::Bus ? "bus." : "track.");
        const std::string canonical = canonicalNodeId(nn.kind, nn.trackId);
        if (nn.id.empty() || !daw::graph::isValidIdentifier(nn.id) || usedIds.count(nn.id) ||
            nn.id.rfind(kindPrefix, 0) != 0) {
            nn.id = canonical;
            if (usedIds.count(nn.id)) {
                size_t suffix = 2;
                std::string base = nn.id;
                while (usedIds.count(base + "." + std::to_string(suffix))) ++suffix;
                nn.id = base + "." + std::to_string(suffix);
            }
            if (!origId.empty() && origId != nn.id && !idRemap.count(origId)) idRemap[origId] = nn.id;
        }
        usedIds.insert(nn.id);
        next.push_back(std::move(nn));
    }
    // Anadir nodos para pistas sin nodo (sin inventar conexiones).
    for (const auto& t : p.tracks) {
        if (usedTracks.count(t.id)) continue;
        RoutingNode n;
        n.kind = t.kind == TrackKind::Bus ? RoutingNodeKind::Bus : RoutingNodeKind::Track;
        n.trackId = t.id;
        n.id = canonicalNodeId(n.kind, t.id);
        if (usedIds.count(n.id)) {
            size_t suffix = 2;
            std::string base = n.id;
            while (usedIds.count(base + "." + std::to_string(suffix))) ++suffix;
            n.id = base + "." + std::to_string(suffix);
        }
        usedIds.insert(n.id);
        next.push_back(std::move(n));
    }
    for (auto& c : g.connections) {
        auto sit = idRemap.find(c.sourceNodeId);
        if (sit != idRemap.end()) c.sourceNodeId = sit->second;
        auto dit = idRemap.find(c.targetNodeId);
        if (dit != idRemap.end()) c.targetNodeId = dit->second;
    }
    g.nodes = std::move(next);
    std::set<std::string> nodeIds;
    for (const auto& n : g.nodes) nodeIds.insert(n.id);
    g.connections.erase(std::remove_if(g.connections.begin(), g.connections.end(), [&](const RoutingConnection& c) {
        return !nodeIds.count(c.sourceNodeId) || !nodeIds.count(c.targetNodeId);
    }), g.connections.end());
    // ensure seq above any route.<n> id
    for (const auto& c : g.connections) {
        if (c.id.rfind("route.", 0) == 0) {
            try {
                uint64_t n = std::stoull(c.id.substr(6));
                if (n >= g.nextConnectionSeq) g.nextConnectionSeq = n + 1;
            } catch (...) {}
        }
    }
    if (g.nextConnectionSeq == 0) g.nextConnectionSeq = 1;
}

void buildRoutingGraphFromLegacy(Project& p) {
    std::vector<SendRef> oldSends;
    oldSends.reserve(p.tracks.size());
    RoutingGraph g;
    g.schemaVersion = kRoutingSchemaVersion;
    g.graphId = "project.routing";
    RoutingNode master;
    master.id = kRoutingMasterNodeId;
    master.kind = RoutingNodeKind::Master;
    master.trackId = 0;
    g.nodes.push_back(master);
    std::map<Id, std::string> nodeOfTrack;
    for (const auto& t : p.tracks) {
        RoutingNode n;
        n.kind = t.kind == TrackKind::Bus ? RoutingNodeKind::Bus : RoutingNodeKind::Track;
        n.trackId = t.id;
        n.id = canonicalNodeId(n.kind, t.id);
        nodeOfTrack[t.id] = n.id;
        g.nodes.push_back(std::move(n));
    }
    auto nodeFor = [&](Id tid) -> std::string {
        auto it = nodeOfTrack.find(tid);
        return it == nodeOfTrack.end() ? std::string() : it->second;
    };
    for (const auto& t : p.tracks) {
        const std::string src = nodeFor(t.id);
        if (t.kind == TrackKind::Bus) {
            RoutingConnection c;
            c.id = "busmaster." + std::to_string(t.id);
            c.sourceNodeId = src;
            c.targetNodeId = kRoutingMasterNodeId;
            c.kind = RoutingConnectionKind::Direct;
            c.gainDb = 0.0;
            c.enabled = true;
            g.connections.push_back(std::move(c));
        } else {
            RoutingConnection c;
            c.id = "direct." + std::to_string(t.id);
            c.sourceNodeId = src;
            c.targetNodeId = kRoutingMasterNodeId;
            c.kind = RoutingConnectionKind::Direct;
            c.gainDb = 0.0;
            c.enabled = true;
            g.connections.push_back(std::move(c));
        }
        for (const auto& s : t.sends) {
            const std::string dst = nodeFor(s.busTrackId);
            if (dst.empty()) continue;
            RoutingConnection c;
            c.id = "send." + std::to_string(t.id) + "." + std::to_string(s.busTrackId);
            c.sourceNodeId = src;
            c.targetNodeId = dst;
            c.kind = RoutingConnectionKind::Send;
            c.gainDb = s.gainDb;
            c.enabled = true;
            c.sendMode = RoutingSendMode::PostFader;
            g.connections.push_back(std::move(c));
        }
        for (const auto& e : t.effects) {
            if (e.kind != "compressor") continue;
            const double* sid = nullptr;
            for (const auto& kv : e.params) if (kv.first == "sidechainTrackId") sid = &kv.second;
            if (!sid) continue;
            const Id srcTrack = static_cast<Id>(std::llround(*sid));
            if (srcTrack == kInvalidId) continue;
            const std::string sNode = nodeFor(srcTrack);
            if (sNode.empty()) continue;
            RoutingConnection c;
            c.id = "sidechain." + std::to_string(srcTrack) + "." + std::to_string(t.id) + "." + std::to_string(e.id);
            c.sourceNodeId = sNode;
            c.targetNodeId = src;
            c.kind = RoutingConnectionKind::Sidechain;
            c.gainDb = 0.0;
            c.enabled = true;
            c.sendMode = RoutingSendMode::PostFader;
            c.targetEffectId = e.id;
            g.connections.push_back(std::move(c));
        }
    }
    g.nextConnectionSeq = 1;
    p.routing = std::move(g);
}

void syncLegacyProjectionsFromRouting(Project& p) {
    for (auto& t : p.tracks) {
        t.sends.clear();
        for (auto& e : t.effects) {
            e.params.erase(std::remove_if(e.params.begin(), e.params.end(), [](const auto& kv) {
                return kv.first == "sidechainTrackId";
            }), e.params.end());
        }
    }
    const RoutingGraph& g = p.routing;
    // Indices locales: la sincronizacion corre tras cada mutacion (incluso
    // dentro de system.batch); evitar busquedas lineales O(N*E).
    std::map<std::string, const RoutingNode*> nodeById;
    for (const auto& n : g.nodes) nodeById[n.id] = &n;
    std::map<Id, Track*> trackById;
    for (auto& t : p.tracks) trackById[t.id] = &t;
    for (const auto& c : g.connections) {
        if (!c.enabled) continue;
        auto sit = nodeById.find(c.sourceNodeId);
        auto dit = nodeById.find(c.targetNodeId);
        const RoutingNode* src = sit == nodeById.end() ? nullptr : sit->second;
        const RoutingNode* dst = dit == nodeById.end() ? nullptr : dit->second;
        if (!src || !dst || src->kind == RoutingNodeKind::Master || dst->kind == RoutingNodeKind::Master) continue;
        auto sti = trackById.find(src->trackId);
        auto dti = trackById.find(dst->trackId);
        Track* st = sti == trackById.end() ? nullptr : sti->second;
        Track* dt = dti == trackById.end() ? nullptr : dti->second;
        if (!st || !dt) continue;
        if (c.kind == RoutingConnectionKind::Send && dt->kind == TrackKind::Bus) {
            bool found = false;
            for (auto& s : st->sends) if (s.busTrackId == dt->id) { s.gainDb = c.gainDb; found = true; }
            if (!found) st->sends.push_back(SendRef{dt->id, c.gainDb});
        } else if (c.kind == RoutingConnectionKind::Sidechain) {
            for (auto& e : dt->effects) {
                if (e.id != c.targetEffectId) continue;
                if (e.kind != "compressor") continue;
                bool replaced = false;
                for (auto& kv : e.params) {
                    if (kv.first == "sidechainTrackId") { kv.second = static_cast<double>(st->id); replaced = true; }
                }
                if (!replaced) e.params.push_back({"sidechainTrackId", static_cast<double>(st->id)});
            }
        }
    }
}

bool routingIsV7Representable(const Project& p, std::string* reason) {
    auto fail = [&](const std::string& why) {
        if (reason) *reason = why;
        return false;
    };
    if (!p.fxGrids.empty() || !p.masterEffects.empty())
        return fail("FX Grid y masterEffects no son representables en v7");
    for (const auto& t : p.tracks)
        for (const auto& e : t.effects)
            if (e.kind == "fxgrid" || !e.fxGridId.empty())
                return fail("dispositivo FX Grid no representable en v7");
    for (const auto& l : p.automationLanes)
        if (l.target == "fxgridParam" || l.target == "fxgridMacro" || !l.key.empty())
            return fail("automatizacion FX Grid no representable en v7");
    if (p.routing.nodes.empty() && p.routing.connections.empty()) return true; // proyecto legacy puro
    if (p.routing.schemaVersion != kRoutingSchemaVersion) return fail("routing.schemaVersion distinto de 1");
    if (p.routing.graphId != "project.routing") return fail("routing.graphId personalizado");
    for (const auto& n : p.routing.nodes) {
        if (!isEmptyMeta(n.metadata)) return fail("metadatos visuales de nodo no representables en v7");
        if (n.kind == RoutingNodeKind::Return) return fail("nodo Return no representable en v7");
    }
    for (const auto& c : p.routing.connections) {
        if (!isEmptyMeta(c.metadata)) return fail("metadatos de conexion no representables en v7");
    }
    // Proyectar y reconstruir el routing canonico legacy para comparar sin perdida.
    Project copy = p;
    syncLegacyProjectionsFromRouting(copy);
    Project legacy = copy;
    legacy.routing = RoutingGraph{};
    buildRoutingGraphFromLegacy(legacy);
    auto sortNodes = [](const RoutingGraph& g) {
        std::vector<const RoutingNode*> v;
        for (const auto& n : g.nodes) v.push_back(&n);
        std::sort(v.begin(), v.end(), [](auto a, auto b) { return a->id < b->id; });
        return v;
    };
    auto sortConns = [](const RoutingGraph& g) {
        std::vector<const RoutingConnection*> v;
        for (const auto& c : g.connections) v.push_back(&c);
        std::sort(v.begin(), v.end(), [](auto a, auto b) { return a->id < b->id; });
        return v;
    };
    auto na = sortNodes(copy.routing), nb = sortNodes(legacy.routing);
    if (na.size() != nb.size()) return fail("numero de nodos distinto del routing legacy");
    for (size_t i = 0; i < na.size(); ++i) {
        if (na[i]->id != nb[i]->id || na[i]->kind != nb[i]->kind || na[i]->trackId != nb[i]->trackId)
            return fail("nodo no representable en v7: " + na[i]->id);
    }
    auto ca = sortConns(copy.routing), cb = sortConns(legacy.routing);
    if (ca.size() != cb.size()) return fail("conexiones avanzadas (return/pre-fader/desconectadas) no representables en v7");
    for (size_t i = 0; i < ca.size(); ++i) {
        const auto& a = *ca[i];
        const auto& b = *cb[i];
        if (a.id != b.id) return fail("ID de conexion no canonico en v7: " + a.id);
        if (a.sourceNodeId != b.sourceNodeId || a.targetNodeId != b.targetNodeId || a.kind != b.kind ||
            !sameGain(a.gainDb, b.gainDb) || a.enabled != b.enabled || a.sendMode != b.sendMode ||
            a.targetEffectId != b.targetEffectId)
            return fail("conexion no representable en v7: " + a.id);
    }
    return true;
}

int projectFormatVersionFor(const Project& p) {
    return routingIsV7Representable(p) ? kLegacyFormatVersion : kFormatVersion;
}

RoutingConnection* addRoutingConnection(RoutingGraph& g, RoutingConnection c, std::string* error) {
    if (c.id.empty()) c.id = nextConnectionId(g);
    if (!daw::graph::isValidIdentifier(c.id)) {
        if (error) *error = "id de conexion invalido";
        return nullptr;
    }
    if (findRoutingConnection(g, c.id)) {
        if (error) *error = "id de conexion duplicado: " + c.id;
        return nullptr;
    }
    g.connections.push_back(std::move(c));
    return &g.connections.back();
}

bool removeRoutingConnection(RoutingGraph& g, const std::string& connectionId) {
    auto it = std::find_if(g.connections.begin(), g.connections.end(),
                           [&](const RoutingConnection& c) { return c.id == connectionId; });
    if (it == g.connections.end()) return false;
    g.connections.erase(it);
    return true;
}

std::string nextConnectionId(RoutingGraph& g, const std::string& prefix) {
    for (;;) {
        const std::string id = prefix + "." + std::to_string(g.nextConnectionSeq++);
        if (!findRoutingConnection(g, id)) return id;
    }
}

std::optional<Error> routingGraphFromJson(const json::Value& j, const Project& project, RoutingGraph& out) {
    (void)project;
    Error err;
    if (!j.isObject()) return validationError("PARSE_ERROR", "routing no es objeto", "routing");
    if (!checkKeys(j, {"schemaVersion", "graphId", "nodes", "connections", "nextConnectionSeq"}, err, "routing")) return err;
    int64_t ver = 0;
    if (!reqInt(j, "schemaVersion", ver, err)) return err;
    if (ver != kRoutingSchemaVersion)
        return validationError("UNSUPPORTED", "routing.schemaVersion no soportada: " + std::to_string(ver), "routing.schemaVersion");
    RoutingGraph g;
    g.schemaVersion = static_cast<int>(ver);
    if (!reqStr(j, "graphId", g.graphId, err, "routing")) return err;
    if (!daw::graph::isValidIdentifier(g.graphId))
        return validationError("PARSE_ERROR", "routing.graphId invalido", "routing.graphId");
    const Value* nodes = j.find("nodes");
    if (!nodes || !nodes->isArray()) return validationError("VALIDATION_MISSING_FIELD", "falta routing.nodes", "routing.nodes");
    if (nodes->asArray().size() > kMaxRoutingNodes)
        return validationError("VALIDATION_OUT_OF_RANGE", "demasiados nodos de routing", "routing.nodes");
    for (const auto& nj : nodes->asArray()) {
        if (!nj.isObject()) return validationError("PARSE_ERROR", "nodo de routing no es objeto", "routing.nodes");
        if (!checkKeys(nj, {"id", "kind", "trackId", "metadata"}, err, "routingNode")) return err;
        RoutingNode n;
        std::string kindStr;
        if (!reqStr(nj, "id", n.id, err, "routingNode") || !reqStr(nj, "kind", kindStr, err, "routingNode")) return err;
        auto k = parseRoutingNodeKind(kindStr);
        if (!k) return validationError("PARSE_ERROR", "kind de nodo routing desconocido: " + kindStr, "routing.nodes.kind");
        n.kind = *k;
        int64_t tid = 0;
        if (!optInt(nj, "trackId", tid, err)) return err;
        n.trackId = tid;
        if (const Value* md = nj.find("metadata")) {
            std::string why;
            if (!md->isObject() || !daw::graph::isMetadataJsonAllowed(*md, &why))
                return validationError("PARSE_ERROR", "metadata de nodo routing invalida: " + why, "routing.nodes.metadata");
            n.metadata = *md;
        }
        g.nodes.push_back(std::move(n));
    }
    const Value* conns = j.find("connections");
    if (!conns || !conns->isArray()) return validationError("VALIDATION_MISSING_FIELD", "falta routing.connections", "routing.connections");
    if (conns->asArray().size() > kMaxRoutingConnections)
        return validationError("VALIDATION_OUT_OF_RANGE", "demasiadas conexiones de routing", "routing.connections");
    for (const auto& cj : conns->asArray()) {
        if (!cj.isObject()) return validationError("PARSE_ERROR", "conexion de routing no es objeto", "routing.connections");
        if (!checkKeys(cj, {"id", "source", "target", "kind", "gainDb", "enabled", "sendMode", "targetEffectId", "metadata"}, err,
                       "routingConnection")) return err;
        RoutingConnection c;
        std::string kindStr;
        if (!reqStr(cj, "id", c.id, err, "routingConnection") ||
            !reqStr(cj, "source", c.sourceNodeId, err, "routingConnection") ||
            !reqStr(cj, "target", c.targetNodeId, err, "routingConnection") ||
            !reqStr(cj, "kind", kindStr, err, "routingConnection")) return err;
        auto k = parseRoutingConnectionKind(kindStr);
        if (!k) return validationError("PARSE_ERROR", "kind de conexion routing desconocido: " + kindStr, "routing.connections.kind");
        c.kind = *k;
        if (!optNum(cj, "gainDb", c.gainDb, err)) return err;
        if (!std::isfinite(c.gainDb)) return validationError("VALIDATION_OUT_OF_RANGE", "gainDb no finito en routing", "routing.connections.gainDb");
        if (!optBool(cj, "enabled", c.enabled, err)) return err;
        std::string modeStr = "post_fader";
        if (const Value* ms = cj.find("sendMode")) {
            if (!ms->isString()) return validationError("VALIDATION_INVALID_TYPE", "sendMode debe ser texto", "sendMode");
            modeStr = ms->asString();
        }
        auto mode = parseRoutingSendMode(modeStr);
        if (!mode) return validationError("PARSE_ERROR", "sendMode routing desconocido: " + modeStr, "routing.connections.sendMode");
        c.sendMode = *mode;
        if (!optInt(cj, "targetEffectId", c.targetEffectId, err)) return err;
        if (const Value* md = cj.find("metadata")) {
            std::string why;
            if (!md->isObject() || !daw::graph::isMetadataJsonAllowed(*md, &why))
                return validationError("PARSE_ERROR", "metadata de conexion routing invalida: " + why, "routing.connections.metadata");
            c.metadata = *md;
        }
        g.connections.push_back(std::move(c));
    }
    int64_t seq = 1;
    if (!optInt(j, "nextConnectionSeq", seq, err)) return err;
    if (seq <= 0) seq = 1;
    g.nextConnectionSeq = static_cast<uint64_t>(seq);
    out = std::move(g);
    return std::nullopt;
}

RoutingValidationResult validateRoutingGraph(const Project& p) {
    RoutingValidationResult r;
    const RoutingGraph& g = p.routing;
    if (g.schemaVersion != kRoutingSchemaVersion) {
        addIssue(r, "ROUTING_UNSUPPORTED_SCHEMA", "routing.schemaVersion no soportada", {}, {}, "schemaVersion");
        return r;
    }
    if (!daw::graph::isValidIdentifier(g.graphId))
        addIssue(r, "ROUTING_INVALID_ID", "routing.graphId invalido", {}, {}, "graphId");
    if (g.nodes.size() > kMaxRoutingNodes)
        addIssue(r, "ROUTING_LIMIT_NODES", "demasiados nodos de routing", {}, {}, "nodes");
    if (g.connections.size() > kMaxRoutingConnections)
        addIssue(r, "ROUTING_LIMIT_CONNECTIONS", "demasiadas conexiones de routing", {}, {}, "connections");
    std::set<std::string> nodeIds;
    std::map<std::string, const RoutingNode*> nodeById;
    std::map<Id, const Track*> trackById;
    for (const auto& t : p.tracks) trackById[t.id] = &t;
    for (const auto& n : g.nodes) nodeById[n.id] = &n;
    std::set<Id> trackNodeRefs;
    int masterCount = 0;
    for (const auto& n : g.nodes) {
        if (!daw::graph::isValidIdentifier(n.id))
            addIssue(r, "ROUTING_INVALID_ID", "nodeId invalido: " + n.id, n.id, {}, "id");
        if (!nodeIds.insert(n.id).second)
            addIssue(r, "ROUTING_DUPLICATE_ID", "nodeId duplicado: " + n.id, n.id, {}, "id");
        std::string why;
        if (!n.metadata.isObject() || !daw::graph::isMetadataJsonAllowed(n.metadata, &why))
            addIssue(r, "ROUTING_INVALID_METADATA", "metadata invalida en nodo " + n.id + ": " + why, n.id, {}, "metadata");
        if (n.kind == RoutingNodeKind::Master) {
            ++masterCount;
            if (n.id != kRoutingMasterNodeId) addIssue(r, "ROUTING_MASTER_INVALID", "el nodo master debe tener id 'master'", n.id, {}, "id");
            if (n.trackId != 0) addIssue(r, "ROUTING_MASTER_INVALID", "master no debe referenciar trackId", n.id, {}, "trackId");
            continue;
        }
        auto tit = trackById.find(n.trackId);
        const Track* t = tit == trackById.end() ? nullptr : tit->second;
        if (!t) {
            addIssue(r, "ROUTING_INVALID_REFERENCE", "nodo de routing referencia pista inexistente: " + std::to_string(n.trackId),
                     n.id, {}, "trackId");
            continue;
        }
        if (!trackNodeRefs.insert(n.trackId).second)
            addIssue(r, "ROUTING_DUPLICATE_REFERENCE", "mas de un nodo referencia la misma pista", n.id, {}, "trackId");
        if (n.kind == RoutingNodeKind::Track && t->kind == TrackKind::Bus)
            addIssue(r, "ROUTING_KIND_MISMATCH", "nodo Track no puede referenciar una pista bus", n.id, {}, "kind");
        if ((n.kind == RoutingNodeKind::Bus || n.kind == RoutingNodeKind::Return) && t->kind != TrackKind::Bus)
            addIssue(r, "ROUTING_KIND_MISMATCH", "nodo Bus/Return requiere pista de tipo bus", n.id, {}, "kind");
    }
    if (masterCount != 1)
        addIssue(r, "ROUTING_MASTER_MISSING", "el routing debe contener exactamente un nodo master", {}, {}, "nodes");
    // Toda pista debe tener exactamente un nodo (entidad musical <-> representacion).
    for (const auto& t : p.tracks) {
        if (!trackNodeRefs.count(t.id))
            addIssue(r, "ROUTING_TRACK_NODE_MISSING", "pista sin nodo de routing: " + std::to_string(t.id), {}, {}, "nodes");
    }
    std::set<std::string> connIds;
    std::map<std::string, int> outgoingDirect;
    std::set<std::string> sendPairs;
    std::set<std::string> sideTargets;
    std::map<std::string, std::vector<std::string>> adj;
    for (const auto& c : g.connections) {
        if (!daw::graph::isValidIdentifier(c.id))
            addIssue(r, "ROUTING_INVALID_ID", "connectionId invalido: " + c.id, {}, c.id, "id");
        if (!connIds.insert(c.id).second)
            addIssue(r, "ROUTING_DUPLICATE_ID", "connectionId duplicado: " + c.id, {}, c.id, "id");
        if (!std::isfinite(c.gainDb) || !(c.gainDb >= -60.0 && c.gainDb <= 12.0))
            addIssue(r, "ROUTING_GAIN_OUT_OF_RANGE", "gainDb fuera de -60..12 en " + c.id, {}, c.id, "gainDb");
        std::string why;
        if (!c.metadata.isObject() || !daw::graph::isMetadataJsonAllowed(c.metadata, &why))
            addIssue(r, "ROUTING_INVALID_METADATA", "metadata invalida en conexion " + c.id, {}, c.id, "metadata");
        auto sit = nodeById.find(c.sourceNodeId);
        auto dit = nodeById.find(c.targetNodeId);
        const RoutingNode* src = sit == nodeById.end() ? nullptr : sit->second;
        const RoutingNode* dst = dit == nodeById.end() ? nullptr : dit->second;
        if (!src) {
            addIssue(r, "ROUTING_INVALID_REFERENCE", "conexion con nodo origen inexistente: " + c.sourceNodeId, {}, c.id, "source");
            continue;
        }
        if (!dst) {
            addIssue(r, "ROUTING_INVALID_REFERENCE", "conexion con nodo destino inexistente: " + c.targetNodeId, {}, c.id, "target");
            continue;
        }
        if (c.sourceNodeId == c.targetNodeId) {
            addIssue(r, "ROUTING_SELF_CONNECTION", "conexion de un nodo consigo mismo", c.sourceNodeId, c.id, "target");
            continue;
        }
        if (src->kind == RoutingNodeKind::Master) {
            addIssue(r, "ROUTING_INVALID_SOURCE", "master no puede ser origen de conexiones", c.sourceNodeId, c.id, "source");
            continue;
        }
        if (c.kind == RoutingConnectionKind::Direct) {
            if (c.targetEffectId != 0)
                addIssue(r, "ROUTING_INVALID_FIELD", "conexion direct no debe tener targetEffectId", c.targetNodeId, c.id, "targetEffectId");
            if (c.sendMode != RoutingSendMode::PostFader)
                addIssue(r, "ROUTING_INVALID_SEND_MODE", "sendMode solo aplica a conexiones send", {}, c.id, "sendMode");
            if (dst->kind == RoutingNodeKind::Track) {
                addIssue(r, "ROUTING_INVALID_TARGET", "una conexion direct/send no puede entrar en una pista (solo buses/returns/master)",
                         c.targetNodeId, c.id, "target");
            } else if (c.enabled) {
                ++outgoingDirect[c.sourceNodeId];
                if (outgoingDirect[c.sourceNodeId] > 1) {
                    addIssue(r, "ROUTING_DIRECT_OUTPUT_EXISTS",
                             "el nodo ya tiene una salida directa activa; use un send o reemplace la salida directa",
                             c.sourceNodeId, c.id, "source");
                }
            }
        } else if (c.kind == RoutingConnectionKind::Send) {
            if (c.targetEffectId != 0)
                addIssue(r, "ROUTING_INVALID_FIELD", "conexion send no debe tener targetEffectId", c.targetNodeId, c.id, "targetEffectId");
            if (dst->kind != RoutingNodeKind::Bus && dst->kind != RoutingNodeKind::Return)
                addIssue(r, "ROUTING_INVALID_TARGET", "un send debe apuntar a un bus o return", c.targetNodeId, c.id, "target");
            const std::string pair = c.sourceNodeId + "->" + c.targetNodeId;
            if (!sendPairs.insert(pair).second)
                addIssue(r, "ROUTING_DUPLICATE_CONNECTION", "send duplicado entre los mismos nodos", c.sourceNodeId, c.id, "target");
        } else { // Sidechain
            if (src->kind == RoutingNodeKind::Master) {
                addIssue(r, "ROUTING_INVALID_SOURCE", "master no puede originar sidechain", c.sourceNodeId, c.id, "source");
            }
            if (dst->kind == RoutingNodeKind::Master) {
                addIssue(r, "ROUTING_SIDECHAIN_UNSUPPORTED_TARGET", "master no admite sidechain", c.targetNodeId, c.id, "target");
            }
            if (c.sendMode != RoutingSendMode::PostFader)
                addIssue(r, "ROUTING_INVALID_SEND_MODE", "sidechain se extrae siempre post-FX/pre-fader", {}, c.id, "sendMode");
            auto dti = trackById.find(dst->trackId);
            const Track* dt = dti == trackById.end() ? nullptr : dti->second;
            const EffectDef* found = nullptr;
            if (dt) for (const auto& e : dt->effects) if (e.id == c.targetEffectId) found = &e;
            if (!dt || c.targetEffectId == 0 || !found) {
                addIssue(r, "ROUTING_SIDECHAIN_TARGET_NOT_FOUND",
                         "sidechain referencia un efecto inexistente en el destino", c.targetNodeId, c.id, "targetEffectId");
            } else if (found->kind != "compressor" && found->kind != "fxgrid") {
                addIssue(r, "ROUTING_SIDECHAIN_UNSUPPORTED_TARGET",
                         "el efecto destino no soporta sidechain (compressor o dispositivo FX Grid): " + found->kind,
                         c.targetNodeId, c.id, "targetEffectId");
            } else if (c.enabled) {
                const std::string key = c.targetNodeId + "#" + std::to_string(c.targetEffectId);
                if (!sideTargets.insert(key).second)
                    addIssue(r, "ROUTING_SIDECHAIN_DUPLICATE_TARGET",
                             "varias fuentes sidechain activas para el mismo efecto", c.targetNodeId, c.id, "targetEffectId");
            }
        }
        if (c.enabled) adj[c.sourceNodeId].push_back(c.targetNodeId);
    }
    // Deteccion de ciclos con camino (solo aristas activas; feedback libre prohibido).
    // DFS iterativo explicito: una cadena larga (p. ej. 1024 buses) no debe
    // consumir la pila del hilo ni provocar stack overflow.
    std::map<std::string, int> color;
    std::vector<std::string> stack;
    std::vector<std::string> cyclePath;
    std::vector<std::pair<std::string, size_t>> frames;
    auto pushFrame = [&](const std::string& id) {
        color[id] = 1;
        stack.push_back(id);
        frames.emplace_back(id, 0);
    };
    for (const auto& n : g.nodes) {
        if (color[n.id] != 0) continue;
        pushFrame(n.id);
        bool found = false;
        while (!frames.empty() && !found) {
            auto& fr = frames.back();
            const std::string& u = fr.first;
            auto it = adj.find(u);
            const size_t deg = (it == adj.end()) ? 0 : it->second.size();
            if (fr.second < deg) {
                const std::string v = it->second[fr.second++];
                if (color[v] == 0) {
                    pushFrame(v);
                } else if (color[v] == 1) {
                    auto sit = std::find(stack.begin(), stack.end(), v);
                    cyclePath.assign(sit, stack.end());
                    cyclePath.push_back(v);
                    found = true;
                }
            } else {
                color[u] = 2;
                stack.pop_back();
                frames.pop_back();
            }
        }
        if (found) break;
    }
    if (!cyclePath.empty()) {
        Value details = Value::object();
        Value arr = Value::array();
        for (const auto& id : cyclePath) arr.push(Value::str(id));
        details.set("cyclePath", std::move(arr));
        details.set("sourceNodeId", Value::str(cyclePath.front()));
        details.set("targetNodeId", Value::str(cyclePath[cyclePath.size() - 2]));
        const std::string& edgeTarget = cyclePath.back();
        std::string edgeId;
        for (const auto& c : g.connections) {
            if (c.enabled && c.sourceNodeId == cyclePath[cyclePath.size() - 2] && c.targetNodeId == edgeTarget) {
                edgeId = c.id;
                break;
            }
        }
        addIssue(r, "ROUTING_CYCLE_DETECTED", "la conexion introduciria un ciclo de audio",
                 cyclePath.front(), edgeId, "target", std::move(details));
    }
    // Reutilizar validacion estructural de dawgraph sobre el grafo habilitado.
    std::vector<RoutingValidationIssue> convIssues;
    auto doc = routingGraphToGraphDocument(p, p.sampleRate > 0 ? p.sampleRate : 48000, 512, &convIssues, false);
    for (auto& i : convIssues) r.errors.push_back(std::move(i));
    if (doc) {
        // Solo validar si el modelo basico es coherente; GraphValidation usa
        // los descriptores routing.* registrados en dawgraph.
        daw::graph::NodeRegistry registry;
        daw::graph::ValidationOptions opt;
        opt.maxNodes = static_cast<int>(kMaxRoutingNodes);
        opt.maxConnections = static_cast<int>(kMaxRoutingConnections);
        auto vr = daw::graph::validateGraphDocument(*doc, registry, opt);
        for (const auto& e : vr.errors) {
            // Evitar duplicar errores de dominio ya reportados con codigo propio.
            if (e.code == "GRAPH_CYCLE_NOT_ALLOWED" && !cyclePath.empty()) continue;
            RoutingValidationIssue i;
            i.code = "GRAPH_" + e.code;
            i.message = e.message;
            i.nodeId = e.nodeId;
            i.connectionId = e.edgeId;
            i.field = e.paramId.empty() ? e.portId : e.paramId;
            Value d = e.details;
            if (d.isObject()) {
                d.set("graphCode", Value::str(e.code));
                i.details = std::move(d);
            }
            r.errors.push_back(std::move(i));
        }
    }
    r.valid = r.errors.empty();
    return r;
}

std::optional<daw::graph::GraphDocument> routingGraphToGraphDocument(
    const Project& p, int sampleRate, int maxBlockFrames, std::vector<RoutingValidationIssue>* issues,
    bool includeDisabled) {
    const RoutingGraph& rg = p.routing;
    daw::graph::GraphDocument doc = daw::graph::createGraphDocument("project.routing", p.name, daw::graph::GraphDomain::Routing);
    doc.processing.pdcEnabled = p.pdcEnabled;
    doc.processing.maxBlockFrames = std::max(1, std::min(8192, maxBlockFrames));
    doc.processing.maxEventsPerBlock = 256;
    std::map<std::string, std::string> typeOfNode;
    std::map<Id, const Track*> trackById;
    for (const auto& t : p.tracks) trackById[t.id] = &t;
    for (const auto& n : rg.nodes) {
        std::string typeId;
        int64_t latency = 0;
        switch (n.kind) {
            case RoutingNodeKind::Track: typeId = "routing.track"; break;
            case RoutingNodeKind::Bus: typeId = "routing.bus"; break;
            case RoutingNodeKind::Return: typeId = "routing.return"; break;
            case RoutingNodeKind::Master: typeId = "routing.master"; break;
        }
        if (n.kind != RoutingNodeKind::Master) {
            auto tit = trackById.find(n.trackId);
            if (tit != trackById.end())
                latency = daw::audio::trackLatencySamples(*tit->second, sampleRate > 0 ? sampleRate : 48000, &p);
        } else {
            latency = daw::audio::chainLatencySamples(p.masterEffects, sampleRate > 0 ? sampleRate : 48000, &p);
        }
        daw::graph::NodeInstance ni;
        ni.nodeId = n.id;
        ni.typeId = typeId;
        ni.typeVersion = 1;
        ni.name = n.id;
        ni.parameters.emplace_back("latencySamples", latency);
        doc.graph.nodes.push_back(std::move(ni));
        typeOfNode[n.id] = typeId;
    }
    for (const auto& c : rg.connections) {
        if (!c.enabled && !includeDisabled) continue;
        if (!typeOfNode.count(c.sourceNodeId) || !typeOfNode.count(c.targetNodeId)) continue;
        daw::graph::Connection gc;
        gc.edgeId = c.id;
        gc.from = {c.sourceNodeId, "out"};
        gc.to = {c.targetNodeId, c.kind == RoutingConnectionKind::Sidechain ? "sidechain" : "in"};
        gc.feedback = false;
        gc.feedbackGain = 1.0;
        doc.graph.connections.push_back(std::move(gc));
    }
    (void)issues;
    return doc;
}

} // namespace daw::core
