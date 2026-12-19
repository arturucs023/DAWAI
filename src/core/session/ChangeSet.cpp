#include "core/session/ChangeSet.hpp"
#include "core/RoutingGraph.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace daw::core::session {

namespace {

using json::Value;

bool diffDouble(double a, double b) {
    return std::fabs(a - b) > 1e-12;
}

Value noteData(const MidiNote& n) {
    Value j = Value::object();
    j.set("id", Value::integer(n.id));
    j.set("pitch", Value::integer(n.pitch));
    j.set("startTick", Value::integer(n.startTick));
    j.set("lengthTicks", Value::integer(n.lengthTicks));
    j.set("velocity", Value::integer(n.velocity));
    j.set("channel", Value::integer(n.channel));
    j.set("probability", Value::integer(n.probability));
    return j;
}

Value instrumentData(const InstrumentRef& ins) {
    Value j = Value::object();
    j.set("kind", Value::str(ins.kind));
    j.set("preset", Value::str(ins.preset));
    if (!ins.pluginStateBase64.empty()) j.set("pluginStateBase64", Value::str(ins.pluginStateBase64));
    if (!ins.pluginClassId.empty()) j.set("pluginClassId", Value::str(ins.pluginClassId));
    if (!ins.params.empty()) {
        Value ps = Value::array();
        for (const auto& kv : ins.params) {
            Value p = Value::object();
            p.set("id", Value::integer(kv.first));
            p.set("value", Value::number(kv.second));
            ps.push(std::move(p));
        }
        j.set("params", std::move(ps));
    }
    return j;
}

Value effectData(const EffectDef& e) {
    Value j = Value::object();
    j.set("id", Value::integer(e.id));
    j.set("kind", Value::str(e.kind));
    j.set("enabled", Value::boolean(e.enabled));
    if (!e.fxGridId.empty()) j.set("fxGridId", Value::str(e.fxGridId));
    if (!e.pluginPath.empty()) j.set("pluginPath", Value::str(e.pluginPath));
    if (!e.pluginClassId.empty()) j.set("pluginClassId", Value::str(e.pluginClassId));
    if (!e.pluginStateBase64.empty()) j.set("pluginStateBase64", Value::str(e.pluginStateBase64));
    if (!e.pluginParams.empty()) {
        Value ps = Value::array();
        for (const auto& kv : e.pluginParams) {
            Value p = Value::object();
            p.set("id", Value::integer(kv.first));
            p.set("value", Value::number(kv.second));
            ps.push(std::move(p));
        }
        j.set("pluginParams", std::move(ps));
    }
    Value ps = Value::object();
    for (const auto& kv : e.params) ps.set(kv.first, Value::number(kv.second));
    j.set("params", std::move(ps));
    return j;
}

Value trackSummary(const Track& t) {
    Value j = Value::object();
    j.set("id", Value::integer(t.id));
    j.set("kind", Value::str(toString(t.kind)));
    j.set("name", Value::str(t.name));
    j.set("gainDb", Value::number(t.gainDb));
    j.set("pan", Value::number(t.pan));
    j.set("mute", Value::boolean(t.mute));
    j.set("solo", Value::boolean(t.solo));
    j.set("color", Value::str(t.color));
    j.set("groupId", Value::integer(t.groupId));
    j.set("monitor", Value::boolean(t.monitor));
    j.set("instrument", t.instrument ? instrumentData(*t.instrument) : Value::null());
    Value effs = Value::array();
    for (const auto& e : t.effects) effs.push(effectData(e));
    j.set("effects", std::move(effs));
    Value sends = Value::array();
    for (const auto& s : t.sends) {
        Value sj = Value::object();
        sj.set("busTrackId", Value::integer(s.busTrackId));
        sj.set("gainDb", Value::number(s.gainDb));
        sends.push(std::move(sj));
    }
    j.set("sends", std::move(sends));
    j.set("midiClipCount", Value::integer(static_cast<int64_t>(t.midiClips.size())));
    j.set("audioClipCount", Value::integer(static_cast<int64_t>(t.audioClips.size())));
    return j;
}

Value midiClipData(const Track& t, const MidiClip& c) {
    Value j = Value::object();
    j.set("id", Value::integer(c.id));
    j.set("trackId", Value::integer(t.id));
    j.set("kind", Value::str("midi"));
    j.set("name", Value::str(c.name));
    j.set("startTick", Value::integer(c.startTick));
    j.set("lengthTicks", Value::integer(c.lengthTicks));
    j.set("noteCount", Value::integer(static_cast<int64_t>(c.notes.size())));
    return j;
}

Value audioClipData(const Track& t, const AudioClip& c) {
    Value j = Value::object();
    j.set("id", Value::integer(c.id));
    j.set("trackId", Value::integer(t.id));
    j.set("kind", Value::str("audio"));
    j.set("name", Value::str(c.name));
    j.set("startTick", Value::integer(c.startTick));
    j.set("lengthTicks", Value::integer(c.lengthTicks));
    j.set("sourcePath", Value::str(c.sourcePath));
    j.set("offsetTicks", Value::integer(c.offsetTicks));
    j.set("fadeInTicks", Value::integer(c.fadeInTicks));
    j.set("fadeOutTicks", Value::integer(c.fadeOutTicks));
    return j;
}

void addTopic(ProjectDiffResult& out, const std::string& topic) {
    if (std::find(out.topics.begin(), out.topics.end(), topic) == out.topics.end())
        out.topics.push_back(topic);
}

Value makeChange(const std::string& topic, const std::string& entity, const std::string& kind,
                 int64_t id, int64_t trackId = 0, int64_t clipId = 0, int64_t effectId = 0) {
    Value c = Value::object();
    c.set("topic", Value::str(topic));
    c.set("entity", Value::str(entity));
    c.set("kind", Value::str(kind));
    if (id != 0) c.set("id", Value::integer(id));
    if (trackId != 0) c.set("trackId", Value::integer(trackId));
    if (clipId != 0) c.set("clipId", Value::integer(clipId));
    if (effectId != 0) c.set("effectId", Value::integer(effectId));
    return c;
}

void pushChange(ProjectDiffResult& out, Value change) {
    const Value* topic = change.find("topic");
    if (topic && topic->isString()) addTopic(out, topic->asString());
    out.changes.push(std::move(change));
    ++out.changeCount;
}

void addChangedFields(Value& change, const std::vector<std::string>& fields) {
    Value arr = Value::array();
    for (const auto& f : fields) arr.push(Value::str(f));
    change.set("fields", std::move(arr));
}

bool sameInstrument(const std::optional<InstrumentRef>& a, const std::optional<InstrumentRef>& b) {
    if (a.has_value() != b.has_value()) return false;
    if (!a) return true;
    return json::stringify(instrumentData(*a)) == json::stringify(instrumentData(*b));
}

bool sameEffect(const EffectDef& a, const EffectDef& b) {
    return json::stringify(effectData(a)) == json::stringify(effectData(b));
}

void diffNotesForClip(const Track& track, const MidiClip& before, const MidiClip& after,
                      ProjectDiffResult& out, size_t maxNoteChanges,
                      std::vector<Value>& noteChanges, std::set<int64_t>& affectedClips,
                      bool& notesTruncated) {
    std::map<int64_t, const MidiNote*> mapBefore, mapAfter;
    for (const auto& n : before.notes) mapBefore[n.id] = &n;
    for (const auto& n : after.notes) mapAfter[n.id] = &n;
    auto canAdd = [&]() -> bool {
        if (noteChanges.size() >= maxNoteChanges) { notesTruncated = true; return false; }
        return true;
    };
    for (const auto& kv : mapAfter) {
        const MidiNote& n = *kv.second;
        auto it = mapBefore.find(kv.first);
        if (it == mapBefore.end()) {
            if (!canAdd()) continue;
            Value c = makeChange("notes", "note", "created", n.id, track.id, after.id);
            c.set("data", noteData(n));
            noteChanges.push_back(std::move(c));
            affectedClips.insert(after.id);
            ++out.noteChanges;
        } else {
            const MidiNote& o = *it->second;
            bool changed = o.pitch != n.pitch || o.startTick != n.startTick ||
                           o.lengthTicks != n.lengthTicks || o.velocity != n.velocity ||
                           o.channel != n.channel || o.probability != n.probability;
            if (changed) {
                if (!canAdd()) continue;
                Value c = makeChange("notes", "note", "updated", n.id, track.id, after.id);
                Value fields = Value::array();
                if (o.pitch != n.pitch) fields.push(Value::str("pitch"));
                if (o.startTick != n.startTick) fields.push(Value::str("startTick"));
                if (o.lengthTicks != n.lengthTicks) fields.push(Value::str("lengthTicks"));
                if (o.velocity != n.velocity) fields.push(Value::str("velocity"));
                if (o.channel != n.channel) fields.push(Value::str("channel"));
                if (o.probability != n.probability) fields.push(Value::str("probability"));
                c.set("fields", std::move(fields));
                c.set("data", noteData(n));
                noteChanges.push_back(std::move(c));
                affectedClips.insert(after.id);
                ++out.noteChanges;
            }
        }
    }
    for (const auto& kv : mapBefore) {
        if (mapAfter.count(kv.first)) continue;
        if (!canAdd()) continue;
        Value c = makeChange("notes", "note", "deleted", kv.first, track.id, before.id);
        noteChanges.push_back(std::move(c));
        affectedClips.insert(before.id);
        ++out.noteChanges;
    }
}

void diffClipsAndNotes(const Track& tb, const Track& ta, ProjectDiffResult& out,
                       size_t maxNoteChanges, std::vector<Value>& noteChanges,
                       std::set<int64_t>& affectedClips, bool& notesTruncated) {
    // MIDI clips
    std::map<int64_t, const MidiClip*> mb, ma;
    for (const auto& c : tb.midiClips) mb[c.id] = &c;
    for (const auto& c : ta.midiClips) ma[c.id] = &c;
    for (const auto& kv : ma) {
        const MidiClip& c = *kv.second;
        auto it = mb.find(kv.first);
        if (it == mb.end()) {
            Value ch = makeChange("clip", "clip", "created", c.id, ta.id, c.id);
            ch.set("clipKind", Value::str("midi"));
            ch.set("data", midiClipData(ta, c));
            pushChange(out, std::move(ch));
            // Todas las notas del clip creado son creadas.
            MidiClip empty;
            empty.id = c.id;
            diffNotesForClip(ta, empty, c, out, maxNoteChanges, noteChanges, affectedClips, notesTruncated);
        } else {
            const MidiClip& o = *it->second;
            std::vector<std::string> fields;
            if (o.name != c.name) fields.push_back("name");
            if (o.startTick != c.startTick) fields.push_back("startTick");
            if (o.lengthTicks != c.lengthTicks) fields.push_back("lengthTicks");
            if (o.notes.size() != c.notes.size()) fields.push_back("noteCount");
            if (!fields.empty()) {
                Value ch = makeChange("clip", "clip", "updated", c.id, ta.id, c.id);
                ch.set("clipKind", Value::str("midi"));
                addChangedFields(ch, fields);
                ch.set("data", midiClipData(ta, c));
                pushChange(out, std::move(ch));
            }
            diffNotesForClip(ta, o, c, out, maxNoteChanges, noteChanges, affectedClips, notesTruncated);
        }
    }
    for (const auto& kv : mb) {
        if (ma.count(kv.first)) continue;
        Value ch = makeChange("clip", "clip", "deleted", kv.first, tb.id, kv.first);
        ch.set("clipKind", Value::str("midi"));
        pushChange(out, std::move(ch));
    }
    // Audio clips
    std::map<int64_t, const AudioClip*> ab, aa;
    for (const auto& c : tb.audioClips) ab[c.id] = &c;
    for (const auto& c : ta.audioClips) aa[c.id] = &c;
    for (const auto& kv : aa) {
        const AudioClip& c = *kv.second;
        auto it = ab.find(kv.first);
        if (it == ab.end()) {
            Value ch = makeChange("clip", "clip", "created", c.id, ta.id, c.id);
            ch.set("clipKind", Value::str("audio"));
            ch.set("data", audioClipData(ta, c));
            pushChange(out, std::move(ch));
        } else {
            const AudioClip& o = *it->second;
            std::vector<std::string> fields;
            if (o.name != c.name) fields.push_back("name");
            if (o.startTick != c.startTick) fields.push_back("startTick");
            if (o.lengthTicks != c.lengthTicks) fields.push_back("lengthTicks");
            if (o.sourcePath != c.sourcePath) fields.push_back("sourcePath");
            if (o.offsetTicks != c.offsetTicks) fields.push_back("offsetTicks");
            if (o.fadeInTicks != c.fadeInTicks) fields.push_back("fadeInTicks");
            if (o.fadeOutTicks != c.fadeOutTicks) fields.push_back("fadeOutTicks");
            if (!fields.empty()) {
                Value ch = makeChange("clip", "clip", "updated", c.id, ta.id, c.id);
                ch.set("clipKind", Value::str("audio"));
                addChangedFields(ch, fields);
                ch.set("data", audioClipData(ta, c));
                pushChange(out, std::move(ch));
            }
        }
    }
    for (const auto& kv : ab) {
        if (aa.count(kv.first)) continue;
        Value ch = makeChange("clip", "clip", "deleted", kv.first, tb.id, kv.first);
        ch.set("clipKind", Value::str("audio"));
        pushChange(out, std::move(ch));
    }
}

void diffEffectsAndInstrument(const Track& tb, const Track& ta, ProjectDiffResult& out) {
    if (!sameInstrument(tb.instrument, ta.instrument)) {
        std::string kind = !tb.instrument ? "created" : (!ta.instrument ? "deleted" : "updated");
        Value ch = makeChange("instrument", "instrument", kind, ta.id, ta.id, 0, 0);
        ch.set("data", ta.instrument ? instrumentData(*ta.instrument) : Value::null());
        if (ta.instrument) ch.set("instrument", instrumentData(*ta.instrument));
        pushChange(out, std::move(ch));
    }
    std::map<int64_t, const EffectDef*> eb, ea;
    for (const auto& e : tb.effects) eb[e.id] = &e;
    for (const auto& e : ta.effects) ea[e.id] = &e;
    for (const auto& kv : ea) {
        const EffectDef& e = *kv.second;
        auto it = eb.find(kv.first);
        if (it == eb.end()) {
            Value ch = makeChange("effects", "effect", "created", e.id, ta.id, 0, e.id);
            ch.set("data", effectData(e));
            pushChange(out, std::move(ch));
        } else if (!sameEffect(*it->second, e)) {
            Value ch = makeChange("effects", "effect", "updated", e.id, ta.id, 0, e.id);
            ch.set("data", effectData(e));
            pushChange(out, std::move(ch));
        }
    }
    for (const auto& kv : eb) {
        if (ea.count(kv.first)) continue;
        Value ch = makeChange("effects", "effect", "deleted", kv.first, ta.id, 0, kv.first);
        pushChange(out, std::move(ch));
    }
}

void diffTrackScalars(const Track& tb, const Track& ta, ProjectDiffResult& out) {
    std::vector<std::string> fields;
    if (tb.kind != ta.kind) fields.push_back("kind");
    if (tb.name != ta.name) fields.push_back("name");
    if (diffDouble(tb.gainDb, ta.gainDb)) fields.push_back("gainDb");
    if (diffDouble(tb.pan, ta.pan)) fields.push_back("pan");
    if (tb.mute != ta.mute) fields.push_back("mute");
    if (tb.solo != ta.solo) fields.push_back("solo");
    if (tb.color != ta.color) fields.push_back("color");
    if (tb.groupId != ta.groupId) fields.push_back("groupId");
    if (tb.monitor != ta.monitor) fields.push_back("monitor");
    if (tb.midiClips.size() != ta.midiClips.size()) fields.push_back("midiClipCount");
    if (tb.audioClips.size() != ta.audioClips.size()) fields.push_back("audioClipCount");
    if (!sameInstrument(tb.instrument, ta.instrument)) fields.push_back("instrument");
    if (json::stringify([&]() { Value a = Value::array(); for (const auto& e : tb.effects) a.push(effectData(e)); return a; }()) !=
        json::stringify([&]() { Value a = Value::array(); for (const auto& e : ta.effects) a.push(effectData(e)); return a; }()))
        fields.push_back("effects");
    if (tb.sends.size() != ta.sends.size()) fields.push_back("sends");
    else {
        for (size_t i = 0; i < tb.sends.size(); ++i) {
            if (tb.sends[i].busTrackId != ta.sends[i].busTrackId ||
                diffDouble(tb.sends[i].gainDb, ta.sends[i].gainDb)) {
                fields.push_back("sends");
                break;
            }
        }
    }
    if (!fields.empty()) {
        Value ch = makeChange("track", "track", "updated", ta.id, ta.id);
        addChangedFields(ch, fields);
        ch.set("data", trackSummary(ta));
        pushChange(out, std::move(ch));
    }
}

void diffRoutingGraph(const RoutingGraph& before, const RoutingGraph& after, ProjectDiffResult& out) {
    auto nodeMap = [](const RoutingGraph& g) {
        std::map<std::string, const RoutingNode*> m;
        for (const auto& n : g.nodes) m[n.id] = &n;
        return m;
    };
    auto connMap = [](const RoutingGraph& g) {
        std::map<std::string, const RoutingConnection*> m;
        for (const auto& c : g.connections) m[c.id] = &c;
        return m;
    };
    auto na = nodeMap(before), nb = nodeMap(after);
    for (const auto& kv : nb) {
        auto it = na.find(kv.first);
        if (it == na.end()) {
            Value ch = makeChange("routing", "routing_node", "created", 0);
            ch.set("routingId", Value::str(kv.first));
            ch.set("data", routingNodeToJson(*kv.second));
            pushChange(out, std::move(ch));
        } else if (json::stringify(routingNodeToJson(*it->second)) != json::stringify(routingNodeToJson(*kv.second))) {
            Value ch = makeChange("routing", "routing_node", "updated", 0);
            ch.set("routingId", Value::str(kv.first));
            ch.set("data", routingNodeToJson(*kv.second));
            pushChange(out, std::move(ch));
        }
    }
    for (const auto& kv : na) {
        if (nb.count(kv.first)) continue;
        Value ch = makeChange("routing", "routing_node", "deleted", 0);
        ch.set("routingId", Value::str(kv.first));
        ch.set("data", routingNodeToJson(*kv.second));
        pushChange(out, std::move(ch));
    }
    auto ca = connMap(before), cb = connMap(after);
    for (const auto& kv : cb) {
        auto it = ca.find(kv.first);
        if (it == ca.end()) {
            Value ch = makeChange("routing", "routing_connection", "created", 0);
            ch.set("routingId", Value::str(kv.first));
            ch.set("data", routingConnectionToJson(*kv.second));
            pushChange(out, std::move(ch));
        } else if (json::stringify(routingConnectionToJson(*it->second)) != json::stringify(routingConnectionToJson(*kv.second))) {
            Value ch = makeChange("routing", "routing_connection", "updated", 0);
            ch.set("routingId", Value::str(kv.first));
            ch.set("data", routingConnectionToJson(*kv.second));
            pushChange(out, std::move(ch));
        }
    }
    for (const auto& kv : ca) {
        if (cb.count(kv.first)) continue;
        Value ch = makeChange("routing", "routing_connection", "deleted", 0);
        ch.set("routingId", Value::str(kv.first));
        ch.set("data", routingConnectionToJson(*kv.second));
        pushChange(out, std::move(ch));
    }
    if (before.graphId != after.graphId) {
        Value ch = makeChange("routing", "routing", "updated", 0);
        Value data = Value::object();
        data.set("graphId", Value::str(after.graphId));
        ch.set("data", std::move(data));
        pushChange(out, std::move(ch));
    }
}

Value fxNodeChangeData(const daw::graph::NodeInstance& n) {
    Value j = Value::object();
    j.set("nodeId", Value::str(n.nodeId));
    j.set("typeId", Value::str(n.typeId));
    j.set("typeVersion", Value::integer(n.typeVersion));
    j.set("name", Value::str(n.name));
    j.set("bypass", Value::boolean(n.bypass));
    Value params = Value::object();
    for (const auto& kv : n.parameters) params.set(kv.first, daw::graph::paramValueToJson(kv.second));
    j.set("parameters", std::move(params));
    if (n.metadata.isObject() && !n.metadata.asObject().empty()) j.set("metadata", n.metadata);
    if (n.typeId == "fx.plugin") {
        Value st = Value::object();
        for (const char* k : {"pluginFormat", "pluginPath", "pluginClassId"}) {
            if (const Value* v = n.state.find(k); v && v->isString()) st.set(k, *v);
        }
        j.set("plugin", std::move(st));
    }
    return j;
}

Value fxEdgeChangeData(const daw::graph::Connection& c) {
    Value j = Value::object();
    j.set("edgeId", Value::str(c.edgeId));
    j.set("fromNode", Value::str(c.from.nodeId));
    j.set("fromPort", Value::str(c.from.portId));
    j.set("toNode", Value::str(c.to.nodeId));
    j.set("toPort", Value::str(c.to.portId));
    j.set("feedback", Value::boolean(c.feedback));
    j.set("feedbackGain", Value::number(c.feedbackGain));
    return j;
}

void diffFxGrids(const std::vector<FxGridInstance>& before, const std::vector<FxGridInstance>& after,
                 ProjectDiffResult& out) {
    std::map<std::string, const FxGridInstance*> mb, ma;
    for (const auto& fx : before) mb[fx.id] = &fx;
    for (const auto& fx : after) ma[fx.id] = &fx;
    auto fxChange = [&](const std::string& entity, const std::string& kind, const std::string& instanceId,
                        const std::string& entityId, const std::string& fieldName, Value data) {
        Value ch = makeChange("fxgrid", entity, kind, 0);
        ch.set("instanceId", Value::str(instanceId));
        ch.set("fxgridId", Value::str(entityId));
        ch.set("fxgridEntityType", Value::str(entity));
        ch.set(fieldName, Value::str(entityId));
        ch.set("data", std::move(data));
        pushChange(out, std::move(ch));
    };
    for (const auto& kv : ma) {
        const FxGridInstance& a = *kv.second;
        auto it = mb.find(kv.first);
        if (it == mb.end()) {
            Value data = Value::object();
            data.set("id", Value::str(a.id));
            data.set("name", Value::str(a.name));
            data.set("presetId", Value::str(a.presetId));
            data.set("bypass", Value::boolean(a.bypass));
            data.set("nodeCount", Value::integer(static_cast<int64_t>(a.graph.graph.nodes.size())));
            data.set("connectionCount", Value::integer(static_cast<int64_t>(a.graph.graph.connections.size())));
            data.set("macros", fxMacrosToJson(a.macros));
            fxChange("fxgrid_device", "created", a.id, a.id, "instanceId", std::move(data));
            for (const auto& n : a.graph.graph.nodes)
                fxChange("fxgrid_node", "created", a.id, n.nodeId, "nodeId", fxNodeChangeData(n));
            for (const auto& c : a.graph.graph.connections)
                fxChange("fxgrid_connection", "created", a.id, c.edgeId, "edgeId", fxEdgeChangeData(c));
            for (const auto& m : a.macros)
                fxChange("fxgrid_macro", "created", a.id, m.id, "macroId",
                         fxMacrosToJson({m}).asArray().front());
            continue;
        }
        // a = instancia despues; b = instancia antes.
        const FxGridInstance& b = *it->second;
        if (a.name != b.name || a.bypass != b.bypass || a.presetId != b.presetId ||
            json::stringify(a.metadata) != json::stringify(b.metadata)) {
            Value data = Value::object();
            data.set("id", Value::str(a.id));
            data.set("name", Value::str(a.name));
            data.set("presetId", Value::str(a.presetId));
            data.set("bypass", Value::boolean(a.bypass));
            fxChange("fxgrid_device", "updated", a.id, a.id, "instanceId", std::move(data));
        }
        // Nodos
        std::map<std::string, const daw::graph::NodeInstance*> beforeNodes, afterNodes;
        for (const auto& n : b.graph.graph.nodes) beforeNodes[n.nodeId] = &n;
        for (const auto& n : a.graph.graph.nodes) afterNodes[n.nodeId] = &n;
        for (const auto& nkv : afterNodes) {
            auto nit = beforeNodes.find(nkv.first);
            if (nit == beforeNodes.end()) {
                fxChange("fxgrid_node", "created", a.id, nkv.first, "nodeId", fxNodeChangeData(*nkv.second));
            } else if (json::stringify(fxNodeChangeData(*nit->second)) != json::stringify(fxNodeChangeData(*nkv.second))) {
                fxChange("fxgrid_node", "updated", a.id, nkv.first, "nodeId", fxNodeChangeData(*nkv.second));
            }
        }
        for (const auto& nkv : beforeNodes) {
            if (afterNodes.count(nkv.first)) continue;
            fxChange("fxgrid_node", "deleted", a.id, nkv.first, "nodeId", fxNodeChangeData(*nkv.second));
        }
        // Conexiones
        std::map<std::string, const daw::graph::Connection*> beforeEdges, afterEdges;
        for (const auto& c : b.graph.graph.connections) beforeEdges[c.edgeId] = &c;
        for (const auto& c : a.graph.graph.connections) afterEdges[c.edgeId] = &c;
        for (const auto& ekv : afterEdges) {
            auto eit = beforeEdges.find(ekv.first);
            if (eit == beforeEdges.end()) {
                fxChange("fxgrid_connection", "created", a.id, ekv.first, "edgeId", fxEdgeChangeData(*ekv.second));
            } else if (json::stringify(fxEdgeChangeData(*eit->second)) != json::stringify(fxEdgeChangeData(*ekv.second))) {
                fxChange("fxgrid_connection", "updated", a.id, ekv.first, "edgeId", fxEdgeChangeData(*ekv.second));
            }
        }
        for (const auto& ekv : beforeEdges) {
            if (afterEdges.count(ekv.first)) continue;
            fxChange("fxgrid_connection", "deleted", a.id, ekv.first, "edgeId", fxEdgeChangeData(*ekv.second));
        }
        // Macros y mapeos (si cambio la estructura del macro o su valor)
        std::map<std::string, const FxMacro*> beforeMacros, afterMacros;
        for (const auto& m : b.macros) beforeMacros[m.id] = &m;
        for (const auto& m : a.macros) afterMacros[m.id] = &m;
        for (const auto& mkv : afterMacros) {
            auto mit = beforeMacros.find(mkv.first);
            if (mit == beforeMacros.end()) {
                fxChange("fxgrid_macro", "created", a.id, mkv.first, "macroId",
                         fxMacrosToJson({*mkv.second}).asArray().front());
            } else if (std::fabs(mit->second->value - mkv.second->value) > 1e-12 ||
                       json::stringify(fxMacrosToJson({*mit->second})) != json::stringify(fxMacrosToJson({*mkv.second}))) {
                fxChange("fxgrid_macro", "updated", a.id, mkv.first, "macroId",
                         fxMacrosToJson({*mkv.second}).asArray().front());
            }
        }
        for (const auto& mkv : beforeMacros) {
            if (afterMacros.count(mkv.first)) continue;
            fxChange("fxgrid_macro", "deleted", a.id, mkv.first, "macroId",
                     fxMacrosToJson({*mkv.second}).asArray().front());
        }
    }
    for (const auto& kv : mb) {
        if (ma.count(kv.first)) continue;
        const FxGridInstance& b = *kv.second;
        Value data = Value::object();
        data.set("id", Value::str(b.id));
        data.set("name", Value::str(b.name));
        fxChange("fxgrid_device", "deleted", b.id, b.id, "instanceId", std::move(data));
    }
}

} // namespace

