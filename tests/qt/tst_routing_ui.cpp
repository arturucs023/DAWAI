// Fase 2B.5 - Pruebas Qt/QML del Routing Grid: RoutingController (snapshot,
// comandos, seleccion, validacion), GraphCanvas/Scene Graph, Routing Grid en
// el shell real, Live Follow con EditorTarget::RoutingGrid (pausa/reanudar,
// highlights), resoluciones/DPI y ausencia de telemetria simulada sin motor.
#include <QtTest>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSignalSpy>

#include "json/Json.hpp"
#include "ui/app/AgentActivityController.hpp"
#include "ui/app/AppController.hpp"
#include "ui/app/ProjectController.hpp"
#include "ui/app/RoutingController.hpp"
#include "ui/app/SemanticNavigation.hpp"
#include "ui/app/StudioResources.hpp"

using namespace daw::ui;
namespace json = daw::json;

namespace {

bool waitFor(const std::function<bool()>& pred, int timeoutMs = 6000) {
    QElapsedTimer t;
    t.start();
    while (!pred() && t.elapsed() < timeoutMs) QTest::qWait(5);
    return pred();
}

BridgeReply callP(DispatcherClient& client, const QString& command, const json::Value& params, int timeoutMs = 5000) {
    BridgeReply reply;
    bool done = false;
    RequestOptions opts;
    opts.priority = RequestPriority::Interactive;
    client.request(command, params, opts, [&](const BridgeReply& r) {
        reply = r;
        done = true;
    });
    if (!waitFor([&]() { return done; }, timeoutMs)) {
        reply = BridgeReply{};
        reply.ok = false;
        reply.errorCode = QStringLiteral("TEST_TIMEOUT");
        reply.errorMessage = QStringLiteral("timeout esperando respuesta");
    }
    return reply;
}

QByteArray routingChangeSet(qint64 seq, qint64 revision, const QString& opId, const QString& kind,
                            const QString& routingId, const QString& cmd = QStringLiteral("routing.connect")) {
    QJsonObject data{{"id", routingId}, {"source", "track.2"}, {"target", "bus.3"}, {"kind", "send"},
                     {"gainDb", -3.0}, {"enabled", true}, {"sendMode", "post_fader"}};
    QJsonObject change{{"topic", "routing"}, {"entity", "routing_connection"}, {"kind", kind},
                       {"routingId", routingId}, {"opId", opId}, {"data", data}};
    QJsonObject cs{{"revision", revision}, {"actor", "client:cli_ext1"}, {"clientId", "cli_ext1"},
                   {"opId", opId}, {"command", cmd}, {"requiresRefresh", false},
                   {"changes", QJsonArray{change}}};
    QJsonObject ev{{"type", "changeset"}, {"seq", seq}, {"revision", revision},
                   {"actor", "client:cli_ext1"}, {"clientId", "cli_ext1"}, {"opId", opId},
                   {"command", cmd}, {"changeSet", cs}};
    return QJsonDocument(ev).toJson(QJsonDocument::Compact);
}

} // namespace

class RoutingUiTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
        daw::ui::registerStudioFonts();
    }

    void routingGridSurfaceLoadsAndSynchronizes();
    void liveFollowRoutesNavigationPauseResumeAndHighlights();
    void routingGridResolutionsAndNoFakeMeters();
};

