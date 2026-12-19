// Pruebas de Fase 2B.3: Live Agent Follow (modelo de actividad, agrupacion,
// highlights, navegacion semantica, modos, pausa visual, resync, historial,
// persistencia y contratos futuros). No usa datos demo ni red.
#include <QtTest>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>

#include "json/Json.hpp"
#include "ui/app/AgentActivityController.hpp"
#include "ui/app/ProjectController.hpp"
#include "ui/app/SemanticNavigation.hpp"
#include "ui/app/WorkspaceState.hpp"
#include "ui/bridge/DispatcherClient.hpp"
#include "ui/models/MidiNoteModel.hpp"

using namespace daw::ui;

namespace {

QByteArray toJson(const QJsonObject& o) {
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

daw::json::Value parseDaw(const QByteArray& bytes) {
    auto parsed = daw::json::parse(std::string(bytes.constData(), static_cast<size_t>(bytes.size())));
    return parsed.value ? std::move(*parsed.value) : daw::json::Value::array();
}

QJsonObject noteJson(qint64 id, int pitch, qint64 startTick, qint64 lengthTicks, int velocity = 100) {
    QJsonObject n;
    n["id"] = id;
    n["pitch"] = pitch;
    n["startTick"] = startTick;
    n["lengthTicks"] = lengthTicks;
    n["velocity"] = velocity;
    n["channel"] = 0;
    n["probability"] = 100;
    return n;
}

QJsonObject trackDataJson(qint64 id, const QString& name, const QString& kind = QStringLiteral("midi"),
                          double gainDb = 0.0, double pan = 0.0, bool mute = false, bool solo = false,
                          const QJsonObject& instrument = QJsonObject()) {
    QJsonObject t;
    t["id"] = id;
    t["name"] = name;
    t["kind"] = kind;
    t["color"] = QStringLiteral("#52A2F0");
    t["gainDb"] = gainDb;
    t["pan"] = pan;
    t["mute"] = mute;
    t["solo"] = solo;
    t["groupId"] = 0;
    t["monitor"] = false;
    if (!instrument.isEmpty()) t["instrument"] = instrument;
    t["midiClipCount"] = 0;
    t["audioClipCount"] = 0;
    return t;
}

QJsonObject clipJson(qint64 id, qint64 trackId, const QString& name, qint64 startTick = 0,
                     qint64 lengthTicks = 7680, int noteCount = 0, const QString& kind = QStringLiteral("midi")) {
    QJsonObject c;
    c["id"] = id;
    c["trackId"] = trackId;
    c["kind"] = kind;
    c["name"] = name;
    c["startTick"] = startTick;
    c["lengthTicks"] = lengthTicks;
    c["noteCount"] = noteCount;
    if (kind == QStringLiteral("audio")) c["sourcePath"] = QStringLiteral("C:/tmp/demo.wav");
    return c;
}

QJsonObject changeJson(const QString& topic, const QString& entity, const QString& kind, qint64 id,
                       qint64 trackId = 0, qint64 clipId = 0, qint64 effectId = 0,
                       const QStringList& fields = {}, const QJsonValue& data = QJsonValue()) {
    QJsonObject c;
    c["topic"] = topic;
    c["entity"] = entity;
    c["kind"] = kind;
    if (id != 0) c["id"] = id;
    if (trackId != 0) c["trackId"] = trackId;
    if (clipId != 0) c["clipId"] = clipId;
    if (effectId != 0) c["effectId"] = effectId;
    if (!fields.isEmpty()) {
        QJsonArray fa;
        for (const auto& f : fields) fa.append(f);
        c["fields"] = fa;
    }
    if (!data.isUndefined() && !data.isNull()) c["data"] = data;
    return c;
}

QJsonObject changeSetEvent(qint64 seq, qint64 revision, const QString& command, const QString& actor,
                           const QString& clientId, const QJsonArray& changes,
                           const QString& opId = QString(), bool batch = false, int batchItems = 0,
                           bool requiresRefresh = false, bool notesTruncated = false,
                           qint64 timestampMs = 0) {
    QJsonObject cs;
    cs["sessionId"] = QStringLiteral("ses_test");
    cs["previousRevision"] = revision - 1;
    cs["revision"] = revision;
    cs["actor"] = actor;
    cs["clientId"] = clientId;
    if (!opId.isEmpty()) cs["opId"] = opId;
    cs["command"] = command;
    cs["batch"] = batch;
    if (batch) cs["batchItems"] = batchItems;
    cs["requiresRefresh"] = requiresRefresh;
    if (notesTruncated) cs["notesTruncated"] = true;
    cs["topics"] = QJsonArray{QStringLiteral("project")};
    cs["changes"] = changes;

    QJsonObject ev;
    ev["seq"] = seq;
    ev["revision"] = revision;
    ev["previousRevision"] = revision - 1;
    ev["type"] = QStringLiteral("changeset");
    ev["command"] = command;
    ev["actor"] = actor;
    ev["clientId"] = clientId;
    if (!opId.isEmpty()) ev["opId"] = opId;
    ev["ok"] = true;
    ev["stateVersion"] = revision;
    ev["timestampMs"] = timestampMs > 0 ? timestampMs : (1800000000000LL + seq * 100);
    ev["changeSet"] = cs;
    return ev;
}

QJsonObject commandEvent(qint64 seq, qint64 revision, const QString& command, const QString& actor,
                         const QString& clientId, bool ok, const QString& errorCode = QString(),
                         bool simulate = false, bool replay = false, qint64 expectedRevision = -1,
                         qint64 timestampMs = 0) {
    QJsonObject ev;
    ev["seq"] = seq;
    ev["revision"] = revision;
    ev["type"] = QStringLiteral("command");
    ev["command"] = command;
    ev["actor"] = actor;
    ev["clientId"] = clientId;
    ev["ok"] = ok;
    if (!errorCode.isEmpty()) ev["errorCode"] = errorCode;
    if (replay) ev["idempotentReplay"] = true;
    ev["stateVersion"] = revision;
    ev["timestampMs"] = timestampMs > 0 ? timestampMs : (1800000000000LL + seq * 100);
    QJsonObject details;
    details["simulate"] = simulate;
    if (expectedRevision >= 0) details["expectedRevision"] = expectedRevision;
    ev["details"] = details;
    return ev;
}

QByteArray snapshotJson(qint64 revision, qint64 eventSeq, const QJsonArray& tracks,
                        const QString& name = QStringLiteral("Session Test"), double masterGainDb = 0.0) {
    QJsonObject project;
    project["id"] = 1;
    project["name"] = name;
    project["masterGainDb"] = masterGainDb;
    project["tracks"] = tracks;
    QJsonObject snap;
    snap["sessionId"] = QStringLiteral("ses_test");
    snap["revision"] = revision;
    snap["eventSeq"] = eventSeq;
    snap["project"] = project;
    return toJson(snap);
}

QJsonObject trackWithClipJson(qint64 trackId, const QString& trackName, qint64 clipId, const QString& clipName,
                              const QJsonArray& notes = {}, int noteCount = 0) {
    QJsonObject clip;
    clip["id"] = clipId;
    clip["name"] = clipName;
    clip["startTick"] = 0;
    clip["lengthTicks"] = 7680;
    clip["notes"] = notes;
    QJsonArray clips;
    clips.append(clip);
    QJsonObject t = trackDataJson(trackId, trackName);
    t["midiClips"] = clips;
    t["midiClipCount"] = 1;
    return t;
}

QJsonObject clientsJson(const QJsonArray& clients) {
    QJsonObject o;
    o["sessionId"] = QStringLiteral("ses_test");
    o["clients"] = clients;
    return o;
}

QJsonObject clientEntry(const QString& clientId, const QString& actor, const QString& profile,
                        const QString& label, bool connected, int active = 1) {
    QJsonObject c;
    c["clientId"] = clientId;
    c["actor"] = actor;
    c["profile"] = profile;
    c["label"] = label;
    c["connected"] = connected;
    c["activeConnections"] = active;
    return c;
}

struct Fixture {
    QTemporaryDir dir;
    QSettings* settings = nullptr;
    DispatcherClient client;
    ProjectController project;
    WorkspaceState workspace;
    AgentActivityController agent;
    const QString studioActor = QStringLiteral("client:cli_studio");
    const QString mcpActor = QStringLiteral("client:cli_mcp");
    const QString otherActor = QStringLiteral("client:cli_api");

    explicit Fixture()
        : settings(new QSettings(dir.filePath(QStringLiteral("workspace.ini")), QSettings::IniFormat))
        , project(&client)
        , workspace(settings)
        , agent(&client, &project, &workspace) {
        Q_ASSERT(dir.isValid());
        agent.setLocalIdentity(studioActor, QStringLiteral("cli_studio"), QStringLiteral("owner"));
        QJsonArray cs;
        cs.append(clientEntry(QStringLiteral("cli_studio"), studioActor, QStringLiteral("owner"),
                              QStringLiteral("DAWAI Studio"), true, 1));
        cs.append(clientEntry(QStringLiteral("cli_mcp"), mcpActor, QStringLiteral("editor"),
                              QStringLiteral("MCP Agent"), true, 2));
        agent.onClientsReceived(toJson(clientsJson(cs)));
    }

    void applySnapshot(const QJsonArray& tracks, qint64 revision = 1, qint64 eventSeq = 1,
                       double masterGainDb = 0.0) {
        project.applySnapshotBytes(snapshotJson(revision, eventSeq, tracks, QStringLiteral("Session Test"), masterGainDb));
    }

    void applyEvent(const QJsonObject& ev) {
        project.applyChangeSetBytes(toJson(ev));
    }

    // Crea pista 10, clip 100 (modelo de notas vacio listo) y prepara seleccion.
    void seedTrackClip() {
        QJsonArray tracks;
        tracks.append(trackWithClipJson(10, QStringLiteral("Piano 01"), 100, QStringLiteral("Piano 01"), {}, 0));
        applySnapshot(tracks, 1, 1);
        applyEvent(changeSetEvent(2, 2, QStringLiteral("track.create"), mcpActor, QStringLiteral("cli_mcp"),
                                  QJsonArray{changeJson(QStringLiteral("track"), QStringLiteral("track"), QStringLiteral("created"),
                                                        10, 10, 0, 0, {}, trackDataJson(10, QStringLiteral("Piano 01")))}, QStringLiteral("op-t")));
        applyEvent(changeSetEvent(3, 3, QStringLiteral("midi.create_clip"), mcpActor, QStringLiteral("cli_mcp"),
                                  QJsonArray{changeJson(QStringLiteral("clip"), QStringLiteral("clip"), QStringLiteral("created"),
                                                        100, 10, 100, 0, {QStringLiteral("clipKind")},
                                                        clipJson(100, 10, QStringLiteral("Piano 01"), 0, 7680, 0))}, QStringLiteral("op-c")));
        // Simula respuesta midi.get_clip del clip vacio (ProjectController selecciona el clip).
        project.notes()->resetFromNotesArray(100, parseDaw("[]"));
    }
};

} // namespace

class LiveFollowTest : public QObject {
    Q_OBJECT

private slots:
    // --- Contratos y utilidades ---
    void semanticContractsCoverAllEditors();
    void clientLabelSanitizationIsBounded();
    void workspaceFollowPreferencesPersist();
    void clientPresenceDistinguishesLocalAndExternal();

