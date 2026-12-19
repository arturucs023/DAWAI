// Fase 2B.6 - Pruebas Qt/QML del FX Grid: FxGridController, GraphCanvas/Scene
// Graph reutilizado, editor FxGridSurface en el shell real (libreria, canvas,
// inspector, macros, telemetria honesta), Live Follow con EditorTarget::FxGrid
// y resoluciones.
#include <QtTest>
#include <QCoreApplication>
#include <QDir>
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
#include <QTemporaryDir>

#include "json/Json.hpp"
#include "ui/bridge/DispatcherClient.hpp"
#include "ui/app/AgentActivityController.hpp"
#include "ui/app/AppController.hpp"
#include "ui/app/FxGridController.hpp"
#include "ui/app/ProjectController.hpp"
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

QByteArray fxGridChangeSet(qint64 seq, qint64 revision, const QString& opId, const QString& kind,
                           const QString& nodeId, const QString& cmd = QStringLiteral("fxgrid.add_node")) {
    QJsonObject data{{"nodeId", nodeId}, {"typeId", "fx.gain"}, {"typeVersion", 1}, {"bypass", false}};
    QJsonObject change{{"topic", "fxgrid"}, {"entity", "fxgrid_node"}, {"kind", kind},
                       {"instanceId", "fxgrid.1"}, {"fxgridId", nodeId},
                       {"fxgridEntityType", "fxgrid_node"}, {"nodeId", nodeId}, {"data", data}};
    QJsonObject cs{{"revision", revision}, {"actor", "client:cli_ext1"}, {"clientId", "cli_ext1"},
                   {"opId", opId}, {"command", cmd}, {"requiresRefresh", false},
                   {"changes", QJsonArray{change}}};
    QJsonObject ev{{"type", "changeset"}, {"seq", seq}, {"revision", revision},
                   {"actor", "client:cli_ext1"}, {"clientId", "cli_ext1"}, {"opId", opId},
                   {"command", cmd}, {"changeSet", cs}};
    return QJsonDocument(ev).toJson(QJsonDocument::Compact);
}
} // namespace

class FxGridUiTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
        daw::ui::registerStudioFonts();
    }
    void editorSurfaceLoadsAndEditsRealGraph();
    void liveFollowFxGridNavigatesPausesAndHighlights();
    void resolutionsAndHonestTelemetry();
    void presetsAndMacrosFromController();
};