void RoutingUiTest::routingGridSurfaceLoadsAndSynchronizes() {
    AppController controller;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("app"), &controller);
    DispatcherClient::StartOptions opts;
    opts.audio = false;
    opts.previewAudio = false;
    controller.start(opts);
    QTRY_VERIFY_WITH_TIMEOUT(controller.client()->ready(), 6000);
    engine.loadFromModule("Dawai.Studio", "Main");
    QVERIFY2(!engine.rootObjects().isEmpty(), "Main.qml no produjo raiz");
    QObject* root = engine.rootObjects().constFirst();
    QVERIFY(root != nullptr);

    auto* routing = controller.routing();
    auto* agent = controller.agentActivity();
    QVERIFY(routing != nullptr && agent != nullptr);
    QCOMPARE(editorTargetAvailable(EditorTarget::RoutingGrid), true);

    agent->openEditor(QStringLiteral("routing_grid"));
    QTRY_COMPARE_WITH_TIMEOUT(agent->activeEditor(), QStringLiteral("routing_grid"), 2000);
    QObject* surface = root->findChild<QObject*>(QStringLiteral("routingGridSurface"));
    QVERIFY2(surface != nullptr, "RoutingGridSurface en el shell");
    auto* surfaceItem = qobject_cast<QQuickItem*>(surface);
    QVERIFY(surfaceItem != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(surfaceItem->isVisible(), 2000);

    // GraphCanvas/Scene Graph item instanciado y visible.
    QObject* graph = root->findChild<QObject*>(QStringLiteral("routingGraphCanvas"));
    QVERIFY2(graph != nullptr, "GraphCanvasItem presente");
    auto* graphItem = qobject_cast<QQuickItem*>(graph);
    QVERIFY(graphItem != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(graphItem->width() > 80 && graphItem->height() > 80, 2000);
    QVERIFY(waitFor([&]() { return routing->nodeCount() == 1; }, 4000));
    QCOMPARE(routing->nodeCount(), 1);
    QCOMPARE(routing->connections().size(), 0);
    QVERIFY(routing->valid());

    // Sin motor en vivo no se simulan niveles.
    QCOMPARE(routing->levelsAvailable(), false);
    const QVariantMap lvl0 = routing->levelForNode(QStringLiteral("master"));
    QCOMPARE(lvl0.value(QStringLiteral("available")).toBool(), false);
    QVERIFY(!lvl0.value(QStringLiteral("reason")).toString().isEmpty());

    // Crear pista via ProjectController y refrescar routing (modo standalone).
    controller.project()->createTrack(QStringLiteral("midi"), QStringLiteral("Lead"));
    QVERIFY(waitFor([&]() { return controller.project()->trackCount() == 1; }, 5000));
    const qint64 trackId = controller.project()->tracks()->rows().isEmpty() ? 0 : controller.project()->tracks()->rows().at(0).id;
    QVERIFY(trackId > 0);
    const QString trackNode = QStringLiteral("track.") + QString::number(trackId);
    routing->refresh();
    QVERIFY(waitFor([&]() { return routing->nodeCount() == 2; }, 5000));
    QCOMPARE(routing->connections().size(), 1);

    // Crear bus desde RoutingController (comando routing.create_bus real).
    routing->createBus(QStringLiteral("BusA"));
    QVERIFY(waitFor([&]() { return routing->nodeCount() == 3 && routing->connectionCount() == 2; }, 5000));
    const QVariantMap busInfo = routing->nodes().size() == 3 ? [&]() {
        for (const QVariant& v : routing->nodes()) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("kind")).toString() == QStringLiteral("bus")) return m;
        }
        return QVariantMap{};
    }() : QVariantMap{};
    QVERIFY(!busInfo.isEmpty());
    const QString busNode = busInfo.value(QStringLiteral("id")).toString();
    QVERIFY(busNode.startsWith(QStringLiteral("bus.")));
    QVERIFY(waitFor([&]() { return controller.project()->trackCount() == 2; }, 5000));

    // Conectar send pre-fader y verificar estado autoritativo reflejado.
    QCOMPARE(routing->compatibility(trackNode, busNode, QStringLiteral("send")).value(QStringLiteral("ok")).toBool(), true);
    routing->connectNodes(trackNode, busNode, QStringLiteral("send"), QStringLiteral("pre_fader"), -3.0, 0, false, QString());
    QVERIFY(waitFor([&]() { return routing->connectionCount() == 3; }, 5000));
    QVariantMap sendEdge;
    for (const QVariant& v : routing->connections()) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("type")).toString() == QStringLiteral("send")) sendEdge = m;
    }
    QVERIFY(!sendEdge.isEmpty());
    QCOMPARE(sendEdge.value(QStringLiteral("source")).toString(), trackNode);
    QCOMPARE(sendEdge.value(QStringLiteral("target")).toString(), busNode);
    QCOMPARE(sendEdge.value(QStringLiteral("sendMode")).toString(), QStringLiteral("pre_fader"));
    QVERIFY(qAbs(sendEdge.value(QStringLiteral("gainDb")).toDouble() + 3.0) < 1e-6);

    // Seleccion y datos del inspector.
    routing->selectNode(trackNode);
    QCOMPARE(routing->selectedNodeId(), trackNode);
    QCOMPARE(routing->selectedNodeInfo().value(QStringLiteral("id")).toString(), trackNode);
    QVERIFY(routing->selectedNodeInfo().value(QStringLiteral("outgoing")).toStringList().size() >= 2);
    routing->selectConnection(sendEdge.value(QStringLiteral("id")).toString());
    QCOMPARE(routing->selectedConnectionId(), sendEdge.value(QStringLiteral("id")).toString());
    QVERIFY(!routing->selectedConnectionInfo().isEmpty());
    QVERIFY(routing->selectedConnectionInfo().value(QStringLiteral("sourceName")).toString().contains(QStringLiteral("Lead")));

    // Compatibilidad local para feedback visual.
    QCOMPARE(routing->compatibility(trackNode, trackNode, QStringLiteral("direct")).value(QStringLiteral("code")).toString(),
             QStringLiteral("ROUTING_SELF_CONNECTION"));
    QCOMPARE(routing->compatibility(trackNode, busNode, QStringLiteral("send")).value(QStringLiteral("code")).toString(),
             QStringLiteral("ROUTING_DUPLICATE_CONNECTION"));
    QCOMPARE(routing->compatibility(trackNode, QStringLiteral("master"), QStringLiteral("send")).value(QStringLiteral("code")).toString(),
             QStringLiteral("ROUTING_INVALID_TARGET"));

    // Comando invalido: error estructurado llega a actionFinished sin mutar.
    QSignalSpy actionSpy(routing, &RoutingController::actionFinished);
    routing->connectNodes(trackNode, trackNode, QStringLiteral("direct"), QStringLiteral("post_fader"), 0.0, 0, false, QString());
    QVERIFY(waitFor([&]() { return actionSpy.count() > 0; }, 4000));
    const QList<QVariant> args = actionSpy.takeFirst();
    QCOMPARE(args.at(0).toBool(), false);
    QCOMPARE(args.at(1).toString(), QStringLiteral("ROUTING_SELF_CONNECTION"));
    QVERIFY(args.at(2).toString().contains(QStringLiteral("ciclo")) ||
            args.at(2).toString().contains(QStringLiteral("consigo")) ||
            !args.at(2).toString().isEmpty());
    QCOMPARE(routing->connectionCount(), 3);
    QVERIFY(routing->valid());

    // Metadato visual (routing.update_node_metadata) actualiza posicion.
    routing->moveNode(trackNode, 260.0, 175.0);
    QVERIFY(waitFor([&]() { return qAbs(routing->nodeInfo(trackNode).value(QStringLiteral("x")).toDouble() - 260.0) < 1e-6; }, 5000));

    // GraphCanvas: zoom/fit, culling/busqueda y focusing.
    QVERIFY(QMetaObject::invokeMethod(graph, "fitAll"));
    QTRY_VERIFY_WITH_TIMEOUT(graph->property("viewRevision").toInt() > 0, 1000);
    QStringList visible;
    QVERIFY(QMetaObject::invokeMethod(graph, "visibleNodeIds", Q_RETURN_ARG(QStringList, visible)));
    QVERIFY(!visible.isEmpty());
    bool invokedFocus = false;
    QVERIFY(QMetaObject::invokeMethod(graph, "focusSearch", Q_RETURN_ARG(bool, invokedFocus), Q_ARG(QString, QStringLiteral("BusA"))));
    QVERIFY(invokedFocus);
    QTRY_COMPARE_WITH_TIMEOUT(graph->property("searchMatchCount").toInt(), 1, 1500);
    QVERIFY(QMetaObject::invokeMethod(graph, "visibleNodeIds", Q_RETURN_ARG(QStringList, visible)));
    QCOMPARE(visible.size(), 1);
    QCOMPARE(visible.first(), busNode);
    QVERIFY(QMetaObject::invokeMethod(graph, "focusSearch", Q_RETURN_ARG(bool, invokedFocus), Q_ARG(QString, QString())));
    QTRY_COMPARE_WITH_TIMEOUT(graph->property("searchMatchCount").toInt(), 3, 1500);

    // Inspector QML refleja la seleccion actual.
    routing->selectNode(trackNode);
    QTRY_COMPARE_WITH_TIMEOUT(surface->property("hasNodeSel").toBool(), true, 1500);
    QCOMPARE(surface->property("selNode").toMap().value(QStringLiteral("id")).toString(), trackNode);
}