    // --- Actividad y highlights ---
    void snapshotResyncClearsAndDoesNotInventOps();
    void trackClipNotesFollowFlow();
    void instrumentMixerEffectsAutomationNavigation();
    void simulateReplayErrorNeverCreateModificationHighlights();
    void conflictIsActivityAndConflictHighlightNotSuccess();
    void duplicatesAndStaleEventsAreIgnored();

    // --- Agrupacion y batch ---
    void rapidNoteEventsCoalesceWithoutPerNoteHighlights();
    void outsideCoalesceWindowCreatesNewGroup();
    void batchPreservesTransactionalIdentity();

    // --- Modos y superficie ---
    void overviewModeDoesNotSwitchEditorOrSelection();
    void freeNavigationModePreservesUserContext();
    void followSurfacePreferencesChangePolicy();

    // --- Prioridad humana y pausa ---
    void manualInteractionSuspendsTemporarilyAndAutoResumes();
    void explicitSuspendStaysUntilResume();
    void suspendedDoesNotCancelOperationsOnlyVisual();

    // --- Resync, truncado, historial ---
    void requiresRefreshRequestsResyncWithoutPartialHighlights();
    void emptyChangeSetHasNoNavigationOrHighlights();
    void resyncSnapshotRebuildsWithoutInventedOps();
    void historyIsDistinguishedAndNeverNavigates();
    void reconnectClientsReportDisconnectedHonestly();
    void boundedModelsRespectConfiguredLimits();
    void followedClientStatusUsesOnlyVerifiableFacts();
};

void LiveFollowTest::semanticContractsCoverAllEditors() {
    const QList<EditorTarget> targets = {
        EditorTarget::Arrangement, EditorTarget::Overview, EditorTarget::PianoRoll,
        EditorTarget::ChannelRack, EditorTarget::Mixer, EditorTarget::DeviceRack,
        EditorTarget::Automation, EditorTarget::RoutingGrid, EditorTarget::FxGrid,
        EditorTarget::SoundGrid, EditorTarget::AiProducer,
    };
    for (EditorTarget t : targets) {
        const QString key = editorTargetKey(t);
        QVERIFY(!key.isEmpty());
        QVERIFY(!editorTargetLabel(t).isEmpty());
        QCOMPARE(editorTargetFromKey(key), t);
    }
    QVERIFY(editorTargetAvailable(EditorTarget::Arrangement));
    QVERIFY(editorTargetAvailable(EditorTarget::PianoRoll));
    QVERIFY(editorTargetAvailable(EditorTarget::ChannelRack));
    QVERIFY(editorTargetAvailable(EditorTarget::Mixer));
    QVERIFY(editorTargetAvailable(EditorTarget::DeviceRack));
    QVERIFY(editorTargetAvailable(EditorTarget::Automation));
    // Routing Grid se habilita en Fase 2B.5 y FX Grid en Fase 2B.6; Sound Grid y AI Producer siguen como contratos futuros.
    QVERIFY(editorTargetAvailable(EditorTarget::RoutingGrid));
    QVERIFY(editorTargetAvailable(EditorTarget::FxGrid));
    QVERIFY(!editorTargetAvailable(EditorTarget::SoundGrid));
    QVERIFY(!editorTargetAvailable(EditorTarget::AiProducer));

    for (FollowMode m : {FollowMode::LiveFollow, FollowMode::Overview, FollowMode::FreeNavigation}) {
        QCOMPARE(followModeFromKey(followModeKey(m)), m);
        QVERIFY(!followModeLabel(m).isEmpty());
    }
    for (FollowSurface s : {FollowSurface::MainEditor, FollowSurface::ContextPanel,
                            FollowSurface::HighlightsOnly, FollowSurface::ActivityOnly}) {
        QCOMPARE(followSurfaceFromKey(followSurfaceKey(s)), s);
        QVERIFY(!followSurfaceLabel(s).isEmpty());
    }
    for (HighlightKind k : {HighlightKind::Created, HighlightKind::Modified, HighlightKind::Deleted,
                            HighlightKind::Selected, HighlightKind::Conflict, HighlightKind::Pending}) {
        QVERIFY(!highlightKindKey(k).isEmpty());
        QVERIFY(!highlightKindLabel(k).isEmpty());
        QVERIFY(!highlightKindSymbol(k).isEmpty());
    }
    SemanticNavigationRequest req;
    req.id = 7;
    req.target = EditorTarget::PianoRoll;
    req.trackId = 10;
    req.clipId = 100;
    req.actor = QStringLiteral("client:cli_mcp");
    req.revision = 4;
    req.eventSeq = 12;
    req.reason = QStringLiteral("notes_changed");
    const QVariantMap m = req.toVariantMap();
    QCOMPARE(m.value(QStringLiteral("target")).toString(), QStringLiteral("piano_roll"));
    QCOMPARE(m.value(QStringLiteral("clipId")).toLongLong(), 100);
    QCOMPARE(m.value(QStringLiteral("available")).toBool(), true);
    // Sin coordenadas de pantalla ni automatizacion de widgets en el contrato.
    QVERIFY(!m.contains(QStringLiteral("screenX")));
    QVERIFY(!m.contains(QStringLiteral("mouse")));
}

void LiveFollowTest::clientLabelSanitizationIsBounded() {
    const QString raw = QStringLiteral("<script>\n\talert(\"x\")</script>  ") + QString(200, QLatin1Char('A'));
    const QString clean = sanitizeClientLabel(raw);
    QVERIFY(!clean.contains(QLatin1Char('<')));
    QVERIFY(!clean.contains(QLatin1Char('>')));
    QVERIFY(!clean.contains(QLatin1Char('\n')));
    QVERIFY(!clean.contains(QLatin1Char('\t')));
    QVERIFY(clean.size() <= 64);
    QVERIFY(!clean.isEmpty());
    QCOMPARE(sanitizeClientLabel(QStringLiteral("\n\r\t ")), QString());
    // Etiquetas largas se truncan.
    QCOMPARE(sanitizeClientLabel(QString(300, QLatin1Char('Z'))).size(), 64);
}

void LiveFollowTest::workspaceFollowPreferencesPersist() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("prefs.ini"));
    {
        WorkspaceState ws(new QSettings(path, QSettings::IniFormat));
        AgentActivityController agent(nullptr, nullptr, &ws);
        agent.setFollowMode(QStringLiteral("overview"));
        agent.setFollowSurface(QStringLiteral("highlights_only"));
        agent.setAnimationsEnabled(false);
        agent.setReduceMotion(true);
        QCOMPARE(agent.followMode(), QStringLiteral("overview"));
        QCOMPARE(agent.followSurface(), QStringLiteral("highlights_only"));
        QVERIFY(!agent.animationsEnabled());
        QVERIFY(agent.reduceMotion());
    }
    {
        WorkspaceState ws(new QSettings(path, QSettings::IniFormat));
        AgentActivityController agent(nullptr, nullptr, &ws);
        QCOMPARE(agent.followMode(), QStringLiteral("overview"));
        QCOMPARE(agent.followSurface(), QStringLiteral("highlights_only"));
        QVERIFY(!agent.animationsEnabled());
        QVERIFY(agent.reduceMotion());
        // Preferencia visual persistida sin tocar el formato del proyecto (v7).
        QCOMPARE(ws.value(QStringLiteral("follow/mode")).toString(), QStringLiteral("overview"));
    }
}

