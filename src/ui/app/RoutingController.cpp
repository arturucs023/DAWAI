#include "ui/app/RoutingController.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <algorithm>
#include <cmath>

#include "ui/app/AgentActivityController.hpp"
#include "ui/app/ProjectController.hpp"
#include "ui/app/WorkspaceState.hpp"
#include "ui/bridge/DispatcherClient.hpp"

namespace daw::ui {
namespace {

using daw::json::Value;

double dOf(const Value* v, double def = 0.0) { return (v && v->isNumber()) ? v->asDouble() : def; }
qint64 iOf(const Value* v, qint64 def = 0) { return (v && v->isNumber()) ? v->asInt() : def; }
QString sOf(const Value* v, const QString& def = QString()) {
    return (v && v->isString()) ? QString::fromStdString(v->asString()) : def;
}
bool bOf(const Value* v, bool def = false) { return (v && v->isBool()) ? v->asBool() : def; }

QVariant variantFromJson(const Value& v, int depth = 0) {
    if (depth > 12) return QVariant();
    switch (v.type()) {
        case Value::Type::Null: return QVariant();
        case Value::Type::Bool: return v.asBool();
        case Value::Type::Int: return QVariant::fromValue<qlonglong>(v.asInt());
        case Value::Type::Double: return v.asDouble();
        case Value::Type::String: return QString::fromStdString(v.asString());
        case Value::Type::Array: {
            QVariantList arr;
            for (const auto& e : v.asArray()) arr.append(variantFromJson(e, depth + 1));
            return arr;
        }
        case Value::Type::Object: {
            QVariantMap obj;
            for (const auto& kv : v.asObject()) obj.insert(QString::fromStdString(kv.first), variantFromJson(kv.second, depth + 1));
            return obj;
        }
    }
    return QVariant();
}

QVariantMap mapFromJson(const Value* v) {
    if (!v || !v->isObject()) return {};
    return variantFromJson(*v).toMap();
}

bool parseJson(const QByteArray& bytes, Value& out) {
    auto parsed = daw::json::parse(std::string(bytes.constData(), static_cast<size_t>(bytes.size())));
    if (!parsed.value) return false;
    out = std::move(*parsed.value);
    return true;
}

QString formatBridgeError(const BridgeReply& reply) {
    QString msg = reply.errorMessage.isEmpty() ? QStringLiteral("operacion rechazada") : reply.errorMessage;
    if (reply.errorDetailsJson.isEmpty()) return msg;
    Value d;
    if (!parseJson(reply.errorDetailsJson.toUtf8(), d) || !d.isObject()) return msg;
    QStringList parts;
    if (const Value* cp = d.find("cyclePath"); cp && cp->isArray()) {
        QStringList nodes;
        for (const auto& n : cp->asArray()) if (n.isString()) nodes << QString::fromStdString(n.asString());
        if (!nodes.isEmpty()) parts << QStringLiteral("ciclo: ") + nodes.join(QStringLiteral(" -> "));
    }
    if (const Value* s = d.find("sourceNodeId"); s && s->isString())
        parts << QStringLiteral("origen: ") + QString::fromStdString(s->asString());
    if (const Value* t = d.find("targetNodeId"); t && t->isString())
        parts << QStringLiteral("destino: ") + QString::fromStdString(t->asString());
    if (const Value* e = d.find("edgeId"); e && e->isString())
        parts << QStringLiteral("conexion: ") + QString::fromStdString(e->asString());
    if (const Value* pc = d.find("projectChanged"); pc && pc->isBool() && !pc->asBool())
        parts << QStringLiteral("proyecto sin cambios");
    if (const Value* limit = d.find("maxValue"); limit && limit->isNumber()) {
        if (const Value* field = d.find("field"); field && field->isString())
            parts << QStringLiteral("limite %1=%2").arg(QString::fromStdString(field->asString())).arg(limit->asDouble());
    }
    if (!parts.isEmpty()) msg += QStringLiteral(" (") + parts.join(QStringLiteral("; ")) + QStringLiteral(")");
    return msg;
}

} // namespace

RoutingController::RoutingController(DispatcherClient* client, ProjectController* project, WorkspaceState* workspace,
                                     QObject* parent)
    : QObject(parent), m_client(client), m_project(project), m_workspace(workspace) {
    m_levelsTimer = new QTimer(this);
    m_levelsTimer->setTimerType(Qt::CoarseTimer);
    m_levelsTimer->setInterval(125);
    connect(m_levelsTimer, &QTimer::timeout, this, &RoutingController::onLevelsTimer);
    if (m_project) {
        connect(m_project, &ProjectController::snapshotAppliedEvent, this, &RoutingController::onSnapshotApplied);
        connect(m_project, &ProjectController::changeSetAppliedEvent, this, &RoutingController::onChangeSetApplied);
    }
    if (m_client) {
        connect(m_client, &DispatcherClient::connectionStateChanged, this, &RoutingController::onSessionStateChanged);
        connect(m_client, &DispatcherClient::readyChanged, this, [this]() {
            if (m_client && m_client->ready()) {
                scheduleRefresh();
                scheduleLatency();
                scheduleEngineInfo();
            }
        });
    }
}

RoutingController::~RoutingController() = default;

void RoutingController::setAgentActivity(AgentActivityController* agent) {
    if (m_agent == agent) return;
    if (m_agent) disconnect(m_agent, nullptr, this, nullptr);
    m_agent = agent;
    if (m_agent && m_agent->highlights()) {
        connect(m_agent->highlights(), &HighlightListModel::highlightChanged, this, [this]() {
            ++m_highlightRevision;
            emit highlightsChanged();
        });
        connect(m_agent->highlights(), &HighlightListModel::countChanged, this, [this]() {
            ++m_highlightRevision;
            emit highlightsChanged();
        });
    }
    ++m_highlightRevision;
    emit highlightsChanged();
}

double RoutingController::outputLatencyMs() const {
    return m_sampleRate > 0 ? m_outputLatencySamples * 1000.0 / static_cast<double>(m_sampleRate) : 0.0;
}

void RoutingController::reset() {
    m_rawNodes.clear();
    m_rawEdges.clear();
    m_nodes.clear();
    m_edges.clear();
    m_levels.clear();
    m_outgoing.clear();
    m_incoming.clear();
    m_edgeDelay.clear();
    m_nodeLatency.clear();
    m_selectedNodeId.clear();
    m_selectedConnectionId.clear();
    m_selectedNodeIds.clear();
    m_levelsAvailable = false;
    m_outputLatencySamples = 0;
    m_valid = true;
    m_validationErrors.clear();
    m_validationText = QStringLiteral("Routing valido");
    m_engineInfo.clear();
    m_engineSummary = QStringLiteral("Motor en vivo no consultado");
    emit routingChanged();
    emit selectionChanged();
    emit validationChanged();
    emit latencyChanged();
    emit levelsChanged();
    emit engineInfoChanged();
    emit stateChanged();
}

void RoutingController::updateValidationText() {
    if (m_validationErrors.isEmpty()) {
        m_validationText = m_valid ? QStringLiteral("Routing valido") : QStringLiteral("Routing invalido");
    } else {
        m_validationText = m_validationErrors.first();
        if (m_validationErrors.size() > 1)
            m_validationText += QStringLiteral(" (+%1)").arg(m_validationErrors.size() - 1);
    }
}

void RoutingController::applyRoutingJson(const Value& routing) {
    m_rawNodes.clear();
    m_rawEdges.clear();
    if (!routing.isObject()) return;
    const Value* ns = routing.find("nodes");
    if (ns && ns->isArray()) {
        for (const auto& nj : ns->asArray()) {
            RawNode n;
            n.id = sOf(nj.find("id"));
            n.kind = sOf(nj.find("kind"));
            n.type = sOf(nj.find("type"));
            n.name = sOf(nj.find("name"));
            n.trackId = iOf(nj.find("trackId"));
            n.metadata = mapFromJson(nj.find("metadata"));
            if (const Value* ui = nj.find("metadata") ? nj.find("metadata")->find("ui") : nullptr; ui && ui->isObject()) {
                const Value* xv = ui->find("x"); const Value* yv = ui->find("y");
                if (xv && xv->isNumber() && yv && yv->isNumber()) {
                    n.hasExplicitPos = true;
                    n.x = xv->asDouble();
                    n.y = yv->asDouble();
                }
            }
            if (!n.id.isEmpty()) m_rawNodes.push_back(std::move(n));
        }
    }
    const Value* cs = routing.find("connections");
    if (cs && cs->isArray()) {
        for (const auto& cj : cs->asArray()) {
            RawEdge e;
            e.id = sOf(cj.find("id"));
            e.source = sOf(cj.find("source"));
            e.target = sOf(cj.find("target"));
            e.type = sOf(cj.find("type"), sOf(cj.find("kind"), QStringLiteral("direct")));
            e.gainDb = dOf(cj.find("gainDb"));
            e.enabled = bOf(cj.find("enabled"), true);
            e.sendMode = sOf(cj.find("sendMode"), QStringLiteral("post_fader"));
            e.targetEffectId = iOf(cj.find("targetEffectId"));
            e.sourceTrackId = iOf(cj.find("sourceTrackId"));
            e.targetTrackId = iOf(cj.find("targetTrackId"));
            e.metadata = mapFromJson(cj.find("metadata"));
            if (!e.id.isEmpty()) m_rawEdges.push_back(std::move(e));
        }
    }
}

void RoutingController::applyDescribeResult(const Value& result) {
    const Value* routing = result.find("routing");
    if (!routing || !routing->isObject()) return;
    m_revision = static_cast<int>(iOf(result.find("projectRevision"), iOf(result.find("stateVersion"), m_revision)));
    m_sampleRate = static_cast<int>(iOf(result.find("sampleRate"), m_sampleRate));
    m_valid = bOf(routing->find("valid"), true);
    m_validationErrors.clear();
    if (const Value* errs = result.find("errors"); errs && errs->isArray()) {
        for (const auto& e : errs->asArray()) {
            const QString code = sOf(e.find("code"));
            const QString msg = sOf(e.find("message"));
            m_validationErrors << (code.isEmpty() ? msg : (code + QStringLiteral(": ") + msg));
        }
    }
    m_rawNodes.clear();
    m_rawEdges.clear();
    if (const Value* ns = routing->find("nodes"); ns && ns->isArray()) {
        for (const auto& nj : ns->asArray()) {
            RawNode n;
            n.id = sOf(nj.find("id"));
            n.type = sOf(nj.find("type"));
            n.kind = sOf(nj.find("kind"));
            n.name = sOf(nj.find("name"));
            n.trackId = iOf(nj.find("trackId"));
            n.trackKind = sOf(nj.find("trackKind"));
            n.color = sOf(nj.find("color"));
            n.gainDb = dOf(nj.find("gainDb"));
            n.pan = dOf(nj.find("pan"));
            n.mute = bOf(nj.find("mute"));
            n.solo = bOf(nj.find("solo"));
            if (const Value* ins = nj.find("instrument"); ins && ins->isObject()) {
                n.instrumentKind = sOf(ins->find("kind"));
                n.instrumentPreset = sOf(ins->find("preset"));
            }
            n.chainLatencySamples = static_cast<int>(iOf(nj.find("chainLatencySamples")));
            n.effects = variantFromJson(nj.find("effects") ? *nj.find("effects") : Value::array()).toList();
            n.compressorEffectIds = variantFromJson(nj.find("compressorEffectIds") ? *nj.find("compressorEffectIds") : Value::array()).toList();
            n.inputs = variantFromJson(nj.find("inputs") ? *nj.find("inputs") : Value::array()).toList();
            n.outputs = variantFromJson(nj.find("outputs") ? *nj.find("outputs") : Value::array()).toList();
            n.metadata = mapFromJson(nj.find("metadata"));
            if (const Value* ui = nj.find("metadata") ? nj.find("metadata")->find("ui") : nullptr; ui && ui->isObject()) {
                const Value* xv = ui->find("x"); const Value* yv = ui->find("y");
                if (xv && xv->isNumber() && yv && yv->isNumber()) {
                    n.hasExplicitPos = true;
                    n.x = xv->asDouble();
                    n.y = yv->asDouble();
                }
            }
            if (!n.id.isEmpty()) m_rawNodes.push_back(std::move(n));
        }
    }
    if (const Value* cs = routing->find("connections"); cs && cs->isArray()) {
        for (const auto& cj : cs->asArray()) {
            RawEdge e;
            e.id = sOf(cj.find("id"));
            e.source = sOf(cj.find("source"));
            e.target = sOf(cj.find("target"));
            e.type = sOf(cj.find("type"), sOf(cj.find("kind"), QStringLiteral("direct")));
            e.gainDb = dOf(cj.find("gainDb"));
            e.enabled = bOf(cj.find("enabled"), true);
            e.sendMode = sOf(cj.find("sendMode"), QStringLiteral("post_fader"));
            e.targetEffectId = iOf(cj.find("targetEffectId"));
            e.sourceTrackId = iOf(cj.find("sourceTrackId"));
            e.targetTrackId = iOf(cj.find("targetTrackId"));
            e.metadata = mapFromJson(cj.find("metadata"));
            if (!e.id.isEmpty()) m_rawEdges.push_back(std::move(e));
        }
    }
    updateSelectionAfterDataChange();
    enrich();
    updateValidationText();
    emit routingChanged();
    emit validationChanged();
    emit stateChanged();
}

void RoutingController::enrich() {
    // Actualiza datos de presentacion desde ProjectController (fuente unica
    // tambien para Mixer) sin duplicar estado musical en el controlador.
    for (auto& n : m_rawNodes) {
        if (n.kind == QStringLiteral("master")) {
            n.type = QStringLiteral("master");
            n.name = QStringLiteral("Master");
            continue;
        }
        if (m_project && n.trackId != 0) {
            const QVariantMap ti = m_project->trackInfo(n.trackId);
            if (ti.value(QStringLiteral("found")).toBool()) {
                n.name = ti.value(QStringLiteral("name")).toString();
                n.trackKind = ti.value(QStringLiteral("kind")).toString();
                n.color = ti.value(QStringLiteral("color")).toString();
                n.gainDb = ti.value(QStringLiteral("gainDb")).toDouble();
                n.pan = ti.value(QStringLiteral("pan")).toDouble();
                n.mute = ti.value(QStringLiteral("mute")).toBool();
                n.solo = ti.value(QStringLiteral("solo")).toBool();
                n.instrumentKind = ti.value(QStringLiteral("instrumentKind")).toString();
                n.instrumentPreset = ti.value(QStringLiteral("instrumentPreset")).toString();
                if (n.type.isEmpty()) {
                    if (n.kind == QStringLiteral("return")) n.type = QStringLiteral("return");
                    else if (n.kind == QStringLiteral("bus")) n.type = QStringLiteral("bus");
                    else if (n.trackKind == QStringLiteral("audio")) n.type = QStringLiteral("audio_track");
                    else n.type = QStringLiteral("midi_track");
                }
            }
        }
    }
    // Auto-layout determinista para nodos sin posicion explicita persistida.
    QList<int> tracks, buses, returns, masters;
    for (int i = 0; i < m_rawNodes.size(); ++i) {
        const auto& n = m_rawNodes.at(i);
        if (n.kind == QStringLiteral("master")) masters.append(i);
        else if (n.kind == QStringLiteral("return")) returns.append(i);
        else if (n.kind == QStringLiteral("bus")) buses.append(i);
        else tracks.append(i);
    }
    const int rowsPerColumn = 10;
    const double colW = 270.0, rowH = 102.0, startX = 40.0, startY = 36.0;
    int nextCol = 0;
    auto placeGroup = [&](const QList<int>& group) {
        if (group.isEmpty()) return;
        int maxUsedCol = 0;
        for (int k = 0; k < group.size(); ++k) {
            const int col = nextCol + k / rowsPerColumn;
            const int row = k % rowsPerColumn;
            maxUsedCol = std::max(maxUsedCol, col);
            auto& n = m_rawNodes[group.at(k)];
            if (n.hasExplicitPos) continue;
            n.x = startX + col * colW;
            n.y = startY + row * rowH;
        }
        nextCol = maxUsedCol + 1;
    };
    placeGroup(tracks);
    placeGroup(buses);
    placeGroup(returns);
    for (int idx : masters) {
        auto& n = m_rawNodes[idx];
        if (!n.hasExplicitPos) {
            n.x = startX + std::max(1, nextCol) * colW;
            n.y = startY + 20.0;
        }
    }

    m_outgoing.clear();
    m_incoming.clear();
    for (const auto& e : m_rawEdges) {
        m_outgoing[e.source].append(e.id);
        m_incoming[e.target].append(e.id);
    }

    m_nodes.clear();
    m_nodes.reserve(m_rawNodes.size());
    for (const auto& n : m_rawNodes) {
        QVariantMap m;
        m.insert(QStringLiteral("id"), n.id);
        m.insert(QStringLiteral("type"), n.type);
        m.insert(QStringLiteral("kind"), n.kind);
        m.insert(QStringLiteral("trackId"), QVariant::fromValue<qlonglong>(n.trackId));
        m.insert(QStringLiteral("name"), n.name);
        m.insert(QStringLiteral("trackKind"), n.trackKind);
        m.insert(QStringLiteral("color"), n.color);
        m.insert(QStringLiteral("x"), n.x);
        m.insert(QStringLiteral("y"), n.y);
        m.insert(QStringLiteral("width"), 190.0);
        m.insert(QStringLiteral("height"), 80.0);
        m.insert(QStringLiteral("gainDb"), n.gainDb);
        m.insert(QStringLiteral("pan"), n.pan);
        m.insert(QStringLiteral("mute"), n.mute);
        m.insert(QStringLiteral("solo"), n.solo);
        m.insert(QStringLiteral("instrumentKind"), n.instrumentKind);
        m.insert(QStringLiteral("instrumentPreset"), n.instrumentPreset);
        m.insert(QStringLiteral("chainLatencySamples"), n.chainLatencySamples);
        m.insert(QStringLiteral("effects"), n.effects);
        m.insert(QStringLiteral("compressorEffectIds"), n.compressorEffectIds);
        m.insert(QStringLiteral("inputs"), n.inputs);
        m.insert(QStringLiteral("outputs"), n.outputs);
        m.insert(QStringLiteral("metadata"), n.metadata);
        m.insert(QStringLiteral("nodeLatencySamples"), m_nodeLatency.value(n.id, n.chainLatencySamples));
        m.insert(QStringLiteral("level"), levelForNode(n.id));
        m.insert(QStringLiteral("highlight"), highlightForNode(n.id));
        m_nodes.append(m);
    }
    m_edges.clear();
    m_edges.reserve(m_rawEdges.size());
    for (const auto& e : m_rawEdges) {
        QVariantMap m;
        m.insert(QStringLiteral("id"), e.id);
        m.insert(QStringLiteral("source"), e.source);
        m.insert(QStringLiteral("target"), e.target);
        m.insert(QStringLiteral("type"), e.type);
        m.insert(QStringLiteral("kind"), e.type);
        m.insert(QStringLiteral("gainDb"), e.gainDb);
        m.insert(QStringLiteral("enabled"), e.enabled);
        m.insert(QStringLiteral("sendMode"), e.sendMode);
        m.insert(QStringLiteral("targetEffectId"), QVariant::fromValue<qlonglong>(e.targetEffectId));
        m.insert(QStringLiteral("sourceTrackId"), QVariant::fromValue<qlonglong>(e.sourceTrackId));
        m.insert(QStringLiteral("targetTrackId"), QVariant::fromValue<qlonglong>(e.targetTrackId));
        m.insert(QStringLiteral("delaySamples"), QVariant::fromValue<qlonglong>(m_edgeDelay.value(e.id, 0)));
        m.insert(QStringLiteral("metadata"), e.metadata);
        m_edges.append(m);
    }
}

void RoutingController::rebuildOutgoingMaps() {
    m_outgoing.clear();
    m_incoming.clear();
    for (const auto& e : m_rawEdges) {
        m_outgoing[e.source].append(e.id);
        m_incoming[e.target].append(e.id);
    }
}

void RoutingController::updateSelectionAfterDataChange() {
    QSet<QString> nodeIds;
    for (const auto& n : m_rawNodes) nodeIds.insert(n.id);
    QSet<QString> edgeIds;
    for (const auto& e : m_rawEdges) edgeIds.insert(e.id);
    QStringList keep;
    for (const auto& id : m_selectedNodeIds) if (nodeIds.contains(id)) keep << id;
    bool changed = keep != m_selectedNodeIds;
    m_selectedNodeIds = keep;
    if (!m_selectedNodeId.isEmpty() && !nodeIds.contains(m_selectedNodeId)) {
        m_selectedNodeId.clear();
        changed = true;
    }
    if (m_selectedNodeId.isEmpty() && !m_selectedNodeIds.isEmpty())
        m_selectedNodeId = m_selectedNodeIds.first();
    if (!m_selectedConnectionId.isEmpty() && !edgeIds.contains(m_selectedConnectionId)) {
        m_selectedConnectionId.clear();
        changed = true;
    }
    if (changed) emit selectionChanged();
}

void RoutingController::refresh() {
    if (!m_client || !m_client->ready() || m_client->closing()) return;
    m_refreshScheduled = false;
    RequestOptions opts;
    opts.priority = RequestPriority::Background;
    opts.coalesceKey = QStringLiteral("routing:describe");
    opts.notifyOnError = false;
    QPointer<RoutingController> self(this);
    m_client->requestObject(QStringLiteral("routing.describe"), opts, [this, self](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        Value res;
        if (!parseJson(reply.resultJson, res) || !res.isObject()) return;
        applyDescribeResult(res);
        scheduleLatency();
        scheduleEngineInfo();
    });
}

void RoutingController::scheduleRefresh() {
    if (m_refreshScheduled) return;
    m_refreshScheduled = true;
    QTimer::singleShot(0, this, [this]() { if (m_refreshScheduled) refresh(); });
}

void RoutingController::refreshLatency() {
    if (!m_client || !m_client->ready() || m_client->closing()) return;
    m_latencyScheduled = false;
    RequestOptions opts;
    opts.priority = RequestPriority::Background;
    opts.coalesceKey = QStringLiteral("routing:get_latency");
    opts.notifyOnError = false;
    QPointer<RoutingController> self(this);
    m_client->requestObject(QStringLiteral("routing.get_latency"), opts, [this, self](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        Value res;
        if (!parseJson(reply.resultJson, res) || !res.isObject()) return;
        m_sampleRate = static_cast<int>(iOf(res.find("sampleRate"), m_sampleRate));
        m_outputLatencySamples = static_cast<int>(iOf(res.find("outputLatencySamples"), 0));
        m_edgeDelay.clear();
        m_nodeLatency.clear();
        if (const Value* cs = res.find("connections"); cs && cs->isArray()) {
            for (const auto& c : cs->asArray())
                m_edgeDelay.insert(sOf(c.find("id")), iOf(c.find("compensationDelaySamples")));
        }
        if (const Value* ns = res.find("nodes"); ns && ns->isArray()) {
            for (const auto& n : ns->asArray())
                m_nodeLatency.insert(sOf(n.find("nodeId")), static_cast<int>(iOf(n.find("latencySamples"))));
        }
        emit latencyChanged();
        enrich();
        emit routingChanged();
    });
}

void RoutingController::scheduleLatency() {
    if (m_latencyScheduled) return;
    m_latencyScheduled = true;
    QTimer::singleShot(0, this, [this]() { if (m_latencyScheduled) refreshLatency(); });
}

void RoutingController::refreshEngineInfo() {
    if (!m_client || !m_client->ready() || m_client->closing()) return;
    m_engineScheduled = false;
    RequestOptions opts;
    opts.priority = RequestPriority::Background;
    opts.coalesceKey = QStringLiteral("routing:inspect");
    opts.notifyOnError = false;
    QPointer<RoutingController> self(this);
    m_client->requestObject(QStringLiteral("routing.inspect"), opts, [this, self](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        Value res;
        if (!parseJson(reply.resultJson, res) || !res.isObject()) return;
        const Value* eng = res.find("engine");
        QVariantMap info = mapFromJson(eng);
        m_engineInfo = info;
        if (eng && eng->isObject() && bOf(eng->find("available"), false)) {
            const bool ready = bOf(eng->find("audioReady"), false);
            const bool playing = bOf(eng->find("playing"), false);
            const QString device = sOf(eng->find("deviceName"));
            const qint64 transitions = iOf(eng->find("topologyTransitions"));
            const qint64 hot = iOf(eng->find("hotParameterUpdates"));
            const qint64 overruns = iOf(eng->find("callbackOverruns"));
            const qint64 latency = iOf(eng->find("outputLatencySamples"));
            m_engineSummary = QStringLiteral("%1%2 · latencia %3 · transiciones %4 · hot params %5%6")
                .arg(ready ? (device.isEmpty() ? QStringLiteral("Audio activo") : device) : QStringLiteral("Sin audio"))
                .arg(playing ? QStringLiteral(" (reproduciendo)") : QString())
                .arg(latency).arg(transitions).arg(hot)
                .arg(overruns > 0 ? QStringLiteral(" · overruns ") + QString::number(overruns) : QString());
        } else {
            m_engineSummary = QStringLiteral("Sin motor de audio en vivo");
        }
        emit engineInfoChanged();
    });
}

void RoutingController::scheduleEngineInfo() {
    if (m_engineScheduled) return;
    m_engineScheduled = true;
    QTimer::singleShot(0, this, [this]() { if (m_engineScheduled) refreshEngineInfo(); });
}

void RoutingController::refreshLevels() {
    if (!m_client || !m_client->ready() || m_client->closing()) return;
    RequestOptions opts;
    opts.priority = RequestPriority::Background;
    opts.coalesceKey = QStringLiteral("routing:levels");
    opts.notifyOnError = false;
    QPointer<RoutingController> self(this);
    m_client->requestObject(QStringLiteral("routing.get_levels"), opts, [this, self](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        Value res;
        if (!parseJson(reply.resultJson, res) || !res.isObject()) return;
        const bool avail = bOf(res.find("available"), false) && res.find("levels") && res.find("levels")->isArray();
        m_levelsAvailable = avail;
        m_levels.clear();
        if (avail) {
            for (const auto& lj : res.find("levels")->asArray()) {
                const QString nodeId = sOf(lj.find("nodeId"));
                if (nodeId.isEmpty()) continue;
                QVariantMap lm;
                lm.insert(QStringLiteral("available"), true);
                lm.insert(QStringLiteral("peakL"), dOf(lj.find("peakL")));
                lm.insert(QStringLiteral("peakR"), dOf(lj.find("peakR")));
                lm.insert(QStringLiteral("rms"), dOf(lj.find("rms")));
                lm.insert(QStringLiteral("peakLDb"), dOf(lj.find("peakLDb")));
                lm.insert(QStringLiteral("peakRDb"), dOf(lj.find("peakRDb")));
                lm.insert(QStringLiteral("rmsDb"), dOf(lj.find("rmsDb")));
                lm.insert(QStringLiteral("clipped"), bOf(lj.find("clipped"), false));
                m_levels.insert(nodeId, lm);
            }
        }
        ++m_levelsRevision;
        emit levelsChanged();
    });
}

void RoutingController::onLevelsTimer() {
    if (!m_viewActive || !m_playing) {
        m_levelsTimer->stop();
        return;
    }
    ++m_tickCounter;
    refreshLevels();
    if (m_tickCounter % 12 == 0) refreshEngineInfo();
}

void RoutingController::setViewActive(bool active) {
    if (m_viewActive == active) return;
    m_viewActive = active;
    if (active) {
        refreshLevels();
        if (m_playing) m_levelsTimer->start();
        scheduleEngineInfo();
    } else {
        m_levelsTimer->stop();
    }
}

void RoutingController::setPlaying(bool playing) {
    if (m_playing == playing) return;
    m_playing = playing;
    if (m_playing) {
        if (m_viewActive) {
            refreshLevels();
            m_levelsTimer->start();
        }
        scheduleEngineInfo();
    } else {
        m_levelsTimer->stop();
        if (m_viewActive) refreshLevels();
        scheduleEngineInfo();
    }
}

void RoutingController::notifyInteraction(const QString& kind) {
    if (m_agent) m_agent->notifyManualInteraction(kind);
}

QVariantMap RoutingController::nodeInfo(const QString& id) const {
    for (const auto& v : m_nodes) {
        if (v.toMap().value(QStringLiteral("id")).toString() == id) return v.toMap();
    }
    return {};
}

QVariantMap RoutingController::connectionInfo(const QString& id) const {
    for (const auto& v : m_edges) {
        if (v.toMap().value(QStringLiteral("id")).toString() == id) return v.toMap();
    }
    return {};
}

QVariantMap RoutingController::levelForNode(const QString& id) const {
    if (!m_levelsAvailable) {
        QVariantMap m;
        m.insert(QStringLiteral("available"), false);
        m.insert(QStringLiteral("reason"), QStringLiteral("telemetria no disponible"));
        return m;
    }
    return m_levels.value(id, QVariantMap{{QStringLiteral("available"), true}, {QStringLiteral("peakL"), 0.0},
                                          {QStringLiteral("peakR"), 0.0}, {QStringLiteral("rms"), 0.0},
                                          {QStringLiteral("clipped"), false}});
}

QVariantMap RoutingController::highlightForNode(const QString& id) const {
    if (!m_agent) return QVariantMap{{QStringLiteral("found"), false}};
    return m_agent->highlightForRouting(QStringLiteral("routing_node"), id);
}

QVariantMap RoutingController::highlightForConnection(const QString& id) const {
    if (!m_agent) return QVariantMap{{QStringLiteral("found"), false}};
    return m_agent->highlightForRouting(QStringLiteral("routing_connection"), id);
}

double RoutingController::connectionDelay(const QString& id) const { return static_cast<double>(m_edgeDelay.value(id, 0)); }
int RoutingController::nodeLatency(const QString& id) const { return m_nodeLatency.value(id, 0); }

QString RoutingController::nodeName(const QString& id) const {
    const auto info = nodeInfo(id);
    return info.isEmpty() ? id : info.value(QStringLiteral("name")).toString();
}

QString RoutingController::connectionSummary(const QString& id) const {
    const auto e = connectionInfo(id);
    if (e.isEmpty()) return id;
    return QStringLiteral("%1 → %2 · %3 · %4 dB · %5")
        .arg(e.value(QStringLiteral("source")).toString(), e.value(QStringLiteral("target")).toString(),
             e.value(QStringLiteral("type")).toString())
        .arg(e.value(QStringLiteral("gainDb")).toDouble(), 0, 'f', 1)
        .arg(e.value(QStringLiteral("enabled")).toBool() ? QStringLiteral("on") : QStringLiteral("off"));
}

QStringList RoutingController::outgoingConnectionIds(const QString& nodeId) const {
    return m_outgoing.value(nodeId);
}
QStringList RoutingController::incomingConnectionIds(const QString& nodeId) const {
    return m_incoming.value(nodeId);
}

QVariantMap RoutingController::compatibility(const QString& sourceNodeId, const QString& targetNodeId,
                                             const QString& kind) const {
    QVariantMap r;
    auto fail = [&](const QString& code, const QString& reason) {
        r.insert(QStringLiteral("ok"), false);
        r.insert(QStringLiteral("code"), code);
        r.insert(QStringLiteral("reason"), reason);
        return r;
    };
    const QVariantMap src = nodeInfo(sourceNodeId);
    const QVariantMap dst = nodeInfo(targetNodeId);
    if (src.isEmpty() || dst.isEmpty()) return fail(QStringLiteral("ROUTING_INVALID_REFERENCE"), QStringLiteral("Nodo inexistente"));
    if (sourceNodeId == targetNodeId) return fail(QStringLiteral("ROUTING_SELF_CONNECTION"), QStringLiteral("No se puede conectar un nodo consigo mismo"));
    const QString sk = src.value(QStringLiteral("kind")).toString();
    const QString dk = dst.value(QStringLiteral("kind")).toString();
    if (sk == QStringLiteral("master")) return fail(QStringLiteral("ROUTING_INVALID_SOURCE"), QStringLiteral("Master no puede ser origen"));
    if (kind == QStringLiteral("sidechain")) {
        if (dk == QStringLiteral("master")) return fail(QStringLiteral("ROUTING_SIDECHAIN_UNSUPPORTED_TARGET"), QStringLiteral("Master no admite sidechain"));
        if (dst.value(QStringLiteral("compressorEffectIds")).toList().isEmpty())
            return fail(QStringLiteral("ROUTING_SIDECHAIN_UNSUPPORTED_TARGET"), QStringLiteral("La pista destino no tiene compresor compatible"));
    } else if (kind == QStringLiteral("send")) {
        if (dk != QStringLiteral("bus") && dk != QStringLiteral("return"))
            return fail(QStringLiteral("ROUTING_INVALID_TARGET"), QStringLiteral("Un envio debe ir a un Bus o Return"));
        for (const auto& e : m_rawEdges) {
            if (e.enabled && e.type == kind && e.source == sourceNodeId && e.target == targetNodeId)
                return fail(QStringLiteral("ROUTING_DUPLICATE_CONNECTION"), QStringLiteral("Ya existe ese envio"));
        }
    } else if (kind == QStringLiteral("direct")) {
        if (dk == QStringLiteral("track") || dst.value(QStringLiteral("type")).toString().endsWith(QStringLiteral("_track")))
            return fail(QStringLiteral("ROUTING_INVALID_TARGET"), QStringLiteral("Una pista no admite entrada de audio directa"));
    } else {
        return fail(QStringLiteral("ROUTING_INVALID_FIELD"), QStringLiteral("Tipo de conexion desconocido"));
    }
    // Deteccion local de ciclo (aristas activas) para indicacion visual.
    QSet<QString> seen;
    QList<QString> stack{targetNodeId};
    while (!stack.isEmpty()) {
        const QString cur = stack.takeLast();
        if (cur == sourceNodeId) return fail(QStringLiteral("ROUTING_CYCLE_DETECTED"), QStringLiteral("La conexion introduciria un ciclo de audio"));
        if (seen.contains(cur)) continue;
        seen.insert(cur);
        for (const auto& e : m_rawEdges) {
            if (e.enabled && e.source == cur) stack.append(e.target);
        }
    }
    r.insert(QStringLiteral("ok"), true);
    r.insert(QStringLiteral("reason"), QString());
    return r;
}

QVariantMap RoutingController::selectedNodeInfo() const {
    if (m_selectedNodeIds.size() > 1) {
        QVariantMap m;
        m.insert(QStringLiteral("multi"), true);
        m.insert(QStringLiteral("count"), m_selectedNodeIds.size());
        QVariantList ids;
        for (const auto& id : m_selectedNodeIds) ids << id;
        m.insert(QStringLiteral("ids"), ids);
        return m;
    }
    if (m_selectedNodeId.isEmpty()) return {};
    auto n = nodeInfo(m_selectedNodeId);
    if (n.isEmpty()) return {};
    n.insert(QStringLiteral("outgoing"), QVariant(outgoingConnectionIds(m_selectedNodeId)));
    n.insert(QStringLiteral("incoming"), QVariant(incomingConnectionIds(m_selectedNodeId)));
    return n;
}

QVariantMap RoutingController::selectedConnectionInfo() const {
    if (m_selectedConnectionId.isEmpty()) return {};
    auto c = connectionInfo(m_selectedConnectionId);
    if (c.isEmpty()) return {};
    c.insert(QStringLiteral("sourceName"), nodeName(c.value(QStringLiteral("source")).toString()));
    c.insert(QStringLiteral("targetName"), nodeName(c.value(QStringLiteral("target")).toString()));
    c.insert(QStringLiteral("highlight"), highlightForConnection(m_selectedConnectionId));
    return c;
}

void RoutingController::selectNode(const QString& id, bool additive) {
    if (id.isEmpty()) { clearSelection(); return; }
    if (nodeInfo(id).isEmpty()) return;
    m_selectedConnectionId.clear();
    if (additive) {
        if (m_selectedNodeIds.contains(id)) m_selectedNodeIds.removeAll(id);
        else m_selectedNodeIds.append(id);
    } else {
        m_selectedNodeIds = {id};
    }
    m_selectedNodeId = m_selectedNodeIds.isEmpty() ? QString() : m_selectedNodeIds.last();
    emit selectionChanged();
}

void RoutingController::toggleNodeSelection(const QString& id) { selectNode(id, true); }

void RoutingController::selectNodes(const QStringList& ids) {
    QStringList valid;
    for (const auto& id : ids) if (!nodeInfo(id).isEmpty() && !valid.contains(id)) valid << id;
    m_selectedNodeIds = valid;
    m_selectedNodeId = valid.isEmpty() ? QString() : valid.first();
    m_selectedConnectionId.clear();
    emit selectionChanged();
}

void RoutingController::selectConnection(const QString& id) {
    if (id.isEmpty()) { clearSelection(); return; }
    if (connectionInfo(id).isEmpty()) return;
    m_selectedConnectionId = id;
    m_selectedNodeIds.clear();
    m_selectedNodeId.clear();
    emit selectionChanged();
}

void RoutingController::clearSelection() {
    if (m_selectedNodeId.isEmpty() && m_selectedConnectionId.isEmpty() && m_selectedNodeIds.isEmpty()) return;
    m_selectedNodeId.clear();
    m_selectedConnectionId.clear();
    m_selectedNodeIds.clear();
    emit selectionChanged();
}

void RoutingController::setSelectedNodeId(const QString& id) { selectNode(id, false); }
void RoutingController::setSelectedConnectionId(const QString& id) { selectConnection(id); }

void RoutingController::onSnapshotApplied(const QByteArray& snapshotJson) {
    Value snap;
    if (parseJson(snapshotJson, snap) && snap.isObject()) {
        const Value* proj = snap.find("project");
        if (proj && proj->isObject()) {
            if (const Value* routing = proj->find("routing"); routing && routing->isObject()) {
                applyRoutingJson(*routing);
                updateSelectionAfterDataChange();
                enrich();
                emit routingChanged();
            }
        }
    }
    scheduleRefresh();
    scheduleLatency();
    scheduleEngineInfo();
}

void RoutingController::applyChangeSetChanges(const Value& changes) {
    for (const auto& ch : changes.asArray()) {
        if (!ch.isObject()) continue;
        if (sOf(ch.find("topic")) != QStringLiteral("routing")) continue;
        const QString entity = sOf(ch.find("entity"));
        const QString kind = sOf(ch.find("kind"));
        const Value* data = ch.find("data");
        if (entity == QStringLiteral("routing_node")) {
            const QString id = sOf(data ? data->find("id") : ch.find("routingId"));
            if (id.isEmpty()) continue;
            if (kind == QStringLiteral("deleted")) {
                m_rawNodes.erase(std::remove_if(m_rawNodes.begin(), m_rawNodes.end(),
                    [&](const RawNode& n) { return n.id == id; }), m_rawNodes.end());
                m_rawEdges.erase(std::remove_if(m_rawEdges.begin(), m_rawEdges.end(),
                    [&](const RawEdge& e) { return e.source == id || e.target == id; }), m_rawEdges.end());
            } else if (data && data->isObject()) {
                RawNode* existing = nullptr;
                for (auto& n : m_rawNodes) if (n.id == id) existing = &n;
                RawNode n = existing ? *existing : RawNode{};
                n.id = id;
                n.kind = sOf(data->find("kind"), n.kind);
                n.trackId = iOf(data->find("trackId"), n.trackId);
                n.metadata = mapFromJson(data->find("metadata"));
                n.hasExplicitPos = false;
                if (const Value* ui = data->find("metadata") ? data->find("metadata")->find("ui") : nullptr; ui && ui->isObject()) {
                    const Value* xv = ui->find("x"); const Value* yv = ui->find("y");
                    if (xv && xv->isNumber() && yv && yv->isNumber()) {
                        n.hasExplicitPos = true;
                        n.x = xv->asDouble();
                        n.y = yv->asDouble();
                    }
                }
                if (existing) *existing = std::move(n);
                else m_rawNodes.push_back(std::move(n));
            }
        } else if (entity == QStringLiteral("routing_connection")) {
            const QString id = sOf(data ? data->find("id") : ch.find("routingId"));
            if (id.isEmpty()) continue;
            if (kind == QStringLiteral("deleted")) {
                m_rawEdges.erase(std::remove_if(m_rawEdges.begin(), m_rawEdges.end(),
                    [&](const RawEdge& e) { return e.id == id; }), m_rawEdges.end());
            } else if (data && data->isObject()) {
                RawEdge e;
                e.id = id;
                e.source = sOf(data->find("source"));
                e.target = sOf(data->find("target"));
                e.type = sOf(data->find("type"), QStringLiteral("direct"));
                e.gainDb = dOf(data->find("gainDb"));
                e.enabled = bOf(data->find("enabled"), true);
                e.sendMode = sOf(data->find("sendMode"), QStringLiteral("post_fader"));
                e.targetEffectId = iOf(data->find("targetEffectId"));
                e.sourceTrackId = iOf(data->find("sourceTrackId"));
                e.targetTrackId = iOf(data->find("targetTrackId"));
                e.metadata = mapFromJson(data->find("metadata"));
                RawEdge* existing = nullptr;
                for (auto& cur : m_rawEdges) if (cur.id == id) existing = &cur;
                if (existing) *existing = std::move(e);
                else m_rawEdges.push_back(std::move(e));
            }
        }
    }
}

void RoutingController::onChangeSetApplied(const QByteArray& eventJson) {
    Value ev;
    if (!parseJson(eventJson, ev) || !ev.isObject()) return;
    const Value* cs = ev.find("changeSet");
    if (!cs || !cs->isObject()) return;
    if (bOf(cs->find("requiresRefresh"), false)) return; // snapshot/resync reemplazara el estado
    const Value* changes = cs->find("changes");
    if (!changes || !changes->isArray()) return;
    bool hasRouting = false, dataDirty = false, latencyDirty = false;
    for (const auto& ch : changes->asArray()) {
        if (!ch.isObject()) continue;
        const QString topic = sOf(ch.find("topic"));
        if (topic == QStringLiteral("routing")) { hasRouting = true; dataDirty = true; latencyDirty = true; }
        else if (topic == QStringLiteral("track")) { dataDirty = true; latencyDirty = true; }
        else if (topic == QStringLiteral("effects") || topic == QStringLiteral("instrument") ||
                 topic == QStringLiteral("project") && false) { latencyDirty = true; }
    }
    if (hasRouting) {
        applyChangeSetChanges(*changes);
        updateSelectionAfterDataChange();
    }
    if (dataDirty) {
        enrich();
        emit routingChanged();
        // Refresco autoritativo coalescido para enriquecer nodos nuevos o
        // efectos/compresores sin reconstruir el proyecto ni pedir snapshot.
        scheduleRefresh();
    }
    if (latencyDirty) scheduleLatency();
    if (hasRouting) {
        scheduleEngineInfo();
        if (m_viewActive) refreshLevels();
    }
}

void RoutingController::onSessionStateChanged() {
    if (!m_client) return;
    if (m_client->connectionState() == QStringLiteral("session_closed")) reset();
}

void RoutingController::sendRoutingCommand(const QString& command, const Value& params, bool mutating, bool visualOnly) {
    if (!m_client || !m_client->ready() || m_client->closing()) {
        emit actionFinished(false, QStringLiteral("TRANSPORT_ERROR"), QStringLiteral("Puente no disponible"));
        return;
    }
    RequestOptions opts;
    opts.priority = RequestPriority::Interactive;
    opts.notifyOnError = true;
    if (mutating && m_client->isConnectedMode() && m_client->revision() > 0)
        opts.expectedRevision = m_client->revision();
    QPointer<RoutingController> self(this);
    m_client->request(command, params, opts, [this, self, mutating, visualOnly, command](const BridgeReply& reply) {
        if (!self) return;
        if (!reply.ok) {
            emit actionFinished(false, reply.errorCode, formatBridgeError(reply));
            return;
        }
        emit actionFinished(true, QString(), QString());
        if (mutating) {
            if (visualOnly) {
                scheduleRefresh();
            } else {
                scheduleRefresh();
                scheduleLatency();
                scheduleEngineInfo();
                // En modo standalone el ControlWorker no emite ChangeSets:
                // refrescar el proyecto GUI mantiene Mixer/Studio sincronizados.
                if (m_client && !m_client->isConnectedMode() && m_project) m_project->refreshAll();
            }
        }
        Q_UNUSED(command);
    });
}

void RoutingController::sendTrackCommand(const QString& command, const Value& params) {
    if (!m_client || !m_client->ready() || m_client->closing()) return;
    RequestOptions opts;
    opts.priority = RequestPriority::Interactive;
    opts.notifyOnError = true;
    if (m_client->isConnectedMode() && m_client->revision() > 0)
        opts.expectedRevision = m_client->revision();
    QPointer<RoutingController> self(this);
    m_client->request(command, params, opts, [this, self](const BridgeReply& reply) {
        if (!self) return;
        if (!reply.ok) {
            emit actionFinished(false, reply.errorCode, formatBridgeError(reply));
            return;
        }
        emit actionFinished(true, QString(), QString());
        scheduleRefresh();
        scheduleLatency();
        if (m_client && !m_client->isConnectedMode() && m_project) m_project->refreshAll();
    });
}

void RoutingController::connectNodes(const QString& sourceNodeId, const QString& targetNodeId, const QString& kind,
                                     const QString& sendMode, double gainDb, qint64 targetEffectId, bool replaceDirect,
                                     const QString& connectionId) {
    Value p = Value::object();
    p.set("sourceNodeId", Value::str(sourceNodeId.toStdString()));
    p.set("targetNodeId", Value::str(targetNodeId.toStdString()));
    p.set("kind", Value::str(kind.toStdString()));
    p.set("sendMode", Value::str(sendMode.toStdString()));
    p.set("gainDb", Value::number(gainDb));
    p.set("enabled", Value::boolean(true));
    if (targetEffectId > 0) p.set("targetEffectId", Value::integer(targetEffectId));
    if (replaceDirect) p.set("replaceDirect", Value::boolean(true));
    if (!connectionId.isEmpty()) p.set("connectionId", Value::str(connectionId.toStdString()));
    sendRoutingCommand(QStringLiteral("routing.connect"), p);
}

void RoutingController::disconnectConnection(const QString& id) {
    Value p = Value::object();
    p.set("connectionId", Value::str(id.toStdString()));
    if (m_selectedConnectionId == id) clearSelection();
    sendRoutingCommand(QStringLiteral("routing.disconnect"), p);
}

void RoutingController::setConnectionGain(const QString& id, double gainDb) {
    const auto c = connectionInfo(id);
    if (c.isEmpty()) return;
    Value p = Value::object();
    p.set("connectionId", Value::str(id.toStdString()));
    p.set("gainDb", Value::number(gainDb));
    const QString cmd = c.value(QStringLiteral("type")).toString() == QStringLiteral("send")
                            ? QStringLiteral("routing.set_send_gain")
                            : QStringLiteral("routing.update_connection");
    sendRoutingCommand(cmd, p);
}

void RoutingController::setConnectionEnabled(const QString& id, bool enabled) {
    Value p = Value::object();
    p.set("connectionId", Value::str(id.toStdString()));
    p.set("enabled", Value::boolean(enabled));
    sendRoutingCommand(QStringLiteral("routing.update_connection"), p);
}

void RoutingController::setSendMode(const QString& id, const QString& mode) {
    Value p = Value::object();
    p.set("connectionId", Value::str(id.toStdString()));
    p.set("sendMode", Value::str(mode.toStdString()));
    sendRoutingCommand(QStringLiteral("routing.set_send_mode"), p);
}

void RoutingController::moveNode(const QString& id, double x, double y) {
    Value p = Value::object();
    p.set("nodeId", Value::str(id.toStdString()));
    p.set("x", Value::number(x));
    p.set("y", Value::number(y));
    sendRoutingCommand(QStringLiteral("routing.update_node_metadata"), p, true, true);
}

void RoutingController::setNodeColor(const QString& id, const QString& color) {
    Value p = Value::object();
    p.set("nodeId", Value::str(id.toStdString()));
    p.set("color", Value::str(color.toStdString()));
    sendRoutingCommand(QStringLiteral("routing.update_node_metadata"), p, true, true);
}

void RoutingController::createBus(const QString& name) {
    Value p = Value::object();
    if (!name.trimmed().isEmpty()) p.set("name", Value::str(name.trimmed().toStdString()));
    sendRoutingCommand(QStringLiteral("routing.create_bus"), p);
}

void RoutingController::createReturn(const QString& name) {
    Value p = Value::object();
    if (!name.trimmed().isEmpty()) p.set("name", Value::str(name.trimmed().toStdString()));
    sendRoutingCommand(QStringLiteral("routing.create_return"), p);
}

void RoutingController::setTrackGain(qint64 trackId, double gainDb) {
    gainDb = std::max(-60.0, std::min(24.0, gainDb));
    Value p = Value::object();
    p.set("trackId", Value::integer(trackId));
    p.set("gainDb", Value::number(gainDb));
    sendTrackCommand(QStringLiteral("mixer.set_gain_db"), p);
}

void RoutingController::setTrackPan(qint64 trackId, double pan) {
    pan = std::max(-1.0, std::min(1.0, pan));
    Value p = Value::object();
    p.set("trackId", Value::integer(trackId));
    p.set("pan", Value::number(pan));
    sendTrackCommand(QStringLiteral("mixer.set_pan"), p);
}

void RoutingController::toggleTrackMute(qint64 trackId) {
    if (!m_project) return;
    const auto ti = m_project->trackInfo(trackId);
    const bool cur = ti.value(QStringLiteral("mute")).toBool();
    Value p = Value::object();
    p.set("trackId", Value::integer(trackId));
    p.set("mute", Value::boolean(!cur));
    sendTrackCommand(QStringLiteral("mixer.set_mute"), p);
}

void RoutingController::toggleTrackSolo(qint64 trackId) {
    if (!m_project) return;
    const auto ti = m_project->trackInfo(trackId);
    const bool cur = ti.value(QStringLiteral("solo")).toBool();
    Value p = Value::object();
    p.set("trackId", Value::integer(trackId));
    p.set("solo", Value::boolean(!cur));
    sendTrackCommand(QStringLiteral("mixer.set_solo"), p);
}

void RoutingController::setMasterGain(double gainDb) {
    gainDb = std::max(-60.0, std::min(12.0, gainDb));
    Value p = Value::object();
    p.set("gainDb", Value::number(gainDb));
    sendTrackCommand(QStringLiteral("mixer.set_master_gain"), p);
}

void RoutingController::undo() {
    Value p = Value::object();
    sendRoutingCommand(QStringLiteral("history.undo"), p);
}

void RoutingController::redo() {
    Value p = Value::object();
    sendRoutingCommand(QStringLiteral("history.redo"), p);
}

} // namespace daw::ui