void RoutingUiTest::liveFollowRoutesNavigationPauseResumeAndHighlights() {
    AppController controller;
    DispatcherClient::StartOptions opts;
    opts.audio = false;
    opts.previewAudio = false;
    controller.start(opts);
    QTRY_VERIFY_WITH_TIMEOUT(controller.client()->ready(), 6000);
    auto* agent = controller.agentActivity();
    auto* project = controller.project();
    QVERIFY(agent && project);
    agent->setLocalIdentity(QStringLiteral("client:cli_local"), QStringLiteral("cli_local"), QStringLiteral("owner"));
    agent->setCoalesceWindowMs(0);
    agent->setFollowMode(QStringLiteral("live_follow"));
    agent->setFollowSurface(QStringLiteral("main_editor"));
    agent->openEditor(QStringLiteral("arrangement"));
    agent->followClient(QStringLiteral("client:cli_ext1"));
    QCOMPARE(agent->selectedClientActor(), QStringLiteral("client:cli_ext1"));
    QCOMPARE(agent->followMode(), QStringLiteral("live_follow"));
    QCOMPARE(agent->followSurface(), QStringLiteral("main_editor"));
    QCOMPARE(agent->activeEditor(), QStringLiteral("arrangement"));
    const qint64 appliedBefore = agent->navigationAppliedCount();
    const qint64 suppressedBefore = agent->navigationSuppressedCount();

    // ChangeSet externo de routing -> Live Follow cambia a Routing Grid y resalta.
    project->applyChangeSetBytes(routingChangeSet(1, 1, QStringLiteral("op_r1"), QStringLiteral("created"),
                                                  QStringLiteral("route.1")));
    QTRY_COMPARE_WITH_TIMEOUT(agent->activeEditor(), QStringLiteral("routing_grid"), 2000);
    QCOMPARE(agent->followContext().value(QStringLiteral("target")).toString(), QStringLiteral("routing_grid"));
    QCOMPARE(agent->followContext().value(QStringLiteral("routingId")).toString(), QStringLiteral("route.1"));
    QCOMPARE(agent->followContext().value(QStringLiteral("routingEntityType")).toString(), QStringLiteral("routing_connection"));
    QVERIFY(agent->navigationAppliedCount() > appliedBefore);
    QVERIFY(agent->activity()->count() >= 1);
    const ActivityGroup& latest = agent->activity()->groups().last();
    QCOMPARE(activityKindKey(latest.kind), QStringLiteral("routing"));
    QCOMPARE(latest.kind, ActivityKind::Routing);
    QVERIFY(agent->highlightForRouting(QStringLiteral("routing_connection"), QStringLiteral("route.1"))
                .value(QStringLiteral("found")).toBool());
    QCOMPARE(agent->activityKindFilterKeys().contains(QStringLiteral("routing")), true);

    // Pausa manual: los ChangeSets siguen registrando actividad pero no navegan
    // ni actualizan contexto/highlights.
    agent->suspendFollow();
    QVERIFY(agent->suspended());
    const qint64 appliedPaused = agent->navigationAppliedCount();
    const qint64 suppressedPaused = agent->navigationSuppressedCount();
    project->applyChangeSetBytes(routingChangeSet(2, 2, QStringLiteral("op_r2"), QStringLiteral("updated"),
                                                  QStringLiteral("route.2")));
    QTRY_VERIFY_WITH_TIMEOUT(agent->activity()->count() >= 2, 2000);
    QCOMPARE(agent->activeEditor(), QStringLiteral("routing_grid"));
    QCOMPARE(agent->followContext().value(QStringLiteral("routingId")).toString(), QStringLiteral("route.1"));
    QCOMPARE(agent->navigationAppliedCount(), appliedPaused);
    QVERIFY(agent->navigationSuppressedCount() > suppressedPaused);
    QCOMPARE(agent->highlightForRouting(QStringLiteral("routing_connection"), QStringLiteral("route.2"))
                 .value(QStringLiteral("found")).toBool(), false);

    // Reanudar: siguiente cambio vuelve a navegar y actualizar contexto.
    agent->resumeFollow();
    QVERIFY(!agent->suspended());
    const qint64 appliedResumed = agent->navigationAppliedCount();
    project->applyChangeSetBytes(routingChangeSet(3, 3, QStringLiteral("op_r3"), QStringLiteral("created"),
                                                  QStringLiteral("route.3")));
    QTRY_VERIFY_WITH_TIMEOUT(agent->followContext().value(QStringLiteral("routingId")).toString() == QStringLiteral("route.3"), 2000);
    QVERIFY(agent->navigationAppliedCount() > appliedResumed);
    QVERIFY(agent->highlightForRouting(QStringLiteral("routing_connection"), QStringLiteral("route.3"))
                .value(QStringLiteral("found")).toBool());
    (void)suppressedBefore;
}