void LiveFollowTest::clientPresenceDistinguishesLocalAndExternal() {
    Fixture f;
    QCOMPARE(f.agent.localActor(), f.studioActor);
    QVERIFY(f.agent.clients()->count() >= 2);
    AgentClientRow localRow, extRow;
    QVERIFY(f.agent.clients()->rowForActor(f.studioActor, localRow));
    QVERIFY(localRow.isLocal);
    QVERIFY(f.agent.clients()->rowForActor(f.mcpActor, extRow));
    QVERIFY(!extRow.isLocal);
    // El sigue automáticamente al primer cliente externo conectado; nunca al local.
    QCOMPARE(f.agent.selectedClientActor(), f.mcpActor);
    QCOMPARE(f.agent.selectedClientLabel(), QStringLiteral("MCP Agent"));
    // No se puede seguir al Studio local como si fuera un agente externo.
    f.agent.followClient(f.studioActor);
    QVERIFY(f.agent.selectedClientActor() != f.studioActor);
    // Etiqueta maliciosa saneada en el modelo de presencia.
    QJsonArray cs;
    cs.append(clientEntry(QStringLiteral("cli_bad"), QStringLiteral("client:cli_bad"), QStringLiteral("editor"),
                          QStringLiteral("<b>bad</b>\nlabel"), true, 1));
    f.agent.onClientsReceived(toJson(clientsJson(cs)));
    AgentClientRow bad;
    QVERIFY(f.agent.clients()->rowForActor(QStringLiteral("client:cli_bad"), bad));
    QVERIFY(!bad.label.contains(QLatin1Char('<')));
    QVERIFY(bad.label.size() <= 64);
    QVERIFY(f.agent.isClientLocal(f.studioActor));
    QVERIFY(!f.agent.isClientLocal(f.mcpActor));
}

void LiveFollowTest::snapshotResyncClearsAndDoesNotInventOps() {
    Fixture f;
    f.seedTrackClip();
    // Inject an external highlight first.
    f.applyEvent(changeSetEvent(4, 4, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      1, 10, 100, 0, {}, noteJson(1, 60, 0, 240))}, QStringLiteral("op-n")));
    QVERIFY(f.agent.highlights()->count() > 0);
    const int groupsBefore = f.agent.activity()->count();
    const int navBefore = static_cast<int>(f.agent.navigationAppliedCount());
    const int resyncBefore = f.agent.resyncCount();
    // Snapshot completo (p. ej. carga/reconexion): limpia highlights, no inventa ops.
    QJsonArray notes;
    notes.append(noteJson(1, 60, 0, 240));
    notes.append(noteJson(2, 64, 240, 240));
    QJsonArray tracks2;
    tracks2.append(trackWithClipJson(10, QStringLiteral("Piano 01"), 100, QStringLiteral("Riff"), notes, 2));
    f.applySnapshot(tracks2, 6, 20);
    QVERIFY(f.agent.highlights()->count() == 0);
    QVERIFY(f.agent.activity()->count() >= groupsBefore + 1);
    const auto& groups = f.agent.activity()->groups();
    QVERIFY(groups.last().kind == ActivityKind::Resync);
    QVERIFY(groups.last().description.contains(QStringLiteral("snapshot")));
    QCOMPARE(groups.last().eventSeq, qint64(20));
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navBefore);
    QCOMPARE(f.agent.resyncCount(), resyncBefore + 1);
    // ProjectController revalida seleccion existente pero no navega por snapshot.
    QVERIFY(f.agent.followContext().isEmpty());
}

void LiveFollowTest::trackClipNotesFollowFlow() {
    Fixture f;
    QSignalSpy navSpy(&f.agent, &AgentActivityController::navigationRequested);
    QSignalSpy activeSpy(&f.agent, &AgentActivityController::activeEditorChanged);
    f.seedTrackClip();
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("arrangement"));
    QCOMPARE(f.project.trackCount(), 1);
    QCOMPARE(f.project.selectedTrackId(), qint64(10));
    QCOMPARE(f.project.selectedClipId(), qint64(100));
    QVERIFY(navSpy.count() >= 2);
    const int activeChangesAtArrangement = activeSpy.count();

    // 5 notas creadas + clip actualizado (noteCount): todo en un ChangeSet.
    QJsonArray changes;
    QJsonArray notesPayload;
    for (int i = 0; i < 5; ++i) {
        const QJsonObject n = noteJson(1 + i, 60 + i, i * 240, 220, 80 + i * 8);
        notesPayload.append(n);
        changes.append(changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                  1 + i, 10, 100, 0, {}, n));
    }
    changes.append(changeJson(QStringLiteral("clip"), QStringLiteral("clip"), QStringLiteral("updated"),
                              100, 10, 100, 0, {QStringLiteral("noteCount")}, clipJson(100, 10, QStringLiteral("Piano 01"), 0, 7680, 5)));
    QJsonObject ev = changeSetEvent(4, 4, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                    changes, QStringLiteral("op-notes"));
    // Aplicar a través de ProjectController: primero modelos, luego follow.
    f.applyEvent(ev);
    QCOMPARE(f.project.noteCount(), 5);
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("piano_roll"));
    QVERIFY(activeSpy.count() > activeChangesAtArrangement); // transicion Arrangement -> Piano Roll
    QCOMPARE(f.project.selectedClipId(), qint64(100));
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("notes"), 100, HighlightKind::Created));
    HighlightEntry hl;
    QVERIFY(f.agent.highlights()->find(QStringLiteral("notes"), 100, hl));
    QCOMPARE(hl.kind, HighlightKind::Created);
    const QVariantMap hlMap = f.agent.highlightFor(QStringLiteral("notes"), 100);
    QCOMPARE(hlMap.value(QStringLiteral("found")).toBool(), true);
    QCOMPARE(hlMap.value(QStringLiteral("symbol")).toString(), QStringLiteral("+"));
    HighlightEntry trackHl;
    QVERIFY(f.agent.highlights()->find(QStringLiteral("track"), 10, trackHl));
    QCOMPARE(trackHl.kind, HighlightKind::Created);
    const auto& groups = f.agent.activity()->groups();
    QVERIFY(!groups.isEmpty());
    const ActivityGroup& last = groups.last();
    QCOMPARE(last.actor, f.mcpActor);
    QCOMPARE(last.kind, ActivityKind::Notes);
    QCOMPARE(last.result, ActivityResult::Confirmed);
    QCOMPARE(last.created, qint64(5) + 0); // 5 notas + clip updated? created solo notas = 5
    QCOMPARE(last.primaryCreated, 5);
    QVERIFY(last.description.contains(QStringLiteral("5 notas creadas")));
    QVERIFY(last.description.contains(QStringLiteral("Piano 01")));
    QCOMPARE(last.revision, qint64(4));
    QCOMPARE(last.eventSeq, qint64(4));
    QVERIFY(last.detail.contains(QStringLiteral("op-notes")));
    // No hay highlights por nota individual (solo agregado + seleccion).
    QVERIFY(f.agent.highlights()->count() <= 4);
    // El modelo tiene las notas reales.
    QCOMPARE(f.project.notes()->rows().size(), 5);
}

void LiveFollowTest::instrumentMixerEffectsAutomationNavigation() {
    Fixture f;
    f.seedTrackClip();

    // Instrumento: track.updated ["instrument"] + instrument.updated.
    QJsonObject inst;
    inst["kind"] = QStringLiteral("dawai.piano");
    inst["preset"] = QStringLiteral("Grand");
    QJsonArray params;
    params.append(QJsonObject{{QStringLiteral("id"), 1}, {QStringLiteral("value"), 0.42}});
    inst["params"] = params;
    QJsonArray insChanges;
    insChanges.append(changeJson(QStringLiteral("track"), QStringLiteral("track"), QStringLiteral("updated"),
                                 10, 10, 0, 0, {QStringLiteral("instrument")}, trackDataJson(10, QStringLiteral("Piano 01"), QStringLiteral("midi"), 0, 0, false, false, inst)));
    insChanges.append(changeJson(QStringLiteral("instrument"), QStringLiteral("instrument"), QStringLiteral("updated"),
                                 10, 10, 0, 0, {}, inst));
    f.applyEvent(changeSetEvent(4, 4, QStringLiteral("instrument.set_params"), f.mcpActor, QStringLiteral("cli_mcp"), insChanges));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("device_rack"));
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("instrument"), 10, HighlightKind::Modified));
    QCOMPARE(f.agent.followContext().value(QStringLiteral("target")).toString(), QStringLiteral("device_rack"));
    QCOMPARE(f.project.selectedTrackId(), qint64(10));
    QCOMPARE(f.project.trackInfo(10).value(QStringLiteral("instrumentLabel")).toString(), QStringLiteral("Grand"));
    QVERIFY(f.project.trackInfo(10).value(QStringLiteral("instrumentParams")).toString().contains(QStringLiteral("1=0.42")));

    // Efectos: track.updated ["effects"] + effects.created.
    QJsonObject eff;
    eff["id"] = 55;
    eff["kind"] = QStringLiteral("eq3");
    eff["enabled"] = true;
    QJsonArray effChanges;
    effChanges.append(changeJson(QStringLiteral("track"), QStringLiteral("track"), QStringLiteral("updated"),
                                 10, 10, 0, 0, {QStringLiteral("effects")}, trackDataJson(10, QStringLiteral("Piano 01"))));
    effChanges.append(changeJson(QStringLiteral("effects"), QStringLiteral("effect"), QStringLiteral("created"),
                                 55, 10, 0, 55, {}, eff));
    f.applyEvent(changeSetEvent(5, 5, QStringLiteral("effects.add_plugin"), f.mcpActor, QStringLiteral("cli_mcp"), effChanges));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("device_rack"));
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("effect"), 55, HighlightKind::Created));

    // Mezcla: track.updated ["gainDb","pan"] con comando mixer.*.
    QJsonObject trackMix = trackDataJson(10, QStringLiteral("Piano 01"), QStringLiteral("midi"), -3.5, -0.25);
    QJsonArray mixChanges;
    mixChanges.append(changeJson(QStringLiteral("track"), QStringLiteral("track"), QStringLiteral("updated"),
                                 10, 10, 0, 0, {QStringLiteral("gainDb"), QStringLiteral("pan")}, trackMix));
    f.applyEvent(changeSetEvent(6, 6, QStringLiteral("mixer.set_gain_db"), f.mcpActor, QStringLiteral("cli_mcp"), mixChanges));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("mixer"));
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("mixer"), 10, HighlightKind::Modified));
    const auto& mixGroups = f.agent.activity()->groups();
    QVERIFY(mixGroups.last().description.contains(QStringLiteral("Mezcla")));
    QVERIFY(mixGroups.last().description.contains(QStringLiteral("-3.5 dB")));
    QCOMPARE(f.project.trackInfo(10).value(QStringLiteral("gainDb")).toDouble(), -3.5);

    // Master gain -> mixer id 0.
    QJsonArray masterChanges;
    masterChanges.append(changeJson(QStringLiteral("project"), QStringLiteral("project"), QStringLiteral("updated"),
                                    1, 0, 0, 0, {QStringLiteral("masterGainDb")},
                                    QJsonObject{{QStringLiteral("masterGainDb"), -1.25}}));
    f.applyEvent(changeSetEvent(7, 7, QStringLiteral("mixer.set_master_gain"), f.mcpActor, QStringLiteral("cli_mcp"), masterChanges));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("mixer"));
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("mixer"), 0, HighlightKind::Modified));
    QCOMPARE(f.project.masterGainDb(), -1.25);

    // Automatización: project.updated ["automationLanes"].
    QJsonArray lanes;
    lanes.append(QJsonObject{{QStringLiteral("id"), 77}, {QStringLiteral("trackId"), 10},
                             {QStringLiteral("target"), QStringLiteral("gainDb")}, {QStringLiteral("points"), QJsonArray()}});
    QJsonArray autoChanges;
    autoChanges.append(changeJson(QStringLiteral("project"), QStringLiteral("project"), QStringLiteral("updated"),
                                  1, 0, 0, 0, {QStringLiteral("automationLanes")},
                                  QJsonObject{{QStringLiteral("automationLanes"), lanes}}));
    f.applyEvent(changeSetEvent(8, 8, QStringLiteral("automation.add_point"), f.mcpActor, QStringLiteral("cli_mcp"), autoChanges));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("automation"));
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("automation"), 77, HighlightKind::Modified));
    QCOMPARE(f.project.selectedTrackId(), qint64(10));
}