ProjectDiffResult diffProjects(const Project& before, const Project& after, size_t maxNoteChanges) {
    ProjectDiffResult out;
    if (maxNoteChanges == 0) maxNoteChanges = 1;

    // Project metadata.
    std::vector<std::string> pf;
    Value pfv = Value::object();
    auto addPf = [&](const char* key, Value val) {
        pf.push_back(key);
        pfv.set(key, std::move(val));
    };
    if (before.name != after.name) addPf("name", Value::str(after.name));
    if (diffDouble(before.tempoBpm, after.tempoBpm)) addPf("tempoBpm", Value::number(after.tempoBpm));
    if (before.timeSigNumerator != after.timeSigNumerator) addPf("timeSigNumerator", Value::integer(after.timeSigNumerator));
    if (before.timeSigDenominator != after.timeSigDenominator) addPf("timeSigDenominator", Value::integer(after.timeSigDenominator));
    if (before.sampleRate != after.sampleRate) addPf("sampleRate", Value::integer(after.sampleRate));
    if (before.loopEndTick != after.loopEndTick) addPf("loopEndTick", Value::integer(after.loopEndTick));
    if (before.pdcEnabled != after.pdcEnabled) addPf("pdcEnabled", Value::boolean(after.pdcEnabled));
    if (diffDouble(before.masterGainDb, after.masterGainDb)) addPf("masterGainDb", Value::number(after.masterGainDb));
    if (before.id != after.id) addPf("id", Value::integer(after.id));
    if (!pf.empty()) {
        Value ch = makeChange("project", "project", "updated", after.id);
        Value fa = Value::array();
        for (const auto& f : pf) fa.push(Value::str(f));
        ch.set("fields", std::move(fa));
        ch.set("data", pfv);
        pushChange(out, std::move(ch));
    }
    // Automation/markers/regions/groups changes (compact property replacement).
    auto appendMetaArrayIfChanged = [&](const char* key, const Value& beforeVal, const Value& afterVal) {
        if (json::stringify(beforeVal) == json::stringify(afterVal)) return;
        Value ch = makeChange("project", "project", "updated", after.id);
        Value fa = Value::array();
        fa.push(Value::str(key));
        ch.set("fields", std::move(fa));
        Value data = Value::object();
        data.set(key, afterVal);
        ch.set("data", std::move(data));
        pushChange(out, std::move(ch));
    };
    Value bLanes = Value::array(), aLanes = Value::array();
    for (const auto& l : before.automationLanes) {
        Value lj = Value::object();
        lj.set("id", Value::integer(l.id)); lj.set("trackId", Value::integer(l.trackId));
        lj.set("target", Value::str(l.target)); lj.set("effectId", Value::integer(l.effectId));
        lj.set("paramId", Value::integer(l.paramId));
        if (!l.key.empty()) lj.set("key", Value::str(l.key));
        Value pts = Value::array();
        for (const auto& p : l.points) {
            Value pj = Value::object(); pj.set("id", Value::integer(p.id)); pj.set("tick", Value::integer(p.tick));
            pj.set("value", Value::number(p.value)); pj.set("curve", Value::str(p.curve)); pts.push(std::move(pj));
        }
        lj.set("points", std::move(pts)); bLanes.push(std::move(lj));
    }
    for (const auto& l : after.automationLanes) {
        Value lj = Value::object();
        lj.set("id", Value::integer(l.id)); lj.set("trackId", Value::integer(l.trackId));
        lj.set("target", Value::str(l.target)); lj.set("effectId", Value::integer(l.effectId));
        lj.set("paramId", Value::integer(l.paramId));
        if (!l.key.empty()) lj.set("key", Value::str(l.key));
        Value pts = Value::array();
        for (const auto& p : l.points) {
            Value pj = Value::object(); pj.set("id", Value::integer(p.id)); pj.set("tick", Value::integer(p.tick));
            pj.set("value", Value::number(p.value)); pj.set("curve", Value::str(p.curve)); pts.push(std::move(pj));
        }
        lj.set("points", std::move(pts)); aLanes.push(std::move(lj));
    }
    appendMetaArrayIfChanged("automationLanes", bLanes, aLanes);
    Value bMarkers = Value::array(), aMarkers = Value::array();
    for (const auto& m : before.markers) { Value x = Value::object(); x.set("id", Value::integer(m.id)); x.set("name", Value::str(m.name)); x.set("tick", Value::integer(m.tick)); bMarkers.push(std::move(x)); }
    for (const auto& m : after.markers) { Value x = Value::object(); x.set("id", Value::integer(m.id)); x.set("name", Value::str(m.name)); x.set("tick", Value::integer(m.tick)); aMarkers.push(std::move(x)); }
    appendMetaArrayIfChanged("markers", bMarkers, aMarkers);
    Value bRegions = Value::array(), aRegions = Value::array();
    for (const auto& r : before.regions) { Value x = Value::object(); x.set("id", Value::integer(r.id)); x.set("name", Value::str(r.name)); x.set("startTick", Value::integer(r.startTick)); x.set("endTick", Value::integer(r.endTick)); bRegions.push(std::move(x)); }
    for (const auto& r : after.regions) { Value x = Value::object(); x.set("id", Value::integer(r.id)); x.set("name", Value::str(r.name)); x.set("startTick", Value::integer(r.startTick)); x.set("endTick", Value::integer(r.endTick)); aRegions.push(std::move(x)); }
    appendMetaArrayIfChanged("regions", bRegions, aRegions);
    Value bGroups = Value::array(), aGroups = Value::array();
    for (const auto& g : before.groups) { Value x = Value::object(); x.set("id", Value::integer(g.id)); x.set("name", Value::str(g.name)); x.set("color", Value::str(g.color)); bGroups.push(std::move(x)); }
    for (const auto& g : after.groups) { Value x = Value::object(); x.set("id", Value::integer(g.id)); x.set("name", Value::str(g.name)); x.set("color", Value::str(g.color)); aGroups.push(std::move(x)); }
    appendMetaArrayIfChanged("groups", bGroups, aGroups);

    std::map<int64_t, const Track*> tb, ta;
    for (const auto& t : before.tracks) tb[t.id] = &t;
    for (const auto& t : after.tracks) ta[t.id] = &t;

    std::vector<Value> noteChanges;
    std::set<int64_t> affectedClips;
    bool notesTruncated = false;

    for (const auto& kv : ta) {
        const Track& a = *kv.second;
        auto it = tb.find(kv.first);
        if (it == tb.end()) {
            Value ch = makeChange("track", "track", "created", a.id, a.id);
            ch.set("data", trackSummary(a));
            pushChange(out, std::move(ch));
            if (a.instrument) {
                Value ins = makeChange("instrument", "instrument", "created", a.id, a.id, 0, 0);
                ins.set("data", instrumentData(*a.instrument));
                ins.set("instrument", instrumentData(*a.instrument));
                pushChange(out, std::move(ins));
            }
            for (const auto& e : a.effects) {
                Value ec = makeChange("effects", "effect", "created", e.id, a.id, 0, e.id);
                ec.set("data", effectData(e));
                pushChange(out, std::move(ec));
            }
            Track empty;
            empty.id = a.id;
            diffClipsAndNotes(empty, a, out, maxNoteChanges, noteChanges, affectedClips, notesTruncated);
        } else {
            const Track& b = *it->second;
            diffTrackScalars(b, a, out);
            diffEffectsAndInstrument(b, a, out);
            diffClipsAndNotes(b, a, out, maxNoteChanges, noteChanges, affectedClips, notesTruncated);
        }
    }
    for (const auto& kv : tb) {
        if (ta.count(kv.first)) continue;
        const Track& b = *kv.second;
        Value ch = makeChange("track", "track", "deleted", b.id, b.id);
        pushChange(out, std::move(ch));
        for (const auto& c : b.midiClips) {
            Value cc = makeChange("clip", "clip", "deleted", c.id, b.id, c.id);
            cc.set("clipKind", Value::str("midi"));
            pushChange(out, std::move(cc));
        }
        for (const auto& c : b.audioClips) {
            Value cc = makeChange("clip", "clip", "deleted", c.id, b.id, c.id);
            cc.set("clipKind", Value::str("audio"));
            pushChange(out, std::move(cc));
        }
    }

    if (notesTruncated) {
        out.notesTruncated = true;
        out.requiresRefresh = true;
        addTopic(out, "notes");
        for (int64_t cid : affectedClips) out.affectedClipIds.push(Value::integer(cid));
        // No enviar cambios de notas parciales: el cliente debe resincronizar.
    } else {
        for (auto& nc : noteChanges) pushChange(out, std::move(nc));
    }
    if (out.changes.asArray().size() > 8192) out.requiresRefresh = true;
    if (out.topics.empty() && out.changeCount > 0) out.topics.push_back("project");
    diffRoutingGraph(before.routing, after.routing, out);
    diffFxGrids(before.fxGrids, after.fxGrids, out);
    return out;
}