void FxGridUiTest::editorSurfaceLoadsAndEditsRealGraph() {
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

    auto* fx = controller.fxGrid();
    auto* agent = controller.agentActivity();
    QVERIFY(fx != nullptr && agent != nullptr);
    QCOMPARE(editorTargetAvailable(EditorTarget::FxGrid), true);
    QCOMPARE(editorTargetKey(EditorTarget::FxGrid), QStringLiteral("fx_grid"));

    agent->openEditor(QStringLiteral("fx_grid"));
    QTRY_COMPARE_WITH_TIMEOUT(agent->activeEditor(), QStringLiteral("fx_grid"), 2000);
    QObject* surface = root->findChild<QObject*>(QStringLiteral("fxGridSurface"));
    QVERIFY2(surface != nullptr, "FxGridSurface en el shell");
    auto* surfaceItem = qobject_cast<QQuickItem*>(surface);
    QVERIFY(surfaceItem != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(surfaceItem->isVisible(), 2000);
    QVERIFY(root->findChild<QObject*>(QStringLiteral("fxGridLibrary")) != nullptr);
    QVERIFY(root->findChild<QObject*>(QStringLiteral("fxGridInspector")) != nullptr);
    QObject* graph = root->findChild<QObject*>(QStringLiteral("fxGridGraphCanvas"));
    QVERIFY2(graph != nullptr, "GraphCanvasItem reutilizado para FX Grid");
    auto* graphItem = qobject_cast<QQuickItem*>(graph);
    QVERIFY(graphItem != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(graphItem->width() > 120 && graphItem->height() > 120, 2500);

    // Sin instancias: estado honesto y biblioteca poblada por catalogo real.
    QVERIFY(waitFor([&]() { return fx->nodeTypes().size() >= 55; }, 5000));
    QVERIFY(fx->nodeCategories().size() >= 5);
    QCOMPARE(fx->levelsAvailable(), false);
    QCOMPARE(fx->levelForNode(QStringLiteral("in")).value(QStringLiteral("available")).toBool(), false);

    // Crear pista y dispositivo FX Grid insertado real.
    controller.project()->createTrack(QStringLiteral("midi"), QStringLiteral("Lead"));
    QVERIFY(waitFor([&]() { return controller.project()->trackCount() == 1; }, 5000));
    const qint64 trackId = controller.project()->tracks()->rows().at(0).id;
    fx->setViewActive(true);
    fx->createInstance(trackId, QStringLiteral("Lead FX"));
    QVERIFY(waitFor([&]() { return fx->instances().size() == 1 && !fx->currentInstanceId().isEmpty(); }, 6000));
    fx->refresh();
    QVERIFY(waitFor([&]() { return fx->nodeCount() == 2 && fx->connectionCount() == 1; }, 6000));
    QCOMPARE(fx->currentInstanceName(), QStringLiteral("Lead FX"));
    QVERIFY(fx->valid());
    QCOMPARE(fx->selectedNodeId(), QString());

    // Editar grafo real por comandos fxgrid.* via controlador.
    fx->disconnectConnection(QStringLiteral("route.in.out"));
    QVERIFY(waitFor([&]() { return fx->connectionCount() == 0; }, 5000));
    fx->addNodeFromLibrary(QStringLiteral("fx.gain"), 420, 220);
    QVERIFY(waitFor([&]() { return fx->nodeCount() == 3; }, 5000));
    QString gainId;
    for (const auto& nv : fx->nodes()) {
        const QVariantMap nm = nv.toMap();
        if (nm.value(QStringLiteral("typeId")).toString() == QStringLiteral("fx.gain"))
            gainId = nm.value(QStringLiteral("id")).toString();
    }
    QVERIFY(!gainId.isEmpty());
    fx->connectPorts(QStringLiteral("in"), QStringLiteral("out"), gainId, QStringLiteral("in"));
    QVERIFY(waitFor([&]() { return fx->connectionCount() == 1; }, 5000));
    fx->connectPorts(gainId, QStringLiteral("out"), QStringLiteral("out"), QStringLiteral("in"));
    QVERIFY(waitFor([&]() { return fx->connectionCount() == 2; }, 5000));
    QCOMPARE(fx->compatibility(QStringLiteral("in"), QStringLiteral("out"), QString()).value(QStringLiteral("ok")).toBool(), false);

    // Seleccion + parametro hot + inspector QML.
    fx->selectNode(gainId);
    QCOMPARE(fx->selectedNodeId(), gainId);
    QVERIFY(!fx->selectedNodeInfo().isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(surface->property("hasNodeSel").toBool(), true, 2000);
    QCOMPARE(surface->property("selNode").toMap().value(QStringLiteral("id")).toString(), gainId);
    fx->setParameter(gainId, QStringLiteral("gainDb"), -6.0);
    QVERIFY(waitFor([&]() { return fx->parameterInfo(gainId, QStringLiteral("gainDb"))
                                       .value(QStringLiteral("real")).toDouble() < -5.9; }, 5000));
    QVERIFY(qAbs(fx->parameterInfo(gainId, QStringLiteral("gainDb")).value(QStringLiteral("real")).toDouble() + 6.0) < 1e-6);

    // Bypass de nodo y de dispositivo.
    fx->setNodeBypass(gainId, true);
    QVERIFY(waitFor([&]() { return fx->nodeInfo(gainId).value(QStringLiteral("bypass")).toBool(); }, 5000));
    fx->setNodeBypass(gainId, false);
    QVERIFY(waitFor([&]() { return !fx->nodeInfo(gainId).value(QStringLiteral("bypass")).toBool(); }, 5000));
    fx->setBypass(true);
    QVERIFY(waitFor([&]() { return fx->currentBypass(); }, 5000));
    QVERIFY(waitFor([&]() { return fx->outputLatencySamples() == 0; }, 5000));
    fx->setBypass(false);
    QVERIFY(waitFor([&]() { return !fx->currentBypass(); }, 5000));

    // Error estructurado llega a actionFinished (puerto inexistente).
    QSignalSpy actionSpy(fx, &FxGridController::actionFinished);
    fx->connectPorts(QStringLiteral("in"), QStringLiteral("nope"), QStringLiteral("out"), QStringLiteral("in"));
    QVERIFY(waitFor([&]() { return actionSpy.count() > 0; }, 5000));
    const QList<QVariant> args = actionSpy.takeFirst();
    QCOMPARE(args.at(0).toBool(), false);
    QVERIFY(!args.at(1).toString().isEmpty());
    QVERIFY(!args.at(2).toString().isEmpty());

    // GraphCanvas: fit/zoom/busqueda real sobre nodos FX.
    QVERIFY(QMetaObject::invokeMethod(graph, "fitAll"));
    QTRY_VERIFY_WITH_TIMEOUT(graph->property("viewRevision").toInt() > 0, 1000);
    QStringList visible;
    QVERIFY(QMetaObject::invokeMethod(graph, "visibleNodeIds", Q_RETURN_ARG(QStringList, visible)));
    QCOMPARE(visible.size(), 3);
    bool invokedFocus = false;
    QVERIFY(QMetaObject::invokeMethod(graph, "focusSearch", Q_RETURN_ARG(bool, invokedFocus),
                                      Q_ARG(QString, QStringLiteral("Audio Output"))));
    QVERIFY(invokedFocus);
    QTRY_COMPARE_WITH_TIMEOUT(graph->property("searchMatchCount").toInt(), 1, 2000);
    QVERIFY(QMetaObject::invokeMethod(graph, "focusSearch", Q_RETURN_ARG(bool, invokedFocus), Q_ARG(QString, QString())));
    QTRY_COMPARE_WITH_TIMEOUT(graph->property("searchMatchCount").toInt(), 3, 2000);
    qreal nx = -9999, ny = -9999;
    QVERIFY(QMetaObject::invokeMethod(graph, "nodeScreenX", Q_RETURN_ARG(qreal, nx), Q_ARG(QString, gainId)));
    QVERIFY(QMetaObject::invokeMethod(graph, "nodeScreenY", Q_RETURN_ARG(qreal, ny), Q_ARG(QString, gainId)));
    QVERIFY(nx > -2000 && ny > -2000);

    // Telemetria honesta sin motor: nivel no disponible con razon.
    QCOMPARE(fx->levelsAvailable(), false);
    const QVariantMap lv = fx->levelForNode(gainId);
    QCOMPARE(lv.value(QStringLiteral("available")).toBool(), false);
    QVERIFY(!lv.value(QStringLiteral("reason")).toString().isEmpty());
    QVERIFY(fx->engineSummary().contains(QStringLiteral("Sin motor")) ||
            fx->engineSummary().contains(QStringLiteral("no consultado")));
    engine.quit();
}

void FxGridUiTest::liveFollowFxGridNavigatesPausesAndHighlights() {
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
    const qint64 appliedBefore = agent->navigationAppliedCount();

    // ChangeSet externo fxgrid -> navega a FX Grid y resalta el nodo.
    project->applyChangeSetBytes(fxGridChangeSet(1, 1, QStringLiteral("op_fx1"), QStringLiteral("created"),
                                                 QStringLiteral("n1")));
    QTRY_COMPARE_WITH_TIMEOUT(agent->activeEditor(), QStringLiteral("fx_grid"), 2500);
    QCOMPARE(agent->followContext().value(QStringLiteral("target")).toString(), QStringLiteral("fx_grid"));
    QCOMPARE(agent->followContext().value(QStringLiteral("fxGridId")).toString(), QStringLiteral("n1"));
    QCOMPARE(agent->followContext().value(QStringLiteral("fxGridEntityType")).toString(), QStringLiteral("fxgrid_node"));
    QVERIFY(agent->navigationAppliedCount() > appliedBefore);
    QVERIFY(agent->activity()->count() >= 1);
    const ActivityGroup& latest = agent->activity()->groups().last();
    QCOMPARE(latest.kind, ActivityKind::FxGrid);
    QCOMPARE(activityKindKey(latest.kind), QStringLiteral("fxgrid"));
    QVERIFY(agent->highlightForFxGrid(QStringLiteral("fxgrid_node"), QStringLiteral("n1"))
                .value(QStringLiteral("found")).toBool());
    QCOMPARE(agent->activityKindFilterKeys().contains(QStringLiteral("fxgrid")), true);

    // Pausa visual: registra actividad pero no navega ni actualiza contexto.
    agent->suspendFollow();
    const qint64 appliedPaused = agent->navigationAppliedCount();
    const qint64 suppressedPaused = agent->navigationSuppressedCount();
    project->applyChangeSetBytes(fxGridChangeSet(2, 2, QStringLiteral("op_fx2"), QStringLiteral("updated"),
                                                 QStringLiteral("n2"), QStringLiteral("fxgrid.set_parameter")));
    QTRY_VERIFY_WITH_TIMEOUT(agent->activity()->count() >= 2, 2500);
    QCOMPARE(agent->activeEditor(), QStringLiteral("fx_grid"));
    QCOMPARE(agent->followContext().value(QStringLiteral("fxGridId")).toString(), QStringLiteral("n1"));
    QCOMPARE(agent->navigationAppliedCount(), appliedPaused);
    QVERIFY(agent->navigationSuppressedCount() > suppressedPaused);
    QCOMPARE(agent->highlightForFxGrid(QStringLiteral("fxgrid_node"), QStringLiteral("n2"))
                 .value(QStringLiteral("found")).toBool(), false);

    // Reanudar: siguiente cambio navega de nuevo.
    agent->resumeFollow();
    const qint64 appliedResumed = agent->navigationAppliedCount();
    project->applyChangeSetBytes(fxGridChangeSet(3, 3, QStringLiteral("op_fx3"), QStringLiteral("created"),
                                                 QStringLiteral("n3")));
    QTRY_VERIFY_WITH_TIMEOUT(agent->followContext().value(QStringLiteral("fxGridId")).toString() ==
                                 QStringLiteral("n3"), 2500);
    QVERIFY(agent->navigationAppliedCount() > appliedResumed);
    QVERIFY(agent->highlightForFxGrid(QStringLiteral("fxgrid_node"), QStringLiteral("n3"))
                .value(QStringLiteral("found")).toBool());
}

void FxGridUiTest::resolutionsAndHonestTelemetry() {
    AppController controller;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("app"), &controller);
    DispatcherClient::StartOptions opts;
    opts.audio = false;
    opts.previewAudio = false;
    controller.start(opts);
    QTRY_VERIFY_WITH_TIMEOUT(controller.client()->ready(), 6000);
    controller.agentActivity()->openEditor(QStringLiteral("fx_grid"));
    engine.loadFromModule("Dawai.Studio", "Main");
    QVERIFY(!engine.rootObjects().isEmpty());
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
    QVERIFY(window != nullptr);
    auto* fx = controller.fxGrid();
    controller.project()->createTrack(QStringLiteral("midi"), QStringLiteral("T"));
    QVERIFY(waitFor([&]() { return controller.project()->trackCount() == 1; }, 5000));
    fx->createInstance(controller.project()->tracks()->rows().at(0).id, QStringLiteral("Res FX"));
    QVERIFY(waitFor([&]() { return !fx->currentInstanceId().isEmpty(); }, 5000));
    QObject* graph = window->findChild<QObject*>(QStringLiteral("fxGridGraphCanvas"));
    QVERIFY(graph != nullptr);
    auto* graphItem = qobject_cast<QQuickItem*>(graph);
    QVERIFY(graphItem != nullptr);
    const QList<QSize> sizes = {QSize(1280, 720), QSize(1920, 1080), QSize(2560, 1440)};
    for (const QSize& sz : sizes) {
        window->resize(sz);
        QTRY_COMPARE_WITH_TIMEOUT(window->width(), sz.width(), 2000);
        QTRY_COMPARE_WITH_TIMEOUT(window->height(), sz.height(), 2000);
        QCoreApplication::processEvents();
        QTest::qWait(40);
        QVERIFY2(graphItem->width() > 100 && graphItem->height() > 100, "canvas FX visible");
        QVERIFY(QMetaObject::invokeMethod(graph, "fitAll"));
        QCoreApplication::processEvents();
    }
    QCOMPARE(fx->levelsAvailable(), false);
    QCOMPARE(fx->levelForNode(QStringLiteral("in")).value(QStringLiteral("available")).toBool(), false);
    engine.quit();
}

void FxGridUiTest::presetsAndMacrosFromController() {
    AppController controller;
    DispatcherClient::StartOptions opts;
    opts.audio = false;
    opts.previewAudio = false;
    controller.start(opts);
    QTRY_VERIFY_WITH_TIMEOUT(controller.client()->ready(), 6000);
    auto* fx = controller.fxGrid();
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    controller.authorizeDirectory(tmp.path());
    QTest::qWait(80);
    controller.project()->createTrack(QStringLiteral("midi"), QStringLiteral("MacroTrack"));
    QVERIFY(waitFor([&]() { return controller.project()->trackCount() == 1; }, 5000));
    fx->createInstance(controller.project()->tracks()->rows().at(0).id, QStringLiteral("Macro FX"));
    QVERIFY(waitFor([&]() { return !fx->currentInstanceId().isEmpty(); }, 5000));
    fx->refresh();
    QVERIFY(waitFor([&]() { return fx->nodeCount() == 2; }, 5000));
    fx->disconnectConnection(QStringLiteral("route.in.out"));
    QVERIFY(waitFor([&]() { return fx->connectionCount() == 0; }, 5000));
    fx->addNodeFromLibrary(QStringLiteral("fx.gain"), 380, 200);
    QVERIFY(waitFor([&]() { return fx->nodeCount() == 3; }, 5000));
    QString gainId;
    for (const auto& nv : fx->nodes())
        if (nv.toMap().value(QStringLiteral("typeId")).toString() == QStringLiteral("fx.gain"))
            gainId = nv.toMap().value(QStringLiteral("id")).toString();
    QVERIFY(!gainId.isEmpty());
    fx->connectPorts(QStringLiteral("in"), QStringLiteral("out"), gainId, QStringLiteral("in"));
    QVERIFY(waitFor([&]() { return fx->connectionCount() == 1; }, 5000));
    fx->connectPorts(gainId, QStringLiteral("out"), QStringLiteral("out"), QStringLiteral("in"));
    QVERIFY(waitFor([&]() { return fx->connectionCount() == 2; }, 5000));

    fx->createMacro(QStringLiteral("Level"));
    QVERIFY(waitFor([&]() { return fx->macros().size() == 1; }, 5000));
    const QString macroId = fx->macros().first().toMap().value(QStringLiteral("id")).toString();
    fx->renameMacro(macroId, QStringLiteral("Nivel"));
    QVERIFY(waitFor([&]() { return fx->macros().first().toMap().value(QStringLiteral("name")).toString() ==
                                   QStringLiteral("Nivel"); }, 5000));
    fx->mapMacro(macroId, gainId, QStringLiteral("gainDb"));
    QVERIFY(waitFor([&]() { return fx->macros().first().toMap().value(QStringLiteral("mappings")).toList().size() == 1; }, 5000));
    fx->setMacro(macroId, 0.5);
    QVERIFY(waitFor([&]() { return fx->macros().first().toMap().value(QStringLiteral("value")).toDouble() > 0.49; }, 5000));
    const double mappedReal = fx->parameterInfo(gainId, QStringLiteral("gainDb")).value(QStringLiteral("real")).toDouble();
    QVERIFY(mappedReal > -50.0 && mappedReal < 15.0);

    // Guardar/cargar preset real via Dispatcher (ruta permitida).
    const QString presetPath = QDir(tmp.path()).filePath(QStringLiteral("ui_gain.fxgrid.json"));
    QSignalSpy actionSpy(fx, &FxGridController::actionFinished);
    fx->savePreset(presetPath, QStringLiteral("preset.ui.gain"), QStringLiteral("UI Gain"), QString(), QStringLiteral("Test"), true);
    QVERIFY(waitFor([&]() { return QFile::exists(presetPath); }, 5000));
    QVERIFY(waitFor([&]() { return actionSpy.count() > 0; }, 5000));
    QVERIFY(actionSpy.takeFirst().at(0).toBool());
    QVERIFY(QFileInfo(presetPath).size() > 100);
    fx->setParameter(gainId, QStringLiteral("gainDb"), 0.0);
    QVERIFY(waitFor([&]() { return fx->parameterInfo(gainId, QStringLiteral("gainDb")).value(QStringLiteral("real")).toDouble() > -0.1; }, 5000));
    fx->loadPreset(presetPath);
    QVERIFY(waitFor([&]() { return fx->nodeCount() == 3 && fx->macros().size() == 1; }, 5000));

    // Modulacion real en el grafo: LFO -> gain.mod visible en el inspector.
    fx->addNodeFromLibrary(QStringLiteral("fx.lfo"), 180, 200);
    QVERIFY(waitFor([&]() { return fx->nodeCount() == 4; }, 5000));
    QString lfoId;
    for (const auto& nv : fx->nodes())
        if (nv.toMap().value(QStringLiteral("typeId")).toString() == QStringLiteral("fx.lfo"))
            lfoId = nv.toMap().value(QStringLiteral("id")).toString();
    QVERIFY(!lfoId.isEmpty());
    fx->connectPorts(lfoId, QStringLiteral("out"), gainId, QStringLiteral("mod"));
    QVERIFY(waitFor([&]() { return fx->connectionCount() == 3; }, 5000));
    QVERIFY(waitFor([&]() { return fx->modulationForNode(gainId).size() == 1; }, 5000));
    const QVariantMap modInfo = fx->modulationForNode(gainId).first().toMap();
    QCOMPARE(modInfo.value(QStringLiteral("source")).toString(), lfoId);
    QCOMPARE(modInfo.value(QStringLiteral("targetPort")).toString(), QStringLiteral("mod"));

    // Automatizacion real de proyecto: automation.create fxgridParam -> inspector.
    const qint64 effectId = fx->instances().isEmpty() ? 0
        : fx->instances().first().toMap().value(QStringLiteral("effectId")).toLongLong();
    QVERIFY(effectId > 0);
    daw::json::Value autoParams = daw::json::Value::object();
    autoParams.set("trackId", daw::json::Value::integer(controller.project()->tracks()->rows().at(0).id));
    autoParams.set("target", daw::json::Value::str("fxgridParam"));
    autoParams.set("effectId", daw::json::Value::integer(effectId));
    autoParams.set("key", daw::json::Value::str((gainId + QStringLiteral("/gainDb")).toStdString()));
    bool autoOk = false;
    QVERIFY(controller.client()->request(QStringLiteral("automation.create"), autoParams, RequestOptions{},
                                         [&autoOk](const BridgeReply& reply) { autoOk = reply.ok; }) > 0);
    QVERIFY(waitFor([&]() { return autoOk; }, 5000));
    fx->refresh();
    fx->refreshAutomation();
    QVERIFY(waitFor([&]() { return fx->automationForNode(gainId).size() == 1; }, 5000));
    const QVariantMap autoInfo = fx->automationForNode(gainId).first().toMap();
    QCOMPARE(autoInfo.value(QStringLiteral("target")).toString(), QStringLiteral("fxgridParam"));
    QCOMPARE(autoInfo.value(QStringLiteral("key")).toString(), gainId + QStringLiteral("/gainDb"));
    QCOMPARE(fx->automationForParameter(gainId, QStringLiteral("gainDb")).size(), 1);
}

QTEST_MAIN(FxGridUiTest)
#include "tst_fxgrid_ui.moc"