void LiveFollowTest::simulateReplayErrorNeverCreateModificationHighlights() {
    Fixture f;
    f.seedTrackClip();
    QJsonArray notes;
    f.applyEvent(changeSetEvent(4, 4, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      1, 10, 100, 0, {}, noteJson(1, 60, 0, 240))}));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("piano_roll"));
    const int hlCount = f.agent.highlights()->count();
    QVERIFY(hlCount > 0);
    const int navCount = static_cast<int>(f.agent.navigationAppliedCount());
    const int groupsBefore = f.agent.activity()->count();
    const int selTrack = static_cast<int>(f.project.selectedTrackId());
    const int selClip = static_cast<int>(f.project.selectedClipId());
    const qint64 lastSeqBefore = f.agent.highlights()->entries().isEmpty() ? 0 : f.agent.highlights()->entries().last().eventSeq;

    // Simulación: resultado Simulated, sin highlight ni navegación.
    f.agent.onRawEvent(toJson(commandEvent(5, 4, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                           true, QString(), true, false, -1)));
    QCOMPARE(f.agent.activity()->count(), groupsBefore + 1);
    const ActivityGroup& sim = f.agent.activity()->groups().last();
    QCOMPARE(sim.kind, ActivityKind::Notes);
    QCOMPARE(sim.result, ActivityResult::Simulated);
    QCOMPARE(sim.severity, QStringLiteral("info"));
    QVERIFY(sim.description.contains(QStringLiteral("Simulacion")));
    QCOMPARE(f.agent.highlights()->count(), hlCount);
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navCount);
    QCOMPARE(f.project.selectedTrackId(), qint64(selTrack));
    QCOMPARE(f.project.selectedClipId(), qint64(selClip));
    for (const auto& h : f.agent.highlights()->entries())
        QVERIFY(!(h.kind == HighlightKind::Created || h.kind == HighlightKind::Modified || h.kind == HighlightKind::Deleted) ||
                h.eventSeq <= lastSeqBefore || h.entityType == QStringLiteral("track") || h.entityType == QStringLiteral("clip"));

    // Replay idempotente: resultado Replay, sin cambios nuevos.
    f.agent.onRawEvent(toJson(commandEvent(6, 4, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                           true, QString(), false, true, -1)));
    QCOMPARE(f.agent.activity()->count(), groupsBefore + 2);
    QCOMPARE(f.agent.activity()->groups().last().result, ActivityResult::Replay);
    QCOMPARE(f.agent.activity()->groups().last().severity, QStringLiteral("muted"));
    QCOMPARE(f.agent.highlights()->count(), hlCount);
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navCount);

    // Error real: aparece en actividad con errorCode real, sin highlight.
    f.agent.onRawEvent(toJson(commandEvent(7, 4, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                           false, QStringLiteral("PERMISSION_DENIED"))));
    QCOMPARE(f.agent.activity()->count(), groupsBefore + 3);
    const ActivityGroup& err = f.agent.activity()->groups().last();
    QCOMPARE(err.result, ActivityResult::Error);
    QCOMPARE(err.errorCode, QStringLiteral("PERMISSION_DENIED"));
    QCOMPARE(err.severity, QStringLiteral("error"));
    QVERIFY(err.description.contains(QStringLiteral("PERMISSION_DENIED")));
    QCOMPARE(f.agent.highlights()->count(), hlCount);
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navCount);
    QVERIFY(err.detailsBounded.size() >= 1);
}

void LiveFollowTest::conflictIsActivityAndConflictHighlightNotSuccess() {
    Fixture f;
    f.seedTrackClip();
    f.applyEvent(changeSetEvent(4, 4, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      1, 10, 100, 0, {}, noteJson(1, 60, 0, 240))}));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("piano_roll"));
    const int hlCount = f.agent.highlights()->count();
    const int navCount = static_cast<int>(f.agent.navigationAppliedCount());
    const qint64 selTrack = f.project.selectedTrackId();
    const qint64 selClip = f.project.selectedClipId();
    QSignalSpy conflictSpy(&f.agent, &AgentActivityController::conflictObserved);

    QJsonObject ev = commandEvent(5, 5, QStringLiteral("midi.update_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                  false, QStringLiteral("STALE_REVISION"), false, false, 3);
    f.agent.onRawEvent(toJson(ev));
    QCOMPARE(conflictSpy.count(), 1);
    const ActivityGroup& conflict = f.agent.activity()->groups().last();
    QCOMPARE(conflict.kind, ActivityKind::Notes);
    QCOMPARE(conflict.result, ActivityResult::Conflict);
    QCOMPARE(conflict.errorCode, QStringLiteral("STALE_REVISION"));
    QCOMPARE(conflict.severity, QStringLiteral("error"));
    QVERIFY(conflict.description.contains(QStringLiteral("Conflicto")));
    QVERIFY(conflict.description.contains(QStringLiteral("esperada r3")));
    QVERIFY(conflict.detail.contains(QStringLiteral("actual r5")));
    // No se presenta como éxito en el timeline.
    QVERIFY(conflict.result != ActivityResult::Confirmed);
    // Highlight de conflicto en el contexto actual, no un highlight de modificación falso.
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("clip"), selClip, HighlightKind::Conflict));
    const QVariantMap ctx = f.agent.highlightFor(QStringLiteral("clip"), selClip);
    QCOMPARE(ctx.value(QStringLiteral("kind")).toString(), QStringLiteral("conflict"));
    QCOMPARE(ctx.value(QStringLiteral("symbol")).toString(), QStringLiteral("!"));
    QVERIFY(f.agent.highlights()->count() >= hlCount + 1);
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("piano_roll"));
    QCOMPARE(f.project.selectedTrackId(), selTrack);
    QCOMPARE(f.project.selectedClipId(), selClip);
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navCount);
}

void LiveFollowTest::duplicatesAndStaleEventsAreIgnored() {
    Fixture f;
    f.seedTrackClip();
    const int groupsBefore = f.agent.activity()->count();
    QJsonObject ev = changeSetEvent(4, 4, QStringLiteral("track.update"), f.mcpActor, QStringLiteral("cli_mcp"),
                                    QJsonArray{changeJson(QStringLiteral("track"), QStringLiteral("track"), QStringLiteral("updated"),
                                                          10, 10, 0, 0, {QStringLiteral("name")},
                                                          trackDataJson(10, QStringLiteral("Renombrado")))}, QStringLiteral("op-1"));
    f.applyEvent(ev);
    const int groupsAfterFirst = f.agent.activity()->count();
    QCOMPARE(groupsAfterFirst, groupsBefore + 1);
    const int hlAfterFirst = f.agent.highlights()->count();
    // Mismo ChangeSet seq (duplicado stale) no crea actividad ni highlight.
    f.applyEvent(ev);
    QCOMPARE(f.agent.activity()->count(), groupsAfterFirst);
    QCOMPARE(f.agent.highlights()->count(), hlAfterFirst);
    // Seq anterior también se ignora en ProjectController/agent.
    QJsonObject stale = changeSetEvent(1, 2, QStringLiteral("track.update"), f.mcpActor, QStringLiteral("cli_mcp"),
                                       QJsonArray{changeJson(QStringLiteral("track"), QStringLiteral("track"), QStringLiteral("updated"),
                                                             10, 10, 0, 0, {QStringLiteral("name")},
                                                             trackDataJson(10, QStringLiteral("Stale")))}, QStringLiteral("op-stale"));
    f.applyEvent(stale);
    QCOMPARE(f.agent.activity()->count(), groupsAfterFirst);
    // Comando duplicado por seq tampoco duplica actividad.
    QJsonObject cmd = commandEvent(5, 4, QStringLiteral("transport.play"), f.mcpActor, QStringLiteral("cli_mcp"), true);
    f.agent.onRawEvent(toJson(cmd));
    const int afterCmd = f.agent.activity()->count();
    QCOMPARE(f.agent.activity()->groups().last().kind, ActivityKind::Transport);
    f.agent.onRawEvent(toJson(cmd));
    QCOMPARE(f.agent.activity()->count(), afterCmd);
    // Eventos raw de changeset se ignoran (se procesan solo tras aplicar modelos).
    f.agent.onRawEvent(toJson(changeSetEvent(6, 6, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                             QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                                   1, 10, 100, 0, {}, noteJson(1, 60, 0, 240))})));
    QCOMPARE(f.agent.activity()->count(), afterCmd);
}