ProjectDiffResult projectResetDiff(const Project& after) {
    ProjectDiffResult out;
    Value ch = makeChange("project", "project", "reset", after.id);
    Value data = Value::object();
    data.set("name", Value::str(after.name));
    data.set("tempoBpm", Value::number(after.tempoBpm));
    data.set("timeSigNumerator", Value::integer(after.timeSigNumerator));
    data.set("timeSigDenominator", Value::integer(after.timeSigDenominator));
    data.set("sampleRate", Value::integer(after.sampleRate));
    data.set("loopEndTick", Value::integer(after.loopEndTick));
    data.set("pdcEnabled", Value::boolean(after.pdcEnabled));
    data.set("masterGainDb", Value::number(after.masterGainDb));
    data.set("trackCount", Value::integer(static_cast<int64_t>(after.tracks.size())));
    ch.set("data", std::move(data));
    pushChange(out, std::move(ch));
    out.requiresRefresh = true;
    addTopic(out, "project");
    return out;
}

json::Value buildChangeSetJson(const ProjectDiffResult& diff, const ChangeSetMeta& meta) {
    Value cs = Value::object();
    cs.set("sessionId", Value::str(meta.sessionId));
    cs.set("previousRevision", Value::integer(meta.previousRevision));
    cs.set("revision", Value::integer(meta.revision));
    cs.set("actor", Value::str(meta.actor));
    cs.set("clientId", Value::str(meta.clientId));
    if (!meta.opId.empty()) cs.set("opId", Value::str(meta.opId));
    cs.set("command", Value::str(meta.command));
    cs.set("batch", Value::boolean(meta.batch));
    if (meta.batch) {
        cs.set("batchItems", Value::integer(meta.batchItems));
        // Un unico ChangeSet representa el lote completo confirmado.
        cs.set("batchStart", Value::boolean(true));
        cs.set("batchEnd", Value::boolean(true));
        cs.set("batchIndex", Value::integer(0));
    }
    cs.set("requiresRefresh", Value::boolean(diff.requiresRefresh));
    if (diff.notesTruncated) cs.set("notesTruncated", Value::boolean(true));
    if (!diff.affectedClipIds.asArray().empty()) cs.set("affectedClipIds", diff.affectedClipIds);
    Value topics = Value::array();
    for (const auto& t : diff.topics) topics.push(Value::str(t));
    cs.set("topics", std::move(topics));
    cs.set("changes", diff.changes);
    return cs;
}

} // namespace daw::core::session