void RoutingUiTest::routingGridResolutionsAndNoFakeMeters() {
    AppController controller;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("app"), &controller);
    DispatcherClient::StartOptions opts;
    opts.audio = false;
    opts.previewAudio = false;
    controller.start(opts);
    QTRY_VERIFY_WITH_TIMEOUT(controller.client()->ready(), 6000);
    controller.agentActivity()->openEditor(QStringLiteral("routing_grid"));
    engine.loadFromModule("Dawai.Studio", "Main");
    QVERIFY(!engine.rootObjects().isEmpty());
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
    QVERIFY(window != nullptr);
    QObject* graph = window->findChild<QObject*>(QStringLiteral("routingGraphCanvas"));
    QVERIFY(graph != nullptr);
    auto* graphItem = qobject_cast<QQuickItem*>(graph);
    QVERIFY(graphItem != nullptr);
    auto* routing = controller.routing();
    QVERIFY(routing != nullptr);
    QVERIFY(waitFor([&]() { return routing->nodeCount() >= 1; }, 4000));

    const QList<QSize> sizes = {QSize(1280, 720), QSize(1920, 1080), QSize(2560, 1440)};
    for (const QSize& sz : sizes) {
        window->resize(sz);
        QTRY_COMPARE_WITH_TIMEOUT(window->width(), sz.width(), 2000);
        QTRY_COMPARE_WITH_TIMEOUT(window->height(), sz.height(), 2000);
        QCoreApplication::processEvents();
        QTest::qWait(40);
        QVERIFY2(graphItem->width() > 100 && graphItem->height() > 100,
                 qPrintable(QStringLiteral("canvas太小 en %1x%2: %3x%4")
                                .arg(sz.width()).arg(sz.height()).arg(graphItem->width()).arg(graphItem->height())));
        QVERIFY(QMetaObject::invokeMethod(graph, "fitAll"));
        QCoreApplication::processEvents();
        qreal masterX = -1, masterY = -1;
        QVERIFY(QMetaObject::invokeMethod(graph, "nodeScreenX", Q_RETURN_ARG(qreal, masterX), Q_ARG(QString, QStringLiteral("master"))));
        QVERIFY(QMetaObject::invokeMethod(graph, "nodeScreenY", Q_RETURN_ARG(qreal, masterY), Q_ARG(QString, QStringLiteral("master"))));
        QVERIFY(masterX > -500 && masterX < graphItem->width() + 500);
        QVERIFY(masterY > -500 && masterY < graphItem->height() + 500);
    }
    // Sin motor de audio no hay telemetria ni medidores simulados.
    QCOMPARE(routing->levelsAvailable(), false);
    QCOMPARE(routing->levelForNode(QStringLiteral("master")).value(QStringLiteral("available")).toBool(), false);
    engine.quit();
}

QTEST_MAIN(RoutingUiTest)
#include "tst_routing_ui.moc"