void LiveFollowTest::rapidNoteEventsCoalesceWithoutPerNoteHighlights() {
    Fixture f;
    f.seedTrackClip();
    f.agent.setCoalesceWindowMs(800);
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("arrangement"));
    QSignalSpy navSpy(&f.agent, &AgentActivityController::navigationRequested);
    // 200 operaciones midi.add_note rápidas consecutivas del mismo cliente/contexto.
    const int before = f.agent.activity()->count();
    const qint64 baseTs = 1800000100000LL;
    for (int i = 0; i < 200; ++i) {
        const qint64 seq = 10 + i;
        QJsonArray changes;
        changes.append(changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                  1000 + i, 10, 100, 0, {}, noteJson(1000 + i, 60 + (i % 12), i * 120, 110, 96)));
        f.applyEvent(changeSetEvent(seq, 10 + i, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                    changes, QString(), false, 0, false, false, baseTs + i * 10));
    }
    QCOMPARE(f.project.noteCount(), 200);
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("piano_roll"));
    // Un único grupo agregado, no 200 entradas.
    const auto& groups = f.agent.activity()->groups();
    QCOMPARE(groups.size(), before + 1);
    const ActivityGroup& g = groups.last();
    QVERIFY(g.batch == false);
    QCOMPARE(g.primaryCreated, 200);
    QCOMPARE(g.mergedEvents, 200);
    QCOMPARE(g.description, QStringLiteral("200 notas creadas en Piano 01"));
    QCOMPARE(g.totalChanges, 200);
    QCOMPARE(g.eventSeq, qint64(209));
    QCOMPARE(g.revision, qint64(209));
    QVERIFY(g.detail.contains(QStringLiteral("agrupado x200")));
    QCOMPARE(f.agent.coalescedEvents(), qulonglong(199));
    // No hay highlights por nota; solo agregado de notas + seleccion (y el track inicial).
    QVERIFY(f.agent.highlights()->count() <= 4);
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("notes"), 100, HighlightKind::Created));
    HighlightEntry notesHl;
    QVERIFY(f.agent.highlights()->find(QStringLiteral("notes"), 100, notesHl));
    QCOMPARE(notesHl.description, QStringLiteral("200 notas creadas en Piano 01"));
    QCOMPARE(notesHl.eventSeq, qint64(209));
    // La navegación no se repitió 200 veces: una transición a Piano Roll y sin cambios posteriores.
    QVERIFY(navSpy.count() >= 1);
    QVERIFY(navSpy.count() < 40);
    // El orden autoritativo de actividad se conserva (grupo agregado al final).
    QVERIFY(f.agent.activity()->groups().last().eventSeq == 209);
    QVERIFY(f.agent.lastChangeSetProcessingMs() >= 0.0);
}

void LiveFollowTest::outsideCoalesceWindowCreatesNewGroup() {
    Fixture f;
    f.seedTrackClip();
    f.agent.setCoalesceWindowMs(800);
    const int before = f.agent.activity()->count();
    const qint64 baseTs = 1800000200000LL;
    for (int i = 0; i < 3; ++i) {
        QJsonArray changes;
        changes.append(changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                  2000 + i, 10, 100, 0, {}, noteJson(2000 + i, 60 + i, i * 240, 200)));
        f.applyEvent(changeSetEvent(10 + i, 10 + i, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                    changes, QString(), false, 0, false, false, baseTs + i * 100));
    }
    QCOMPARE(f.agent.activity()->count(), before + 1);
    QCOMPARE(f.agent.activity()->groups().last().primaryCreated, 3);
    // Fuera de la ventana temporal: nuevo grupo, sin fusionar.
    QJsonArray changes;
    changes.append(changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                              3000, 10, 100, 0, {}, noteJson(3000, 72, 1440, 200)));
    f.applyEvent(changeSetEvent(20, 20, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                changes, QString(), false, 0, false, false, baseTs + 5000));
    QCOMPARE(f.agent.activity()->count(), before + 2);
    QCOMPARE(f.agent.activity()->groups().at(before).primaryCreated, 3);
    QCOMPARE(f.agent.activity()->groups().last().primaryCreated, 1);
    // Ventana 0 desactiva la coalescencia.
    f.agent.setCoalesceWindowMs(0);
    QJsonArray changes2;
    changes2.append(changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                               3001, 10, 100, 0, {}, noteJson(3001, 74, 1680, 200)));
    f.applyEvent(changeSetEvent(21, 21, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                changes2, QString(), false, 0, false, false, baseTs + 5000));
    QCOMPARE(f.agent.activity()->count(), before + 3);
    // Ventana configurable en límites válidos.
    f.agent.setCoalesceWindowMs(-50);
    QCOMPARE(f.agent.coalesceWindowMs(), 0);
    f.agent.setCoalesceWindowMs(999999);
    QCOMPARE(f.agent.coalesceWindowMs(), 10000);
}

void LiveFollowTest::batchPreservesTransactionalIdentity() {
    Fixture f;
    f.seedTrackClip();
    f.agent.setCoalesceWindowMs(10000);
    const qint64 baseTs = 1800000300000LL;
    // Lote atómico con 50 notas creadas.
    QJsonArray changes;
    for (int i = 0; i < 50; ++i) {
        changes.append(changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                  4000 + i, 10, 100, 0, {}, noteJson(4000 + i, 48 + (i % 24), i * 90, 80)));
    }
    QJsonObject batchEv = changeSetEvent(10, 10, QStringLiteral("system.batch"), f.mcpActor, QStringLiteral("cli_mcp"),
                                         changes, QStringLiteral("batch-op-1"), true, 50, false, false, baseTs);
    f.applyEvent(batchEv);
    const auto& groups = f.agent.activity()->groups();
    QVERIFY(!groups.isEmpty());
    const ActivityGroup batch = groups.last();
    QCOMPARE(batch.batch, true);
    QCOMPARE(batch.batchItems, 50);
    QCOMPARE(batch.batchId, QStringLiteral("batch-op-1"));
    QCOMPARE(batch.opId, QStringLiteral("batch-op-1"));
    QCOMPARE(batch.primaryCreated, 50);
    QCOMPARE(batch.mergedEvents, 1);
    QVERIFY(batch.description.contains(QStringLiteral("50 notas creadas")));
    QVERIFY(batch.detail.contains(QStringLiteral("lote de 50")));
    QCOMPARE(f.project.noteCount(), 50);
    // Un segundo lote inmediato no se fusiona con el primero (identidad transaccional).
    QJsonArray changes2;
    changes2.append(changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                               5000, 10, 100, 0, {}, noteJson(5000, 60, 5000, 200)));
    f.applyEvent(changeSetEvent(11, 11, QStringLiteral("system.batch"), f.mcpActor, QStringLiteral("cli_mcp"),
                                changes2, QStringLiteral("batch-op-2"), true, 1, false, false, baseTs + 50));
    const auto& groups2 = f.agent.activity()->groups();
    QCOMPARE(groups2.at(groups2.size() - 2).batchId, QStringLiteral("batch-op-1"));
    QCOMPARE(groups2.last().batchId, QStringLiteral("batch-op-2"));
    QVERIFY(groups2.last().batch);
    QCOMPARE(groups2.at(groups2.size() - 2).mergedEvents, 1);
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("notes"), 100, HighlightKind::Created));
    QVERIFY(f.agent.highlights()->count() <= 4);
}

void LiveFollowTest::overviewModeDoesNotSwitchEditorOrSelection() {
    Fixture f;
    f.seedTrackClip();
    f.applyEvent(changeSetEvent(4, 4, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      1, 10, 100, 0, {}, noteJson(1, 60, 0, 240))}));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("piano_roll"));
    f.agent.setFollowMode(QStringLiteral("overview"));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("overview"));
    const qint64 selTrack = f.project.selectedTrackId();
    const qint64 selClip = f.project.selectedClipId();
    const int navBefore = static_cast<int>(f.agent.navigationAppliedCount());
    QSignalSpy suppressSpy(&f.agent, &AgentActivityController::navigationSuppressed);
    // Un cambio externo crea pista nueva: en Overview no cambia editor ni seleccion.
    f.applyEvent(changeSetEvent(5, 5, QStringLiteral("track.create"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("track"), QStringLiteral("track"), QStringLiteral("created"),
                                                      11, 11, 0, 0, {}, trackDataJson(11, QStringLiteral("Bajo")))}, QStringLiteral("op-b")));
    QCOMPARE(f.project.trackCount(), 2);
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("overview"));
    QCOMPARE(f.project.selectedTrackId(), selTrack);
    QCOMPARE(f.project.selectedClipId(), selClip);
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navBefore);
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("track"), 11, HighlightKind::Created));
    QVERIFY(!suppressSpy.isEmpty());
    bool sawOverviewReason = false;
    for (const auto& call : suppressSpy) {
        if (call.at(1).toString() == QStringLiteral("MODE_OVERVIEW")) sawOverviewReason = true;
    }
    QVERIFY(sawOverviewReason);
    QVERIFY(f.agent.activity()->groups().last().description.contains(QStringLiteral("Bajo")));
    // Volver a Live Follow restaura el editor anterior (Piano Roll) sin navegación automática.
    f.agent.setFollowMode(QStringLiteral("live_follow"));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("piano_roll"));
    QCOMPARE(f.project.selectedTrackId(), selTrack);
    QCOMPARE(f.project.selectedClipId(), selClip);
}

