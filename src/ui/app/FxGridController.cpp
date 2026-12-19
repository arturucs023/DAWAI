#include "ui/app/FxGridController.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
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
Value jsonFromVariant(const QVariant& v) {
    if (!v.isValid() || v.isNull()) return Value::null();
    switch (static_cast<QMetaType::Type>(v.typeId())) {
        case QMetaType::Bool: return Value::boolean(v.toBool());
        case QMetaType::Int: return Value::integer(v.toInt());
        case QMetaType::LongLong: return Value::integer(v.toLongLong());
        case QMetaType::Double: return Value::number(v.toDouble());
        case QMetaType::Float: return Value::number(static_cast<double>(v.toFloat()));
        case QMetaType::QString: return Value::str(v.toString().toStdString());
        case QMetaType::QVariantList: {
            Value arr = Value::array();
            for (const auto& e : v.toList()) arr.push(jsonFromVariant(e));
            return arr;
        }
        case QMetaType::QVariantMap: {
            Value obj = Value::object();
            const auto m = v.toMap();
            for (auto it = m.begin(); it != m.end(); ++it)
                obj.set(it.key().toStdString(), jsonFromVariant(it.value()));
            return obj;
        }
        default:
            if (v.typeId() == QMetaType::Long) return Value::integer(static_cast<int64_t>(v.toLongLong()));
            return Value::str(v.toString().toStdString());
    }
}
QString formatBridgeError(const BridgeReply& reply) {
    QString msg = reply.errorMessage.isEmpty() ? QStringLiteral("operacion rechazada") : reply.errorMessage;
    if (reply.errorDetailsJson.isEmpty()) return msg;
    Value d;
    if (!parseJson(reply.errorDetailsJson.toUtf8(), d) || !d.isObject()) return msg;
    QStringList parts;
    if (const Value* n = d.find("nodeId"); n && n->isString()) parts << QStringLiteral("nodo: ") + QString::fromStdString(n->asString());
    if (const Value* e = d.find("edgeId"); e && e->isString()) parts << QStringLiteral("conexion: ") + QString::fromStdString(e->asString());
    if (const Value* p = d.find("paramId"); p && p->isString()) parts << QStringLiteral("parametro: ") + QString::fromStdString(p->asString());
    if (const Value* f = d.find("field"); f && f->isString()) parts << QStringLiteral("campo: ") + QString::fromStdString(f->asString());
    if (const Value* pc = d.find("projectChanged"); pc && pc->isBool() && !pc->asBool())
        parts << QStringLiteral("proyecto sin cambios");
    if (!parts.isEmpty()) msg += QStringLiteral(" (") + parts.join(QStringLiteral("; ")) + QStringLiteral(")");
    return msg;
}

QString categoryColorHex(const QString& category) {
    if (category == QStringLiteral("I/O")) return QStringLiteral("#52A2F0");
    if (category == QStringLiteral("Dynamics")) return QStringLiteral("#FF8F2B");
    if (category == QStringLiteral("EQ") || category == QStringLiteral("Filter")) return QStringLiteral("#3EC4C4");
    if (category == QStringLiteral("Time")) return QStringLiteral("#A370E0");
    if (category == QStringLiteral("Distortion")) return QStringLiteral("#EB78A5");
    if (category == QStringLiteral("Modulation")) return QStringLiteral("#6EDCCD");
    if (category == QStringLiteral("Analysis")) return QStringLiteral("#EEC64E");
    if (category == QStringLiteral("Plugin")) return QStringLiteral("#60CD78");
    return QStringLiteral("#7A8CA8");
}

QStringList preferredControlParams(const QString& typeId) {
    if (typeId == QStringLiteral("fx.compressor")) return {"thresholdDb", "ratio", "makeupDb"};
    if (typeId == QStringLiteral("fx.limiter")) return {"thresholdDb", "ceilingDb", "releaseMs"};
    if (typeId == QStringLiteral("fx.gate")) return {"thresholdDb", "holdMs", "rangeDb"};
    if (typeId == QStringLiteral("fx.delay")) return {"delayMs", "feedback", "mix"};
    if (typeId == QStringLiteral("fx.stereo_delay")) return {"delayLeftMs", "delayRightMs", "mix"};
    if (typeId == QStringLiteral("fx.reverb")) return {"damping", "wet", "width"};
    if (typeId == QStringLiteral("fx.saturation")) return {"driveDb", "mix", "outputDb"};
    if (typeId == QStringLiteral("fx.distortion")) return {"driveDb", "toneHz", "mix"};
    if (typeId == QStringLiteral("fx.chorus")) return {"rateHz", "depthMs", "mix"};
    if (typeId == QStringLiteral("fx.flanger")) return {"rateHz", "depthMs", "feedback"};
    if (typeId == QStringLiteral("fx.phaser")) return {"rateHz", "depth", "mix"};
    if (typeId == QStringLiteral("fx.eq")) return {"g1", "g2", "g3"};
    if (typeId == QStringLiteral("fx.gain")) return {"gainDb"};
    if (typeId == QStringLiteral("fx.pan")) return {"pan"};
    if (typeId == QStringLiteral("fx.stereo_width") || typeId == QStringLiteral("fx.mid_side")) return {"width", "balance"};
    if (typeId == QStringLiteral("fx.crossfader") || typeId == QStringLiteral("fx.dry_wet")) return {"mix"};
    if (typeId == QStringLiteral("fx.lfo")) return {"rateHz", "depth"};
    if (typeId == QStringLiteral("fx.envelope_follower")) return {"attackMs", "releaseMs", "gain"};
    if (typeId == QStringLiteral("fx.lowpass") || typeId == QStringLiteral("fx.highpass") ||
        typeId == QStringLiteral("fx.bandpass") || typeId == QStringLiteral("fx.notch") ||
        typeId == QStringLiteral("fx.low_shelf") || typeId == QStringLiteral("fx.high_shelf") ||
        typeId == QStringLiteral("fx.bell")) return {"cutoffHz", "q", "gainDb"};
    if (typeId == QStringLiteral("fx.soft_clip") || typeId == QStringLiteral("fx.hard_clip")) return {"ceilingDb", "driveDb", "mix"};
    return {};
}

} // namespace

FxGridController::FxGridController(DispatcherClient* client, ProjectController* project, WorkspaceState* workspace,
                                   QObject* parent)
    : QObject(parent), m_client(client), m_project(project), m_workspace(workspace) {
    m_levelsTimer = new QTimer(this);
    m_levelsTimer->setTimerType(Qt::CoarseTimer);
    m_levelsTimer->setInterval(125);
    connect(m_levelsTimer, &QTimer::timeout, this, &FxGridController::onLevelsTimer);
    if (m_project) {
        connect(m_project, &ProjectController::snapshotAppliedEvent, this, &FxGridController::onSnapshotApplied);
        connect(m_project, &ProjectController::changeSetAppliedEvent, this, &FxGridController::onChangeSetApplied);
    }
    if (m_client) {
        connect(m_client, &DispatcherClient::connectionStateChanged, this, &FxGridController::onSessionStateChanged);
        connect(m_client, &DispatcherClient::readyChanged, this, [this]() {
            if (m_client && m_client->ready()) {
                refreshNodeTypes();
                refreshInstances();
                scheduleRefresh();
                scheduleEngineInfo();
                scheduleAutomation();
            }
        });
    }
}

FxGridController::~FxGridController() = default;

