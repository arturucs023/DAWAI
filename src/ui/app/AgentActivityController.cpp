#include "ui/app/AgentActivityController.hpp"

#include "json/Json.hpp"
#include "ui/app/ProjectController.hpp"
#include "ui/app/WorkspaceState.hpp"
#include "ui/bridge/DispatcherClient.hpp"
#include "ui/models/ClipListModel.hpp"
#include "ui/models/MidiNoteModel.hpp"
#include "ui/models/TrackListModel.hpp"

#include <QDateTime>
#include <QElapsedTimer>
#include <QTimer>
#include <QVariant>
#include <algorithm>
#include <cmath>

namespace daw::ui {
namespace {

QString sOf(const daw::json::Value* v, const QString& def = QString()) {
    return (v && v->isString()) ? QString::fromStdString(v->asString()) : def;
}
qint64 iOf(const daw::json::Value* v, qint64 def = 0) {
    return (v && v->isNumber()) ? v->asInt() : def;
}
bool bOf(const daw::json::Value* v, bool def = false) {
    return (v && v->isBool()) ? v->asBool() : def;
}
double dOf(const daw::json::Value* v, double def = 0.0) {
    return (v && v->isNumber()) ? v->asDouble() : def;
}
bool parseJson(const QByteArray& bytes, daw::json::Value& out) {
    auto parsed = daw::json::parse(std::string(bytes.constData(), static_cast<size_t>(bytes.size())));
    if (!parsed.value) return false;
    out = std::move(*parsed.value);
    return true;
}
qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

// Hash estable de ids de routing para highlights (entityId numerico).
qint64 routingHighlightId(const QString& routingId) {
    return static_cast<qint64>(qHash(routingId) & 0x7fffffffffffffffULL);
}

QString bounded(const QString& input, int maxLen = 640) {
    QString s = input.simplified();
    if (s.size() <= maxLen) return s;
    return s.left(maxLen - 3) + QStringLiteral("...");
}

QString sanitizedActorText(const QString& raw, int maxLen = 120) {
    return bounded(sanitizeClientLabel(raw), maxLen);
}

bool startsWith(const QString& s, const QString& prefix) { return s.startsWith(prefix); }

bool isReadOnlyCommand(const QString& cmd) {
    if (cmd.isEmpty()) return true;
    static const QStringList exact = {
        QStringLiteral("system.info"), QStringLiteral("system.capabilities"),
        QStringLiteral("project.get"), QStringLiteral("track.list"), QStringLiteral("track.get"),
        QStringLiteral("midi.list_clips"), QStringLiteral("midi.get_clip"),
        QStringLiteral("audio.list_clips"), QStringLiteral("audio.preview_status"),
        QStringLiteral("transport.get"), QStringLiteral("mixer.get_channel"),
        QStringLiteral("mixer.list_sends"), QStringLiteral("instrument.get_params"),
        QStringLiteral("instruments.list"), QStringLiteral("plugin.list"),
        QStringLiteral("plugin.get_state"), QStringLiteral("plugin.presets"),
        QStringLiteral("marker.list"), QStringLiteral("region.list"), QStringLiteral("group.list"),
        QStringLiteral("clip.list"), QStringLiteral("clip.waveform"),
        QStringLiteral("midi.detect_key"), QStringLiteral("midi.detect_chords"),
        QStringLiteral("jobs.status"), QStringLiteral("jobs.list"),
        QStringLiteral("extensions.list"), QStringLiteral("extensions.info"),
        QStringLiteral("history.list"), QStringLiteral("activity.list"),
        QStringLiteral("activity.summary"), QStringLiteral("learn.list"),
        QStringLiteral("learn.state"),
        QStringLiteral("routing.describe"), QStringLiteral("routing.validate"),
        QStringLiteral("routing.list_nodes"), QStringLiteral("routing.list_connections"),
        QStringLiteral("routing.inspect"), QStringLiteral("routing.get_latency"),
        QStringLiteral("routing.get_levels"),
        QStringLiteral("fxgrid.list"), QStringLiteral("fxgrid.describe"),
        QStringLiteral("fxgrid.list_node_types"), QStringLiteral("fxgrid.describe_node_type"),
        QStringLiteral("fxgrid.validate"), QStringLiteral("fxgrid.inspect"),
        QStringLiteral("fxgrid.get_parameter"), QStringLiteral("fxgrid.get_levels"),
        QStringLiteral("fxgrid.get_latency"),
    };
    if (exact.contains(cmd)) return true;
    static const QStringList prefixes = {
        QStringLiteral("analysis."), QStringLiteral("events."), QStringLiteral("library."),
        QStringLiteral("sound."), QStringLiteral("music."), QStringLiteral("tutor."),
    };
    for (const auto& p : prefixes) if (startsWith(cmd, p)) return true;
    return false;
}

ActivityKind kindForCommand(const QString& cmd) {
    if (startsWith(cmd, QStringLiteral("midi."))) return ActivityKind::Notes;
    if (startsWith(cmd, QStringLiteral("clip."))) return ActivityKind::Clip;
    if (startsWith(cmd, QStringLiteral("track."))) return ActivityKind::Track;
    if (startsWith(cmd, QStringLiteral("mixer."))) return ActivityKind::Mixer;
    if (startsWith(cmd, QStringLiteral("routing."))) return ActivityKind::Routing;
    if (startsWith(cmd, QStringLiteral("fxgrid."))) return ActivityKind::FxGrid;
    if (startsWith(cmd, QStringLiteral("instrument."))) return ActivityKind::Instrument;
    if (startsWith(cmd, QStringLiteral("effects.")) || startsWith(cmd, QStringLiteral("plugin.")))
        return ActivityKind::Effects;
    if (startsWith(cmd, QStringLiteral("automation.")) || startsWith(cmd, QStringLiteral("marker.")) ||
        startsWith(cmd, QStringLiteral("region.")) || startsWith(cmd, QStringLiteral("group.")))
        return ActivityKind::Automation;
    if (startsWith(cmd, QStringLiteral("transport."))) return ActivityKind::Transport;
    if (startsWith(cmd, QStringLiteral("render."))) return ActivityKind::FileExport;
    if (startsWith(cmd, QStringLiteral("jobs."))) return ActivityKind::Jobs;
    if (startsWith(cmd, QStringLiteral("project.")) || startsWith(cmd, QStringLiteral("history.")) ||
        startsWith(cmd, QStringLiteral("system.")) || startsWith(cmd, QStringLiteral("learn.")))
        return ActivityKind::Project;
    if (startsWith(cmd, QStringLiteral("session."))) return ActivityKind::Session;
    if (startsWith(cmd, QStringLiteral("permission."))) return ActivityKind::Permission;
    if (startsWith(cmd, QStringLiteral("audio.")) || startsWith(cmd, QStringLiteral("extensions.")))
        return ActivityKind::FileExport;
    return ActivityKind::Unknown;
}

QString severityForResult(ActivityResult r) {
    switch (r) {
    case ActivityResult::Confirmed: return QStringLiteral("ok");
    case ActivityResult::Simulated: return QStringLiteral("info");
    case ActivityResult::Replay: return QStringLiteral("muted");
    case ActivityResult::Error: return QStringLiteral("error");
    case ActivityResult::Conflict: return QStringLiteral("error");
    }
    return QStringLiteral("info");
}

QStringList parseFields(const daw::json::Value* v) {
    QStringList out;
    if (!v || !v->isArray()) return out;
    for (const auto& f : v->asArray()) {
        if (f.isString()) out << QString::fromStdString(f.asString());
        if (out.size() >= 12) break;
    }
    return out;
}

bool allInSet(const QStringList& fields, const QStringList& allowed) {
    if (fields.isEmpty()) return false;
    for (const auto& f : fields) if (!allowed.contains(f)) return false;
    return true;
}

QString joinWithCount(const QString& base, int count) {
    if (count <= 1) return base;
    return base + QStringLiteral(" (+%1)").arg(count - 1);
}

bool isKnownEditorKey(const QString& key) {
    return key == QStringLiteral("arrangement") || key == QStringLiteral("overview") ||
           key == QStringLiteral("piano_roll") || key == QStringLiteral("channel_rack") ||
           key == QStringLiteral("mixer") || key == QStringLiteral("device_rack") ||
           key == QStringLiteral("automation") || key == QStringLiteral("routing_grid") ||
           key == QStringLiteral("fx_grid") || key == QStringLiteral("sound_grid") ||
           key == QStringLiteral("ai_producer");
}

struct ChangeSummary {
    int trackCreated = 0, trackUpdated = 0, trackDeleted = 0;
    int clipCreated = 0, clipUpdated = 0, clipDeleted = 0;
    int noteCreated = 0, noteUpdated = 0, noteDeleted = 0;
    int instrumentCreated = 0, instrumentUpdated = 0, instrumentDeleted = 0;
    int effectCreated = 0, effectUpdated = 0, effectDeleted = 0;
    int automationLanes = 0, markers = 0, regions = 0, groups = 0;
    int allCreated = 0, allUpdated = 0, allDeleted = 0;
    int totalChanges = 0;
    int projectMeta = 0;
    bool masterGain = false;
    bool hasMasterGainValue = false;
    double masterGainValue = 0.0;
    bool sawMixerFields = false;
    bool sawNonMixerFields = false;
    bool sawNonSpecialTrackUpdate = false;
    bool clipUpdatedWithNonNoteFields = false;
    QStringList fieldsSeen;
    QSet<qint64> createdTracks, updatedTracks, deletedTracks;
    QSet<qint64> createdClips, updatedClips, deletedClips;
    QSet<qint64> createdEffects, updatedEffects, deletedEffects;
    QSet<qint64> instrumentTracks;
    QHash<qint64, qint64> effectTracks;
    QSet<qint64> automationLaneIds;
    QSet<qint64> automationTrackIds;
    int routingNodeCreated = 0, routingNodeUpdated = 0, routingNodeDeleted = 0;
    int routingConnCreated = 0, routingConnUpdated = 0, routingConnDeleted = 0;
    QSet<QString> createdRoutingNodes, updatedRoutingNodes, deletedRoutingNodes;
    QSet<QString> createdRoutingConns, updatedRoutingConns, deletedRoutingConns;
    QString firstRoutingId;
    QString firstRoutingEntity;
    int fxNodeCreated = 0, fxNodeUpdated = 0, fxNodeDeleted = 0;
    int fxConnCreated = 0, fxConnUpdated = 0, fxConnDeleted = 0;
    int fxMacroCreated = 0, fxMacroUpdated = 0, fxMacroDeleted = 0;
    int fxDeviceChanges = 0;
    QSet<QString> createdFxNodes, updatedFxNodes, deletedFxNodes;
    QSet<QString> createdFxConns, updatedFxConns, deletedFxConns;
    QSet<QString> createdFxMacros, updatedFxMacros, deletedFxMacros;
    QString firstFxGridId;
    QString firstFxGridEntity;
    QString firstFxInstanceId;
    qint64 notesClipId = 0, notesTrackId = 0;
    qint64 mainTrackId = 0, mainClipId = 0, mainEffectId = 0, mainProjectId = 0;
    qint64 mixerTrackId = 0;
    QString mixerDetail;
    QStringList instrumentKinds;
    QStringList effectKinds;
    QStringList trackFields;
    QStringList clipFields;
    QStringList automationDetails;
    QStringList projectFields;
};

void addDetailLine(QStringList& lines, const QString& line, int maxLines = 10, int maxLen = 140) {
    if (lines.size() >= maxLines) return;
    const QString b = bounded(line, maxLen);
    if (!b.isEmpty()) lines << b;
}

QList<qint64> sortedIds(const QSet<qint64>& set) {
    QList<qint64> ids = set.values();
    std::sort(ids.begin(), ids.end());
    return ids;
}

} // namespace

AgentActivityController::AgentActivityController(DispatcherClient* client, ProjectController* project,
                                                 WorkspaceState* workspace, QObject* parent)
    : QObject(parent)
    , m_client(client)
    , m_project(project)
    , m_workspace(workspace) {
    qRegisterMetaType<SemanticNavigationRequest>("daw::ui::SemanticNavigationRequest");
    m_clients = new AgentClientModel(this);
    m_activity = new ActivityTimelineModel(this);
    m_activityFilter = new ActivityFilterModel(this);
    m_activityFilter->setSourceModel(m_activity);
    m_highlights = new HighlightListModel(this);

    // Preferencias visuales persistentes via WorkspaceState (QSettings); no
    // cambian el formato v7 del proyecto ni escriben en el daemon.
    m_mode = followModeFromKey(loadSetting(QStringLiteral("mode"), QStringLiteral("live_follow")).toString());
    m_surface = followSurfaceFromKey(loadSetting(QStringLiteral("surface"), QStringLiteral("main_editor")).toString());
    m_animationsEnabled = loadSetting(QStringLiteral("animations"), true).toBool();
    m_reduceMotion = loadSetting(QStringLiteral("reduceMotion"), false).toBool();
    m_selectedActor = loadSetting(QStringLiteral("selectedClient"), QString()).toString().trimmed();
    const QString savedEditor = loadSetting(QStringLiteral("activeEditor"), QStringLiteral("arrangement")).toString();
    if (isKnownEditorKey(savedEditor) && editorTargetAvailable(editorTargetFromKey(savedEditor)) &&
        savedEditor != QStringLiteral("overview")) {
        m_activeEditor = savedEditor;
    }
    if (m_mode == FollowMode::Overview) {
        m_preOverviewEditor = m_activeEditor;
        m_activeEditor = QStringLiteral("overview");
    }
    if (!m_selectedActor.isEmpty()) m_clients->setSelectedActor(m_selectedActor);

    m_tickTimer = new QTimer(this);
    m_tickTimer->setTimerType(Qt::CoarseTimer);
    m_tickTimer->setInterval(250);
    connect(m_tickTimer, &QTimer::timeout, this, &AgentActivityController::onTick);
    connect(m_highlights, &HighlightListModel::countChanged, this, [this]() { updateTimerActivity(); });

    if (m_client) {
        connect(m_client, &DispatcherClient::eventReceived, this, &AgentActivityController::onRawEvent);
        connect(m_client, &DispatcherClient::resyncRequired, this, &AgentActivityController::onResyncRequired);
        connect(m_client, &DispatcherClient::sessionClientsReceived, this, &AgentActivityController::onClientsReceived);
        connect(m_client, &DispatcherClient::eventHistoryReceived, this, &AgentActivityController::onHistoryReceived);
        connect(m_client, &DispatcherClient::connectionStateChanged, this, &AgentActivityController::onConnectionStateChanged);
        connect(m_client, &DispatcherClient::sessionInfoChanged, this, &AgentActivityController::onSessionInfoChanged);
    }
    if (m_project) {
        connect(m_project, &ProjectController::changeSetAppliedEvent, this, &AgentActivityController::onChangeSetApplied);
        connect(m_project, &ProjectController::snapshotAppliedEvent, this, &AgentActivityController::onSnapshotApplied);
    }
    onSessionInfoChanged();
}

AgentActivityController::~AgentActivityController() = default;

QString AgentActivityController::followMode() const { return followModeKey(m_mode); }
QString AgentActivityController::followModeLabel() const { return daw::ui::followModeLabel(m_mode); }
QString AgentActivityController::followSurface() const { return followSurfaceKey(m_surface); }
QString AgentActivityController::followSurfaceLabel() const { return daw::ui::followSurfaceLabel(m_surface); }

QStringList AgentActivityController::followModeKeys() const {
    return {followModeKey(FollowMode::LiveFollow), followModeKey(FollowMode::Overview),
            followModeKey(FollowMode::FreeNavigation)};
}
QStringList AgentActivityController::followSurfaceKeys() const {
    return {followSurfaceKey(FollowSurface::MainEditor), followSurfaceKey(FollowSurface::ContextPanel),
            followSurfaceKey(FollowSurface::HighlightsOnly), followSurfaceKey(FollowSurface::ActivityOnly)};
}
QStringList AgentActivityController::activityKindFilterKeys() const {
    return {QStringLiteral("all"), activityKindKey(ActivityKind::Track), activityKindKey(ActivityKind::Clip),
            activityKindKey(ActivityKind::Notes), activityKindKey(ActivityKind::Instrument),
            activityKindKey(ActivityKind::Mixer), activityKindKey(ActivityKind::Routing), activityKindKey(ActivityKind::FxGrid), activityKindKey(ActivityKind::Effects),
            activityKindKey(ActivityKind::Automation), activityKindKey(ActivityKind::Transport),
            activityKindKey(ActivityKind::Jobs), activityKindKey(ActivityKind::FileExport),
            activityKindKey(ActivityKind::Session), activityKindKey(ActivityKind::Permission),
            activityKindKey(ActivityKind::Resync), activityKindKey(ActivityKind::Project)};
}
QStringList AgentActivityController::activityResultFilterKeys() const {
    return {QStringLiteral("all"), activityResultKey(ActivityResult::Confirmed),
            activityResultKey(ActivityResult::Simulated), activityResultKey(ActivityResult::Replay),
            activityResultKey(ActivityResult::Error), activityResultKey(ActivityResult::Conflict)};
}

QVariantList AgentActivityController::activityClientFilterOptions() const {
    QVariantList out;
    out.append(QVariantMap{{QStringLiteral("value"), QString()}, {QStringLiteral("label"), QStringLiteral("Todos los clientes")}});
    const int maxRows = std::min<int>(static_cast<int>(m_clients->rows().size()), 24);
    for (int i = 0; i < maxRows; ++i) {
        const AgentClientRow& row = m_clients->rows().at(i);
        if (row.actor.isEmpty()) continue;
        QString label = row.isLocal ? QStringLiteral("Este Studio (local)") : m_clients->displayNameForActor(row.actor);
        if (!row.isLocal && row.connectedKnown && !row.connected) label += QStringLiteral(" (desc.)");
        out.append(QVariantMap{{QStringLiteral("value"), row.actor}, {QStringLiteral("label"), bounded(label, 40)}});
    }
    const QString sel = m_selectedActor;
    if (!sel.isEmpty()) {
        bool found = false;
        for (const auto& v : out) if (v.toMap().value(QStringLiteral("value")).toString() == sel) { found = true; break; }
        if (!found) out.append(QVariantMap{{QStringLiteral("value"), sel}, {QStringLiteral("label"), bounded(selectedClientLabel(), 40)}});
    }
    return out;
}

QVariantList AgentActivityController::activityKindFilterOptions() const {
    QVariantList out;
    out.append(QVariantMap{{QStringLiteral("value"), QStringLiteral("all")}, {QStringLiteral("label"), QStringLiteral("Todas las operaciones")}});
    const QList<ActivityKind> kinds = {
        ActivityKind::Track, ActivityKind::Clip, ActivityKind::Notes, ActivityKind::Instrument,
        ActivityKind::Mixer, ActivityKind::Routing, ActivityKind::FxGrid, ActivityKind::Effects, ActivityKind::Automation, ActivityKind::Transport,
        ActivityKind::Jobs, ActivityKind::FileExport, ActivityKind::Session, ActivityKind::Permission,
        ActivityKind::Resync, ActivityKind::Project,
    };
    for (ActivityKind k : kinds)
        out.append(QVariantMap{{QStringLiteral("value"), activityKindKey(k)}, {QStringLiteral("label"), activityKindLabel(k)}});
    return out;
}

QVariantList AgentActivityController::activityResultFilterOptions() const {
    QVariantList out;
    out.append(QVariantMap{{QStringLiteral("value"), QStringLiteral("all")}, {QStringLiteral("label"), QStringLiteral("Todos los resultados")}});
    const QList<ActivityResult> results = {ActivityResult::Confirmed, ActivityResult::Simulated, ActivityResult::Replay,
                                           ActivityResult::Error, ActivityResult::Conflict};
    for (ActivityResult r : results)
        out.append(QVariantMap{{QStringLiteral("value"), activityResultKey(r)}, {QStringLiteral("label"), activityResultLabel(r)}});
    return out;
}

QString AgentActivityController::selectedClientLabel() const {
    if (m_selectedActor.isEmpty()) return QStringLiteral("Sin cliente externo");
    return clientLabelForActor(m_selectedActor);
}

QString AgentActivityController::activeEditorLabel() const {
    return editorTargetLabel(editorTargetFromKey(m_activeEditor));
}

int AgentActivityController::suspendRemainingMs() const {
    if (!m_interactionSuspended || m_interactionDeadlineMs <= 0) return 0;
    return static_cast<int>(std::max<qint64>(0, m_interactionDeadlineMs - nowMs()));
}

int AgentActivityController::maxActivityEntries() const { return m_activity ? m_activity->maxEntries() : 0; }
int AgentActivityController::maxHighlightEntries() const { return m_highlights ? m_highlights->maxEntries() : 0; }

QString AgentActivityController::followedClientStatus() const {
    if (m_selectedActor.isEmpty()) return QStringLiteral("Sin cliente externo seleccionado");
    AgentClientRow row;
    const bool found = m_clients->rowForActor(m_selectedActor, row);
    QString state = QStringLiteral("Estado desconocido");
    if (found && row.connectedKnown) state = row.connected ? QStringLiteral("Conectado") : QStringLiteral("Desconectado");
    QString last;
    const auto& groups = m_activity->groups();
    for (int i = groups.size() - 1; i >= 0; --i) {
        const ActivityGroup& g = groups.at(i);
        if (g.historical || g.actor != m_selectedActor) continue;
        const QString op = g.operation.isEmpty() ? QStringLiteral("resync") : g.operation;
        last = QStringLiteral("ultima op: %1 (%2) rev %3").arg(op, activityResultLabel(g.result)).arg(g.revision);
        break;
    }
    QString s = state;
    if (!last.isEmpty()) s += QStringLiteral(" · ") + last;
    else s += QStringLiteral(" · sin operaciones recientes");
    if (found && row.operationCount > 0) s += QStringLiteral(" · %1 ops").arg(row.operationCount);
    return bounded(s, 180);
}

QString AgentActivityController::followedClientStatusDetail() const {
    if (m_selectedActor.isEmpty()) {
        return QStringLiteral("Elige un cliente externo conectado para seguir su actividad. "
                              "El estado solo refleja hechos verificables de la sesion.");
    }
    AgentClientRow row;
    const bool found = m_clients->rowForActor(m_selectedActor, row);
    QStringList parts;
    parts << QStringLiteral("actor %1").arg(sanitizedActorText(m_selectedActor, 60));
    if (found) {
        if (!row.profile.isEmpty()) parts << QStringLiteral("perfil %1").arg(sanitizedActorText(row.profile, 24));
        if (!row.isLocal) parts << (row.label.isEmpty() ? QStringLiteral("sin etiqueta declarada")
                                                        : QStringLiteral("etiqueta declarada: %1").arg(row.label));
        if (row.connectedKnown) {
            parts << QStringLiteral("conexiones activas %1").arg(row.activeConnections);
        }
    } else {
        parts << QStringLiteral("cliente no listado aun en presencia");
    }
    parts << QStringLiteral("solo se muestran operaciones y conexiones observadas; no se infiere actividad interna");
    return bounded(parts.join(QStringLiteral(" · ")), 260);
}

void AgentActivityController::persistSetting(const QString& key, const QVariant& value) {
    if (m_workspace) m_workspace->setValue(QStringLiteral("follow/") + key, value);
}

QVariant AgentActivityController::loadSetting(const QString& key, const QVariant& def) const {
    if (!m_workspace) return def;
    return m_workspace->value(QStringLiteral("follow/") + key, def);
}

QString AgentActivityController::trackName(qint64 trackId) const {
    if (trackId == 0) return QString();
    if (m_project) {
        const int row = m_project->tracks()->rowForId(trackId);
        if (row >= 0) return m_project->tracks()->rows().at(row).name;
    }
    if (m_trackNames.contains(trackId)) return m_trackNames.value(trackId);
    return QStringLiteral("pista %1").arg(trackId);
}

QString AgentActivityController::clipName(qint64 clipId) const {
    if (clipId == 0) return QString();
    if (m_project) {
        ClipListModel::Row row;
        if (m_project->clips()->findClip(clipId, row)) return row.name;
    }
    if (m_clipNames.contains(clipId)) return m_clipNames.value(clipId);
    return QStringLiteral("clip %1").arg(clipId);
}

void AgentActivityController::syncNameCaches() {
    if (!m_project) return;
    QHash<qint64, QString> nextTracks;
    const auto& tracks = m_project->tracks()->rows();
    for (int i = 0; i < tracks.size() && i < 512; ++i) nextTracks.insert(tracks.at(i).id, tracks.at(i).name);
    // Conserva nombres recientes de entidades eliminadas para descripciones honestas.
    for (auto it = m_trackNames.constBegin(); it != m_trackNames.constEnd(); ++it) {
        if (!nextTracks.contains(it.key()) && nextTracks.size() < 640) nextTracks.insert(it.key(), it.value());
    }
    m_trackNames = nextTracks;
    QHash<qint64, QString> nextClips;
    const auto& clips = m_project->clips()->rows();
    for (int i = 0; i < clips.size() && i < 2048; ++i) nextClips.insert(clips.at(i).id, clips.at(i).name);
    for (auto it = m_clipNames.constBegin(); it != m_clipNames.constEnd(); ++it) {
        if (!nextClips.contains(it.key()) && nextClips.size() < 2304) nextClips.insert(it.key(), it.value());
    }
    m_clipNames = nextClips;
}

bool AgentActivityController::isClientLocal(const QString& actor) const {
    if (actor.isEmpty()) return false;
    if (!m_localActor.isEmpty() && actor == m_localActor) return true;
    AgentClientRow row;
    return m_clients->rowForActor(actor, row) && row.isLocal;
}

QString AgentActivityController::clientLabelForActor(const QString& actor) const {
    return m_clients->displayNameForActor(actor);
}

void AgentActivityController::ensureFollowTargetFor(const QString& actor) {
    if (actor.isEmpty() || isClientLocal(actor)) return;
    if (m_selectedActor.isEmpty() || isClientLocal(m_selectedActor)) {
        m_selectedActor = actor;
        m_clients->setSelectedActor(actor);
        persistSetting(QStringLiteral("selectedClient"), actor);
        emit selectedClientChanged();
        notifyStatusChanged();
    }
}

void AgentActivityController::ensureDefaultTargetFromClients() {
    if (m_selectedActor.isEmpty() || isClientLocal(m_selectedActor)) {
        m_selectedActor.clear();
        for (const auto& row : m_clients->rows()) {
            if (row.isLocal || row.actor.isEmpty()) continue;
            if (row.connectedKnown && row.connected) {
                m_selectedActor = row.actor;
                break;
            }
        }
        if (m_selectedActor.isEmpty()) {
            for (const auto& row : m_clients->rows()) {
                if (row.isLocal || row.actor.isEmpty()) continue;
                m_selectedActor = row.actor;
                break;
            }
        }
        m_clients->setSelectedActor(m_selectedActor);
        if (!m_selectedActor.isEmpty()) persistSetting(QStringLiteral("selectedClient"), m_selectedActor);
        emit selectedClientChanged();
        return;
    }
    // Si el cliente persistido ya no existe en la sesion actual, se limpia.
    bool exists = false;
    for (const auto& row : m_clients->rows()) {
        if (row.actor == m_selectedActor) { exists = true; break; }
    }
    if (!exists && !m_clients->rows().isEmpty()) {
        m_selectedActor.clear();
        m_clients->setSelectedActor(QString());
        persistSetting(QStringLiteral("selectedClient"), QString());
        emit selectedClientChanged();
        ensureDefaultTargetFromClients();
    }
}

bool AgentActivityController::markSeen(qint64 seq) {
    if (seq <= 0) return true;
    if (m_seenSeqs.contains(seq)) return false;
    m_seenSeqs.insert(seq);
    m_seenOrder.append(seq);
    while (m_seenOrder.size() > 1024) {
        const qint64 old = m_seenOrder.takeFirst();
        m_seenSeqs.remove(old);
    }
    return true;
}

int AgentActivityController::findGroupRowBySeq(qint64 seq, const QString& operation, const QString& actor) const {
    if (seq <= 0) return -1;
    const auto& groups = m_activity->groups();
    for (int i = groups.size() - 1; i >= 0; --i) {
        const ActivityGroup& g = groups.at(i);
        if (g.eventSeq == seq && g.operation == operation && g.actor == actor) return i;
    }
    return -1;
}

bool AgentActivityController::canFollowActor(const QString& actor) const {
    return !actor.isEmpty() && !isClientLocal(actor) && actor == m_selectedActor;
}

void AgentActivityController::setActiveEditorInternal(const QString& key, bool persist) {
    QString normalized = key;
    if (!isKnownEditorKey(normalized)) normalized = QStringLiteral("arrangement");
    if (m_activeEditor == normalized) return;
    m_activeEditor = normalized;
    if (persist) persistSetting(QStringLiteral("activeEditor"), m_activeEditor);
    emit activeEditorChanged();
}

void AgentActivityController::setLocalIdentity(const QString& actor, const QString& clientId, const QString& profile) {
    if (m_localActor == actor && m_localClientId == clientId && m_localProfile == profile) return;
    m_localActor = actor;
    m_localClientId = clientId;
    m_localProfile = profile;
    m_clients->setLocalActor(actor, clientId, profile);
    if (!m_selectedActor.isEmpty() && isClientLocal(m_selectedActor)) {
        m_selectedActor.clear();
        m_clients->setSelectedActor(QString());
        persistSetting(QStringLiteral("selectedClient"), QString());
        emit selectedClientChanged();
    }
    if (!actor.isEmpty()) ensureDefaultTargetFromClients();
    emit localIdentityChanged();
    notifyStatusChanged();
}

void AgentActivityController::onSessionInfoChanged() {
    if (!m_client) return;
    const QString actor = m_client->actor();
    QString cid = actor.startsWith(QStringLiteral("client:")) ? actor.mid(7) : QString();
    setLocalIdentity(actor, cid, m_client->profile());
}

void AgentActivityController::setFollowMode(const QString& key) {
    const FollowMode next = followModeFromKey(key);
    if (next == m_mode) return;
    const FollowMode prev = m_mode;
    m_mode = next;
    persistSetting(QStringLiteral("mode"), followModeKey(m_mode));
    if (m_mode == FollowMode::Overview) {
        if (m_activeEditor != QStringLiteral("overview")) {
            if (isKnownEditorKey(m_activeEditor) && editorTargetAvailable(editorTargetFromKey(m_activeEditor)))
                m_preOverviewEditor = m_activeEditor;
            setActiveEditorInternal(QStringLiteral("overview"), true);
        }
    } else if (prev == FollowMode::Overview && m_mode == FollowMode::LiveFollow) {
        if (m_activeEditor == QStringLiteral("overview")) {
            const QString restore = (isKnownEditorKey(m_preOverviewEditor) && m_preOverviewEditor != QStringLiteral("overview"))
                ? m_preOverviewEditor : QStringLiteral("arrangement");
            setActiveEditorInternal(restore, true);
        }
    }
    emit followModeChanged();
    notifyStatusChanged();
}

void AgentActivityController::setFollowSurface(const QString& key) {
    const FollowSurface next = followSurfaceFromKey(key);
    if (next == m_surface) return;
    m_surface = next;
    persistSetting(QStringLiteral("surface"), followSurfaceKey(m_surface));
    if (m_surface == FollowSurface::ActivityOnly) clearHighlights();
    emit followSurfaceChanged();
    emit followContextChanged();
    notifyStatusChanged();
}

void AgentActivityController::setSelectedClientActor(const QString& actor) {
    QString effective = actor.trimmed();
    if (isClientLocal(effective)) effective.clear();
    if (effective == m_selectedActor) return;
    m_selectedActor = effective;
    m_clients->setSelectedActor(effective);
    persistSetting(QStringLiteral("selectedClient"), effective);
    emit selectedClientChanged();
    notifyStatusChanged();
}

void AgentActivityController::followClient(const QString& actor) { setSelectedClientActor(actor); }

void AgentActivityController::notifyManualInteraction(const QString& kind) {
    if (!m_autoSuspend || m_manualSuspended) return;
    if (m_mode != FollowMode::LiveFollow) return;
    const QString k = sanitizedActorText(kind, 64);
    m_interactionSuspended = true;
    m_interactionDeadlineMs = nowMs() + std::max(200, m_interactionCooldownMs);
    m_suspendReason = k.isEmpty() ? QStringLiteral("Interaccion manual") : (QStringLiteral("Interaccion manual: ") + k);
    emit suspendedChanged();
    emit suspendRemainingChanged();
    updateTimerActivity();
}

void AgentActivityController::suspendFollow() {
    if (m_manualSuspended) return;
    m_manualSuspended = true;
    m_interactionSuspended = false;
    m_interactionDeadlineMs = 0;
    m_suspendReason = QStringLiteral("Pausa manual del seguimiento visual (no detiene al agente externo)");
    emit suspendedChanged();
    emit suspendRemainingChanged();
    updateTimerActivity();
}

void AgentActivityController::resumeFollow() {
    if (!m_manualSuspended && !m_interactionSuspended && m_suspendReason.isEmpty()) return;
    m_manualSuspended = false;
    m_interactionSuspended = false;
    m_interactionDeadlineMs = 0;
    m_suspendReason.clear();
    emit suspendedChanged();
    emit suspendRemainingChanged();
    updateTimerActivity();
}

void AgentActivityController::toggleSuspend() {
    if (suspended()) resumeFollow();
    else suspendFollow();
}

void AgentActivityController::openEditor(const QString& key) {
    const EditorTarget target = editorTargetFromKey(key);
    if (!editorTargetAvailable(target)) return;
    if (m_mode == FollowMode::Overview && key != QStringLiteral("overview")) {
        // Navegacion manual explicita del usuario: cambia el contexto visible.
        m_preOverviewEditor = key;
    }
    setActiveEditorInternal(key, true);
}

void AgentActivityController::clearHighlights() {
    m_highlights->clear();
    updateTimerActivity();
}

void AgentActivityController::clearActivity() {
    m_activity->clear();
    m_resyncGroupId = 0;
    m_resyncInProgress = false;
    notifyStatusChanged();
}

void AgentActivityController::refreshClients() {
    if (m_client) m_client->refreshSessionClients();
}

void AgentActivityController::requestHistory(int limit) {
    if (m_client) m_client->requestEventHistory(std::max(1, std::min(200, limit)));
}

void AgentActivityController::setActivityFilters(const QString& client, const QString& operation,
                                                 const QString& result) {
    m_activityFilter->setClientFilter(client);
    m_activityFilter->setOperationFilter(operation);
    m_activityFilter->setResultFilter(result);
}

void AgentActivityController::setAutoSuspendOnInteraction(bool value) {
    if (m_autoSuspend == value) return;
    m_autoSuspend = value;
    emit configChanged();
}

void AgentActivityController::setInteractionCooldownMs(int value) {
    value = std::max(200, std::min(60000, value));
    if (m_interactionCooldownMs == value) return;
    m_interactionCooldownMs = value;
    emit configChanged();
}

void AgentActivityController::setCoalesceWindowMs(int value) {
    value = std::max(0, std::min(10000, value));
    if (m_coalesceWindowMs == value) return;
    m_coalesceWindowMs = value;
    emit configChanged();
}

void AgentActivityController::setHighlightDurationMs(int value) {
    value = std::max(200, std::min(60000, value));
    if (m_highlightDurationMs == value) return;
    m_highlightDurationMs = value;
    emit configChanged();
}

void AgentActivityController::setAnimationsEnabled(bool value) {
    if (m_animationsEnabled == value) return;
    m_animationsEnabled = value;
    persistSetting(QStringLiteral("animations"), value);
    emit visualPrefsChanged();
}

void AgentActivityController::setReduceMotion(bool value) {
    if (m_reduceMotion == value) return;
    m_reduceMotion = value;
    persistSetting(QStringLiteral("reduceMotion"), value);
    emit visualPrefsChanged();
}

void AgentActivityController::setMaxActivityEntries(int value) {
    if (!m_activity) return;
    const int before = m_activity->maxEntries();
    m_activity->setMaxEntries(value);
    if (before != m_activity->maxEntries()) emit configChanged();
}

void AgentActivityController::setMaxHighlightEntries(int value) {
    if (!m_highlights) return;
    const int before = m_highlights->maxEntries();
    m_highlights->setMaxEntries(value);
    if (before != m_highlights->maxEntries()) emit configChanged();
}

void AgentActivityController::updateTimerActivity() {
    if (!m_tickTimer) return;
    const bool needed = (m_highlights && m_highlights->count() > 0) || m_interactionSuspended;
    if (needed && !m_tickTimer->isActive()) m_tickTimer->start();
    else if (!needed && m_tickTimer->isActive()) m_tickTimer->stop();
}

void AgentActivityController::onTick() {
    const qint64 now = nowMs();
    if (m_highlights && m_highlights->count() > 0) m_highlights->removeExpired(now);
    if (m_interactionSuspended) {
        if (m_interactionDeadlineMs > 0 && now >= m_interactionDeadlineMs) {
            m_interactionSuspended = false;
            m_interactionDeadlineMs = 0;
            if (!m_manualSuspended) m_suspendReason.clear();
            emit suspendedChanged();
        }
        emit suspendRemainingChanged();
    }
    updateTimerActivity();
}

void AgentActivityController::notifyStatusChanged() {
    emit statusChanged();
}

void AgentActivityController::addHighlight(const QString& entityType, qint64 entityId, qint64 trackId, qint64 clipId,
                                           HighlightKind kind, const QString& actor, qint64 revision, qint64 eventSeq,
                                           const QString& description, qint64 nowValue) {
    if (entityType.isEmpty()) return;
    HighlightEntry e;
    e.entityType = entityType;
    e.entityId = entityId;
    e.trackId = trackId;
    e.clipId = clipId;
    e.kind = kind;
    e.actor = actor;
    e.revision = revision;
    e.eventSeq = eventSeq;
    e.expiresAtMs = nowValue + std::max(200, m_highlightDurationMs);
    e.description = bounded(description, 160);
    m_highlights->upsert(e);
}

void AgentActivityController::addSelectedHighlight(const SemanticNavigationRequest& req, qint64 nowValue) {
    if (m_surface == FollowSurface::ActivityOnly || suspended()) return;
    QString type;
    qint64 id = 0;
    qint64 trackId = req.trackId;
    qint64 clipId = req.clipId;
    if (clipId != 0 && m_project && m_project->clips()->rowForId(clipId) >= 0) {
        type = QStringLiteral("clip");
        id = clipId;
    } else if (trackId != 0 && m_project && m_project->tracks()->rowForId(trackId) >= 0) {
        type = QStringLiteral("track");
        id = trackId;
    } else if (req.target == EditorTarget::RoutingGrid && !req.routingId.isEmpty() &&
               !req.routingEntityType.isEmpty() && req.routingEntityType != QStringLiteral("routing")) {
        type = req.routingEntityType;
        id = routingHighlightId(req.routingId);
    } else if (req.target == EditorTarget::FxGrid && !req.fxGridId.isEmpty()) {
        type = req.fxGridEntityType.isEmpty() ? QStringLiteral("fxgrid_node") : req.fxGridEntityType;
        id = routingHighlightId(req.fxGridId);
    }
    if (type.isEmpty()) return;
    HighlightEntry existing;
    if (m_highlights->find(type, id, existing) && existing.kind != HighlightKind::Selected) return;
    const QString label = type == QStringLiteral("clip") ? clipName(id)
                        : (type == QStringLiteral("track") ? trackName(id)
                        : (req.target == EditorTarget::FxGrid ? req.fxGridId : req.routingId));
    addHighlight(type, id, trackId, clipId, HighlightKind::Selected, req.actor, req.revision, req.eventSeq,
                 QStringLiteral("Contexto seguido: %1").arg(label), nowValue);
}

QVariantMap AgentActivityController::highlightFor(const QString& entityType, qint64 entityId) const {
    QVariantMap m;
    HighlightEntry e;
    if (!m_highlights || !m_highlights->find(entityType, entityId, e)) {
        m.insert(QStringLiteral("found"), false);
        return m;
    }
    m.insert(QStringLiteral("found"), true);
    m.insert(QStringLiteral("entityType"), e.entityType);
    m.insert(QStringLiteral("entityId"), QVariant::fromValue<qlonglong>(e.entityId));
    m.insert(QStringLiteral("trackId"), QVariant::fromValue<qlonglong>(e.trackId));
    m.insert(QStringLiteral("clipId"), QVariant::fromValue<qlonglong>(e.clipId));
    m.insert(QStringLiteral("kind"), highlightKindKey(e.kind));
    m.insert(QStringLiteral("kindLabel"), highlightKindLabel(e.kind));
    m.insert(QStringLiteral("symbol"), highlightKindSymbol(e.kind));
    m.insert(QStringLiteral("description"), e.description);
    m.insert(QStringLiteral("actor"), e.actor);
    m.insert(QStringLiteral("revision"), QVariant::fromValue<qlonglong>(e.revision));
    m.insert(QStringLiteral("eventSeq"), QVariant::fromValue<qlonglong>(e.eventSeq));
    m.insert(QStringLiteral("expiresAt"), QVariant::fromValue<qlonglong>(e.expiresAtMs));
    return m;
}

QVariantMap AgentActivityController::highlightForRouting(const QString& entityType, const QString& routingId) const {
    return highlightFor(entityType, routingHighlightId(routingId));
}

QVariantMap AgentActivityController::highlightForFxGrid(const QString& entityType, const QString& fxGridId) const {
    return highlightFor(entityType, routingHighlightId(fxGridId));
}

QString AgentActivityController::describeAggregate(const ActivityGroup& g) const {
    if (g.kind == ActivityKind::Notes) {
        QStringList parts;
        if (g.primaryCreated > 0)
            parts << QStringLiteral("%1 %2").arg(g.primaryCreated).arg(g.primaryCreated == 1 ? QStringLiteral("nota creada") : QStringLiteral("notas creadas"));
        if (g.primaryUpdated > 0)
            parts << QStringLiteral("%1 %2").arg(g.primaryUpdated).arg(g.primaryUpdated == 1 ? QStringLiteral("nota modificada") : QStringLiteral("notas modificadas"));
        if (g.primaryDeleted > 0)
            parts << QStringLiteral("%1 %2").arg(g.primaryDeleted).arg(g.primaryDeleted == 1 ? QStringLiteral("nota eliminada") : QStringLiteral("notas eliminadas"));
        QString desc = parts.join(QStringLiteral(", "));
        if (!desc.isEmpty()) {
            desc[0] = desc.at(0).toUpper();
            if (!g.contextName.isEmpty()) desc += QStringLiteral(" en ") + g.contextName;
            return bounded(desc, 180);
        }
    }
    return bounded(g.description, 180);
}

bool AgentActivityController::appendOrMergeLiveGroup(const ActivityGroup& input) {
    ActivityGroup group = input;
    if (group.groupId == 0) group.groupId = nextGroupId();
    // Si el historial recuperado del journal ya contiene este evento, se
    // promueve a actividad live sin duplicarlo.
    const int existingRow = findGroupRowBySeq(group.eventSeq, group.operation, group.actor);
    if (existingRow >= 0) {
        ActivityGroup updated = group;
        updated.groupId = m_activity->groups().at(existingRow).groupId;
        m_activity->updateGroup(existingRow, updated);
        notifyStatusChanged();
        return false;
    }
    // Coalescencia de operaciones confirmadas rapidas del mismo actor/contexto.
    const auto& rows = m_activity->groups();
    if (!rows.isEmpty() && group.result == ActivityResult::Confirmed && !group.batch && !group.historical) {
        const int tail = static_cast<int>(rows.size()) - 1;
        ActivityGroup prev = rows.at(tail);
        if (!prev.historical && prev.result == ActivityResult::Confirmed && !prev.batch &&
            prev.actor == group.actor && prev.kind == group.kind && prev.operation == group.operation &&
            prev.primaryTrackId == group.primaryTrackId && prev.primaryClipId == group.primaryClipId) {
            qint64 delta = group.timestampMs - prev.lastTimestampMs;
            if (delta < 0) delta = 0;
            if (m_coalesceWindowMs > 0 && delta <= m_coalesceWindowMs) {
                prev.created += group.created;
                prev.updated += group.updated;
                prev.deleted += group.deleted;
                prev.primaryCreated += group.primaryCreated;
                prev.primaryUpdated += group.primaryUpdated;
                prev.primaryDeleted += group.primaryDeleted;
                prev.totalChanges += group.totalChanges;
                prev.mergedEvents += 1;
                prev.revision = group.revision;
                prev.eventSeq = group.eventSeq;
                prev.lastSeq = group.eventSeq;
                prev.lastTimestampMs = group.timestampMs > 0 ? group.timestampMs : nowMs();
                prev.detail = bounded(group.detail + QStringLiteral(" · agrupado x%1").arg(prev.mergedEvents), 640);
                if (!group.detailsBounded.isEmpty()) prev.detailsBounded = group.detailsBounded;
                if (!group.contextName.isEmpty()) prev.contextName = group.contextName;
                if (group.kind == ActivityKind::Notes) {
                    prev.description = describeAggregate(prev);
                } else if (!group.description.isEmpty()) {
                    prev.description = bounded(group.description + QStringLiteral(" (x%1)").arg(prev.mergedEvents), 180);
                }
                m_activity->updateGroup(tail, prev);
                m_coalesced++;
                emit statsChanged();
                notifyStatusChanged();
                return true;
            }
        }
    }
    m_activity->appendGroup(group);
    notifyStatusChanged();
    return false;
}

ActivityGroup AgentActivityController::buildChangeSetGroup(const daw::json::Value& ev, bool historical,
                                                           QList<HighlightEntry>* highlightsOut,
                                                           bool* shouldNavigate, SemanticNavigationRequest* navOut,
                                                           QList<qint64>* deletedTracksOut, QList<qint64>* deletedClipsOut) {
    ActivityGroup g;
    if (shouldNavigate) *shouldNavigate = false;
    if (highlightsOut) highlightsOut->clear();
    if (deletedTracksOut) deletedTracksOut->clear();
    if (deletedClipsOut) deletedClipsOut->clear();
    const daw::json::Value* cs = ev.find("changeSet");
    if (!cs || !cs->isObject()) cs = &ev;
    g.actor = sOf(ev.find("actor"), sOf(cs->find("actor")));
    g.clientId = sOf(ev.find("clientId"), sOf(cs->find("clientId")));
    g.isLocal = !m_localActor.isEmpty() && g.actor == m_localActor;
    g.clientLabel = clientLabelForActor(g.actor);
    g.operation = sOf(ev.find("command"), sOf(cs->find("command")));
    g.opId = sOf(ev.find("opId"), sOf(cs->find("opId")));
    g.revision = iOf(ev.find("revision"), iOf(cs->find("revision"), 0));
    g.eventSeq = iOf(ev.find("seq"), iOf(cs->find("eventSeq"), 0));
    g.firstSeq = g.eventSeq;
    g.lastSeq = g.eventSeq;
    g.timestampMs = iOf(ev.find("timestampMs"), iOf(cs->find("timestampMs"), 0));
    if (g.timestampMs <= 0) g.timestampMs = nowMs();
    g.lastTimestampMs = g.timestampMs;
    g.historical = historical;
    g.batch = bOf(cs->find("batch"), false);
    g.batchItems = static_cast<int>(iOf(cs->find("batchItems"), 0));
    if (g.batch) {
        g.batchId = !g.opId.isEmpty() ? g.opId
                                      : (g.eventSeq > 0 ? QStringLiteral("seq:%1").arg(g.eventSeq) : QStringLiteral("batch"));
    }
    const bool requiresRefresh = bOf(cs->find("requiresRefresh"), false);
    const bool notesTruncated = bOf(cs->find("notesTruncated"), false);

    if (requiresRefresh) {
        g.kind = ActivityKind::Resync;
        g.result = ActivityResult::Confirmed;
        g.severity = QStringLiteral("warning");
        g.description = g.operation.isEmpty() ? QStringLiteral("Resincronizacion solicitada")
                                              : (QStringLiteral("Resincronizacion solicitada tras ") + g.operation);
        QStringList detail;
        detail << QStringLiteral("op=%1").arg(g.operation.isEmpty() ? QStringLiteral("-") : g.operation);
        detail << QStringLiteral("requiresRefresh=true");
        if (notesTruncated) detail << QStringLiteral("notesTruncated=true");
        detail << QStringLiteral("rev %1 · seq %2").arg(g.revision).arg(g.eventSeq);
        if (g.batch) detail << QStringLiteral("lote de %1 comandos").arg(g.batchItems);
        g.detail = bounded(detail.join(QStringLiteral(" · ")), 640);
        addDetailLine(g.detailsBounded, QStringLiteral("ChangeSet truncado o demasiado grande; se reconstruira desde snapshot"));
        addDetailLine(g.detailsBounded, QStringLiteral("No se emitieron cambios individuales ni highlights parciales"));
        return g;
    }

    ChangeSummary sum;
    const daw::json::Value* changes = cs->find("changes");
    if (changes && changes->isArray()) {
        for (const auto& ch : changes->asArray()) {
            if (!ch.isObject()) continue;
            const QString topic = sOf(ch.find("topic"));
            const QString kind = sOf(ch.find("kind"));
            const qint64 id = iOf(ch.find("id"), 0);
            const qint64 trackId = iOf(ch.find("trackId"), 0);
            const qint64 clipId = iOf(ch.find("clipId"), 0);
            const qint64 effectId = iOf(ch.find("effectId"), 0);
            const daw::json::Value* data = ch.find("data");
            ++sum.totalChanges;
            if (kind == QStringLiteral("created")) ++sum.allCreated;
            else if (kind == QStringLiteral("deleted")) ++sum.allDeleted;
            else ++sum.allUpdated;

            if (topic == QStringLiteral("notes")) {
                if (kind == QStringLiteral("created")) ++sum.noteCreated;
                else if (kind == QStringLiteral("deleted")) ++sum.noteDeleted;
                else ++sum.noteUpdated;
                if (clipId != 0) sum.notesClipId = clipId;
                if (trackId != 0) sum.notesTrackId = trackId;
                if (sum.mainClipId == 0) sum.mainClipId = clipId;
                if (sum.mainTrackId == 0) sum.mainTrackId = trackId;
            } else if (topic == QStringLiteral("clip")) {
                if (kind == QStringLiteral("created")) { ++sum.clipCreated; sum.createdClips.insert(id); if (sum.mainClipId == 0) sum.mainClipId = id; if (sum.mainTrackId == 0) sum.mainTrackId = trackId; }
                else if (kind == QStringLiteral("deleted")) { ++sum.clipDeleted; sum.deletedClips.insert(id); if (sum.mainClipId == 0) sum.mainClipId = id; if (sum.mainTrackId == 0) sum.mainTrackId = trackId; }
                else { ++sum.clipUpdated; sum.updatedClips.insert(id); const QStringList fields = parseFields(ch.find("fields")); for (const auto& f : fields) if (!sum.clipFields.contains(f) && sum.clipFields.size() < 12) sum.clipFields << f; bool onlyNoteCount = !fields.isEmpty(); for (const auto& f : fields) if (f != QStringLiteral("noteCount")) onlyNoteCount = false; if (!onlyNoteCount) sum.clipUpdatedWithNonNoteFields = true; if (sum.mainClipId == 0) sum.mainClipId = id; }
                (void)data;
            } else if (topic == QStringLiteral("track")) {
                if (kind == QStringLiteral("created")) { ++sum.trackCreated; sum.createdTracks.insert(id); if (sum.mainTrackId == 0) sum.mainTrackId = id; }
                else if (kind == QStringLiteral("deleted")) { ++sum.trackDeleted; sum.deletedTracks.insert(id); if (sum.mainTrackId == 0) sum.mainTrackId = id; }
                else {
                    ++sum.trackUpdated;
                    sum.updatedTracks.insert(id);
                    if (sum.mainTrackId == 0) sum.mainTrackId = id;
                    const QStringList fields = parseFields(ch.find("fields"));
                    if (!fields.isEmpty()) {
                        for (const auto& f : fields) if (!sum.trackFields.contains(f) && sum.trackFields.size() < 12) sum.trackFields << f;
                        static const QStringList mixerFields = {QStringLiteral("gainDb"), QStringLiteral("pan"),
                                                              QStringLiteral("mute"), QStringLiteral("solo"), QStringLiteral("sends")};
                        static const QStringList specialFields = {QStringLiteral("instrument"), QStringLiteral("effects"),
                                                                 QStringLiteral("gainDb"), QStringLiteral("pan"),
                                                                 QStringLiteral("mute"), QStringLiteral("solo"), QStringLiteral("sends")};
                        bool anyMixer = false, allMixer = true, anySpecial = false;
                        for (const auto& f : fields) {
                            if (mixerFields.contains(f)) anyMixer = true; else allMixer = false;
                            if (specialFields.contains(f)) anySpecial = true;
                        }
                        if (anyMixer) sum.sawMixerFields = true;
                        if (!allMixer) sum.sawNonMixerFields = true;
                        if (!anySpecial) sum.sawNonSpecialTrackUpdate = true;
                        if (anyMixer && allMixer && data && data->isObject()) {
                            QStringList parts;
                            if (fields.contains(QStringLiteral("gainDb")))
                                parts << QStringLiteral("ganancia %1 dB").arg(data->find("gainDb") ? dOf(data->find("gainDb")) : 0.0, 0, 'f', 1);
                            if (fields.contains(QStringLiteral("pan")))
                                parts << QStringLiteral("pan %1").arg(data->find("pan") ? dOf(data->find("pan")) : 0.0, 0, 'f', 2);
                            if (fields.contains(QStringLiteral("mute")))
                                parts << (bOf(data->find("mute"), false) ? QStringLiteral("mute activado") : QStringLiteral("mute desactivado"));
                            if (fields.contains(QStringLiteral("solo")))
                                parts << (bOf(data->find("solo"), false) ? QStringLiteral("solo activado") : QStringLiteral("solo desactivado"));
                            if (fields.contains(QStringLiteral("sends")))
                                parts << QStringLiteral("sends actualizados");
                            if (!parts.isEmpty()) {
                                sum.mixerTrackId = id;
                                sum.mixerDetail = parts.join(QStringLiteral(", "));
                            }
                        }
                    }
                }
            } else if (topic == QStringLiteral("instrument")) {
                if (kind == QStringLiteral("created")) ++sum.instrumentCreated;
                else if (kind == QStringLiteral("deleted")) ++sum.instrumentDeleted;
                else ++sum.instrumentUpdated;
                const qint64 tid = trackId != 0 ? trackId : id;
                if (tid != 0) sum.instrumentTracks.insert(tid);
                if (sum.mainTrackId == 0 && tid != 0) sum.mainTrackId = tid;
                if (data && data->isObject()) {
                    const QString ik = sOf(data->find("kind"));
                    const QString ip = sOf(data->find("preset"));
                    QString label = bounded((ik + (ip.isEmpty() ? QString() : QStringLiteral(" / ") + ip)).trimmed(), 48);
                    if (!label.isEmpty() && !sum.instrumentKinds.contains(label) && sum.instrumentKinds.size() < 4)
                        sum.instrumentKinds << label;
                }
            } else if (topic == QStringLiteral("effects")) {
                if (kind == QStringLiteral("created")) { ++sum.effectCreated; sum.createdEffects.insert(effectId != 0 ? effectId : id); }
                else if (kind == QStringLiteral("deleted")) { ++sum.effectDeleted; sum.deletedEffects.insert(effectId != 0 ? effectId : id); }
                else { ++sum.effectUpdated; sum.updatedEffects.insert(effectId != 0 ? effectId : id); }
                const qint64 eid = effectId != 0 ? effectId : id;
                if (trackId != 0) sum.effectTracks.insert(eid, trackId);
                if (sum.mainTrackId == 0 && trackId != 0) sum.mainTrackId = trackId;
                if (sum.mainEffectId == 0 && eid != 0) sum.mainEffectId = eid;
                if (data && data->isObject()) {
                    const QString ek = sOf(data->find("kind"));
                    if (!ek.isEmpty() && !sum.effectKinds.contains(ek) && sum.effectKinds.size() < 4) sum.effectKinds << ek;
                }
            } else if (topic == QStringLiteral("routing")) {
                const QString entity = sOf(ch.find("entity"));
                QString rid = sOf(ch.find("routingId"));
                if (rid.isEmpty() && data && data->isObject()) rid = sOf(data->find("id"));
                if (rid.isEmpty()) rid = QStringLiteral("routing");
                if (sum.firstRoutingId.isEmpty()) {
                    sum.firstRoutingId = rid;
                    sum.firstRoutingEntity = entity.isEmpty() ? QStringLiteral("routing") : entity;
                }
                if (entity == QStringLiteral("routing_node")) {
                    if (kind == QStringLiteral("created")) { ++sum.routingNodeCreated; sum.createdRoutingNodes.insert(rid); }
                    else if (kind == QStringLiteral("deleted")) { ++sum.routingNodeDeleted; sum.deletedRoutingNodes.insert(rid); }
                    else { ++sum.routingNodeUpdated; sum.updatedRoutingNodes.insert(rid); }
                } else if (entity == QStringLiteral("routing_connection")) {
                    if (kind == QStringLiteral("created")) { ++sum.routingConnCreated; sum.createdRoutingConns.insert(rid); }
                    else if (kind == QStringLiteral("deleted")) { ++sum.routingConnDeleted; sum.deletedRoutingConns.insert(rid); }
                    else { ++sum.routingConnUpdated; sum.updatedRoutingConns.insert(rid); }
                }
                qint64 tid = iOf(ch.find("trackId"), 0);
                if (tid == 0 && data && data->isObject()) {
                    tid = iOf(data->find("trackId"), iOf(data->find("sourceTrackId"), 0));
                }
                if (sum.mainTrackId == 0 && tid != 0) sum.mainTrackId = tid;
                addDetailLine(sum.automationDetails, QStringLiteral("routing %1 %2 %3").arg(entity, kind, rid));
            } else if (topic == QStringLiteral("fxgrid")) {
                const QString entity = sOf(ch.find("entity"));
                const QString inst = sOf(ch.find("instanceId"));
                QString fid = sOf(ch.find("fxgridId"));
                if (fid.isEmpty() && data && data->isObject()) fid = sOf(data->find("id"));
                if (fid.isEmpty()) fid = inst;
                if (sum.firstFxInstanceId.isEmpty()) sum.firstFxInstanceId = inst;
                if (entity != QStringLiteral("fxgrid_device") && sum.firstFxGridId.isEmpty()) {
                    const QString etype = entity.isEmpty() ? QStringLiteral("fxgrid_node") : entity;
                    sum.firstFxGridId = fid;
                    sum.firstFxGridEntity = etype;
                }
                if (entity == QStringLiteral("fxgrid_node")) {
                    if (kind == QStringLiteral("created")) { ++sum.fxNodeCreated; sum.createdFxNodes.insert(fid); }
                    else if (kind == QStringLiteral("deleted")) { ++sum.fxNodeDeleted; sum.deletedFxNodes.insert(fid); }
                    else { ++sum.fxNodeUpdated; sum.updatedFxNodes.insert(fid); }
                } else if (entity == QStringLiteral("fxgrid_connection")) {
                    if (kind == QStringLiteral("created")) { ++sum.fxConnCreated; sum.createdFxConns.insert(fid); }
                    else if (kind == QStringLiteral("deleted")) { ++sum.fxConnDeleted; sum.deletedFxConns.insert(fid); }
                    else { ++sum.fxConnUpdated; sum.updatedFxConns.insert(fid); }
                } else if (entity == QStringLiteral("fxgrid_macro")) {
                    if (kind == QStringLiteral("created")) { ++sum.fxMacroCreated; sum.createdFxMacros.insert(fid); }
                    else if (kind == QStringLiteral("deleted")) { ++sum.fxMacroDeleted; sum.deletedFxMacros.insert(fid); }
                    else { ++sum.fxMacroUpdated; sum.updatedFxMacros.insert(fid); }
                } else if (entity == QStringLiteral("fxgrid_device")) {
                    ++sum.fxDeviceChanges;
                    if (kind == QStringLiteral("created") && sum.firstFxInstanceId.isEmpty()) sum.firstFxInstanceId = inst;
                }
                addDetailLine(sum.automationDetails, QStringLiteral("fxgrid %1 %2 %3").arg(entity, kind, fid));
            } else if (topic == QStringLiteral("project")) {
                const QStringList fields = parseFields(ch.find("fields"));
                if (fields.isEmpty()) {
                    ++sum.projectMeta;
                } else {
                    for (const auto& f : fields) {
                        if (!sum.projectFields.contains(f) && sum.projectFields.size() < 12) sum.projectFields << f;
                        if (f == QStringLiteral("automationLanes")) {
                            ++sum.automationLanes;
                            if (data && data->isObject()) {
                                if (const auto* lanes = data->find("automationLanes"); lanes && lanes->isArray()) {
                                    int n = 0;
                                    for (const auto& lane : lanes->asArray()) {
                                        if (!lane.isObject()) continue;
                                        const qint64 lid = iOf(lane.find("id"), 0);
                                        const qint64 ltid = iOf(lane.find("trackId"), 0);
                                        if (lid != 0) sum.automationLaneIds.insert(lid);
                                        if (ltid != 0) sum.automationTrackIds.insert(ltid);
                                        if (++n >= 16) break;
                                    }
                                }
                            }
                        } else if (f == QStringLiteral("markers")) ++sum.markers;
                        else if (f == QStringLiteral("regions")) ++sum.regions;
                        else if (f == QStringLiteral("groups")) ++sum.groups;
                        else if (f == QStringLiteral("masterGainDb")) {
                            sum.masterGain = true;
                            if (data && data->isObject()) {
                                sum.hasMasterGainValue = true;
                                sum.masterGainValue = dOf(data->find("masterGainDb"));
                            }
                        } else if (f == QStringLiteral("id")) {
                            // sin efecto visible
                        } else {
                            ++sum.projectMeta;
                        }
                    }
                }
                if (id != 0 && sum.mainProjectId == 0) sum.mainProjectId = id;
            } else {
                addDetailLine(sum.automationDetails, QStringLiteral("%1 %2").arg(topic.isEmpty() ? QStringLiteral("cambio") : topic, kind));
            }
        }
    }

    if (sum.totalChanges == 0) {
        // Comando confirmado sin cambios efectivos (p. ej. mismo valor): no
        // navega, no crea highlights y no falsea una modificacion.
        g.kind = kindForCommand(g.operation);
        g.result = ActivityResult::Confirmed;
        g.severity = QStringLiteral("muted");
        g.description = g.operation.isEmpty() ? QStringLiteral("Sin cambios")
                                              : QStringLiteral("Sin cambios (%1)").arg(g.operation);
        g.detail = bounded(QStringLiteral("op=%1 · 0 cambios efectivos · rev %2 · seq %3")
                               .arg(g.operation).arg(g.revision).arg(g.eventSeq), 640);
        addDetailLine(g.detailsBounded, g.detail, 3, 220);
        return g;
    }

    const bool hasNotes = (sum.noteCreated + sum.noteUpdated + sum.noteDeleted) > 0;
    const bool hasInstrument = (sum.instrumentCreated + sum.instrumentUpdated + sum.instrumentDeleted) > 0;
    const bool hasEffects = (sum.effectCreated + sum.effectUpdated + sum.effectDeleted) > 0;
    const bool hasClip = (sum.clipCreated + sum.clipUpdated + sum.clipDeleted) > 0;
    const bool hasTrack = (sum.trackCreated + sum.trackUpdated + sum.trackDeleted) > 0;
    const bool hasAutomation = sum.automationLanes > 0;
    const bool hasRouting = (sum.routingNodeCreated + sum.routingNodeUpdated + sum.routingNodeDeleted +
                             sum.routingConnCreated + sum.routingConnUpdated + sum.routingConnDeleted) > 0;
    const bool hasFxGrid = (sum.fxNodeCreated + sum.fxNodeUpdated + sum.fxNodeDeleted +
                            sum.fxConnCreated + sum.fxConnUpdated + sum.fxConnDeleted +
                            sum.fxMacroCreated + sum.fxMacroUpdated + sum.fxMacroDeleted +
                            sum.fxDeviceChanges) > 0;
    const bool hasProjectMeta = sum.projectMeta > 0 || sum.markers > 0 || sum.regions > 0 || sum.groups > 0;
    const bool explicitMixer = startsWith(g.operation, QStringLiteral("mixer."));
    const bool mixerTrackOnly = hasTrack && sum.trackCreated == 0 && sum.trackDeleted == 0 &&
                                sum.sawMixerFields && !sum.sawNonMixerFields;
    const bool mixerMasterOnly = sum.masterGain && !hasTrack && !hasClip && !hasNotes && !hasInstrument && !hasEffects && !hasAutomation;
    // track.create (midi) asigna un instrumento por defecto en el nucleo: el
    // dominio seguido debe ser la pista creada (Arrangement), no Device Rack.
    const bool trackCreateWithDefaultInstrument = hasTrack && sum.trackCreated > 0 && hasInstrument &&
                                                   sum.instrumentCreated > 0 && !hasClip && !hasNotes &&
                                                   startsWith(g.operation, QStringLiteral("track.create"));

    EditorTarget target = EditorTarget::Arrangement;
    bool navigate = false;
    ActivityKind kind = kindForCommand(g.operation);
    qint64 navTrackId = 0, navClipId = 0, navEffectId = 0;
    QString navReason;
    QString navInstrument;

    if (hasNotes) {
        kind = ActivityKind::Notes;
        navTrackId = sum.notesTrackId != 0 ? sum.notesTrackId : sum.mainTrackId;
        navClipId = sum.notesClipId != 0 ? sum.notesClipId : sum.mainClipId;
        target = EditorTarget::PianoRoll;
        navigate = true;
        navReason = QStringLiteral("notes_changed");
    } else if (startsWith(g.operation, QStringLiteral("fxgrid.")) && hasFxGrid) {
        kind = ActivityKind::FxGrid;
        navTrackId = sum.mainTrackId;
        target = EditorTarget::FxGrid;
        navigate = true;
        navReason = QStringLiteral("fxgrid_changed");
    } else if (hasFxGrid && startsWith(g.operation, QStringLiteral("history."))) {
        kind = ActivityKind::FxGrid;
        navTrackId = sum.mainTrackId;
        target = EditorTarget::FxGrid;
        navigate = true;
        navReason = QStringLiteral("fxgrid_changed");
    } else if (hasFxGrid) {
        kind = ActivityKind::FxGrid;
        navTrackId = sum.mainTrackId;
        target = EditorTarget::FxGrid;
        navigate = true;
        navReason = QStringLiteral("fxgrid_changed");
    } else if (startsWith(g.operation, QStringLiteral("routing.")) && hasRouting) {
        // Un comando routing.* puede tocar proyecciones legacy (track.sends,
        // effects.sidechainTrackId, alta de pista Bus); el dominio seguido es
        // Routing Grid.
        kind = ActivityKind::Routing;
        navTrackId = sum.mainTrackId;
        target = EditorTarget::RoutingGrid;
        navigate = true;
        navReason = QStringLiteral("routing_changed");
    } else if (hasRouting && startsWith(g.operation, QStringLiteral("history."))) {
        // Undo/redo de una edicion de routing: el ChangeSet incluye tambien
        // proyecciones legacy (track/sends) pero el dominio seguido es Routing.
        kind = ActivityKind::Routing;
        navTrackId = sum.mainTrackId;
        target = EditorTarget::RoutingGrid;
        navigate = true;
        navReason = QStringLiteral("routing_changed");
    } else if (hasInstrument && !trackCreateWithDefaultInstrument) {
        kind = ActivityKind::Instrument;
        navTrackId = !sum.instrumentTracks.isEmpty() ? sortedIds(sum.instrumentTracks).first() : sum.mainTrackId;
        target = EditorTarget::DeviceRack;
        navigate = true;
        navReason = QStringLiteral("instrument_changed");
        if (!sum.instrumentKinds.isEmpty()) navInstrument = sum.instrumentKinds.first();
    } else if (hasEffects) {
        kind = ActivityKind::Effects;
        navTrackId = sum.mainTrackId;
        navEffectId = sum.mainEffectId;
        target = EditorTarget::DeviceRack;
        navigate = true;
        navReason = QStringLiteral("effects_changed");
    } else if (explicitMixer || mixerTrackOnly || mixerMasterOnly) {
        kind = ActivityKind::Mixer;
        navTrackId = sum.mixerTrackId != 0 ? sum.mixerTrackId : (sum.masterGain ? 0 : sum.mainTrackId);
        target = EditorTarget::Mixer;
        navigate = true;
        navReason = QStringLiteral("mixer_changed");
    } else if (hasClip) {
        kind = ActivityKind::Clip;
        navTrackId = sum.mainTrackId;
        navClipId = sum.mainClipId;
        target = EditorTarget::Arrangement;
        navigate = true;
        navReason = QStringLiteral("clip_changed");
    } else if (hasTrack) {
        kind = ActivityKind::Track;
        navTrackId = sum.mainTrackId;
        target = EditorTarget::Arrangement;
        navigate = true;
        navReason = QStringLiteral("track_changed");
    } else if (hasRouting) {
        kind = ActivityKind::Routing;
        navTrackId = sum.mainTrackId;
        target = EditorTarget::RoutingGrid;
        navigate = true;
        navReason = QStringLiteral("routing_changed");
    } else if (hasAutomation || startsWith(g.operation, QStringLiteral("automation."))) {
        kind = ActivityKind::Automation;
        navTrackId = !sum.automationTrackIds.isEmpty() ? sortedIds(sum.automationTrackIds).first() : 0;
        target = EditorTarget::Automation;
        navigate = true;
        navReason = QStringLiteral("automation_changed");
    } else if (hasProjectMeta) {
        kind = ActivityKind::Project;
        navTrackId = 0;
        target = EditorTarget::Arrangement;
        navigate = true;
        navReason = QStringLiteral("project_changed");
    } else if (kind == ActivityKind::Transport || kind == ActivityKind::Jobs ||
               kind == ActivityKind::FileExport || kind == ActivityKind::Session ||
               kind == ActivityKind::Permission) {
        navigate = false;
    } else if (g.batch) {
        kind = ActivityKind::Project;
        navigate = hasTrack || hasClip;
        navTrackId = sum.mainTrackId;
        navClipId = sum.mainClipId;
        target = EditorTarget::Arrangement;
        navReason = QStringLiteral("batch_changed");
    } else {
        navigate = kind == ActivityKind::Track || kind == ActivityKind::Clip || kind == ActivityKind::Mixer ||
                   kind == ActivityKind::Instrument || kind == ActivityKind::Effects || kind == ActivityKind::Automation;
        navTrackId = sum.mainTrackId;
        navClipId = sum.mainClipId;
        navReason = QStringLiteral("command_changed");
    }

    g.kind = kind;
    g.result = ActivityResult::Confirmed;
    g.severity = QStringLiteral("ok");
    g.created = sum.allCreated;
    g.updated = sum.allUpdated;
    g.deleted = sum.allDeleted;
    g.totalChanges = sum.totalChanges;

    const QString notesClipLabel = clipName(sum.notesClipId != 0 ? sum.notesClipId : sum.mainClipId);
    const QString notesTrackLabel = trackName(sum.notesTrackId != 0 ? sum.notesTrackId : sum.mainTrackId);
    const QString mainTrackLabel = trackName(sum.mainTrackId);
    const QString mainClipLabel = clipName(sum.mainClipId);
    const QString notesDescription = [&]() {
        QStringList parts;
        if (sum.noteCreated > 0)
            parts << QStringLiteral("%1 %2").arg(sum.noteCreated).arg(sum.noteCreated == 1 ? QStringLiteral("nota creada") : QStringLiteral("notas creadas"));
        if (sum.noteUpdated > 0)
            parts << QStringLiteral("%1 %2").arg(sum.noteUpdated).arg(sum.noteUpdated == 1 ? QStringLiteral("nota modificada") : QStringLiteral("notas modificadas"));
        if (sum.noteDeleted > 0)
            parts << QStringLiteral("%1 %2").arg(sum.noteDeleted).arg(sum.noteDeleted == 1 ? QStringLiteral("nota eliminada") : QStringLiteral("notas eliminadas"));
        QString desc = parts.join(QStringLiteral(", "));
        if (!desc.isEmpty()) {
            desc[0] = desc.at(0).toUpper();
            const QString loc = !notesClipLabel.isEmpty() ? notesClipLabel : notesTrackLabel;
            if (!loc.isEmpty()) desc += QStringLiteral(" en ") + loc;
        }
        return bounded(desc, 180);
    }();

    const QString mixerDescription = [&]() {
        QStringList parts;
        if (!sum.mixerDetail.isEmpty()) parts << sum.mixerDetail;
        if (sum.hasMasterGainValue) parts << QStringLiteral("master %1 dB").arg(sum.masterGainValue, 0, 'f', 1);
        else if (sum.masterGain && sum.mixerDetail.isEmpty()) parts << QStringLiteral("ganancia master actualizada");
        QString text = parts.join(QStringLiteral(", "));
        if (text.isEmpty()) text = QStringLiteral("parametros actualizados");
        QString loc = trackName(sum.mixerTrackId);
        if (!loc.isEmpty() && !startsWith(loc, QStringLiteral("pista "))) return bounded(QStringLiteral("Mezcla: %1 en \"%2\"").arg(text, loc), 180);
        if (sum.masterGain && sum.mixerTrackId == 0) return bounded(QStringLiteral("Mezcla master: %1").arg(text), 180);
        return bounded(QStringLiteral("Mezcla: %1").arg(text), 180);
    }();

    auto trackFieldsText = [&]() {
        if (sum.trackFields.isEmpty()) return QString();
        QStringList f = sum.trackFields.mid(0, 5);
        return f.join(QStringLiteral(", "));
    };

    if (kind == ActivityKind::Notes) {
        g.contextName = !notesClipLabel.isEmpty() ? notesClipLabel : notesTrackLabel;
        g.primaryCreated = sum.noteCreated;
        g.primaryUpdated = sum.noteUpdated;
        g.primaryDeleted = sum.noteDeleted;
        g.primaryTrackId = navTrackId;
        g.primaryClipId = navClipId;
        g.description = notesDescription.isEmpty() ? QStringLiteral("Cambios en notas") : notesDescription;
    } else if (kind == ActivityKind::Clip) {
        g.contextName = mainClipLabel;
        g.primaryCreated = sum.clipCreated;
        g.primaryUpdated = sum.clipUpdated;
        g.primaryDeleted = sum.clipDeleted;
        g.primaryTrackId = navTrackId;
        g.primaryClipId = navClipId;
        if (sum.clipCreated > 0) {
            g.description = bounded(QStringLiteral("Clip \"%1\" creado%2")
                                        .arg(clipName(navClipId),
                                             navTrackId != 0 ? QStringLiteral(" en \"%1\"").arg(trackName(navTrackId)) : QString()),
                                    180);
            if (sum.clipCreated > 1) g.description = joinWithCount(g.description, sum.clipCreated);
        } else if (sum.clipDeleted > 0 && sum.clipUpdated == 0) {
            g.description = joinWithCount(QStringLiteral("Clip \"%1\" eliminado").arg(clipName(navClipId)), sum.clipDeleted);
        } else {
            g.description = QStringLiteral("Clip \"%1\" actualizado").arg(mainClipLabel.isEmpty() ? clipName(navClipId) : mainClipLabel);
            if (!sum.clipFields.isEmpty()) g.description += QStringLiteral(" (%1)").arg(sum.clipFields.mid(0, 4).join(QStringLiteral(", ")));
            g.description = bounded(g.description, 180);
        }
    } else if (kind == ActivityKind::Track) {
        g.contextName = mainTrackLabel;
        g.primaryCreated = sum.trackCreated;
        g.primaryUpdated = sum.trackUpdated;
        g.primaryDeleted = sum.trackDeleted;
        g.primaryTrackId = navTrackId;
        if (sum.trackCreated > 0) {
            g.description = joinWithCount(QStringLiteral("Pista \"%1\" creada").arg(trackName(navTrackId)), sum.trackCreated);
        } else if (sum.trackDeleted > 0 && sum.trackUpdated == 0) {
            g.description = joinWithCount(QStringLiteral("Pista \"%1\" eliminada").arg(trackName(navTrackId)), sum.trackDeleted);
        } else {
            g.description = QStringLiteral("Pista \"%1\" actualizada").arg(mainTrackLabel);
            const QString ft = trackFieldsText();
            if (!ft.isEmpty()) g.description += QStringLiteral(" (%1)").arg(ft);
            g.description = bounded(g.description, 180);
        }
    } else if (kind == ActivityKind::Instrument) {
        const QString kindLabel = sum.instrumentKinds.isEmpty() ? QString() : QStringLiteral(" ") + sum.instrumentKinds.first();
        g.contextName = mainTrackLabel;
        g.primaryCreated = sum.instrumentCreated;
        g.primaryUpdated = sum.instrumentUpdated;
        g.primaryDeleted = sum.instrumentDeleted;
        g.primaryTrackId = navTrackId;
        if (sum.instrumentDeleted > 0 && sum.instrumentUpdated == 0 && sum.instrumentCreated == 0)
            g.description = QStringLiteral("Instrumento eliminado en \"%1\"").arg(trackName(navTrackId));
        else if (sum.instrumentCreated > 0 && sum.instrumentUpdated == 0)
            g.description = QStringLiteral("Instrumento%1 asignado en \"%2\"").arg(kindLabel, trackName(navTrackId));
        else
            g.description = QStringLiteral("Instrumento%1 actualizado en \"%2\"").arg(kindLabel, trackName(navTrackId));
        g.description = bounded(g.description, 180);
    } else if (kind == ActivityKind::Effects) {
        const QString ek = sum.effectKinds.isEmpty() ? QStringLiteral(" de efectos") : QStringLiteral(" ") + sum.effectKinds.first();
        g.contextName = mainTrackLabel;
        g.primaryCreated = sum.effectCreated;
        g.primaryUpdated = sum.effectUpdated;
        g.primaryDeleted = sum.effectDeleted;
        g.primaryTrackId = navTrackId;
        if (sum.effectCreated > 0) g.description = QStringLiteral("Efecto%1 anadido en \"%2\"").arg(ek, trackName(navTrackId));
        else if (sum.effectDeleted > 0 && sum.effectUpdated == 0) g.description = QStringLiteral("Efecto%1 eliminado en \"%2\"").arg(ek, trackName(navTrackId));
        else g.description = QStringLiteral("Efecto%1 actualizado en \"%2\"").arg(ek, trackName(navTrackId));
        g.description = bounded(g.description, 180);
    } else if (kind == ActivityKind::Routing) {
        QStringList parts;
        if (sum.routingNodeCreated + sum.routingConnCreated > 0)
            parts << QStringLiteral("%1 creados").arg(sum.routingNodeCreated + sum.routingConnCreated);
        if (sum.routingNodeUpdated + sum.routingConnUpdated > 0)
            parts << QStringLiteral("%1 actualizados").arg(sum.routingNodeUpdated + sum.routingConnUpdated);
        if (sum.routingNodeDeleted + sum.routingConnDeleted > 0)
            parts << QStringLiteral("%1 eliminados").arg(sum.routingNodeDeleted + sum.routingConnDeleted);
        if (parts.isEmpty()) parts << QStringLiteral("actualizado");
        g.contextName = QStringLiteral("Routing Graph");
        g.primaryCreated = sum.routingNodeCreated + sum.routingConnCreated;
        g.primaryUpdated = sum.routingNodeUpdated + sum.routingConnUpdated;
        g.primaryDeleted = sum.routingNodeDeleted + sum.routingConnDeleted;
        g.primaryTrackId = navTrackId;
        g.description = bounded(QStringLiteral("Routing: %1").arg(parts.join(QStringLiteral(", "))), 180);
    } else if (kind == ActivityKind::FxGrid) {
        QStringList parts;
        const int created = sum.fxNodeCreated + sum.fxConnCreated + sum.fxMacroCreated;
        const int updated = sum.fxNodeUpdated + sum.fxConnUpdated + sum.fxMacroUpdated + sum.fxDeviceChanges;
        const int deleted = sum.fxNodeDeleted + sum.fxConnDeleted + sum.fxMacroDeleted;
        if (created > 0) parts << QStringLiteral("%1 creados").arg(created);
        if (updated > 0) parts << QStringLiteral("%1 actualizados").arg(updated);
        if (deleted > 0) parts << QStringLiteral("%1 eliminados").arg(deleted);
        if (parts.isEmpty()) parts << QStringLiteral("actualizado");
        g.contextName = sum.firstFxInstanceId.isEmpty() ? QStringLiteral("FX Grid") : sum.firstFxInstanceId;
        g.primaryCreated = created;
        g.primaryUpdated = updated;
        g.primaryDeleted = deleted;
        g.primaryTrackId = navTrackId;
        g.description = bounded(QStringLiteral("FX Grid: %1").arg(parts.join(QStringLiteral(", "))), 180);
    } else if (kind == ActivityKind::Mixer) {
        g.contextName = sum.mixerTrackId != 0 ? trackName(sum.mixerTrackId) : QStringLiteral("Master");
        g.primaryUpdated = std::max<int>(1, static_cast<int>(sum.updatedTracks.size()) + (sum.masterGain ? 1 : 0));
        g.primaryTrackId = navTrackId;
        g.description = mixerDescription;
    } else if (kind == ActivityKind::Automation) {
        QStringList parts;
        if (sum.automationLanes > 0) parts << QStringLiteral("Automatizacion actualizada");
        if (sum.markers > 0) parts << QStringLiteral("Marcadores actualizados");
        if (sum.regions > 0) parts << QStringLiteral("Regiones actualizadas");
        if (sum.groups > 0) parts << QStringLiteral("Grupos actualizados");
        if (parts.isEmpty()) parts << QStringLiteral("Automatizacion actualizada");
        QString desc = parts.join(QStringLiteral(" · "));
        const QString loc = trackName(navTrackId);
        if (navTrackId != 0 && !startsWith(loc, QStringLiteral("pista "))) desc += QStringLiteral(" en \"%1\"").arg(loc);
        g.contextName = loc;
        g.primaryUpdated = std::max(1, sum.automationLanes + sum.markers + sum.regions + sum.groups);
        g.primaryTrackId = navTrackId;
        g.description = bounded(desc, 180);
    } else if (kind == ActivityKind::Project) {
        QStringList parts;
        if (!sum.projectFields.isEmpty()) {
            QStringList shown;
            for (const auto& f : sum.projectFields) {
                if (f == QStringLiteral("automationLanes")) continue;
                shown << f;
                if (shown.size() >= 5) break;
            }
            if (!shown.isEmpty()) parts << QStringLiteral("Proyecto actualizado (%1)").arg(shown.join(QStringLiteral(", ")));
        } else {
            parts << QStringLiteral("Proyecto actualizado");
        }
        g.primaryUpdated = 1;
        g.description = bounded(parts.join(QStringLiteral(" · ")), 180);
    } else {
        g.description = g.operation.isEmpty() ? QStringLiteral("Cambios confirmados")
                                              : QStringLiteral("Operacion confirmada: %1").arg(g.operation);
        if (g.batch) g.description = QStringLiteral("Lote ejecutado (%1 cambios)").arg(sum.totalChanges);
        g.primaryUpdated = sum.totalChanges;
        g.description = bounded(g.description, 180);
    }

    // Detalle acotado con acceso a opId, batch, revision, seq y conteos.
    QStringList detail;
    if (!g.operation.isEmpty()) detail << QStringLiteral("op=%1").arg(g.operation);
    if (g.batch) detail << QStringLiteral("lote de %1 comandos · batchId=%2").arg(g.batchItems).arg(g.batchId);
    else if (!g.opId.isEmpty()) detail << QStringLiteral("opId=%1").arg(g.opId);
    detail << QStringLiteral("rev %1 · seq %2").arg(g.revision).arg(g.eventSeq);
    detail << QStringLiteral("%1 cambios (%2 creados, %3 modificados, %4 eliminados)")
                  .arg(g.totalChanges).arg(g.created).arg(g.updated).arg(g.deleted);
    if (hasNotes) detail << QStringLiteral("notas: %1 creadas, %2 modificadas, %3 eliminadas")
                                .arg(sum.noteCreated).arg(sum.noteUpdated).arg(sum.noteDeleted);
    if (hasTrack) detail << QStringLiteral("pista: %1").arg(mainTrackLabel);
    if (hasClip) detail << QStringLiteral("clip: %1").arg(mainClipLabel);
    if (hasInstrument && !sum.instrumentKinds.isEmpty()) detail << QStringLiteral("instrumento: %1").arg(sum.instrumentKinds.first());
    if (hasEffects && !sum.effectKinds.isEmpty()) detail << QStringLiteral("efecto: %1").arg(sum.effectKinds.first());
    if (hasAutomation) detail << QStringLiteral("automatizacion: %1 lanes").arg(sum.automationLaneIds.size());
    if (hasRouting) detail << QStringLiteral("routing: %1 nodos/%2 conexiones").arg(sum.routingNodeCreated + sum.routingNodeUpdated + sum.routingNodeDeleted).arg(sum.routingConnCreated + sum.routingConnUpdated + sum.routingConnDeleted);
    g.detail = bounded(detail.join(QStringLiteral(" · ")), 640);
    addDetailLine(g.detailsBounded, detail.join(QStringLiteral(" · ")), 6, 220);
    if (!notesDescription.isEmpty() && kind == ActivityKind::Notes) addDetailLine(g.detailsBounded, notesDescription);
    for (const auto& ek : sum.effectKinds) addDetailLine(g.detailsBounded, QStringLiteral("efecto %1").arg(ek));
    for (const auto& line : sum.automationDetails) addDetailLine(g.detailsBounded, line);
    if (g.batch) addDetailLine(g.detailsBounded, QStringLiteral("transaccion de lote preservada como una sola operacion"));

    // Highlights temporales derivados de cambios reales confirmados. Nunca se
    // generan para requiresRefresh, simulaciones, replays ni errores.
    if (highlightsOut && !historical) {
        if (deletedTracksOut) *deletedTracksOut = sortedIds(sum.deletedTracks);
        if (deletedClipsOut) *deletedClipsOut = sortedIds(sum.deletedClips);
        const qint64 nowValue = nowMs();
        auto addHl = [&](const QString& entityType, qint64 entityId, qint64 trackId, qint64 clipId,
                         HighlightKind kindValue, const QString& desc) {
            if (highlightsOut->size() >= 32) return;
            HighlightEntry e;
            e.entityType = entityType;
            e.entityId = entityId;
            e.trackId = trackId;
            e.clipId = clipId;
            e.kind = kindValue;
            e.actor = g.actor;
            e.revision = g.revision;
            e.eventSeq = g.eventSeq;
            e.expiresAtMs = nowValue + std::max(200, m_highlightDurationMs);
            e.description = bounded(desc, 150);
            highlightsOut->append(e);
        };
        const QList<qint64> createdTracks = sortedIds(sum.createdTracks);
        for (int i = 0; i < createdTracks.size() && i < 16; ++i) {
            const qint64 tid = createdTracks.at(i);
            addHl(QStringLiteral("track"), tid, tid, 0, HighlightKind::Created,
                  QStringLiteral("Pista \"%1\" creada").arg(trackName(tid)));
        }
        for (const qint64 tid : sortedIds(sum.deletedTracks)) {
            addHl(QStringLiteral("track"), tid, tid, 0, HighlightKind::Deleted,
                  QStringLiteral("Pista \"%1\" eliminada").arg(trackName(tid)));
        }
        if (sum.sawNonSpecialTrackUpdate) {
            const QList<qint64> updatedTracks = sortedIds(sum.updatedTracks);
            for (int i = 0; i < updatedTracks.size() && i < 16; ++i) {
                const qint64 tid = updatedTracks.at(i);
                addHl(QStringLiteral("track"), tid, tid, 0, HighlightKind::Modified,
                      QStringLiteral("Pista \"%1\" actualizada").arg(trackName(tid)));
            }
        }
        const QList<qint64> createdClips = sortedIds(sum.createdClips);
        for (int i = 0; i < createdClips.size() && i < 16; ++i) {
            const qint64 cid = createdClips.at(i);
            qint64 tid = 0;
            if (m_project) { ClipListModel::Row row; if (m_project->clips()->findClip(cid, row)) tid = row.trackId; }
            addHl(QStringLiteral("clip"), cid, tid, cid, HighlightKind::Created,
                  QStringLiteral("Clip \"%1\" creado").arg(clipName(cid)));
        }
        if (!hasNotes || sum.clipUpdatedWithNonNoteFields) {
            const QList<qint64> updatedClips = sortedIds(sum.updatedClips);
            for (int i = 0; i < updatedClips.size() && i < 16; ++i) {
                const qint64 cid = updatedClips.at(i);
                qint64 tid = 0;
                if (m_project) { ClipListModel::Row row; if (m_project->clips()->findClip(cid, row)) tid = row.trackId; }
                addHl(QStringLiteral("clip"), cid, tid, cid, HighlightKind::Modified,
                      QStringLiteral("Clip \"%1\" actualizado").arg(clipName(cid)));
            }
        }
        for (const qint64 cid : sortedIds(sum.deletedClips)) {
            addHl(QStringLiteral("clip"), cid, 0, cid, HighlightKind::Deleted,
                  QStringLiteral("Clip \"%1\" eliminado").arg(clipName(cid)));
        }
        if (hasNotes) {
            const qint64 cid = sum.notesClipId != 0 ? sum.notesClipId : sum.mainClipId;
            const qint64 tid = sum.notesTrackId != 0 ? sum.notesTrackId : sum.mainTrackId;
            HighlightKind nk = HighlightKind::Modified;
            if (sum.noteCreated > 0 && sum.noteUpdated == 0 && sum.noteDeleted == 0) nk = HighlightKind::Created;
            else if (sum.noteDeleted > 0 && sum.noteCreated == 0 && sum.noteUpdated == 0) nk = HighlightKind::Deleted;
            addHl(QStringLiteral("notes"), cid, tid, cid, nk, notesDescription.isEmpty() ? QStringLiteral("Notas modificadas") : notesDescription);
        }
        if (hasInstrument && !trackCreateWithDefaultInstrument) {
            const QList<qint64> insTracks = sortedIds(sum.instrumentTracks);
            HighlightKind ik = HighlightKind::Modified;
            if (sum.instrumentCreated > 0 && sum.instrumentUpdated == 0 && sum.instrumentDeleted == 0) ik = HighlightKind::Created;
            else if (sum.instrumentDeleted > 0 && sum.instrumentCreated == 0 && sum.instrumentUpdated == 0) ik = HighlightKind::Deleted;
            for (int i = 0; i < insTracks.size() && i < 16; ++i) {
                const qint64 tid = insTracks.at(i);
                addHl(QStringLiteral("instrument"), tid, tid, 0, ik,
                      QStringLiteral("Instrumento en \"%1\"").arg(trackName(tid)));
            }
        }
        auto addEffects = [&](const QSet<qint64>& set, HighlightKind kindValue, const QString& verb) {
            const QList<qint64> ids = sortedIds(set);
            for (int i = 0; i < ids.size() && i < 16; ++i) {
                const qint64 eid = ids.at(i);
                const qint64 tid = sum.effectTracks.value(eid, sum.mainTrackId);
                addHl(QStringLiteral("effect"), eid, tid, 0, kindValue,
                      QStringLiteral("Efecto %1 en \"%2\"").arg(verb, trackName(tid)));
            }
        };
        addEffects(sum.createdEffects, HighlightKind::Created, QStringLiteral("anadido"));
        addEffects(sum.updatedEffects, HighlightKind::Modified, QStringLiteral("actualizado"));
        addEffects(sum.deletedEffects, HighlightKind::Deleted, QStringLiteral("eliminado"));
        if (kind == ActivityKind::Mixer || mixerTrackOnly) {
            const qint64 tid = sum.mixerTrackId;
            addHl(QStringLiteral("mixer"), tid, tid, 0, HighlightKind::Modified, mixerDescription);
        }
        if (hasRouting) {
            auto addRoutingSet = [&](const QSet<QString>& ids, const QString& entity, HighlightKind hk, const QString& label) {
                QStringList list = ids.values();
                std::sort(list.begin(), list.end());
                for (int i = 0; i < list.size() && i < 16; ++i) {
                    const QString rid = list.at(i);
                    addHl(entity, routingHighlightId(rid), sum.mainTrackId, 0, hk,
                          QStringLiteral("%1: %2").arg(label, rid));
                }
            };
            addRoutingSet(sum.createdRoutingNodes, QStringLiteral("routing_node"), HighlightKind::Created, QStringLiteral("Nodo creado"));
            addRoutingSet(sum.updatedRoutingNodes, QStringLiteral("routing_node"), HighlightKind::Modified, QStringLiteral("Nodo actualizado"));
            addRoutingSet(sum.deletedRoutingNodes, QStringLiteral("routing_node"), HighlightKind::Deleted, QStringLiteral("Nodo eliminado"));
            addRoutingSet(sum.createdRoutingConns, QStringLiteral("routing_connection"), HighlightKind::Created, QStringLiteral("Conexion creada"));
            addRoutingSet(sum.updatedRoutingConns, QStringLiteral("routing_connection"), HighlightKind::Modified, QStringLiteral("Conexion actualizada"));
            addRoutingSet(sum.deletedRoutingConns, QStringLiteral("routing_connection"), HighlightKind::Deleted, QStringLiteral("Conexion eliminada"));
        }
        if (hasFxGrid) {
            auto addFxSet = [&](const QSet<QString>& ids, const QString& entity, HighlightKind hk, const QString& label) {
                QStringList list = ids.values();
                std::sort(list.begin(), list.end());
                for (int i = 0; i < list.size() && i < 16; ++i) {
                    const QString fid = list.at(i);
                    addHl(entity, routingHighlightId(fid), sum.mainTrackId, 0, hk,
                          QStringLiteral("%1: %2").arg(label, fid));
                }
            };
            addFxSet(sum.createdFxNodes, QStringLiteral("fxgrid_node"), HighlightKind::Created, QStringLiteral("Nodo FX creado"));
            addFxSet(sum.updatedFxNodes, QStringLiteral("fxgrid_node"), HighlightKind::Modified, QStringLiteral("Nodo FX actualizado"));
            addFxSet(sum.deletedFxNodes, QStringLiteral("fxgrid_node"), HighlightKind::Deleted, QStringLiteral("Nodo FX eliminado"));
            addFxSet(sum.createdFxConns, QStringLiteral("fxgrid_connection"), HighlightKind::Created, QStringLiteral("Conexion FX creada"));
            addFxSet(sum.updatedFxConns, QStringLiteral("fxgrid_connection"), HighlightKind::Modified, QStringLiteral("Conexion FX actualizada"));
            addFxSet(sum.deletedFxConns, QStringLiteral("fxgrid_connection"), HighlightKind::Deleted, QStringLiteral("Conexion FX eliminada"));
            addFxSet(sum.createdFxMacros, QStringLiteral("fxgrid_macro"), HighlightKind::Created, QStringLiteral("Macro FX creado"));
            addFxSet(sum.updatedFxMacros, QStringLiteral("fxgrid_macro"), HighlightKind::Modified, QStringLiteral("Macro FX actualizado"));
            addFxSet(sum.deletedFxMacros, QStringLiteral("fxgrid_macro"), HighlightKind::Deleted, QStringLiteral("Macro FX eliminado"));
        }
        if (hasAutomation) {
            const QList<qint64> laneIds = sortedIds(sum.automationLaneIds);
            const qint64 tid = !sum.automationTrackIds.isEmpty() ? sortedIds(sum.automationTrackIds).first() : 0;
            if (laneIds.isEmpty()) {
                addHl(QStringLiteral("automation"), tid, tid, 0, HighlightKind::Modified,
                      QStringLiteral("Automatizacion actualizada"));
            } else {
                for (int i = 0; i < laneIds.size() && i < 8; ++i) {
                    addHl(QStringLiteral("automation"), laneIds.at(i), tid, 0, HighlightKind::Modified,
                          QStringLiteral("Automatizacion #%1 actualizada").arg(laneIds.at(i)));
                }
            }
        }
        if ((sum.markers > 0 || sum.regions > 0 || sum.groups > 0 || (kind == ActivityKind::Project && hasProjectMeta)) &&
            kind != ActivityKind::Automation) {
            addHl(QStringLiteral("project"), sum.mainProjectId, 0, 0, HighlightKind::Modified, g.description);
        }
    } else {
        if (deletedTracksOut) *deletedTracksOut = sortedIds(sum.deletedTracks);
        if (deletedClipsOut) *deletedClipsOut = sortedIds(sum.deletedClips);
    }

    if (shouldNavigate && navOut && !historical) {
        *shouldNavigate = navigate;
        if (navigate) {
            SemanticNavigationRequest req;
            req.target = target;
            req.available = editorTargetAvailable(target);
            req.trackId = navTrackId;
            req.clipId = navClipId;
            req.effectId = navEffectId;
            req.instrumentId = navInstrument;
            req.actor = g.actor;
            req.clientId = g.clientId;
            req.revision = g.revision;
            req.eventSeq = g.eventSeq;
            req.reason = navReason;
            req.priority = g.batch ? 20 : 10;
            req.batch = g.batch;
            req.operation = g.operation;
            if (hasRouting) {
                req.routingId = sum.firstRoutingId;
                req.routingEntityType = sum.firstRoutingEntity;
            }
            if (hasFxGrid) {
                req.fxGridId = sum.firstFxGridId;
                req.fxGridEntityType = sum.firstFxGridEntity.isEmpty()
                                           ? QStringLiteral("fxgrid_node") : sum.firstFxGridEntity;
            }
            *navOut = req;
        }
    }
    return g;
}

ActivityGroup AgentActivityController::buildCommandGroup(const daw::json::Value& ev, bool historical, bool* meaningful) {
    ActivityGroup g;
    if (meaningful) *meaningful = false;
    const QString command = sOf(ev.find("command"));
    if (isReadOnlyCommand(command)) return g;
    g.actor = sOf(ev.find("actor"));
    g.clientId = sOf(ev.find("clientId"));
    g.isLocal = !m_localActor.isEmpty() && g.actor == m_localActor;
    g.clientLabel = clientLabelForActor(g.actor);
    g.operation = command;
    g.opId = sOf(ev.find("opId"));
    g.revision = iOf(ev.find("revision"), 0);
    g.eventSeq = iOf(ev.find("seq"), 0);
    g.firstSeq = g.eventSeq;
    g.lastSeq = g.eventSeq;
    g.timestampMs = iOf(ev.find("timestampMs"), 0);
    if (g.timestampMs <= 0) g.timestampMs = nowMs();
    g.lastTimestampMs = g.timestampMs;
    g.historical = historical;
    g.kind = kindForCommand(command);
    const bool ok = bOf(ev.find("ok"), false);
    const QString errorCode = sOf(ev.find("errorCode"));
    const bool replay = bOf(ev.find("idempotentReplay"), false);
    const daw::json::Value* details = ev.find("details");
    const bool simulate = details && details->isObject() && bOf(details->find("simulate"), false);
    const qint64 expectedRevision = (details && details->isObject()) ? iOf(details->find("expectedRevision"), -1) : -1;
    const qint64 failedIndex = (details && details->isObject()) ? iOf(details->find("failedIndex"), -1) : -1;
    if (meaningful) *meaningful = true;

    if (replay) {
        g.result = ActivityResult::Replay;
        g.description = QStringLiteral("Replay idempotente: %1 (sin cambios nuevos)").arg(command);
    } else if (!ok) {
        if (errorCode == QStringLiteral("STALE_REVISION")) {
            g.result = ActivityResult::Conflict;
            g.description = expectedRevision >= 0
                ? QStringLiteral("Conflicto de revision: %1 (esperada r%2, actual r%3)").arg(command).arg(expectedRevision).arg(g.revision)
                : QStringLiteral("Conflicto de revision: %1").arg(command);
        } else {
            g.result = ActivityResult::Error;
            g.description = QStringLiteral("%1 fallo: %2").arg(command, errorCode.isEmpty() ? QStringLiteral("ERROR") : errorCode);
        }
    } else if (simulate) {
        g.result = ActivityResult::Simulated;
        g.description = QStringLiteral("Simulacion: %1 (sin cambios aplicados)").arg(command);
    } else {
        g.result = ActivityResult::Confirmed;
        if (command == QStringLiteral("transport.play")) g.description = QStringLiteral("Reproduccion iniciada");
        else if (command == QStringLiteral("transport.stop")) g.description = QStringLiteral("Reproduccion detenida");
        else if (command == QStringLiteral("transport.set_position")) g.description = QStringLiteral("Posicion de reproduccion movida");
        else if (command == QStringLiteral("project.save")) g.description = QStringLiteral("Proyecto guardado");
        else if (startsWith(command, QStringLiteral("render."))) g.description = QStringLiteral("Exportacion/render: %1").arg(command);
        else if (command == QStringLiteral("jobs.start")) g.description = QStringLiteral("Trabajo iniciado");
        else if (command == QStringLiteral("jobs.cancel")) g.description = QStringLiteral("Cancelacion de trabajo solicitada");
        else if (command == QStringLiteral("audio.preview")) g.description = QStringLiteral("Previsualizacion de audio iniciada");
        else if (command == QStringLiteral("audio.preview_stop")) g.description = QStringLiteral("Previsualizacion de audio detenida");
        else if (command == QStringLiteral("plugin.open_editor")) g.description = QStringLiteral("Editor de plugin abierto");
        else if (command == QStringLiteral("plugin.close_editor")) g.description = QStringLiteral("Editor de plugin cerrado");
        else if (startsWith(command, QStringLiteral("session."))) g.description = QStringLiteral("Sesion: %1").arg(command);
        else g.description = QStringLiteral("%1 confirmado").arg(command);
    }
    g.severity = severityForResult(g.result);
    g.errorCode = errorCode;
    if (g.result == ActivityResult::Error || g.result == ActivityResult::Conflict) g.severity = QStringLiteral("error");
    QStringList detail;
    if (!command.isEmpty()) detail << QStringLiteral("op=%1").arg(command);
    if (!g.opId.isEmpty()) detail << QStringLiteral("opId=%1").arg(g.opId);
    detail << QStringLiteral("rev %1 · seq %2").arg(g.revision).arg(g.eventSeq);
    if (!errorCode.isEmpty()) detail << QStringLiteral("error=%1").arg(errorCode);
    if (failedIndex >= 0) detail << QStringLiteral("failedIndex=%1").arg(failedIndex);
    if (expectedRevision >= 0) detail << QStringLiteral("esperada r%1 · actual r%2").arg(expectedRevision).arg(g.revision);
    if (simulate) detail << QStringLiteral("simulate=true (sin cambios aplicados)");
    if (replay) detail << QStringLiteral("idempotentReplay=true (sin cambios nuevos)");
    g.detail = bounded(detail.join(QStringLiteral(" · ")), 640);
    addDetailLine(g.detailsBounded, g.detail, 4, 220);
    return g;
}

ActivityGroup AgentActivityController::buildOtherEventGroup(const daw::json::Value& ev, bool historical) {
    ActivityGroup g;
    const QString type = sOf(ev.find("type"));
    if (type.isEmpty()) return g;
    g.actor = sOf(ev.find("actor"));
    g.clientId = sOf(ev.find("clientId"));
    g.isLocal = !m_localActor.isEmpty() && g.actor == m_localActor;
    g.clientLabel = clientLabelForActor(g.actor);
    g.revision = iOf(ev.find("revision"), 0);
    g.eventSeq = iOf(ev.find("seq"), 0);
    g.firstSeq = g.eventSeq;
    g.lastSeq = g.eventSeq;
    g.timestampMs = iOf(ev.find("timestampMs"), 0);
    if (g.timestampMs <= 0) g.timestampMs = nowMs();
    g.lastTimestampMs = g.timestampMs;
    g.historical = historical;
    g.result = bOf(ev.find("ok"), true) ? ActivityResult::Confirmed : ActivityResult::Error;
    g.severity = severityForResult(g.result);
    const daw::json::Value* details = ev.find("details");
    const QString action = details && details->isObject() ? sOf(details->find("action")) : QString();
    g.operation = action.isEmpty() ? type : (type + QStringLiteral(".") + action);
    if (type == QStringLiteral("permission")) {
        g.kind = ActivityKind::Permission;
        const QString profile = details && details->isObject() ? sOf(details->find("profile")) : QString();
        if (action == QStringLiteral("issue_token"))
            g.description = profile.isEmpty() ? QStringLiteral("Token de sesion emitido")
                                              : QStringLiteral("Permiso emitido (perfil %1)").arg(sanitizedActorText(profile, 24));
        else if (action == QStringLiteral("grant_path"))
            g.description = QStringLiteral("Directorio autorizado para la sesion");
        else if (action == QStringLiteral("reject_grant"))
            g.description = QStringLiteral("Autorizacion de directorio rechazada");
        else
            g.description = QStringLiteral("Evento de permisos");
        g.severity = QStringLiteral("info");
    } else if (type == QStringLiteral("session")) {
        g.kind = ActivityKind::Session;
        if (action == QStringLiteral("detach")) g.description = QStringLiteral("Cliente desconectado de la sesion");
        else if (action == QStringLiteral("close")) g.description = QStringLiteral("Sesion cerrada");
        else g.description = QStringLiteral("Evento de sesion");
        g.severity = QStringLiteral("info");
    } else {
        g.kind = ActivityKind::Unknown;
        g.description = QStringLiteral("Evento de sesion: %1").arg(bounded(type, 48));
    }
    QStringList detail;
    detail << QStringLiteral("evento=%1").arg(g.operation);
    detail << QStringLiteral("rev %1 · seq %2").arg(g.revision).arg(g.eventSeq);
    if (!g.actor.isEmpty()) detail << QStringLiteral("actor=%1").arg(sanitizedActorText(g.actor, 48));
    g.detail = bounded(detail.join(QStringLiteral(" · ")), 640);
    addDetailLine(g.detailsBounded, g.detail, 4, 220);
    return g;
}

void AgentActivityController::applyNavigation(const SemanticNavigationRequest& req, const QString& actor, bool allow) {
    if (!allow) return;
    auto suppress = [&](const QString& reason) {
        m_navigationSuppressed++;
        emit navigationSuppressed(req, reason);
        emit statsChanged();
    };
    if (!canFollowActor(actor)) { suppress(QStringLiteral("CLIENT_NOT_FOLLOWED")); return; }
    if (m_manualSuspended || m_interactionSuspended) { suppress(QStringLiteral("SUSPENDED")); return; }
    if (m_mode == FollowMode::Overview) { suppress(QStringLiteral("MODE_OVERVIEW")); return; }
    if (m_mode == FollowMode::FreeNavigation) { suppress(QStringLiteral("MODE_FREE_NAVIGATION")); return; }
    if (m_surface == FollowSurface::HighlightsOnly) { suppress(QStringLiteral("SURFACE_HIGHLIGHTS_ONLY")); return; }
    if (m_surface == FollowSurface::ActivityOnly) { suppress(QStringLiteral("SURFACE_ACTIVITY_ONLY")); return; }
    if (!editorTargetAvailable(req.target)) {
        emit navigationRequested(req);
        suppress(QStringLiteral("EDITOR_NOT_AVAILABLE"));
        return;
    }

    const QString key = editorTargetKey(req.target);
    if (m_surface == FollowSurface::ContextPanel) {
        // Panel contextual: actualiza solo el contexto seguido, sin tocar editor
        // ni seleccion del usuario. No emite solicitudes repetidas para el mismo
        // contexto (p. ej. cientos de notas del mismo clip).
        const QVariantMap prev = m_followContext;
        const bool sameContext = prev.value(QStringLiteral("target")).toString() == key &&
                                 prev.value(QStringLiteral("trackId")).toLongLong() == req.trackId &&
                                 prev.value(QStringLiteral("clipId")).toLongLong() == req.clipId &&
                                 prev.value(QStringLiteral("effectId")).toLongLong() == req.effectId &&
                                 prev.value(QStringLiteral("routingId")).toString() == req.routingId &&
                                 prev.value(QStringLiteral("routingEntityType")).toString() == req.routingEntityType &&
                                 prev.value(QStringLiteral("fxGridId")).toString() == req.fxGridId &&
                                 prev.value(QStringLiteral("fxGridEntityType")).toString() == req.fxGridEntityType &&
                                 prev.value(QStringLiteral("reason")).toString() == req.reason;
        if (sameContext) return;
        emit navigationRequested(req);
        m_followContext = req.toVariantMap();
        emit followContextChanged();
        m_navigationApplied++;
        emit navigationApplied(req);
        emit statsChanged();
        return;
    }

    // MainEditor: cambiar editor solo en transiciones de dominio semantico y
    // seleccionar solo si el objetivo difiere. Si el contexto ya es el seguido,
    // no se emite navegacion por cada nota/parametro repetido.
    const bool editorWillChange = m_activeEditor != key;
    bool trackWillChange = false;
    bool clipWillChange = false;
    if (m_project) {
        if (req.trackId != 0 && m_project->tracks()->rowForId(req.trackId) >= 0 &&
            m_project->selectedTrackId() != req.trackId) trackWillChange = true;
        if (req.clipId != 0 && m_project->clips()->rowForId(req.clipId) >= 0 &&
            m_project->selectedClipId() != req.clipId) clipWillChange = true;
    }
    bool routingWillChange = false;
    if (req.target == EditorTarget::RoutingGrid && !req.routingId.isEmpty()) {
        const QString prevRouting = m_followContext.value(QStringLiteral("routingId")).toString();
        const QString prevEntity = m_followContext.value(QStringLiteral("routingEntityType")).toString();
        routingWillChange = (prevRouting != req.routingId || prevEntity != req.routingEntityType ||
                             m_activeEditor != key);
    }
    bool fxGridWillChange = false;
    if (req.target == EditorTarget::FxGrid && !req.fxGridId.isEmpty()) {
        const QString prevFx = m_followContext.value(QStringLiteral("fxGridId")).toString();
        const QString prevEntity = m_followContext.value(QStringLiteral("fxGridEntityType")).toString();
        fxGridWillChange = (prevFx != req.fxGridId || prevEntity != req.fxGridEntityType || m_activeEditor != key);
    }
    if (!editorWillChange && !trackWillChange && !clipWillChange && !routingWillChange && !fxGridWillChange) return;

    emit navigationRequested(req);
    if (editorWillChange) {
        if (m_activeEditor == QStringLiteral("overview") && m_preOverviewEditor.isEmpty())
            m_preOverviewEditor = key;
        setActiveEditorInternal(key, true);
    }
    m_followContext = req.toVariantMap();
    emit followContextChanged();
    if (m_project) {
        if (req.trackId != 0 && m_project->tracks()->rowForId(req.trackId) >= 0 &&
            m_project->selectedTrackId() != req.trackId) {
            m_project->selectTrack(req.trackId);
        }
        if (req.clipId != 0 && m_project->clips()->rowForId(req.clipId) >= 0 &&
            m_project->selectedClipId() != req.clipId) {
            m_project->selectClip(req.clipId);
        }
    }
    addSelectedHighlight(req, nowMs());
    m_navigationApplied++;
    emit navigationApplied(req);
    emit statsChanged();
}

void AgentActivityController::onRawEvent(const QByteArray& eventJson) {
    daw::json::Value ev;
    if (!parseJson(eventJson, ev) || !ev.isObject()) return;
    const QString type = sOf(ev.find("type"));
    if (type == QStringLiteral("changeset")) return; // se procesa tras aplicar modelos
    const qint64 seq = iOf(ev.find("seq"), 0);
    if (seq > 0 && !markSeen(seq)) return;

    if (type == QStringLiteral("command")) {
        bool meaningful = false;
        ActivityGroup g = buildCommandGroup(ev, false, &meaningful);
        if (!meaningful) return;
        ++m_eventsProcessed;
        ensureFollowTargetFor(g.actor);
        if (!g.actor.isEmpty() || !g.clientId.isEmpty())
            m_clients->recordEvent(g.actor, g.clientId, g.eventSeq, g.revision);
        appendOrMergeLiveGroup(g);
        if (g.result == ActivityResult::Conflict) {
            if (canFollowActor(g.actor)) emit conflictObserved(g.description);
            if (canFollowActor(g.actor) && !suspended() && m_surface != FollowSurface::ActivityOnly) {
                QString entityType;
                qint64 entityId = 0, trackId = 0, clipId = 0;
                const qint64 ctxTrack = m_followContext.value(QStringLiteral("trackId")).toLongLong();
                const qint64 ctxClip = m_followContext.value(QStringLiteral("clipId")).toLongLong();
                if (ctxClip != 0 && m_project && m_project->clips()->rowForId(ctxClip) >= 0) {
                    entityType = QStringLiteral("clip"); entityId = ctxClip; clipId = ctxClip; trackId = ctxTrack;
                } else if (m_project && m_project->selectedClipId() != 0) {
                    clipId = m_project->selectedClipId(); trackId = m_project->selectedTrackId();
                    entityType = QStringLiteral("clip"); entityId = clipId;
                } else if (m_project && m_project->selectedTrackId() != 0) {
                    trackId = m_project->selectedTrackId(); entityType = QStringLiteral("track"); entityId = trackId;
                } else {
                    entityType = QStringLiteral("project");
                }
                addHighlight(entityType, entityId, trackId, clipId, HighlightKind::Conflict, g.actor, g.revision,
                             g.eventSeq, g.description, nowMs());
            }
        }
        emit statsChanged();
        notifyStatusChanged();
        return;
    }

    // Otros eventos reales de sesion/permisos.
    ActivityGroup g = buildOtherEventGroup(ev, false);
    if (g.description.isEmpty()) return;
    ++m_eventsProcessed;
    appendOrMergeLiveGroup(g);
    emit statsChanged();
    notifyStatusChanged();
}

void AgentActivityController::onChangeSetApplied(const QByteArray& eventJson) {
    QElapsedTimer timer;
    timer.start();
    daw::json::Value ev;
    if (!parseJson(eventJson, ev) || !ev.isObject()) return;
    if (sOf(ev.find("type")) != QStringLiteral("changeset")) return;
    const qint64 seq = iOf(ev.find("seq"), 0);
    if (seq > 0 && !markSeen(seq)) return;

    QList<HighlightEntry> newHighlights;
    bool shouldNavigate = false;
    SemanticNavigationRequest nav;
    QList<qint64> deletedTracks, deletedClips;
    ActivityGroup g = buildChangeSetGroup(ev, false, &newHighlights, &shouldNavigate, &nav, &deletedTracks, &deletedClips);
    if (g.description.isEmpty() && g.kind == ActivityKind::Unknown) return;
    ++m_eventsProcessed;
    ensureFollowTargetFor(g.actor);
    if (!g.actor.isEmpty() || !g.clientId.isEmpty())
        m_clients->recordEvent(g.actor, g.clientId, g.eventSeq, g.revision);

    const bool refreshRequired = g.kind == ActivityKind::Resync;
    if (refreshRequired) {
        clearHighlights();
        g.groupId = nextGroupId();
        // Un unico grupo de resync pendiente hasta que llegue el snapshot.
        if (m_resyncInProgress && m_resyncGroupId != 0) {
            const auto& rows = m_activity->groups();
            bool found = false;
            for (int i = 0; i < rows.size(); ++i) {
                if (rows.at(i).groupId == m_resyncGroupId) {
                    g.groupId = m_resyncGroupId;
                    g.timestampMs = rows.at(i).timestampMs;
                    m_activity->updateGroup(i, g);
                    found = true;
                    break;
                }
            }
            if (!found) { m_resyncGroupId = g.groupId; m_activity->appendGroup(g); }
        } else {
            m_resyncGroupId = g.groupId;
            m_activity->appendGroup(g);
        }
        m_resyncInProgress = true;
        m_lastResyncReason = g.operation.isEmpty() ? QStringLiteral("CHANGESET_REQUIRES_REFRESH") : g.operation;
        m_lastChangeSetProcessingMs = static_cast<double>(timer.nsecsElapsed()) / 1e6;
        emit statsChanged();
        notifyStatusChanged();
        return;
    }

    // Limpiar referencias obsoletas antes de aplicar nuevos highlights.
    for (const qint64 tid : deletedTracks) m_highlights->removeForTrack(tid);
    for (const qint64 cid : deletedClips) m_highlights->removeForClip(cid);

    const bool followed = canFollowActor(g.actor);
    const bool visualsAllowed = followed && !suspended() && m_surface != FollowSurface::ActivityOnly;
    const bool merged = appendOrMergeLiveGroup(g);
    const qint64 nowValue = nowMs();
    if (visualsAllowed) {
        for (const auto& hl : newHighlights) {
            addHighlight(hl.entityType, hl.entityId, hl.trackId, hl.clipId, hl.kind, hl.actor, hl.revision,
                         hl.eventSeq, hl.description, nowValue);
        }
        if (merged && g.kind == ActivityKind::Notes) {
            // Actualiza la descripcion del highlight agrupado (p. ej. 200 notas creadas).
            const auto& rows = m_activity->groups();
            if (!rows.isEmpty()) {
                const ActivityGroup& agg = rows.last();
                const qint64 cid = agg.primaryClipId;
                const qint64 tid = agg.primaryTrackId;
                HighlightKind nk = HighlightKind::Modified;
                if (agg.primaryCreated > 0 && agg.primaryUpdated == 0 && agg.primaryDeleted == 0) nk = HighlightKind::Created;
                else if (agg.primaryDeleted > 0 && agg.primaryCreated == 0 && agg.primaryUpdated == 0) nk = HighlightKind::Deleted;
                addHighlight(QStringLiteral("notes"), cid, tid, cid, nk, agg.actor, agg.revision, agg.eventSeq,
                             agg.description, nowValue);
            }
        }
    }
    if (shouldNavigate) applyNavigation(nav, g.actor, followed);
    syncNameCaches();
    m_lastChangeSetProcessingMs = static_cast<double>(timer.nsecsElapsed()) / 1e6;
    emit statsChanged();
    notifyStatusChanged();
}

void AgentActivityController::onSnapshotApplied(const QByteArray& snapshotJson) {
    daw::json::Value snap;
    if (!parseJson(snapshotJson, snap) || !snap.isObject()) return;
    const qint64 revision = iOf(snap.find("revision"), 0);
    const qint64 eventSeq = iOf(snap.find("eventSeq"), iOf(snap.find("revision"), 0));
    int trackCount = 0, clipCount = 0;
    if (const auto* project = snap.find("project"); project && project->isObject()) {
        if (const auto* tracks = project->find("tracks"); tracks && tracks->isArray()) {
            trackCount = static_cast<int>(tracks->asArray().size());
            for (const auto& t : tracks->asArray()) {
                if (!t.isObject()) continue;
                if (const auto* mc = t.find("midiClips"); mc && mc->isArray()) clipCount += static_cast<int>(mc->asArray().size());
                if (const auto* ac = t.find("audioClips"); ac && ac->isArray()) clipCount += static_cast<int>(ac->asArray().size());
            }
        }
    }
    clearHighlights();
    m_resyncCount++;
    const bool hadPending = m_resyncInProgress && m_resyncGroupId != 0;
    const QString description = QStringLiteral("Estado resincronizado desde snapshot");
    const QString detail = bounded(QStringLiteral("rev %1 · eventSeq %2 · %3 pistas · %4 clips · sin operaciones individuales inventadas")
                                       .arg(revision).arg(eventSeq).arg(trackCount).arg(clipCount), 640);
    bool updated = false;
    if (hadPending) {
        const auto& rows = m_activity->groups();
        for (int i = 0; i < rows.size(); ++i) {
            if (rows.at(i).groupId != m_resyncGroupId) continue;
            ActivityGroup g = rows.at(i);
            g.kind = ActivityKind::Resync;
            g.result = ActivityResult::Confirmed;
            g.severity = QStringLiteral("info");
            g.description = description;
            g.detail = detail;
            g.detailsBounded = QStringList{detail};
            g.revision = revision;
            g.eventSeq = eventSeq;
            g.lastSeq = eventSeq;
            g.lastTimestampMs = nowMs();
            m_activity->updateGroup(i, g);
            updated = true;
            break;
        }
    }
    if (!updated) {
        ActivityGroup g;
        g.groupId = nextGroupId();
        g.clientLabel = QStringLiteral("Sesion");
        g.isLocal = true;
        g.kind = ActivityKind::Resync;
        g.result = ActivityResult::Confirmed;
        g.severity = QStringLiteral("info");
        g.operation = QStringLiteral("resync");
        g.description = description;
        g.detail = detail;
        g.detailsBounded = QStringList{detail};
        g.revision = revision;
        g.eventSeq = eventSeq;
        g.firstSeq = eventSeq;
        g.lastSeq = eventSeq;
        g.timestampMs = nowMs();
        g.lastTimestampMs = g.timestampMs;
        m_activity->appendGroup(g);
    }
    m_resyncInProgress = false;
    m_resyncGroupId = 0;
    m_lastResyncGroupEventSeq = static_cast<quint64>(eventSeq);
    if (m_lastResyncReason.isEmpty()) m_lastResyncReason = QStringLiteral("SNAPSHOT");
    if (!m_followContext.isEmpty()) {
        m_followContext.clear();
        emit followContextChanged();
    }
    syncNameCaches();
    notifyStatusChanged();
    emit statsChanged();
}

void AgentActivityController::onResyncRequired(const QString& reason) {
    const QString r = bounded(sanitizeClientLabel(reason), 64);
    m_resyncInProgress = true;
    m_lastResyncReason = r.isEmpty() ? QStringLiteral("RESYNC_REQUIRED") : r;
    clearHighlights();
    if (m_resyncGroupId != 0) {
        const auto& rows = m_activity->groups();
        for (int i = 0; i < rows.size(); ++i) {
            if (rows.at(i).groupId != m_resyncGroupId) continue;
            ActivityGroup g = rows.at(i);
            g.description = QStringLiteral("Resincronizacion requerida: %1").arg(m_lastResyncReason);
            g.detail = bounded(QStringLiteral("motivo=%1 · se reconstruira desde snapshot sin inventar operaciones").arg(m_lastResyncReason), 640);
            g.detailsBounded = QStringList{g.detail};
            g.lastTimestampMs = nowMs();
            m_activity->updateGroup(i, g);
            notifyStatusChanged();
            return;
        }
    }
    ActivityGroup g;
    g.groupId = nextGroupId();
    g.clientLabel = QStringLiteral("Sesion");
    g.isLocal = true;
    g.kind = ActivityKind::Resync;
    g.result = ActivityResult::Confirmed;
    g.severity = QStringLiteral("warning");
    g.operation = QStringLiteral("resync");
    g.description = QStringLiteral("Resincronizacion requerida: %1").arg(m_lastResyncReason);
    g.detail = bounded(QStringLiteral("motivo=%1 · se reconstruira desde snapshot sin inventar operaciones").arg(m_lastResyncReason), 640);
    g.detailsBounded = QStringList{g.detail};
    g.timestampMs = nowMs();
    g.lastTimestampMs = g.timestampMs;
    m_resyncGroupId = g.groupId;
    m_activity->appendGroup(g);
    notifyStatusChanged();
}

void AgentActivityController::onClientsReceived(const QByteArray& clientsJson) {
    m_clients->mergeClientsJson(clientsJson);
    m_clients->setSelectedActor(m_selectedActor);
    ensureDefaultTargetFromClients();
    notifyStatusChanged();
}

void AgentActivityController::onHistoryReceived(const QByteArray& historyResultJson) {
    daw::json::Value result;
    if (!parseJson(historyResultJson, result)) return;
    const daw::json::Value* events = nullptr;
    if (result.isObject()) events = result.find("events");
    if (!events || !events->isArray()) return;
    QList<ActivityGroup> groups;
    const auto& arr = events->asArray();
    const size_t start = arr.size() > 200 ? arr.size() - 200 : 0;
    for (size_t i = start; i < arr.size(); ++i) {
        const daw::json::Value& ev = arr[i];
        if (!ev.isObject()) continue;
        const QString type = sOf(ev.find("type"));
        const qint64 seq = iOf(ev.find("seq"), 0);
        if (type == QStringLiteral("changeset")) {
            ActivityGroup g = buildChangeSetGroup(ev, true, nullptr, nullptr, nullptr, nullptr, nullptr);
            if (g.kind == ActivityKind::Unknown && g.totalChanges == 0) continue;
            g.historical = true;
            if (g.eventSeq == 0) g.eventSeq = seq;
            groups.append(g);
        } else if (type == QStringLiteral("command")) {
            bool meaningful = false;
            ActivityGroup g = buildCommandGroup(ev, true, &meaningful);
            if (!meaningful) continue;
            g.historical = true;
            if (g.eventSeq == 0) g.eventSeq = seq;
            groups.append(g);
        } else if (!type.isEmpty()) {
            ActivityGroup g = buildOtherEventGroup(ev, true);
            if (g.description.isEmpty()) continue;
            g.historical = true;
            if (g.eventSeq == 0) g.eventSeq = seq;
            groups.append(g);
        }
    }
    std::stable_sort(groups.begin(), groups.end(), [](const ActivityGroup& a, const ActivityGroup& b) {
        return a.eventSeq < b.eventSeq;
    });
    m_activity->prependHistoricalGroups(groups);
    notifyStatusChanged();
}

void AgentActivityController::resetForSession(const QString& reason) {
    Q_UNUSED(reason);
    m_activity->clear();
    m_highlights->clear();
    m_clients->clear();
    m_trackNames.clear();
    m_clipNames.clear();
    m_seenSeqs.clear();
    m_seenOrder.clear();
    m_followContext.clear();
    m_resyncGroupId = 0;
    m_resyncInProgress = false;
    m_lastResyncReason.clear();
    m_manualSuspended = false;
    m_interactionSuspended = false;
    m_interactionDeadlineMs = 0;
    m_suspendReason.clear();
    m_localActor.clear();
    m_localClientId.clear();
    m_localProfile.clear();
    m_selectedActor.clear();
    // Restaura la preferencia visual de cliente seguido si sigue siendo valida
    // para esta sesion (se limpia al llegar la presencia si ya no existe).
    const QString savedClient = loadSetting(QStringLiteral("selectedClient"), QString()).toString().trimmed();
    if (!savedClient.isEmpty()) {
        m_selectedActor = savedClient;
        m_clients->setSelectedActor(savedClient);
    }
    m_eventsProcessed = 0;
    m_navigationApplied = 0;
    m_navigationSuppressed = 0;
    m_coalesced = 0;
    m_lastChangeSetProcessingMs = 0.0;
    QString editor = loadSetting(QStringLiteral("activeEditor"), QStringLiteral("arrangement")).toString();
    if (!isKnownEditorKey(editor) || !editorTargetAvailable(editorTargetFromKey(editor)) ||
        editor == QStringLiteral("overview")) {
        editor = QStringLiteral("arrangement");
    }
    if (m_mode == FollowMode::Overview) {
        m_preOverviewEditor = editor;
        m_activeEditor = QStringLiteral("overview");
    } else {
        m_activeEditor = editor;
    }
    emit localIdentityChanged();
    emit selectedClientChanged();
    emit activeEditorChanged();
    emit followContextChanged();
    emit suspendedChanged();
    emit suspendRemainingChanged();
    emit statsChanged();
    notifyStatusChanged();
    updateTimerActivity();
}

void AgentActivityController::onConnectionStateChanged() {
    if (!m_client) return;
    const QString state = m_client->connectionState();
    if (state == QStringLiteral("connected")) {
        onSessionInfoChanged();
        refreshClients();
        requestHistory(80);
    } else if (state == QStringLiteral("session_closed")) {
        clearHighlights();
    }
    notifyStatusChanged();
}

} // namespace daw::ui