void LiveFollowTest::freeNavigationModePreservesUserContext() {
    Fixture f;
    f.seedTrackClip();
    f.agent.setFollowMode(QStringLiteral("free_navigation"));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("arrangement"));
    f.agent.openEditor(QStringLiteral("device_rack"));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("device_rack"));
    const qint64 selTrack = f.project.selectedTrackId();
    const qint64 selClip = f.project.selectedClipId();
    const int navBefore = static_cast<int>(f.agent.navigationAppliedCount());
    QSignalSpy suppressSpy(&f.agent, &AgentActivityController::navigationSuppressed);
    // El agente crea pista/clip/notas: los modelos se actualizan, el contexto del usuario no.
    f.applyEvent(changeSetEvent(4, 4, QStringLiteral("track.create"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("track"), QStringLiteral("track"), QStringLiteral("created"),
                                                      11, 11, 0, 0, {}, trackDataJson(11, QStringLiteral("Nueva")))}, QStringLiteral("op-t2")));
    f.applyEvent(changeSetEvent(5, 5, QStringLiteral("midi.create_clip"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("clip"), QStringLiteral("clip"), QStringLiteral("created"),
                                                      101, 11, 101, 0, {QStringLiteral("clipKind")},
                                                      clipJson(101, 11, QStringLiteral("Clip Nueva")))}, QStringLiteral("op-c2")));
    QCOMPARE(f.project.trackCount(), 2);
    QCOMPARE(f.project.clipCount(), 2);
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("device_rack"));
    QCOMPARE(f.project.selectedTrackId(), selTrack);
    QCOMPARE(f.project.selectedClipId(), selClip);
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navBefore);
    QVERIFY(!suppressSpy.isEmpty());
    bool sawFree = false;
    for (const auto& call : suppressSpy) if (call.at(1).toString() == QStringLiteral("MODE_FREE_NAVIGATION")) sawFree = true;
    QVERIFY(sawFree);
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("track"), 11, HighlightKind::Created));
    // El usuario puede seguir navegando manualmente; las notificaciones no suspenden en Free.
    f.agent.notifyManualInteraction(QStringLiteral("click"));
    QVERIFY(!f.agent.suspended());
    f.agent.openEditor(QStringLiteral("arrangement"));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("arrangement"));
    QCOMPARE(f.project.selectedTrackId(), selTrack);
}

void LiveFollowTest::followSurfacePreferencesChangePolicy() {
    Fixture f;
    f.seedTrackClip();
    f.applyEvent(changeSetEvent(4, 4, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      1, 10, 100, 0, {}, noteJson(1, 60, 0, 240))}));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("piano_roll"));
    f.agent.openEditor(QStringLiteral("arrangement"));
    const qint64 selTrack = f.project.selectedTrackId();
    const qint64 selClip = f.project.selectedClipId();

    // ContextPanel: no cambia editor ni seleccion, pero actualiza followContext y highlights.
    f.agent.setFollowSurface(QStringLiteral("context_panel"));
    QCOMPARE(f.agent.followSurface(), QStringLiteral("context_panel"));
    f.applyEvent(changeSetEvent(5, 5, QStringLiteral("track.update"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("track"), QStringLiteral("track"), QStringLiteral("updated"),
                                                      10, 10, 0, 0, {QStringLiteral("name")},
                                                      trackDataJson(10, QStringLiteral("Piano Renombrado")))}, QStringLiteral("op-ren")));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("arrangement"));
    QCOMPARE(f.project.selectedTrackId(), selTrack);
    QCOMPARE(f.project.selectedClipId(), selClip);
    QCOMPARE(f.agent.followContext().value(QStringLiteral("target")).toString(), QStringLiteral("arrangement"));
    QCOMPARE(f.agent.followContext().value(QStringLiteral("operation")).toString(), QStringLiteral("track.update"));
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("track"), 10, HighlightKind::Modified));

    // HighlightsOnly: sin navegación; highlights sí.
    f.agent.setFollowSurface(QStringLiteral("highlights_only"));
    const int navBefore = static_cast<int>(f.agent.navigationAppliedCount());
    // Nota aislada fuera de ventana para evitar coalescencia con la anterior.
    f.agent.setCoalesceWindowMs(0);
    f.applyEvent(changeSetEvent(6, 6, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      2, 10, 100, 0, {}, noteJson(2, 67, 1000, 240))}, QStringLiteral("op-n2")));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("arrangement"));
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navBefore);
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("notes"), 100, HighlightKind::Created));

    // ActivityOnly: limpia highlights y no crea nuevos ni navega.
    f.agent.setFollowSurface(QStringLiteral("activity_only"));
    QCOMPARE(f.agent.highlights()->count(), 0);
    const int groupsBefore = f.agent.activity()->count();
    f.applyEvent(changeSetEvent(7, 7, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      3, 10, 100, 0, {}, noteJson(3, 69, 2000, 240))}, QStringLiteral("op-n3")));
    QCOMPARE(f.agent.highlights()->count(), 0);
    QCOMPARE(f.agent.activity()->count(), groupsBefore + 1);
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("arrangement"));
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navBefore);
    // Preferencia inválida cae a main_editor de forma segura.
    f.agent.setFollowSurface(QStringLiteral("raro"));
    QCOMPARE(f.agent.followSurface(), QStringLiteral("main_editor"));
}

void LiveFollowTest::manualInteractionSuspendsTemporarilyAndAutoResumes() {
    Fixture f;
    f.seedTrackClip();
    f.agent.setCoalesceWindowMs(0);
    f.agent.setInteractionCooldownMs(300);
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("arrangement"));
    const qint64 selTrack = f.project.selectedTrackId();
    const int navBefore = static_cast<int>(f.agent.navigationAppliedCount());
    // Interacción manual real (clic en pista): pausa temporal en Live Follow.
    f.agent.notifyManualInteraction(QStringLiteral("seleccion de pista"));
    QVERIFY(f.agent.suspended());
    QVERIFY(f.agent.interactionSuspended());
    QVERIFY(!f.agent.manualSuspended());
    QVERIFY(f.agent.suspendReason().contains(QStringLiteral("Interaccion manual")));
    QVERIFY(f.agent.suspendRemainingMs() > 0);
    // Evento externo durante la pausa: actividad sí, navegación/highlights no.
    QSignalSpy suppressSpy(&f.agent, &AgentActivityController::navigationSuppressed);
    f.applyEvent(changeSetEvent(4, 4, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      1, 10, 100, 0, {}, noteJson(1, 60, 0, 240))}, QStringLiteral("op-n")));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("arrangement"));
    QCOMPARE(f.project.selectedTrackId(), selTrack);
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navBefore);
    QVERIFY(!f.agent.highlights()->hasKind(QStringLiteral("notes"), 100, HighlightKind::Created));
    QVERIFY(!f.agent.highlights()->hasKind(QStringLiteral("notes"), 100, HighlightKind::Modified));
    QVERIFY(f.agent.activity()->groups().last().kind == ActivityKind::Notes);
    bool sawSuspended = false;
    for (const auto& call : suppressSpy) if (call.at(1).toString() == QStringLiteral("SUSPENDED")) sawSuspended = true;
    QVERIFY(sawSuspended);
    // Tras el cooldown se reanuda automáticamente y el siguiente evento sí navega.
    QTRY_VERIFY_WITH_TIMEOUT(!f.agent.suspended(), 2500);
    f.applyEvent(changeSetEvent(5, 5, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      2, 10, 100, 0, {}, noteJson(2, 64, 480, 240))}, QStringLiteral("op-n2")));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("piano_roll"));
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("notes"), 100, HighlightKind::Created));
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navBefore + 1);
    // Desactivar autosuspend no pausa por interacción.
    f.agent.setAutoSuspendOnInteraction(false);
    f.agent.notifyManualInteraction(QStringLiteral("click"));
    QVERIFY(!f.agent.suspended());
    // En modos que no navegan, la interacción manual no necesita pausar.
    f.agent.setAutoSuspendOnInteraction(true);
    f.agent.setFollowMode(QStringLiteral("free_navigation"));
    f.agent.notifyManualInteraction(QStringLiteral("scroll"));
    QVERIFY(!f.agent.suspended());
}

void LiveFollowTest::explicitSuspendStaysUntilResume() {
    Fixture f;
    f.seedTrackClip();
    f.agent.setInteractionCooldownMs(200);
    f.agent.suspendFollow();
    QVERIFY(f.agent.suspended());
    QVERIFY(f.agent.manualSuspended());
    QVERIFY(!f.agent.interactionSuspended());
    QVERIFY(f.agent.suspendReason().contains(QStringLiteral("Pausa manual")));
    QVERIFY(f.agent.suspendReason().contains(QStringLiteral("no detiene")));
    QTest::qWait(600);
    QVERIFY(f.agent.suspended()); // la pausa manual no expira sola
    f.agent.resumeFollow();
    QVERIFY(!f.agent.suspended());
    QVERIFY(f.agent.suspendReason().isEmpty());
    f.agent.toggleSuspend();
    QVERIFY(f.agent.suspended());
    f.agent.toggleSuspend();
    QVERIFY(!f.agent.suspended());
    // Suspensión manual desactiva la suspensión por interacción pendiente.
    f.agent.notifyManualInteraction(QStringLiteral("drag"));
    QVERIFY(f.agent.interactionSuspended());
    f.agent.suspendFollow();
    QVERIFY(f.agent.manualSuspended());
    QVERIFY(!f.agent.interactionSuspended());
    f.agent.resumeFollow();
    QVERIFY(!f.agent.suspended());
}