void FxGridController::setAgentActivity(AgentActivityController* agent) {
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

double FxGridController::outputLatencyMs() const {
    return m_sampleRate > 0 ? m_outputLatencySamples * 1000.0 / static_cast<double>(m_sampleRate) : 0.0;
}

void FxGridController::setStatus(const QString& message) {
    if (m_statusMessage == message) return;
    m_statusMessage = message;
    emit statusChanged();
}

void FxGridController::reset() {
    m_rawNodes.clear();
    m_rawEdges.clear();
    m_nodes.clear();
    m_edges.clear();
    m_macros.clear();
    m_instances.clear();
    m_levels.clear();
    m_outgoing.clear();
    m_incoming.clear();
    m_paramsByNode.clear();
    m_graphLanes.clear();
    m_projectLanes.clear();
    m_currentInstanceId.clear();
    m_currentName.clear();
    m_presetId.clear();
    m_currentTrackId = -1;
    m_currentEffectId = 0;
    m_currentBypass = false;
    m_selectedNodeId.clear();
    m_selectedConnectionId.clear();
    m_selectedNodeIds.clear();
    m_levelsAvailable = false;
    m_outputLatencySamples = 0;
    m_valid = true;
    m_validationErrors.clear();
    m_validationText = QStringLiteral("FX Grid valido");
    m_engineInfo.clear();
    m_engineSummary = QStringLiteral("Motor en vivo no consultado");
    emit instancesChanged();
    emit instanceChanged();
    emit graphChanged();
    emit routingChanged();
    emit macrosChanged();
    emit automationChanged();
    emit selectionChanged();
    emit validationChanged();
    emit latencyChanged();
    emit levelsChanged();
    emit engineInfoChanged();
    emit stateChanged();
}

void FxGridController::updateValidationText() {
    if (m_validationErrors.isEmpty()) {
        m_validationText = m_valid ? QStringLiteral("FX Grid valido") : QStringLiteral("FX Grid invalido");
    } else {
        m_validationText = m_validationErrors.first();
        if (m_validationErrors.size() > 1)
            m_validationText += QStringLiteral(" (+%1)").arg(m_validationErrors.size() - 1);
    }
}

QString FxGridController::categoryColor(const QString& category) const { return categoryColorHex(category); }

void FxGridController::refreshNodeTypes() {
    if (!m_client || !m_client->ready() || m_client->closing()) return;
    RequestOptions opts;
    opts.priority = RequestPriority::Background;
    opts.coalesceKey = QStringLiteral("fxgrid:types");
    opts.notifyOnError = false;
    QPointer<FxGridController> self(this);
    Value p = Value::object();
    p.set("limit", Value::integer(256));
    p.set("offset", Value::integer(0));
    m_client->request(QStringLiteral("fxgrid.list_node_types"), p, opts, [this, self](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        Value res;
        if (!parseJson(reply.resultJson, res) || !res.isObject()) return;
        QVariantList types;
        QStringList categories;
        if (const Value* nt = res.find("nodeTypes"); nt && nt->isArray()) {
            for (const auto& t : nt->asArray()) {
                QVariantMap m = mapFromJson(&t);
                if (m.isEmpty()) continue;
                types.append(m);
                const QString cat = m.value(QStringLiteral("category")).toString();
                if (!cat.isEmpty() && !categories.contains(cat)) categories << cat;
            }
        }
        std::sort(categories.begin(), categories.end());
        m_nodeTypes = types;
        m_nodeCategories = categories;
        emit nodeTypesChanged();
    });
}

void FxGridController::refreshInstances() {
    if (!m_client || !m_client->ready() || m_client->closing()) return;
    RequestOptions opts;
    opts.priority = RequestPriority::Background;
    opts.coalesceKey = QStringLiteral("fxgrid:list");
    opts.notifyOnError = false;
    QPointer<FxGridController> self(this);
    Value p = Value::object();
    p.set("limit", Value::integer(256));
    p.set("offset", Value::integer(0));
    m_client->request(QStringLiteral("fxgrid.list"), p, opts, [this, self](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        Value res;
        if (!parseJson(reply.resultJson, res) || !res.isObject()) return;
        QVariantList list;
        QStringList ids;
        if (const Value* arr = res.find("instances"); arr && arr->isArray()) {
            for (const auto& it : arr->asArray()) {
                QVariantMap m = mapFromJson(&it);
                if (m.isEmpty()) continue;
                list.append(m);
                ids << m.value(QStringLiteral("id")).toString();
            }
        }
        m_revision = static_cast<int>(iOf(res.find("projectRevision"), m_revision));
        m_instances = list;
        emit instancesChanged();
        if (m_currentInstanceId.isEmpty() || !ids.contains(m_currentInstanceId)) {
            if (!ids.isEmpty()) {
                m_currentInstanceId = ids.first();
                emit instanceChanged();
                scheduleRefresh();
                scheduleLatency();
                scheduleEngineInfo();
                scheduleAutomation();
            } else {
                m_currentInstanceId.clear();
                m_rawNodes.clear();
                m_rawEdges.clear();
                m_nodes.clear();
                m_edges.clear();
                m_macros.clear();
                m_graphLanes.clear();
                m_projectLanes.clear();
                m_currentName.clear();
                m_currentTrackId = -1;
                m_currentEffectId = 0;
                emit instanceChanged();
                emit graphChanged();
                emit routingChanged();
                emit macrosChanged();
                emit automationChanged();
            }
        }
    });
}

void FxGridController::selectInstance(const QString& id) {
    if (id.isEmpty() || id == m_currentInstanceId) return;
    m_currentInstanceId = id;
    m_selectedNodeId.clear();
    m_selectedConnectionId.clear();
    m_selectedNodeIds.clear();
    // No mostrar el grafo/macros de la instancia anterior mientras llega el describe nuevo.
    m_rawNodes.clear();
    m_rawEdges.clear();
    m_paramsByNode.clear();
    m_outgoing.clear();
    m_incoming.clear();
    m_nodes.clear();
    m_edges.clear();
    m_macros.clear();
    m_graphLanes.clear();
    m_projectLanes.clear();
    m_currentTrackId = -1;
    m_currentEffectId = 0;
    emit instanceChanged();
    emit graphChanged();
    emit routingChanged();
    emit macrosChanged();
    emit automationChanged();
    emit selectionChanged();
    scheduleRefresh();
    scheduleLatency();
    scheduleEngineInfo();
    scheduleAutomation();
    if (m_viewActive) refreshLevels();
}

void FxGridController::refresh() {
    if (!m_client || !m_client->ready() || m_client->closing()) return;
    m_refreshScheduled = false;
    refreshInstances();
    if (m_currentInstanceId.isEmpty()) return;
    RequestOptions opts;
    opts.priority = RequestPriority::Background;
    opts.coalesceKey = QStringLiteral("fxgrid:describe");
    opts.notifyOnError = false;
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("nodeLimit", Value::integer(500));
    p.set("connectionLimit", Value::integer(1000));
    QPointer<FxGridController> self(this);
    const QString requestedId = m_currentInstanceId;
    m_client->request(QStringLiteral("fxgrid.describe"), p, opts, [this, self, requestedId](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        if (requestedId != m_currentInstanceId) return;
        Value res;
        if (!parseJson(reply.resultJson, res) || !res.isObject()) return;
        applyDescribeResult(res);
        scheduleLatency();
        scheduleEngineInfo();
        scheduleAutomation();
    });
}

void FxGridController::scheduleRefresh() {
    if (m_refreshScheduled) return;
    m_refreshScheduled = true;
    QTimer::singleShot(0, this, [this]() { if (m_refreshScheduled) refresh(); });
}

void FxGridController::applyDescribeResult(const Value& result) {
    m_revision = static_cast<int>(iOf(result.find("projectRevision"), iOf(result.find("stateVersion"), m_revision)));
    m_sampleRate = static_cast<int>(iOf(result.find("sampleRate"), m_sampleRate));
    const Value* dev = result.find("device");
    m_currentName = sOf(dev ? dev->find("name") : nullptr, m_currentName);
    m_presetId = sOf(dev ? dev->find("presetId") : nullptr, m_presetId);
    m_currentTrackId = iOf(dev ? dev->find("trackId") : nullptr, -1);
    m_currentEffectId = iOf(dev ? dev->find("effectId") : nullptr, 0);
    m_currentBypass = bOf(result.find("bypass"), dev ? bOf(dev->find("bypass"), false) : false);
    m_valid = bOf(result.find("valid"), true);
    m_outputLatencySamples = static_cast<int>(iOf(result.find("latencySamples"), m_outputLatencySamples));
    m_validationErrors.clear();
    if (const Value* errs = result.find("errors"); errs && errs->isArray()) {
        for (const auto& e : errs->asArray()) {
            const QString code = sOf(e.find("code"));
            const QString msg = sOf(e.find("message"));
            m_validationErrors << (code.isEmpty() ? msg : (code + QStringLiteral(": ") + msg));
        }
    }
    if (const Value* graph = result.find("graph"); graph && graph->isObject()) applyGraph(*graph);
    m_macros.clear();
    if (const Value* arr = result.find("macros"); arr && arr->isArray())
        m_macros = variantFromJson(*arr).toList();
    updateSelectionAfterDataChange();
    updateValidationText();
    emit instanceChanged();
    emit graphChanged();
    emit routingChanged();
    emit macrosChanged();
    emit automationChanged();
    emit validationChanged();
    emit latencyChanged();
    emit stateChanged();
}

void FxGridController::applyGraph(const Value& graph) {
    m_rawNodes.clear();
    m_rawEdges.clear();
    m_paramsByNode.clear();
    m_graphLanes.clear();
    if (const Value* ns = graph.find("nodes"); ns && ns->isArray()) {
        for (const auto& nj : ns->asArray()) {
            RawNode n;
            n.id = sOf(nj.find("id"));
            n.typeId = sOf(nj.find("typeId"));
            n.type = n.typeId;
            n.typeVersion = static_cast<int>(iOf(nj.find("typeVersion"), 1));
            n.name = sOf(nj.find("name"), n.typeId);
            n.category = sOf(nj.find("category"));
            n.description = sOf(nj.find("description"));
            n.bypass = bOf(nj.find("bypass"), false);
            n.metadata = mapFromJson(nj.find("metadata"));
            n.parameters = nj.find("parameters") ? variantFromJson(*nj.find("parameters")).toList() : QVariantList{};
            n.ports = nj.find("ports") ? variantFromJson(*nj.find("ports")).toList() : QVariantList{};
            for (const auto& pv : n.ports) {
                const QVariantMap pm = pv.toMap();
                if (pm.value(QStringLiteral("direction")).toString() == QStringLiteral("input")) n.inputs.append(pm);
                else if (pm.value(QStringLiteral("direction")).toString() == QStringLiteral("output")) n.outputs.append(pm);
            }
            n.latencySamples = static_cast<int>(iOf(nj.find("compiledLatencySamples"), 0));
            if (const Value* ui = nj.find("metadata") ? nj.find("metadata")->find("ui") : nullptr; ui && ui->isObject()) {
                const Value* xv = ui->find("x");
                const Value* yv = ui->find("y");
                if (xv && xv->isNumber() && yv && yv->isNumber()) {
                    n.hasExplicitPos = true;
                    n.x = xv->asDouble();
                    n.y = yv->asDouble();
                }
            }
            n.x += 80.0; // margen visual del shell
            n.y += 50.0;
            m_paramsByNode.insert(n.id, n.parameters);
            if (!n.id.isEmpty()) m_rawNodes.push_back(std::move(n));
        }
    }
    if (const Value* cs = graph.find("connections"); cs && cs->isArray()) {
        for (const auto& cj : cs->asArray()) {
            RawEdge e;
            e.id = sOf(cj.find("id"));
            if (const Value* from = cj.find("from"); from && from->isObject()) {
                e.source = sOf(from->find("nodeId"));
                e.fromPort = sOf(from->find("portId"));
            }
            if (const Value* to = cj.find("to"); to && to->isObject()) {
                e.target = sOf(to->find("nodeId"));
                e.toPort = sOf(to->find("portId"));
            }
            e.feedback = bOf(cj.find("feedback"), false);
            e.feedbackGain = dOf(cj.find("feedbackGain"), 1.0);
            e.delaySamples = dOf(cj.find("compensationDelaySamples"), 0.0);
            e.metadata = mapFromJson(cj.find("metadata"));
            if (!e.id.isEmpty()) m_rawEdges.push_back(std::move(e));
        }
    }
    if (const Value* als = graph.find("automationLanes"); als && als->isArray()) {
        for (const auto& lj : als->asArray()) {
            QVariantMap lm = mapFromJson(&lj);
            if (lm.isEmpty()) continue;
            lm.insert(QStringLiteral("kind"), QStringLiteral("graph"));
            m_graphLanes.append(lm);
        }
    }
    enrich();
}

void FxGridController::enrich() {
    // Auto-layout por capas si el grafo no tiene posiciones persistentes.
    bool anyExplicit = false;
    for (const auto& n : m_rawNodes) if (n.hasExplicitPos) { anyExplicit = true; break; }
    if (!anyExplicit && !m_rawNodes.isEmpty()) {
        QHash<QString, QStringList> adj;
        for (const auto& e : m_rawEdges) adj[e.source].append(e.target);
        QHash<QString, int> depth;
        QList<QString> queue;
        for (const auto& n : m_rawNodes) {
            if (n.typeId == QStringLiteral("fx.audio_input") || n.inputs.isEmpty()) {
                depth.insert(n.id, 0);
                queue.append(n.id);
            }
        }
        while (!queue.isEmpty()) {
            const QString u = queue.takeFirst();
            const int du = depth.value(u, 0);
            for (const QString& v : adj.value(u)) {
                if (!depth.contains(v) || du + 1 > depth.value(v)) {
                    depth.insert(v, du + 1);
                    queue.append(v);
                }
            }
        }
        QHash<int, int> rowByDepth;
        for (auto& n : m_rawNodes) {
            const int d = depth.value(n.id, 0);
            const int row = rowByDepth[d]++;
            n.x = 80.0 + d * 290.0;
            n.y = 70.0 + row * 150.0;
        }
    }
    m_outgoing.clear();
    m_incoming.clear();
    for (const auto& e : m_rawEdges) {
        m_outgoing[e.source].append(e.id);
        m_incoming[e.target].append(e.id);
    }
    // Buscar tipo de senal por puerto de origen.
    auto portSignal = [&](const QString& nodeId, const QString& portId) -> QString {
        for (const auto& n : m_rawNodes) {
            if (n.id != nodeId) continue;
            for (const auto& pv : n.outputs) {
                const QVariantMap pm = pv.toMap();
                if (pm.value(QStringLiteral("portId")).toString() == portId)
                    return pm.value(QStringLiteral("signalType")).toString();
            }
            for (const auto& pv : n.inputs) {
                const QVariantMap pm = pv.toMap();
                if (pm.value(QStringLiteral("portId")).toString() == portId)
                    return pm.value(QStringLiteral("signalType")).toString();
            }
        }
        return {};
    };
    m_nodes.clear();
    m_nodes.reserve(m_rawNodes.size());
    for (const auto& n : m_rawNodes) {
        QVariantMap m;
        m.insert(QStringLiteral("id"), n.id);
        m.insert(QStringLiteral("kind"), QStringLiteral("fx"));
        m.insert(QStringLiteral("type"), n.typeId);
        m.insert(QStringLiteral("typeId"), n.typeId);
        m.insert(QStringLiteral("name"), n.name);
        m.insert(QStringLiteral("category"), n.category);
        m.insert(QStringLiteral("description"), n.description);
        m.insert(QStringLiteral("x"), n.x);
        m.insert(QStringLiteral("y"), n.y);
        m.insert(QStringLiteral("width"), n.width);
        m.insert(QStringLiteral("height"), n.height);
        QString color = categoryColorHex(n.category);
        if (const QVariantMap ui = n.metadata.value(QStringLiteral("ui")).toMap();
            !ui.value(QStringLiteral("color")).toString().isEmpty())
            color = ui.value(QStringLiteral("color")).toString();
        m.insert(QStringLiteral("color"), color);
        m.insert(QStringLiteral("metadata"), n.metadata);
        m.insert(QStringLiteral("bypass"), n.bypass);
        m.insert(QStringLiteral("inputs"), n.inputs);
        m.insert(QStringLiteral("outputs"), n.outputs);
        m.insert(QStringLiteral("parameters"), n.parameters);
        m.insert(QStringLiteral("latencySamples"), n.latencySamples);
        m.insert(QStringLiteral("nodeLatencySamples"), n.latencySamples);
        m.insert(QStringLiteral("gainDb"), 0.0);
        m.insert(QStringLiteral("pan"), 0.0);
        // Controles resumidos para dibujar dentro de la tarjeta del nodo.
        QHash<QString, QVariantMap> byId;
        for (const auto& pv : n.parameters) {
            const QVariantMap pm = pv.toMap();
            byId.insert(pm.value(QStringLiteral("id")).toString(), pm);
        }
        QStringList chosen = preferredControlParams(n.typeId);
        QVariantList controls;
        auto addControl = [&](const QVariantMap& pm) {
            if (pm.isEmpty()) return;
            QString text = QString::number(pm.value(QStringLiteral("real")).toDouble(), 'f', 2);
            const double rv = pm.value(QStringLiteral("real")).toDouble();
            if (std::fabs(rv) >= 100.0) text = QString::number(rv, 'f', 0);
            const QString unit = pm.value(QStringLiteral("unit")).toString();
            if (!unit.isEmpty() && unit != QStringLiteral("normalized") && unit != QStringLiteral("enum") && unit != QStringLiteral("boolean"))
                text += QStringLiteral(" ") + unit;
            QVariantMap cm;
            cm.insert(QStringLiteral("paramId"), pm.value(QStringLiteral("id")));
            cm.insert(QStringLiteral("label"), pm.value(QStringLiteral("name")));
            cm.insert(QStringLiteral("text"), text);
            cm.insert(QStringLiteral("normalized"), pm.value(QStringLiteral("normalized")));
            cm.insert(QStringLiteral("real"), rv);
            controls.append(cm);
        };
        for (const QString& pid : chosen) addControl(byId.value(pid));
        if (controls.size() < 3) {
            for (const auto& pv : n.parameters) {
                if (controls.size() >= 3) break;
                const QVariantMap pm = pv.toMap();
                if (pm.value(QStringLiteral("requiresRecompile")).toBool()) continue;
                bool exists = false;
                for (const auto& cv : controls)
                    if (cv.toMap().value(QStringLiteral("paramId")) == pm.value(QStringLiteral("id"))) exists = true;
                if (!exists) addControl(pm);
            }
        }
        m.insert(QStringLiteral("controls"), controls);
        m.insert(QStringLiteral("level"), levelForNode(n.id));
        m.insert(QStringLiteral("highlight"), highlightForNode(n.id));
        m_nodes.append(m);
    }
    m_edges.clear();
    m_edges.reserve(m_rawEdges.size());
    for (auto& e : m_rawEdges) {
        const QString sig = portSignal(e.source, e.fromPort);
        e.signalType = sig.isEmpty() ? QStringLiteral("audio_stereo") : sig;
        QVariantMap m;
        m.insert(QStringLiteral("id"), e.id);
        m.insert(QStringLiteral("source"), e.source);
        m.insert(QStringLiteral("target"), e.target);
        m.insert(QStringLiteral("fromPort"), e.fromPort);
        m.insert(QStringLiteral("toPort"), e.toPort);
        m.insert(QStringLiteral("type"), e.signalType);
        m.insert(QStringLiteral("kind"), e.signalType);
        m.insert(QStringLiteral("signalType"), e.signalType);
        m.insert(QStringLiteral("feedback"), e.feedback);
        m.insert(QStringLiteral("feedbackGain"), e.feedbackGain);
        m.insert(QStringLiteral("enabled"), true);
        m.insert(QStringLiteral("gainDb"), 0.0);
        m.insert(QStringLiteral("sendMode"), QStringLiteral("post_fader"));
        m.insert(QStringLiteral("delaySamples"), static_cast<qint64>(std::llround(e.delaySamples)));
        m.insert(QStringLiteral("metadata"), e.metadata);
        m.insert(QStringLiteral("highlight"), highlightForConnection(e.id));
        m_edges.append(m);
    }
    ++m_highlightRevision;
    emit highlightsChanged();
}

void FxGridController::refreshLatency() {
    if (!m_client || !m_client->ready() || m_client->closing() || m_currentInstanceId.isEmpty()) return;
    RequestOptions opts;
    opts.priority = RequestPriority::Background;
    opts.coalesceKey = QStringLiteral("fxgrid:latency");
    opts.notifyOnError = false;
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    QPointer<FxGridController> self(this);
    const QString requestedId = m_currentInstanceId;
    m_client->request(QStringLiteral("fxgrid.get_latency"), p, opts, [this, self, requestedId](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        if (requestedId != m_currentInstanceId) return;
        Value res;
        if (!parseJson(reply.resultJson, res) || !res.isObject()) return;
        m_sampleRate = static_cast<int>(iOf(res.find("sampleRate"), m_sampleRate));
        m_outputLatencySamples = static_cast<int>(iOf(res.find("outputLatencySamples"), 0));
        emit latencyChanged();
    });
}

void FxGridController::scheduleLatency() {
    QTimer::singleShot(0, this, [this]() { refreshLatency(); });
}

void FxGridController::refreshEngineInfo() {
    if (!m_client || !m_client->ready() || m_client->closing() || m_currentInstanceId.isEmpty()) return;
    m_engineScheduled = false;
    RequestOptions opts;
    opts.priority = RequestPriority::Background;
    opts.coalesceKey = QStringLiteral("fxgrid:inspect");
    opts.notifyOnError = false;
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    QPointer<FxGridController> self(this);
    const QString requestedId = m_currentInstanceId;
    m_client->request(QStringLiteral("fxgrid.inspect"), p, opts, [this, self, requestedId](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        if (requestedId != m_currentInstanceId) return;
        Value res;
        if (!parseJson(reply.resultJson, res) || !res.isObject()) return;
        applyInspectResult(res);
    });
}

void FxGridController::applyInspectResult(const Value& res) {
    m_valid = bOf(res.find("valid"), m_valid);
    m_outputLatencySamples = static_cast<int>(iOf(res.find("outputLatencySamples"), m_outputLatencySamples));
    m_sampleRate = static_cast<int>(iOf(res.find("sampleRate"), m_sampleRate));
    const Value* eng = res.find("engine");
    m_engineInfo = mapFromJson(eng);
    if (eng && eng->isObject() && bOf(eng->find("available"), false)) {
        const bool ready = bOf(eng->find("audioReady"), false);
        const bool playing = bOf(eng->find("playing"), false);
        const QString device = sOf(eng->find("deviceName"));
        const qint64 devs = iOf(eng->find("devices"));
        const qint64 nodes = iOf(eng->find("nodes"));
        const qint64 hot = iOf(eng->find("hotParameterUpdates"));
        const qint64 pubs = iOf(eng->find("fullPublications"));
        const qint64 overruns = iOf(eng->find("callbackOverruns"));
        const qint64 latency = iOf(eng->find("latencySamples"), m_outputLatencySamples);
        m_engineSummary = QStringLiteral("%1%2 | %3 FX Grid / %4 nodos | PDC %5 | hot %6 | pubs %7%8")
            .arg(ready ? (device.isEmpty() ? QStringLiteral("Audio activo") : device) : QStringLiteral("Sin audio"))
            .arg(playing ? QStringLiteral(" (reproduciendo)") : QString())
            .arg(devs).arg(nodes).arg(latency).arg(hot).arg(pubs)
            .arg(overruns > 0 ? QStringLiteral(" | overruns ") + QString::number(overruns) : QString());
    } else {
        m_engineSummary = QStringLiteral("Sin motor de audio en vivo (standalone sin audio o render offline)");
    }
    emit engineInfoChanged();
    emit latencyChanged();
    emit validationChanged();
    emit stateChanged();
}

void FxGridController::scheduleEngineInfo() {
    if (m_engineScheduled) return;
    m_engineScheduled = true;
    QTimer::singleShot(0, this, [this]() { if (m_engineScheduled) refreshEngineInfo(); });
}

void FxGridController::refreshAutomation() {
    m_automationScheduled = false;
    if (!m_client || !m_client->ready() || m_client->closing()) return;
    if (m_currentEffectId <= 0 || m_currentInstanceId.isEmpty()) {
        if (!m_projectLanes.isEmpty()) {
            m_projectLanes.clear();
            emit automationChanged();
        }
        return;
    }
    RequestOptions opts;
    opts.priority = RequestPriority::Background;
    opts.coalesceKey = QStringLiteral("fxgrid:automation");
    opts.notifyOnError = false;
    Value p = Value::object();
    p.set("trackId", Value::integer(m_currentTrackId));
    QPointer<FxGridController> self(this);
    const QString requestedId = m_currentInstanceId;
    const qint64 requestedTrack = m_currentTrackId;
    const qint64 requestedEffect = m_currentEffectId;
    m_client->request(QStringLiteral("automation.list"), p, opts,
                      [this, self, requestedId, requestedTrack, requestedEffect](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        if (requestedId != m_currentInstanceId) return;
        Value res;
        if (!parseJson(reply.resultJson, res) || !res.isArray()) return;
        QVariantList lanes;
        for (const auto& lj : res.asArray()) {
            QVariantMap lm = mapFromJson(&lj);
            if (lm.isEmpty()) continue;
            const QString target = lm.value(QStringLiteral("target")).toString();
            if (target != QStringLiteral("fxgridParam") && target != QStringLiteral("fxgridMacro")) continue;
            if (lm.value(QStringLiteral("trackId")).toLongLong() != requestedTrack) continue;
            if (lm.value(QStringLiteral("effectId")).toLongLong() != requestedEffect) continue;
            lm.insert(QStringLiteral("pointCount"), lm.value(QStringLiteral("points")).toList().size());
            lanes.append(lm);
        }
        m_projectLanes = lanes;
        emit automationChanged();
    });
}

void FxGridController::scheduleAutomation() {
    if (m_automationScheduled) return;
    m_automationScheduled = true;
    QTimer::singleShot(0, this, [this]() { if (m_automationScheduled) refreshAutomation(); });
}

void FxGridController::refreshLevels() {
    if (!m_client || !m_client->ready() || m_client->closing() || m_currentInstanceId.isEmpty()) return;
    RequestOptions opts;
    opts.priority = RequestPriority::Background;
    opts.coalesceKey = QStringLiteral("fxgrid:levels");
    opts.notifyOnError = false;
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    QPointer<FxGridController> self(this);
    const QString requestedId = m_currentInstanceId;
    m_client->request(QStringLiteral("fxgrid.get_levels"), p, opts, [this, self, requestedId](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        if (requestedId != m_currentInstanceId) return;
        Value res;
        if (!parseJson(reply.resultJson, res) || !res.isObject()) return;
        const bool avail = bOf(res.find("available"), false);
        m_levelsAvailable = avail;
        m_levels.clear();
        if (avail) {
            if (const Value* levels = res.find("levels"); levels && levels->isArray()) {
                for (const auto& lj : levels->asArray()) {
                    const QString nodeId = sOf(lj.find("nodeId"));
                    if (nodeId.isEmpty()) continue;
                    QVariantMap lm;
                    lm.insert(QStringLiteral("available"), true);
                    const double peak = dOf(lj.find("peak"));
                    const double peakL = lj.find("peakL") ? dOf(lj.find("peakL")) : peak;
                    const double peakR = lj.find("peakR") ? dOf(lj.find("peakR")) : peak;
                    const double rms = dOf(lj.find("rms"));
                    lm.insert(QStringLiteral("peakL"), peakL);
                    lm.insert(QStringLiteral("peakR"), peakR);
                    lm.insert(QStringLiteral("rms"), rms);
                    lm.insert(QStringLiteral("peakLDb"), peakL > 1e-9 ? 20.0 * std::log10(peakL) : -120.0);
                    lm.insert(QStringLiteral("peakRDb"), peakR > 1e-9 ? 20.0 * std::log10(peakR) : -120.0);
                    lm.insert(QStringLiteral("rmsDb"), rms > 1e-9 ? 20.0 * std::log10(rms) : -120.0);
                    lm.insert(QStringLiteral("clipped"), bOf(lj.find("clipped"), peak > 0.98));
                    lm.insert(QStringLiteral("gainReductionDb"), dOf(lj.find("gainReductionDb")));
                    lm.insert(QStringLiteral("active"), bOf(lj.find("active"), false));
                    lm.insert(QStringLiteral("samples"), iOf(lj.find("samples")));
                    if (const Value* wf = lj.find("waveform"); wf && wf->isArray()) {
                        QVariantList wave;
                        for (const auto& s : wf->asArray()) wave.append(s.asDouble());
                        lm.insert(QStringLiteral("waveform"), wave);
                    }
                    m_levels.insert(nodeId, lm);
                }
            }
        }
        ++m_levelsRevision;
        emit levelsChanged();
    });
}

void FxGridController::onLevelsTimer() {
    if (!m_viewActive || !m_playing) {
        m_levelsTimer->stop();
        return;
    }
    ++m_tickCounter;
    refreshLevels();
    if (m_tickCounter % 12 == 0) refreshEngineInfo();
}

void FxGridController::setViewActive(bool active) {
    if (m_viewActive == active) return;
    m_viewActive = active;
    if (active) {
        refreshLevels();
        refreshEngineInfo();
        if (m_playing) m_levelsTimer->start();
    } else {
        m_levelsTimer->stop();
    }
}

void FxGridController::setPlaying(bool playing) {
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

void FxGridController::notifyInteraction(const QString& kind) {
    if (m_agent) m_agent->notifyManualInteraction(kind);
}

QVariantMap FxGridController::nodeInfo(const QString& id) const {
    for (const auto& v : m_nodes)
        if (v.toMap().value(QStringLiteral("id")).toString() == id) return v.toMap();
    return {};
}

QVariantMap FxGridController::connectionInfo(const QString& id) const {
    for (const auto& v : m_edges)
        if (v.toMap().value(QStringLiteral("id")).toString() == id) return v.toMap();
    return {};
}

QVariantList FxGridController::modulationForNode(const QString& nodeId) const {
    QVariantList out;
    if (nodeId.isEmpty()) return out;
    for (const auto& ev : m_edges) {
        const QVariantMap em = ev.toMap();
        if (em.value(QStringLiteral("target")).toString() != nodeId) continue;
        const QString sig = em.value(QStringLiteral("signalType")).toString();
        const QString port = em.value(QStringLiteral("toPort")).toString();
        if (sig != QStringLiteral("modulation") && port != QStringLiteral("mod") && !port.startsWith(QStringLiteral("mod_")))
            continue;
        QVariantMap m;
        m.insert(QStringLiteral("edgeId"), em.value(QStringLiteral("id")));
        const QString source = em.value(QStringLiteral("source")).toString();
        m.insert(QStringLiteral("source"), source);
        m.insert(QStringLiteral("sourceName"), nodeName(source));
        m.insert(QStringLiteral("sourcePort"), em.value(QStringLiteral("fromPort")));
        m.insert(QStringLiteral("targetPort"), port);
        m.insert(QStringLiteral("signalType"), sig);
        out.append(m);
    }
    return out;
}

QVariantList FxGridController::automationForParameter(const QString& nodeId, const QString& paramId) const {
    QVariantList out;
    if (nodeId.isEmpty() || paramId.isEmpty()) return out;
    const QString key = nodeId + QStringLiteral("/") + paramId;
    for (const auto& lv : m_graphLanes) {
        const QVariantMap lm = lv.toMap();
        if (lm.value(QStringLiteral("nodeId")).toString() != nodeId ||
            lm.value(QStringLiteral("paramId")).toString() != paramId) continue;
        QVariantMap m = lm;
        m.insert(QStringLiteral("kind"), QStringLiteral("graph"));
        m.insert(QStringLiteral("key"), key);
        m.insert(QStringLiteral("label"), paramId + QStringLiteral(" (grafo)"));
        out.append(m);
    }
    for (const auto& lv : m_projectLanes) {
        const QVariantMap lm = lv.toMap();
        if (lm.value(QStringLiteral("target")).toString() != QStringLiteral("fxgridParam") ||
            lm.value(QStringLiteral("key")).toString() != key) continue;
        QVariantMap m = lm;
        m.insert(QStringLiteral("kind"), QStringLiteral("project"));
        m.insert(QStringLiteral("paramId"), paramId);
        m.insert(QStringLiteral("label"), paramId + QStringLiteral(" (proyecto)"));
        out.append(m);
    }
    for (const auto& mv : m_macros) {
        const QVariantMap mm = mv.toMap();
        const QString macroId = mm.value(QStringLiteral("id")).toString();
        bool mapsParam = false;
        for (const auto& mapv : mm.value(QStringLiteral("mappings")).toList()) {
            const QVariantMap mapm = mapv.toMap();
            if (mapm.value(QStringLiteral("nodeId")).toString() == nodeId &&
                mapm.value(QStringLiteral("paramId")).toString() == paramId) {
                mapsParam = true;
                break;
            }
        }
        if (!mapsParam) continue;
        for (const auto& lv : m_projectLanes) {
            const QVariantMap lm = lv.toMap();
            if (lm.value(QStringLiteral("target")).toString() != QStringLiteral("fxgridMacro") ||
                lm.value(QStringLiteral("key")).toString() != macroId) continue;
            QVariantMap m = lm;
            m.insert(QStringLiteral("kind"), QStringLiteral("macro"));
            m.insert(QStringLiteral("macroId"), macroId);
            m.insert(QStringLiteral("macroName"), mm.value(QStringLiteral("name")));
            m.insert(QStringLiteral("paramId"), paramId);
            m.insert(QStringLiteral("label"), QStringLiteral("Macro ") + mm.value(QStringLiteral("name")).toString() +
                                               QStringLiteral(" -> ") + paramId);
            out.append(m);
        }
    }
    return out;
}

QVariantList FxGridController::automationForNode(const QString& nodeId) const {
    QVariantList out;
    if (nodeId.isEmpty()) return out;
    QStringList paramIds;
    auto addParam = [&paramIds](const QString& pid) {
        if (!pid.isEmpty() && !paramIds.contains(pid)) paramIds.append(pid);
    };
    const QString prefix = nodeId + QStringLiteral("/");
    for (const auto& lv : m_graphLanes) {
        const QVariantMap lm = lv.toMap();
        if (lm.value(QStringLiteral("nodeId")).toString() == nodeId)
            addParam(lm.value(QStringLiteral("paramId")).toString());
    }
    for (const auto& lv : m_projectLanes) {
        const QVariantMap lm = lv.toMap();
        if (lm.value(QStringLiteral("target")).toString() == QStringLiteral("fxgridParam") &&
            lm.value(QStringLiteral("key")).toString().startsWith(prefix))
            addParam(lm.value(QStringLiteral("key")).toString().mid(prefix.size()));
    }
    for (const auto& mv : m_macros) {
        const QVariantMap mm = mv.toMap();
        for (const auto& mapv : mm.value(QStringLiteral("mappings")).toList()) {
            const QVariantMap mapm = mapv.toMap();
            if (mapm.value(QStringLiteral("nodeId")).toString() == nodeId)
                addParam(mapm.value(QStringLiteral("paramId")).toString());
        }
    }
    for (const QString& pid : paramIds) out.append(automationForParameter(nodeId, pid));
    return out;
}

QVariantMap FxGridController::automationForMacro(const QString& macroId) const {
    if (macroId.isEmpty()) return {};
    for (const auto& lv : m_projectLanes) {
        const QVariantMap lm = lv.toMap();
        if (lm.value(QStringLiteral("target")).toString() == QStringLiteral("fxgridMacro") &&
            lm.value(QStringLiteral("key")).toString() == macroId)
            return lm;
    }
    return {};
}

QVariantMap FxGridController::levelForNode(const QString& id) const {
    if (!m_levelsAvailable) {
        QVariantMap m;
        m.insert(QStringLiteral("available"), false);
        m.insert(QStringLiteral("reason"), QStringLiteral("telemetria no disponible (sin reproduccion/motor)"));
        return m;
    }
    if (m_levels.contains(id)) return m_levels.value(id);
    QVariantMap m;
    m.insert(QStringLiteral("available"), true);
    m.insert(QStringLiteral("peakL"), 0.0);
    m.insert(QStringLiteral("peakR"), 0.0);
    m.insert(QStringLiteral("rms"), 0.0);
    m.insert(QStringLiteral("clipped"), false);
    m.insert(QStringLiteral("gainReductionDb"), 0.0);
    return m;
}

QVariantMap FxGridController::highlightForNode(const QString& id) const {
    if (!m_agent) return QVariantMap{{QStringLiteral("found"), false}};
    return m_agent->highlightForFxGrid(QStringLiteral("fxgrid_node"), id);
}

QVariantMap FxGridController::highlightForConnection(const QString& id) const {
    if (!m_agent) return QVariantMap{{QStringLiteral("found"), false}};
    return m_agent->highlightForFxGrid(QStringLiteral("fxgrid_connection"), id);
}

QVariantList FxGridController::portsForNode(const QString& nodeId, bool outputs) const {
    const QVariantMap info = nodeInfo(nodeId);
    return outputs ? info.value(QStringLiteral("outputs")).toList() : info.value(QStringLiteral("inputs")).toList();
}

QVariantMap FxGridController::defaultPositionForNewNode() const {
    const int n = m_rawNodes.size();
    QVariantMap m;
    m.insert(QStringLiteral("x"), 340.0 + (n % 3) * 250.0);
    m.insert(QStringLiteral("y"), 120.0 + (n / 3) * 140.0);
    return m;
}

QVariantMap FxGridController::compatibilityPorts(const QString& sourceNodeId, const QString& sourcePort,
                                                const QString& targetNodeId, const QString& targetPort) const {
    QVariantMap res;
    res.insert(QStringLiteral("ok"), false);
    if (sourceNodeId == targetNodeId) { res.insert(QStringLiteral("reason"), QStringLiteral("origen y destino deben ser nodos distintos")); return res; }
    const QVariantMap src = nodeInfo(sourceNodeId);
    const QVariantMap dst = nodeInfo(targetNodeId);
    if (src.isEmpty() || dst.isEmpty()) { res.insert(QStringLiteral("reason"), QStringLiteral("nodo inexistente")); return res; }
    QVariantMap sp, tp;
    for (const auto& pv : src.value(QStringLiteral("outputs")).toList()) {
        const QVariantMap pm = pv.toMap();
        if (pm.value(QStringLiteral("portId")).toString() == sourcePort) sp = pm;
    }
    for (const auto& pv : dst.value(QStringLiteral("inputs")).toList()) {
        const QVariantMap pm = pv.toMap();
        if (pm.value(QStringLiteral("portId")).toString() == targetPort) tp = pm;
    }
    if (sp.isEmpty()) { res.insert(QStringLiteral("reason"), QStringLiteral("puerto de salida inexistente")); return res; }
    if (tp.isEmpty()) { res.insert(QStringLiteral("reason"), QStringLiteral("puerto de entrada inexistente")); return res; }
    const QString st = sp.value(QStringLiteral("signalType")).toString();
    const QString tt = tp.value(QStringLiteral("signalType")).toString();
    if (st != tt) {
        res.insert(QStringLiteral("reason"), QStringLiteral("puertos incompatibles: %1 -> %2").arg(st, tt));
        return res;
    }
    if (sp.value(QStringLiteral("channels")).toInt() != tp.value(QStringLiteral("channels")).toInt()) {
        res.insert(QStringLiteral("reason"), QStringLiteral("numero de canales incompatible"));
        return res;
    }
    for (const auto& e : m_rawEdges) {
        if (e.target == targetNodeId && e.toPort == targetPort) {
            res.insert(QStringLiteral("reason"), QStringLiteral("el puerto de entrada ya esta conectado"));
            return res;
        }
        if (e.source == sourceNodeId && e.fromPort == sourcePort &&
            e.target == targetNodeId && e.toPort == targetPort) {
            res.insert(QStringLiteral("reason"), QStringLiteral("conexion duplicada"));
            return res;
        }
    }
    res.insert(QStringLiteral("ok"), true);
    res.insert(QStringLiteral("signalType"), st);
    res.insert(QStringLiteral("reason"), QString());
    return res;
}

QVariantMap FxGridController::compatibility(const QString& sourceNodeId, const QString& targetNodeId,
                                            const QString&) const {
    const auto outs = portsForNode(sourceNodeId, true);
    const auto ins = portsForNode(targetNodeId, false);
    if (outs.isEmpty() || ins.isEmpty()) return {{QStringLiteral("ok"), false}, {QStringLiteral("reason"), QStringLiteral("sin puertos compatibles")}};
    QString outPort;
    for (const auto& pv : outs) {
        const QVariantMap pm = pv.toMap();
        if (pm.value(QStringLiteral("portId")).toString() == QStringLiteral("out")) { outPort = QStringLiteral("out"); break; }
    }
    if (outPort.isEmpty()) {
        for (const auto& pv : outs) {
            const QVariantMap pm = pv.toMap();
            if (pm.value(QStringLiteral("signalType")).toString().startsWith(QStringLiteral("audio"))) {
                outPort = pm.value(QStringLiteral("portId")).toString();
                break;
            }
        }
    }
    if (outPort.isEmpty()) outPort = outs.first().toMap().value(QStringLiteral("portId")).toString();
    // Probar entradas libres compatibles (mixer/dry-wet tienen varias).
    QVariantMap last;
    for (const auto& pv : ins) {
        const QVariantMap pm = pv.toMap();
        const QString inPort = pm.value(QStringLiteral("portId")).toString();
        if (!pm.value(QStringLiteral("signalType")).toString().startsWith(QStringLiteral("audio")) &&
            inPort != QStringLiteral("in") && inPort != QStringLiteral("dry") && inPort != QStringLiteral("a") &&
            inPort != QStringLiteral("left"))
            continue;
        last = compatibilityPorts(sourceNodeId, outPort, targetNodeId, inPort);
        if (last.value(QStringLiteral("ok")).toBool()) return last;
    }
    if (!last.isEmpty()) return last;
    return compatibilityPorts(sourceNodeId, outPort, targetNodeId,
                              ins.first().toMap().value(QStringLiteral("portId")).toString());
}

QStringList FxGridController::outgoingConnectionIds(const QString& nodeId) const { return m_outgoing.value(nodeId); }
QStringList FxGridController::incomingConnectionIds(const QString& nodeId) const { return m_incoming.value(nodeId); }

QString FxGridController::nodeName(const QString& id) const {
    const auto info = nodeInfo(id);
    return info.isEmpty() ? id : info.value(QStringLiteral("name")).toString();
}

QString FxGridController::connectionSummary(const QString& id) const {
    const auto c = connectionInfo(id);
    if (c.isEmpty()) return {};
    return QStringLiteral("%1:%2 -> %3:%4 (%5)%6")
        .arg(c.value(QStringLiteral("source")).toString(), c.value(QStringLiteral("fromPort")).toString(),
             c.value(QStringLiteral("target")).toString(), c.value(QStringLiteral("toPort")).toString(),
             c.value(QStringLiteral("signalType")).toString())
        .arg(c.value(QStringLiteral("feedback")).toBool() ? QStringLiteral(" feedback") : QString());
}

QStringList FxGridController::parameterIds(const QString& nodeId) const {
    QStringList out;
    for (const auto& pv : nodeInfo(nodeId).value(QStringLiteral("parameters")).toList())
        out << pv.toMap().value(QStringLiteral("id")).toString();
    return out;
}

QVariantMap FxGridController::parameterInfo(const QString& nodeId, const QString& paramId) const {
    for (const auto& pv : nodeInfo(nodeId).value(QStringLiteral("parameters")).toList()) {
        const QVariantMap m = pv.toMap();
        if (m.value(QStringLiteral("id")).toString() == paramId) return m;
    }
    return {};
}

QVariantMap FxGridController::selectedNodeInfo() const { return nodeInfo(m_selectedNodeId); }
QVariantMap FxGridController::selectedConnectionInfo() const { return connectionInfo(m_selectedConnectionId); }

QVariantList FxGridController::nodeTypeFilter(const QString& search, const QString& category) const {
    QVariantList out;
    const QString q = search.trimmed().toLower();
    for (const auto& tv : m_nodeTypes) {
        const QVariantMap m = tv.toMap();
        if (!category.isEmpty() && m.value(QStringLiteral("category")).toString() != category) continue;
        if (!q.isEmpty()) {
            const QString hay = (m.value(QStringLiteral("typeId")).toString() + QStringLiteral(" ") +
                                 m.value(QStringLiteral("name")).toString() + QStringLiteral(" ") +
                                 m.value(QStringLiteral("description")).toString() + QStringLiteral(" ") +
                                 m.value(QStringLiteral("category")).toString()).toLower();
            if (!hay.contains(q)) continue;
        }
        out.append(m);
    }
    return out;
}

void FxGridController::selectNode(const QString& id, bool additive) {
    if (id.isEmpty() || !nodeInfo(id).isEmpty()) {
        if (additive) {
            if (m_selectedNodeIds.contains(id)) m_selectedNodeIds.removeAll(id);
            else if (!id.isEmpty()) m_selectedNodeIds.append(id);
            if (m_selectedNodeIds.isEmpty()) m_selectedNodeId.clear();
            else if (m_selectedNodeId.isEmpty() || !m_selectedNodeIds.contains(m_selectedNodeId)) m_selectedNodeId = m_selectedNodeIds.first();
        } else {
            m_selectedNodeIds = id.isEmpty() ? QStringList{} : QStringList{id};
            m_selectedNodeId = id;
        }
        m_selectedConnectionId.clear();
        emit selectionChanged();
    }
}
void FxGridController::selectConnection(const QString& id) {
    if (m_selectedConnectionId == id) return;
    m_selectedConnectionId = id;
    if (!id.isEmpty()) {
        m_selectedNodeId.clear();
        m_selectedNodeIds.clear();
    }
    emit selectionChanged();
}
void FxGridController::clearSelection() {
    if (m_selectedNodeId.isEmpty() && m_selectedConnectionId.isEmpty() && m_selectedNodeIds.isEmpty()) return;
    m_selectedNodeId.clear();
    m_selectedConnectionId.clear();
    m_selectedNodeIds.clear();
    emit selectionChanged();
}
void FxGridController::toggleNodeSelection(const QString& id) { selectNode(id, true); }
void FxGridController::selectNodes(const QStringList& ids) {
    m_selectedNodeIds.clear();
    for (const QString& id : ids) if (!id.isEmpty() && !m_selectedNodeIds.contains(id)) m_selectedNodeIds.append(id);
    m_selectedNodeId = m_selectedNodeIds.isEmpty() ? QString() : m_selectedNodeIds.first();
    if (!m_selectedNodeIds.isEmpty()) m_selectedConnectionId.clear();
    emit selectionChanged();
}
void FxGridController::setSelectedNodeId(const QString& id) { selectNode(id, false); }
void FxGridController::setSelectedConnectionId(const QString& id) { selectConnection(id); }

void FxGridController::updateSelectionAfterDataChange() {
    QSet<QString> nodeIds, edgeIds;
    for (const auto& n : m_rawNodes) nodeIds.insert(n.id);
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

void FxGridController::sendCommand(const QString& command, const Value& params, bool mutating,
                                   bool visualOnly, bool affectsInstances) {
    if (!m_client || !m_client->ready() || m_client->closing()) {
        emit actionFinished(false, QStringLiteral("TRANSPORT_ERROR"), QStringLiteral("Puente no disponible"));
        return;
    }
    RequestOptions opts;
    opts.priority = RequestPriority::Interactive;
    opts.notifyOnError = true;
    if (mutating && m_client->isConnectedMode() && m_client->revision() > 0)
        opts.expectedRevision = m_client->revision();
    QPointer<FxGridController> self(this);
    m_client->request(command, params, opts, [this, self, mutating, visualOnly, affectsInstances](const BridgeReply& reply) {
        if (!self) return;
        if (!reply.ok) {
            setStatus(formatBridgeError(reply));
            emit actionFinished(false, reply.errorCode, formatBridgeError(reply));
            return;
        }
        emit actionFinished(true, QString(), QString());
        if (mutating) {
            if (visualOnly) {
                scheduleRefresh();
            } else {
                if (affectsInstances) refreshInstances();
                scheduleRefresh();
                scheduleLatency();
                scheduleEngineInfo();
                if (m_client && !m_client->isConnectedMode() && m_project) m_project->refreshAll();
            }
        }
    });
}

void FxGridController::connectPorts(const QString& sourceNodeId, const QString& sourcePort,
                                    const QString& targetNodeId, const QString& targetPort, const QString& edgeId) {
    if (!m_agent) {}
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("fromNode", Value::str(sourceNodeId.toStdString()));
    p.set("fromPort", Value::str(sourcePort.toStdString()));
    p.set("toNode", Value::str(targetNodeId.toStdString()));
    p.set("toPort", Value::str(targetPort.toStdString()));
    if (!edgeId.isEmpty()) p.set("edgeId", Value::str(edgeId.toStdString()));
    sendCommand(QStringLiteral("fxgrid.connect"), p);
}

void FxGridController::disconnectConnection(const QString& id) {
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("edgeId", Value::str(id.toStdString()));
    if (m_selectedConnectionId == id) selectConnection(QString());
    sendCommand(QStringLiteral("fxgrid.disconnect"), p);
}

void FxGridController::removeNode(const QString& id) {
    if (id.isEmpty()) return;
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("nodeId", Value::str(id.toStdString()));
    sendCommand(QStringLiteral("fxgrid.remove_node"), p);
}

void FxGridController::removeSelected() {
    if (!m_selectedConnectionId.isEmpty()) {
        disconnectConnection(m_selectedConnectionId);
    } else if (!m_selectedNodeIds.isEmpty()) {
        for (const QString& id : m_selectedNodeIds) removeNode(id);
    }
}

void FxGridController::moveNode(const QString& id, double x, double y) {
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("nodeId", Value::str(id.toStdString()));
    p.set("x", Value::number(x - 80.0));
    p.set("y", Value::number(y - 50.0));
    sendCommand(QStringLiteral("fxgrid.update_node_metadata"), p, true, true);
}

void FxGridController::setNodeColor(const QString& id, const QString& color) {
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("nodeId", Value::str(id.toStdString()));
    p.set("color", Value::str(color.toStdString()));
    sendCommand(QStringLiteral("fxgrid.update_node_metadata"), p, true, true);
}

void FxGridController::addNodeAt(const QString& typeId, double x, double y) {
    if (typeId.isEmpty() || m_currentInstanceId.isEmpty()) return;
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("typeId", Value::str(typeId.toStdString()));
    p.set("x", Value::number(x - 80.0));
    p.set("y", Value::number(y - 50.0));
    sendCommand(QStringLiteral("fxgrid.add_node"), p);
}

void FxGridController::addNodeFromLibrary(const QString& typeId, double x, double y) {
    if (x < 0 || y < 0) {
        const QVariantMap pos = defaultPositionForNewNode();
        x = pos.value(QStringLiteral("x")).toDouble();
        y = pos.value(QStringLiteral("y")).toDouble();
    }
    addNodeAt(typeId, x, y);
}

void FxGridController::copyNode(const QString& id) {
    const QVariantMap info = nodeInfo(id);
    if (info.isEmpty()) return;
    QVariantMap cp;
    cp.insert(QStringLiteral("typeId"), info.value(QStringLiteral("typeId")));
    cp.insert(QStringLiteral("name"), info.value(QStringLiteral("name")));
    cp.insert(QStringLiteral("color"), info.value(QStringLiteral("color")));
    Value params = Value::object();
    for (const auto& pv : info.value(QStringLiteral("parameters")).toList()) {
        const QVariantMap pm = pv.toMap();
        params.set(pm.value(QStringLiteral("id")).toString().toStdString(),
                   jsonFromVariant(pm.value(QStringLiteral("value"))));
    }
    cp.insert(QStringLiteral("params"), variantFromJson(params));
    m_copiedNode = cp;
    setStatus(QStringLiteral("Nodo copiado: %1").arg(info.value(QStringLiteral("name")).toString()));
}

void FxGridController::pasteNode() {
    if (m_copiedNode.isEmpty() || m_currentInstanceId.isEmpty()) return;
    const QVariantMap pos = defaultPositionForNewNode();
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("typeId", Value::str(m_copiedNode.value(QStringLiteral("typeId")).toString().toStdString()));
    p.set("name", Value::str(m_copiedNode.value(QStringLiteral("name")).toString().toStdString() + " copia"));
    p.set("x", Value::number(pos.value(QStringLiteral("x")).toDouble() - 80.0));
    p.set("y", Value::number(pos.value(QStringLiteral("y")).toDouble() - 50.0));
    const QString color = m_copiedNode.value(QStringLiteral("color")).toString();
    if (!color.isEmpty()) p.set("color", Value::str(color.toStdString()));
    if (m_copiedNode.value(QStringLiteral("params")).toMap().size() > 0)
        p.set("params", jsonFromVariant(m_copiedNode.value(QStringLiteral("params"))));
    sendCommand(QStringLiteral("fxgrid.add_node"), p);
}

void FxGridController::duplicateNode(const QString& id) {
    copyNode(id);
    pasteNode();
}

void FxGridController::setParameter(const QString& nodeId, const QString& paramId, const QVariant& value) {
    QVariantMap pinfo = parameterInfo(nodeId, paramId);
    if (pinfo.isEmpty()) return;
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("nodeId", Value::str(nodeId.toStdString()));
    p.set("paramId", Value::str(paramId.toStdString()));
    p.set("value", jsonFromVariant(value));
    sendCommand(QStringLiteral("fxgrid.set_parameter"), p);
}

void FxGridController::setNodeBypass(const QString& nodeId, bool bypass) {
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("nodeId", Value::str(nodeId.toStdString()));
    p.set("bypass", Value::boolean(bypass));
    sendCommand(QStringLiteral("fxgrid.set_node_bypass"), p);
}

void FxGridController::setBypass(bool bypass) {
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("bypass", Value::boolean(bypass));
    sendCommand(QStringLiteral("fxgrid.set_bypass"), p, true, false, true);
}

void FxGridController::createMacro(const QString& name) {
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    if (!name.trimmed().isEmpty()) p.set("name", Value::str(name.trimmed().toStdString()));
    sendCommand(QStringLiteral("fxgrid.create_macro"), p);
}

void FxGridController::renameMacro(const QString& macroId, const QString& name) {
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("macroId", Value::str(macroId.toStdString()));
    p.set("name", Value::str(name.toStdString()));
    sendCommand(QStringLiteral("fxgrid.update_macro"), p);
}

void FxGridController::mapMacro(const QString& macroId, const QString& nodeId, const QString& paramId) {
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("macroId", Value::str(macroId.toStdString()));
    p.set("nodeId", Value::str(nodeId.toStdString()));
    p.set("paramId", Value::str(paramId.toStdString()));
    sendCommand(QStringLiteral("fxgrid.map_macro"), p);
}

void FxGridController::setMacro(const QString& macroId, double value) {
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("macroId", Value::str(macroId.toStdString()));
    p.set("value", Value::number(value));
    sendCommand(QStringLiteral("fxgrid.set_macro"), p);
}

void FxGridController::setInstanceName(const QString& name) {
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("name", Value::str(name.toStdString()));
    sendCommand(QStringLiteral("fxgrid.update"), p, true, false, true);
}

void FxGridController::savePreset(const QString& path, const QString& presetId, const QString& name,
                                  const QString& description, const QString& category, bool overwrite) {
    Value p = Value::object();
    p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    p.set("path", Value::str(path.toStdString()));
    if (!presetId.isEmpty()) p.set("presetId", Value::str(presetId.toStdString()));
    if (!name.isEmpty()) p.set("name", Value::str(name.toStdString()));
    if (!description.isEmpty()) p.set("description", Value::str(description.toStdString()));
    if (!category.isEmpty()) p.set("category", Value::str(category.toStdString()));
    if (overwrite) p.set("overwrite", Value::boolean(true));
    if (!m_client || !m_client->ready() || m_client->closing()) return;
    RequestOptions opts;
    opts.priority = RequestPriority::Interactive;
    opts.notifyOnError = true;
    QPointer<FxGridController> self(this);
    m_client->request(QStringLiteral("fxgrid.save_preset"), p, opts, [this, self](const BridgeReply& reply) {
        if (!self) return;
        if (!reply.ok) { setStatus(formatBridgeError(reply)); emit actionFinished(false, reply.errorCode, formatBridgeError(reply)); return; }
        Value res;
        if (parseJson(reply.resultJson, res) && res.isObject())
            setStatus(QStringLiteral("Preset guardado: %1 (%2 bytes)").arg(sOf(res.find("path"))).arg(iOf(res.find("bytes"))));
        emit actionFinished(true, QString(), QString());
    });
}

void FxGridController::loadPreset(const QString& path, const QString& name) {
    Value p = Value::object();
    p.set("path", Value::str(path.toStdString()));
    if (!m_currentInstanceId.isEmpty()) p.set("instanceId", Value::str(m_currentInstanceId.toStdString()));
    if (!name.isEmpty()) p.set("name", Value::str(name.toStdString()));
    sendCommand(QStringLiteral("fxgrid.load_preset"), p, true, false, true);
}

void FxGridController::createInstance(qint64 trackId, const QString& name) {
    Value p = Value::object();
    p.set("trackId", Value::integer(trackId));
    if (!name.trimmed().isEmpty()) p.set("name", Value::str(name.trimmed().toStdString()));
    if (!m_client || !m_client->ready() || m_client->closing()) return;
    RequestOptions opts;
    opts.priority = RequestPriority::Interactive;
    opts.notifyOnError = true;
    QPointer<FxGridController> self(this);
    m_client->request(QStringLiteral("fxgrid.create"), p, opts, [this, self](const BridgeReply& reply) {
        if (!self) return;
        if (!reply.ok) { setStatus(formatBridgeError(reply)); emit actionFinished(false, reply.errorCode, formatBridgeError(reply)); return; }
        Value res;
        if (parseJson(reply.resultJson, res) && res.isObject()) {
            const QString id = sOf(res.find("id"));
            emit actionFinished(true, QString(), QString());
            refreshInstances();
            if (!id.isEmpty()) selectInstance(id);
        }
        if (m_client && !m_client->isConnectedMode() && m_project) m_project->refreshAll();
    });
}

void FxGridController::undo() {
    Value p = Value::object();
    sendCommand(QStringLiteral("history.undo"), p);
}
void FxGridController::redo() {
    Value p = Value::object();
    sendCommand(QStringLiteral("history.redo"), p);
}

void FxGridController::onSnapshotApplied(const QByteArray&) {
    refreshNodeTypes();
    refreshInstances();
    scheduleRefresh();
    scheduleEngineInfo();
    scheduleAutomation();
}

void FxGridController::onChangeSetApplied(const QByteArray& eventJson) {
    Value ev;
    if (!parseJson(eventJson, ev) || !ev.isObject()) return;
    const Value* cs = ev.find("changeSet");
    if (!cs || !cs->isObject()) return;
    if (bOf(cs->find("requiresRefresh"), false)) return;
    const Value* changes = cs->find("changes");
    if (!changes || !changes->isArray()) return;
    bool relevant = false, instDirty = false;
    for (const auto& ch : changes->asArray()) {
        if (!ch.isObject()) continue;
        const QString topic = sOf(ch.find("topic"));
        if (topic == QStringLiteral("fxgrid")) { relevant = true; instDirty = true; }
        else if (topic == QStringLiteral("effects") || topic == QStringLiteral("track") ||
                 topic == QStringLiteral("project")) { relevant = true; instDirty = true; }
        else if (topic == QStringLiteral("history")) { relevant = true; }
    }
    if (!relevant) return;
    if (instDirty) refreshInstances();
    scheduleRefresh();
    scheduleLatency();
    scheduleEngineInfo();
    scheduleAutomation();
    if (m_viewActive) refreshLevels();
}

void FxGridController::onSessionStateChanged() {
    if (!m_client) return;
    if (m_client->connectionState() == QStringLiteral("session_closed")) reset();
}

} // namespace daw::ui