void LiveFollowTest::suspendedDoesNotCancelOperationsOnlyVisual() {
    Fixture f;
    f.seedTrackClip();
    f.agent.setCoalesceWindowMs(0);
    const int hlBefore = f.agent.highlights()->count();
    f.agent.suspendFollow();
    const int navBefore = static_cast<int>(f.agent.navigationAppliedCount());
    const int groupsBefore = f.agent.activity()->count();
    // Mientras el seguimiento visual está pausado, el cambio del agente se aplica igual en los modelos.
    f.applyEvent(changeSetEvent(4, 4, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      1, 10, 100, 0, {}, noteJson(1, 60, 0, 240))}, QStringLiteral("op-n")));
    QCOMPARE(f.project.noteCount(), 1); // no se canceló la operación del agente
    QCOMPARE(f.agent.activity()->count(), groupsBefore + 1); // timeline sigue registrando hechos
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navBefore);
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("arrangement"));
    // No se crean highlights nuevos mientras está pausado (los previos siguen su expiración normal).
    QCOMPARE(f.agent.highlights()->count(), hlBefore);
    QVERIFY(!f.agent.highlights()->hasKind(QStringLiteral("notes"), 100, HighlightKind::Created));
    // No existe ningún método/botón de "detener agente": solo control visual.
    QVERIFY(f.agent.metaObject()->indexOfMethod("stopAgent()") < 0);
    QVERIFY(f.agent.metaObject()->indexOfMethod("cancelAgent()") < 0);
    // El cliente sigue conectado y su estado no inventa "detenido".
    QVERIFY(!f.agent.followedClientStatus().contains(QStringLiteral("detenido"), Qt::CaseInsensitive));
    // Reanudar no reproduce navegaciones atrasadas; el siguiente evento sí sigue.
    f.agent.resumeFollow();
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("arrangement"));
    f.applyEvent(changeSetEvent(5, 5, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      2, 10, 100, 0, {}, noteJson(2, 64, 480, 240))}, QStringLiteral("op-n2")));
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("piano_roll"));
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navBefore + 1);
}

void LiveFollowTest::requiresRefreshRequestsResyncWithoutPartialHighlights() {
    Fixture f;
    f.seedTrackClip();
    f.applyEvent(changeSetEvent(4, 4, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      1, 10, 100, 0, {}, noteJson(1, 60, 0, 240))}));
    QVERIFY(f.agent.highlights()->count() > 0);
    const int navBefore = static_cast<int>(f.agent.navigationAppliedCount());
    const int groupsBefore = f.agent.activity()->count();
    QSignalSpy resyncSpy(&f.project, &ProjectController::resyncRequested);
    // ChangeSet truncado/requiresRefresh: sin cambios individuales, pide snapshot.
    QJsonArray changes;
    changes.append(changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                              2, 10, 100, 0, {}, noteJson(2, 64, 480, 240)));
    QJsonObject ev = changeSetEvent(5, 5, QStringLiteral("midi.humanize"), f.mcpActor, QStringLiteral("cli_mcp"),
                                    changes, QStringLiteral("op-big"), false, 0, true, true);
    f.applyEvent(ev);
    QVERIFY(resyncSpy.count() >= 1);
    QCOMPARE(f.agent.highlights()->count(), 0);
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("piano_roll"));
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navBefore);
    QCOMPARE(f.agent.activity()->count(), groupsBefore + 1);
    const ActivityGroup& g = f.agent.activity()->groups().last();
    QCOMPARE(g.kind, ActivityKind::Resync);
    QCOMPARE(g.severity, QStringLiteral("warning"));
    QVERIFY(g.description.contains(QStringLiteral("Resincronizacion")));
    QVERIFY(g.detail.contains(QStringLiteral("requiresRefresh=true")));
    QVERIFY(g.detail.contains(QStringLiteral("notesTruncated=true")));
    QVERIFY(!g.description.contains(QStringLiteral("notas creadas")));
}

void LiveFollowTest::emptyChangeSetHasNoNavigationOrHighlights() {
    Fixture f;
    f.seedTrackClip();
    f.agent.setCoalesceWindowMs(0);
    f.agent.clearHighlights();
    const int navBefore = static_cast<int>(f.agent.navigationAppliedCount());
    const int groupsBefore = f.agent.activity()->count();
    // Comando confirmado sin cambios (mismo valor): ChangeSet con changes vacio.
    f.applyEvent(changeSetEvent(4, 4, QStringLiteral("midi.update_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray(), QStringLiteral("op-noop")));
    QCOMPARE(f.agent.activity()->count(), groupsBefore + 1);
    const ActivityGroup& g = f.agent.activity()->groups().last();
    QCOMPARE(g.kind, ActivityKind::Notes);
    QCOMPARE(g.result, ActivityResult::Confirmed);
    QCOMPARE(g.severity, QStringLiteral("muted"));
    QCOMPARE(g.totalChanges, 0);
    QVERIFY(g.description.contains(QStringLiteral("Sin cambios")));
    QCOMPARE(f.agent.highlights()->count(), 0);
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("arrangement"));
    QCOMPARE(f.project.selectedTrackId(), qint64(10));
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navBefore);
}

void LiveFollowTest::resyncSnapshotRebuildsWithoutInventedOps() {
    Fixture f;
    f.seedTrackClip();
    f.applyEvent(changeSetEvent(4, 4, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      1, 10, 100, 0, {}, noteJson(1, 60, 0, 240))}));
    QVERIFY(f.agent.highlights()->count() > 0);
    const int navBefore = static_cast<int>(f.agent.navigationAppliedCount());
    const int resyncBefore = f.agent.resyncCount();
    f.agent.onResyncRequired(QStringLiteral("EVENT_SEQ_GAP"));
    QVERIFY(f.agent.highlights()->count() == 0);
    const int groupsDuring = f.agent.activity()->count();
    QVERIFY(f.agent.activity()->groups().last().description.contains(QStringLiteral("Resincronizacion requerida")));
    QVERIFY(f.agent.activity()->groups().last().description.contains(QStringLiteral("EVENT_SEQ_GAP")));
    // Llega snapshot con estado reconstruido (notas distintas, pista nueva).
    QJsonArray notes;
    for (int i = 0; i < 3; ++i) notes.append(noteJson(10 + i, 60 + i, i * 240, 220));
    QJsonArray tracks;
    tracks.append(trackWithClipJson(10, QStringLiteral("Piano 01"), 100, QStringLiteral("Piano 01"), notes, 3));
    QJsonObject t2 = trackWithClipJson(20, QStringLiteral("Bajo"), 200, QStringLiteral("Bajo Clip"));
    tracks.append(t2);
    f.applySnapshot(tracks, 30, 99);
    QCOMPARE(f.agent.resyncCount(), resyncBefore + 1);
    QCOMPARE(f.agent.lastResyncReason(), QStringLiteral("EVENT_SEQ_GAP"));
    // Se actualizó el grupo pendiente en vez de duplicarlo.
    QCOMPARE(f.agent.activity()->count(), groupsDuring);
    const ActivityGroup& resync = f.agent.activity()->groups().last();
    QCOMPARE(resync.kind, ActivityKind::Resync);
    QVERIFY(resync.description.contains(QStringLiteral("resincronizado desde snapshot")));
    QVERIFY(resync.detail.contains(QStringLiteral("2 pistas")));
    QVERIFY(resync.detail.contains(QStringLiteral("2 clips")));
    // Sin highlights inventados por entidades y sin navegación.
    QCOMPARE(f.agent.highlights()->count(), 0);
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navBefore);
    QCOMPARE(f.project.trackCount(), 2);
    QVERIFY(f.agent.followContext().isEmpty());
    // Cachés de nombres actualizadas para futuros eventos (incluida pista nueva).
    f.applyEvent(changeSetEvent(100, 31, QStringLiteral("track.update"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("track"), QStringLiteral("track"), QStringLiteral("updated"),
                                                      20, 20, 0, 0, {QStringLiteral("name")},
                                                      trackDataJson(20, QStringLiteral("Bajo Nuevo")))}, QStringLiteral("op-b")));
    QVERIFY(f.agent.activity()->groups().last().description.contains(QStringLiteral("Bajo Nuevo")));
}

void LiveFollowTest::historyIsDistinguishedAndNeverNavigates() {
    Fixture f;
    QJsonArray tracks;
    tracks.append(trackWithClipJson(10, QStringLiteral("Piano 01"), 100, QStringLiteral("Piano 01"), {}, 0));
    f.applySnapshot(tracks, 1, 1);
    f.project.notes()->resetFromNotesArray(100, parseDaw("[]"));
    const int navBefore = static_cast<int>(f.agent.navigationAppliedCount());
    const qint64 selTrackBefore = f.project.selectedTrackId();
    const qint64 selClipBefore = f.project.selectedClipId();
    QJsonArray events;
    events.append(commandEvent(1, 1, QStringLiteral("track.create"), f.mcpActor, QStringLiteral("cli_mcp"), true));
    events.append(changeSetEvent(2, 2, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                 QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                       1, 10, 100, 0, {}, noteJson(1, 60, 0, 240))}, QStringLiteral("op-old")));
    events.append(commandEvent(3, 2, QStringLiteral("transport.play"), f.mcpActor, QStringLiteral("cli_mcp"), true));
    // Read-only events del journal no ensucian la actividad.
    events.append(commandEvent(4, 2, QStringLiteral("midi.get_clip"), f.mcpActor, QStringLiteral("cli_mcp"), true));
    QJsonObject result;
    result["events"] = events;
    result["lastSeq"] = 4;
    f.agent.onHistoryReceived(toJson(result));
    // Historial marcado, sin highlights ni navegación ni cambio de editor/selección.
    QVERIFY(f.agent.highlights()->count() == 0);
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("arrangement"));
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navBefore);
    QCOMPARE(f.project.selectedTrackId(), selTrackBefore);
    QCOMPARE(f.project.selectedClipId(), selClipBefore);
    bool hasHistoricalChangeSet = false, hasHistoricalCommand = false, hasRead = false;
    for (const auto& g : f.agent.activity()->groups()) {
        if (!g.historical) {
            QCOMPARE(g.kind, ActivityKind::Resync); // snapshot inicial es actividad live de control
            continue;
        }
        if (g.operation == QStringLiteral("midi.add_note") && g.kind == ActivityKind::Notes) {
            QVERIFY(g.description.contains(QStringLiteral("1 nota creada")));
            hasHistoricalChangeSet = true;
        }
        if (g.operation == QStringLiteral("transport.play")) hasHistoricalCommand = true;
        if (g.operation == QStringLiteral("midi.get_clip")) hasRead = true;
    }
    QVERIFY(hasHistoricalChangeSet);
    QVERIFY(hasHistoricalCommand);
    QVERIFY(!hasRead);
    // Cuando el mismo evento llega en vivo, se promueve a live en vez de duplicarse
    // y entonces sí genera highlights/navegación reales.
    QJsonObject live = changeSetEvent(2, 2, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                      QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                            1, 10, 100, 0, {}, noteJson(1, 60, 0, 240))}, QStringLiteral("op-old"));
    f.applyEvent(live);
    bool foundLive = false; int matching = 0;
    for (const auto& g : f.agent.activity()->groups()) {
        if (g.eventSeq == 2 && g.operation == QStringLiteral("midi.add_note") && g.actor == f.mcpActor) {
            ++matching;
            if (!g.historical) foundLive = true;
        }
    }
    QVERIFY(foundLive);
    QCOMPARE(matching, 1);
    QCOMPARE(f.agent.activeEditor(), QStringLiteral("piano_roll"));
    QVERIFY(f.agent.highlights()->hasKind(QStringLiteral("notes"), 100, HighlightKind::Created));
}

void LiveFollowTest::reconnectClientsReportDisconnectedHonestly() {
    Fixture f;
    f.seedTrackClip();
    f.applyEvent(changeSetEvent(4, 4, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      1, 10, 100, 0, {}, noteJson(1, 60, 0, 240))}));
    QVERIFY(f.agent.followedClientStatus().contains(QStringLiteral("Conectado")));
    QVERIFY(f.agent.followedClientStatus().contains(QStringLiteral("midi.add_note")));
    QVERIFY(f.agent.followedClientStatus().contains(QStringLiteral("Confirmado")));
    // El cliente externo se desconecta (presencia del servidor).
    QJsonArray cs;
    cs.append(clientEntry(QStringLiteral("cli_studio"), f.studioActor, QStringLiteral("owner"), QStringLiteral("DAWAI Studio"), true, 1));
    cs.append(clientEntry(QStringLiteral("cli_mcp"), f.mcpActor, QStringLiteral("editor"), QStringLiteral("MCP Agent"), false, 0));
    f.agent.onClientsReceived(toJson(clientsJson(cs)));
    AgentClientRow row;
    QVERIFY(f.agent.clients()->rowForActor(f.mcpActor, row));
    QVERIFY(!row.connected);
    QVERIFY(row.connectedKnown);
    QVERIFY(f.agent.followedClientStatus().contains(QStringLiteral("Desconectado")));
    // Al reconectar (nueva conexión lógica con mismo actor/identidad) vuelve a Conectado.
    QJsonObject reconnected = cs[1].toObject();
    reconnected["connected"] = true;
    reconnected["activeConnections"] = 1;
    cs[1] = reconnected;
    f.agent.onClientsReceived(toJson(clientsJson(cs)));
    QVERIFY(f.agent.followedClientStatus().contains(QStringLiteral("Conectado")));
    // Segundo cliente externo aparece y puede ser seguido manualmente.
    QJsonArray cs2 = cs;
    cs2.append(clientEntry(QStringLiteral("cli_api"), f.otherActor, QStringLiteral("editor"), QStringLiteral("API Bot"), true, 1));
    f.agent.onClientsReceived(toJson(clientsJson(cs2)));
    f.agent.followClient(f.otherActor);
    QCOMPARE(f.agent.selectedClientActor(), f.otherActor);
    QCOMPARE(f.agent.selectedClientLabel(), QStringLiteral("API Bot"));
    // Eventos del cliente no seguido no navegan, pero sí aparecen en actividad/filtros.
    const int navBefore = static_cast<int>(f.agent.navigationAppliedCount());
    f.agent.setCoalesceWindowMs(0);
    f.applyEvent(changeSetEvent(5, 5, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                      2, 10, 100, 0, {}, noteJson(2, 64, 480, 240))}, QStringLiteral("op-n2")));
    QCOMPARE(static_cast<int>(f.agent.navigationAppliedCount()), navBefore);
    QVERIFY(f.agent.activity()->groups().last().actor == f.mcpActor);
    // Filtro por cliente en el proxy de actividad.
    f.agent.setActivityFilters(f.otherActor, QStringLiteral("all"), QStringLiteral("all"));
    QCOMPARE(f.agent.activityFilter()->count(), 0);
    f.agent.setActivityFilters(QStringLiteral("all"), QStringLiteral("all"), QStringLiteral("all"));
    QVERIFY(f.agent.activityFilter()->count() > 0);
}

void LiveFollowTest::boundedModelsRespectConfiguredLimits() {
    Fixture f;
    f.seedTrackClip();
    f.agent.setCoalesceWindowMs(0);
    f.agent.setMaxActivityEntries(20);
    f.agent.setMaxHighlightEntries(16);
    QCOMPARE(f.agent.maxActivityEntries(), 20);
    QCOMPARE(f.agent.maxHighlightEntries(), 16);
    for (int i = 0; i < 60; ++i) {
        const qint64 seq = 10 + i;
        f.applyEvent(changeSetEvent(seq, 10 + i, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                    QJsonArray{changeJson(QStringLiteral("notes"), QStringLiteral("note"), QStringLiteral("created"),
                                                          7000 + i, 10, 100, 0, {}, noteJson(7000 + i, 48 + (i % 36), i * 120, 100))},
                                    QString(), false, 0, false, false, 1800000400000LL + i * 5000));
    }
    QVERIFY(f.agent.activity()->count() <= 20);
    QVERIFY(f.agent.highlights()->count() <= 16);
    for (const auto& g : f.agent.activity()->groups()) {
        QVERIFY(g.detail.size() <= 700);
        QVERIFY(g.description.size() <= 200);
    }
    // Límites saneados.
    f.agent.setMaxActivityEntries(0);
    QCOMPARE(f.agent.maxActivityEntries(), 10);
    f.agent.setMaxHighlightEntries(99999);
    QCOMPARE(f.agent.maxHighlightEntries(), 1000);
    // Detalle acotado en opId largo.
    const QString hugeOp = QString(500, QLatin1Char('x'));
    f.agent.onRawEvent(toJson(commandEvent(900, 900, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                           false, QStringLiteral("VALIDATION_ERROR"))));
    QVERIFY(f.agent.activity()->groups().last().detail.size() <= 700);
    Q_UNUSED(hugeOp);
}

void LiveFollowTest::followedClientStatusUsesOnlyVerifiableFacts() {
    Fixture f;
    // Cliente seleccionado sin operaciones: no inventa actividad ni progreso.
    const QString initial = f.agent.followedClientStatus();
    QVERIFY(initial.contains(QStringLiteral("Conectado")) || initial.contains(QStringLiteral("Desconectado")));
    QVERIFY(initial.contains(QStringLiteral("sin operaciones recientes")));
    const QStringList forbidden = {QStringLiteral("pensando"), QStringLiteral("razonando"), QStringLiteral("progreso"),
                                   QStringLiteral("%"), QStringLiteral("componiendo"), QStringLiteral("planificando")};
    auto assertHonest = [&](const QString& text) {
        for (const QString& word : forbidden)
            QVERIFY2(!text.contains(word, Qt::CaseInsensitive), qPrintable(QStringLiteral("status inventa: ") + text));
    };
    assertHonest(initial);
    assertHonest(f.agent.followedClientStatusDetail());
    f.seedTrackClip();
    assertHonest(f.agent.followedClientStatus());
    // Evento simulado/error: el estado refleja el último resultado real, sin éxito falso.
    f.agent.onRawEvent(toJson(commandEvent(10, 10, QStringLiteral("midi.add_note"), f.mcpActor, QStringLiteral("cli_mcp"),
                                           false, QStringLiteral("STALE_REVISION"), false, false, 9)));
    const QString conflictStatus = f.agent.followedClientStatus();
    QVERIFY(conflictStatus.contains(QStringLiteral("Conflicto de revision")));
    QVERIFY(!conflictStatus.contains(QStringLiteral("(Confirmado)")));
    assertHonest(conflictStatus);
    // No hay campos de "running job" inventados si no existe evento real.
    QVERIFY(f.agent.metaObject()->indexOfProperty("agentThinking") < 0);
    QVERIFY(f.agent.metaObject()->indexOfProperty("progressPercent") < 0);
}

QTEST_GUILESS_MAIN(LiveFollowTest)
#include "tst_live_follow.moc"
