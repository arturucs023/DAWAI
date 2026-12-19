// DAWAI Studio - punto de entrada de la interfaz Qt 6 / QML (Fase 2).
// Crea la raiz de composicion (AppController: DispatcherClient + ControlWorker
// en hilo de control + modelos/controladores + design system) y carga el
// modulo QML Dawai.Studio. No contiene logica musical ni toca el Dispatcher
// directamente: todo pasa por la capa de presentacion.
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMetaObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScreen>
#include <QString>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <cstdlib>
#include <vector>

#include "ui/app/AppController.hpp"
#include "ui/app/StudioResources.hpp"

#ifndef DAWAI_STUDIO_VERSION
#define DAWAI_STUDIO_VERSION "0.1.0"
#endif
#ifndef DAWAI_QT_BUILD_VERSION
#define DAWAI_QT_BUILD_VERSION "unknown"
#endif

namespace {

QString appVersion() { return QStringLiteral(DAWAI_STUDIO_VERSION); }
QString buildQtVersion() { return QStringLiteral(DAWAI_QT_BUILD_VERSION); }

void applyRuntimeInfo(QObject* root) {
    if (!root) return;
    root->setProperty("appVersion", appVersion());
    root->setProperty("qtVersion", QString::fromLatin1(qVersion()));
    root->setProperty("buildQtVersion", buildQtVersion());
    root->setProperty("buildArch", QStringLiteral("MSVC 2022 x64"));
}

void printHelp() {
    QTextStream out(stdout);
    out << "DAWAI Studio " << appVersion() << " - interfaz Qt 6 / QML (Fase 2/2B.2)\n"
        << "Uso: dawai-studio.exe [opciones] [proyecto.daw.json]\n"
        << "  --project <ruta>          Carga un proyecto .daw.json al iniciar (via dispatcher)\n"
        << "  --no-audio                Inicia el puente sin motor WASAPI (util en pruebas)\n"
        << "  --connect                 Conecta a una sesion compartida de dawai-core\n"
        << "  --daemon-pipe <nombre>    Named pipe del daemon (defecto: dawai-core)\n"
        << "  --daemon-token-file <ruta> Fichero del token de daemon (defecto LOCALAPPDATA/DAWAI)\n"
        << "  --session <id>            Sesion existente a la que adjuntarse\n"
        << "  --session-token-file <ruta> Fichero del token de sesion\n"
        << "  --resume-token-file <ruta>  Fichero de identidad logica reanudable (se crea/actualiza)\n"
        << "  --create-session [--session-name <n>]  Crea una sesion nueva (owner)\n"
        << "  --auto-start-daemon       Inicia dawai-core si el pipe no esta disponible\n"
        << "  --label <texto>           Etiqueta visible del cliente (defecto: dawai-studio)\n"
        << "  --profile <owner|editor|restricted>  Comprueba el perfil tras el attach\n"
        << "  --dev-gallery             Abre la galeria de componentes (solo desarrollo)\n"
        << "  --screenshot <png>        Captura la ventana real y sale\n"
        << "  --screenshot-delay <ms>   Espera antes de capturar (defecto 800)\n"
        << "  --window-size <WxH>       Tamano inicial (p.ej. 1920x1080; pantalla completa si coincide con el monitor)\n"
        << "  --validation-control <f>  Archivo JSON de control local SOLO para el arnes de demo/validacion (movido por el script de evidencia)\n"
        << "  --smoke-test              Verifica modulo QML y arranque del puente (sin audio) y sale\n"
        << "  --version                 Muestra version de la app y de Qt\n";
}

bool saveWindowShot(QQuickWindow* window, const QString& path) {
    if (!window) return false;
    const QString absolute = QFileInfo(path).absoluteFilePath();
    QDir().mkpath(QFileInfo(absolute).absolutePath());
    const QImage image = window->grabWindow();
    const bool ok = !image.isNull() && image.save(absolute);
    QTextStream out(stdout);
    out << (ok ? "SCREENSHOT OK " : "SCREENSHOT FAIL ") << absolute << " "
        << image.width() << "x" << image.height() << "\n";
    return ok;
}

} // namespace

int main(int argc, char* argv[]) {
    // Copiar los argumentos originales antes de construir QGuiApplication:
    // Qt consume opciones propias con un solo guion (p. ej. "-session <id>")
    // y muta argc/argv; nuestros flags "--session" deben llegar intactos.
    std::vector<QString> rawArgs;
    rawArgs.reserve(static_cast<size_t>(std::max(0, argc - 1)));
    for (int k = 1; k < argc; ++k) rawArgs.push_back(QString::fromLocal8Bit(argv[k]));
    const int rawArgc = static_cast<int>(rawArgs.size());
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    // El canvas Scene Graph de Routing Grid usa QSGGeometryNode; en Windows
    // sin backend RHI explicito Qt puede caer a software (que no dibuja nodos
    // personalizados). Preferir OpenGL RHI si el usuario no lo forzo.
    if (qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND") && qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QSG_RHI_BACKEND", "opengl");
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("DAWAI"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("dawai.local"));
    QCoreApplication::setApplicationName(QStringLiteral("DAWAI Studio"));
    QCoreApplication::setApplicationVersion(appVersion());

    bool smokeTest = false;
    bool galleryMode = false;
    bool noAudio = false;
    bool connectMode = false;
    bool createSession = false;
    bool autoStartDaemon = false;
    QString screenshotPath;
    int screenshotDelayMs = 800;
    int windowWidth = 0;
    int windowHeight = 0;
    QString projectPath;
    QString validationControlFile;
    QString daemonPipe = QStringLiteral("dawai-core");
    QString daemonTokenFile;
    QString sessionId;
    QString sessionTokenFile;
    QString resumeTokenFile;
    QString sessionName = QStringLiteral("Untitled Session");
    QString clientLabel = QStringLiteral("dawai-studio");
    QString expectedProfile;

    for (int i = 0; i < rawArgc; ++i) {
        const QString& arg = rawArgs[i];
        if (arg == QLatin1String("--version")) {
            QTextStream out(stdout);
            out << "DAWAI Studio " << appVersion() << " (Qt " << qVersion()
                << ", build Qt " << buildQtVersion() << ", MSVC 2022 x64)\n";
            return 0;
        }
        if (arg == QLatin1String("--help") || arg == QLatin1String("-h")) {
            printHelp();
            return 0;
        }
        if (arg == QLatin1String("--smoke-test")) smokeTest = true;
        else if (arg == QLatin1String("--dev-gallery") || arg == QLatin1String("--gallery")) galleryMode = true;
        else if (arg == QLatin1String("--no-audio")) noAudio = true;
        else if (arg == QLatin1String("--connect")) connectMode = true;
        else if (arg == QLatin1String("--create-session")) { connectMode = true; createSession = true; }
        else if (arg == QLatin1String("--auto-start-daemon")) autoStartDaemon = true;
        else if (arg == QLatin1String("--daemon-pipe") && i + 1 < rawArgc) daemonPipe = rawArgs[++i];
        else if (arg == QLatin1String("--daemon-token-file") && i + 1 < rawArgc) daemonTokenFile = rawArgs[++i];
        else if (arg == QLatin1String("--session") && i + 1 < rawArgc) { sessionId = rawArgs[++i]; connectMode = true; }
        else if (arg == QLatin1String("--session-token-file") && i + 1 < rawArgc) { sessionTokenFile = rawArgs[++i]; connectMode = true; }
        else if (arg == QLatin1String("--resume-token-file") && i + 1 < rawArgc) resumeTokenFile = rawArgs[++i];
        else if (arg == QLatin1String("--session-name") && i + 1 < rawArgc) sessionName = rawArgs[++i];
        else if (arg == QLatin1String("--label") && i + 1 < rawArgc) clientLabel = rawArgs[++i];
        else if (arg == QLatin1String("--profile") && i + 1 < rawArgc) expectedProfile = rawArgs[++i];
        else if (arg == QLatin1String("--screenshot") && i + 1 < rawArgc) screenshotPath = rawArgs[++i];
        else if (arg == QLatin1String("--screenshot-delay") && i + 1 < rawArgc) {
            bool okNum = false;
            const int v = rawArgs[++i].toInt(&okNum);
            if (okNum && v >= 0) screenshotDelayMs = v;
        }
        else if (arg == QLatin1String("--project") && i + 1 < rawArgc) projectPath = rawArgs[++i];
        else if (arg == QLatin1String("--validation-control") && i + 1 < rawArgc) validationControlFile = rawArgs[++i];
        else if (arg == QLatin1String("--window-size") && i + 1 < rawArgc) {
            const QString spec = rawArgs[++i].toLower();
            const int sep = spec.indexOf(QLatin1Char('x'));
            if (sep > 0) {
                bool okW = false, okH = false;
                const int w = spec.left(sep).toInt(&okW);
                const int h = spec.mid(sep + 1).toInt(&okH);
                if (okW && okH && w >= 640 && h >= 480 && w <= 7680 && h <= 4320) {
                    windowWidth = w;
                    windowHeight = h;
                }
            }
        }
        else if (!arg.startsWith(QLatin1String("--")) && projectPath.isEmpty()) projectPath = arg;
        else {
            QTextStream err(stderr);
            err << "dawai-studio: opcion no reconocida: " << arg << "\n";
            return 2;
        }
    }

    const QString fontFamily = daw::ui::registerStudioFonts();
    if (fontFamily.isEmpty()) {
        QTextStream err(stderr);
        err << "dawai-studio: aviso: no se pudo registrar la fuente Inter del modulo QML\n";
    }

    // --- Modo galeria de componentes (solo desarrollo; sin puente ni audio) ---
    if (galleryMode) {
        QQmlApplicationEngine engine;
        engine.loadFromModule("Dawai.Studio", "ComponentGallery");
        if (engine.rootObjects().isEmpty()) {
            QTextStream err(stderr);
            err << "dawai-studio: no se pudo cargar la galeria de componentes\n";
            return 2;
        }
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        if (!screenshotPath.isEmpty()) {
            QTimer::singleShot(800, window, [window, screenshotPath]() {
                const bool ok = saveWindowShot(window, screenshotPath);
                QCoreApplication::exit(ok ? 0 : 1);
            });
        }
        return app.exec();
    }

    // --- Shell de validacion del puente (Fase 2) ---
    daw::ui::AppController controller;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("app"), &controller);

    daw::ui::DispatcherClient::StartOptions startOptions;
    // En smoke-test el puente arranca sin WASAPI para ser determinista (CI/offscreen).
    startOptions.audio = !noAudio && !smokeTest;
    startOptions.previewAudio = startOptions.audio;
    if (!projectPath.isEmpty()) {
        const QString dir = QFileInfo(projectPath).absolutePath();
        if (!dir.isEmpty()) startOptions.initialAllowedDirs.append(dir);
    }
    if (connectMode) {
        daw::ui::DaemonConnectionOptions conn;
        conn.pipeName = daemonPipe;
        conn.daemonTokenFile = daemonTokenFile;
        conn.sessionId = sessionId;
        conn.sessionTokenFile = sessionTokenFile;
        conn.resumeTokenFile = resumeTokenFile;
        conn.clientLabel = clientLabel;
        conn.expectedProfile = expectedProfile;
        conn.createSession = createSession;
        conn.sessionName = sessionName;
        conn.audio = !noAudio;
        conn.autoStartDaemon = autoStartDaemon;
        /* autoReconnect=true por defecto */
        controller.startConnected(conn);
    } else {
        controller.start(startOptions);
    }

    engine.loadFromModule("Dawai.Studio", "Main");
    if (engine.rootObjects().isEmpty()) {
        QTextStream err(stderr);
        err << "dawai-studio: no se pudo cargar el modulo QML Dawai.Studio/Main\n";
        controller.stop();
        return 2;
    }
    QObject* root = engine.rootObjects().constFirst();
    applyRuntimeInfo(root);
    auto* window = qobject_cast<QQuickWindow*>(root);
    if (window && windowWidth > 0 && windowHeight > 0) {
        const QRect screenGeom = window->screen() ? window->screen()->geometry() : QRect();
        if (screenGeom.width() == windowWidth && screenGeom.height() == windowHeight) {
            window->showFullScreen();
        } else {
            window->resize(windowWidth, windowHeight);
        }
    }

    bool projectRequested = projectPath.isEmpty();
    auto requestProjectIfNeeded = [&controller, &projectPath, &projectRequested]() {
        if (!projectRequested && controller.client()->ready()) {
            projectRequested = true;
            controller.project()->loadProject(projectPath);
        }
    };
    QObject::connect(controller.client(), &daw::ui::DispatcherClient::readyChanged, &controller,
                     [requestProjectIfNeeded]() { requestProjectIfNeeded(); });
    requestProjectIfNeeded();

    // Arn?s local de validaci?n/demo (Fase 2B.3): SOLO se activa con
    // --validation-control <archivo>. Permite al script de evidencia pedir
    // capturas y acciones de presentaci?n equivalentes a la UI (modo, pausa
    // visual, selecci?n de cliente) para un proceso Studio real. No es un
    // canal de producto, no usa red y no expone l?gica musical nueva.
    // Metricas de frame reales del Scene Graph para benchmarks (ventana real).
    QElapsedTimer frameClock;
    frameClock.start();
    qint64 lastFrameNs = -1;
    std::vector<double> frameIntervalsMs;
    double perfStartNs = 0.0;
    auto resetFramePerf = [&]() {
        frameIntervalsMs.clear();
        lastFrameNs = -1;
        perfStartNs = static_cast<double>(frameClock.nsecsElapsed());
    };
    if (window) {
        resetFramePerf();
        QObject::connect(window, &QQuickWindow::frameSwapped, &app, [&]() {
            const qint64 now = frameClock.nsecsElapsed();
            if (lastFrameNs >= 0) {
                const double dtMs = static_cast<double>(now - lastFrameNs) / 1e6;
                if (dtMs > 0.0 && dtMs < 5000.0) {
                    frameIntervalsMs.push_back(dtMs);
                    if (frameIntervalsMs.size() > 4000)
                        frameIntervalsMs.erase(frameIntervalsMs.begin(), frameIntervalsMs.begin() + 1000);
                }
            }
            lastFrameNs = now;
        });
    }
    QTimer* validationTimer = nullptr;
    QString validationLastContent;
    if (!validationControlFile.isEmpty() && window) {
        const QString ackPath = validationControlFile + QStringLiteral(".ack");
        auto writeAck = [ackPath](const QJsonObject& obj) {
            QFile f(ackPath);
            if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
            f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
            f.close();
        };
        validationTimer = new QTimer(&app);
        validationTimer->setInterval(15);
        QObject::connect(validationTimer, &QTimer::timeout, &app, [&, ackPath, writeAck]() {
            QFile in(validationControlFile);
            if (!in.exists() || !in.open(QIODevice::ReadOnly)) return;
            const QString content = QString::fromUtf8(in.readAll()).trimmed();
            in.close();
            if (content.isEmpty() || content == validationLastContent) return;
            validationLastContent = content;
            QJsonParseError perr;
            const QJsonDocument doc = QJsonDocument::fromJson(content.toUtf8(), &perr);
            if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
                writeAck(QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("json invalido")}});
                return;
            }
            const QJsonObject cmd = doc.object();
            const QJsonValue idVal = cmd.value(QStringLiteral("id"));
            const QString action = cmd.value(QStringLiteral("action")).toString();
            auto okAck = [&]() {
                QJsonObject ack{{QStringLiteral("id"), idVal}, {QStringLiteral("ok"), true}, {QStringLiteral("action"), action}};
                return ack;
            };
            auto failAck = [&](const QString& msg) {
                writeAck(QJsonObject{{QStringLiteral("id"), idVal}, {QStringLiteral("ok"), false}, {QStringLiteral("error"), msg}});
            };
            auto* agent = controller.agentActivity();
            auto* project = controller.project();
            auto* routing = controller.routing();
            auto* fxGrid = controller.fxGrid();
            if (action == QStringLiteral("state")) {
                QJsonObject a = okAck();
                a.insert(QStringLiteral("connectedMode"), controller.connectedMode());
                a.insert(QStringLiteral("connectionState"), controller.client()->connectionState());
                a.insert(QStringLiteral("connectionLabel"), controller.client()->connectionStateLabel());
                a.insert(QStringLiteral("pendingCount"), controller.client()->pendingCount());
                a.insert(QStringLiteral("coalescedPending"), static_cast<double>(controller.client()->coalescedCount()));
                a.insert(QStringLiteral("sessionId"), controller.client()->sessionId());
                a.insert(QStringLiteral("revision"), static_cast<double>(controller.client()->revision()));
                a.insert(QStringLiteral("eventSeq"), static_cast<double>(controller.client()->eventSeq()));
                a.insert(QStringLiteral("localActor"), agent->localActor());
                a.insert(QStringLiteral("mode"), agent->followMode());
                a.insert(QStringLiteral("surface"), agent->followSurface());
                a.insert(QStringLiteral("activeEditor"), agent->activeEditor());
                a.insert(QStringLiteral("selectedClientActor"), agent->selectedClientActor());
                a.insert(QStringLiteral("selectedClientLabel"), agent->selectedClientLabel());
                a.insert(QStringLiteral("followedClientStatus"), agent->followedClientStatus());
                a.insert(QStringLiteral("suspended"), agent->suspended());
                a.insert(QStringLiteral("interactionSuspended"), agent->interactionSuspended());
                a.insert(QStringLiteral("suspendReason"), agent->suspendReason());
                a.insert(QStringLiteral("selectedTrackId"), static_cast<double>(project->selectedTrackId()));
                a.insert(QStringLiteral("selectedClipId"), static_cast<double>(project->selectedClipId()));
                a.insert(QStringLiteral("trackCount"), project->trackCount());
                a.insert(QStringLiteral("clipCount"), project->clipCount());
                a.insert(QStringLiteral("noteCount"), project->noteCount());
                a.insert(QStringLiteral("projectName"), project->projectName());
                a.insert(QStringLiteral("masterGainDb"), project->masterGainDb());
                a.insert(QStringLiteral("playing"), controller.transport()->playing());
                a.insert(QStringLiteral("positionTicks"), static_cast<double>(controller.transport()->positionTicks()));
                a.insert(QStringLiteral("tempoBpm"), controller.transport()->tempoBpm());
                a.insert(QStringLiteral("outputPeakDb"), controller.transport()->outputPeakDb());
                a.insert(QStringLiteral("audioReady"), controller.client()->audioReady());
                a.insert(QStringLiteral("audioError"), controller.client()->audioError());
                a.insert(QStringLiteral("deviceName"), controller.client()->deviceName());
                a.insert(QStringLiteral("activityCount"), agent->activity()->count());
                a.insert(QStringLiteral("activityFilteredCount"), agent->activityFilter()->count());
                a.insert(QStringLiteral("highlightCount"), agent->highlights()->count());
                a.insert(QStringLiteral("navigationApplied"), static_cast<double>(agent->navigationAppliedCount()));
                a.insert(QStringLiteral("navigationSuppressed"), static_cast<double>(agent->navigationSuppressedCount()));
                a.insert(QStringLiteral("coalescedEvents"), static_cast<double>(agent->coalescedEvents()));
                a.insert(QStringLiteral("resyncCount"), agent->resyncCount());
                a.insert(QStringLiteral("lastResyncReason"), agent->lastResyncReason());
                a.insert(QStringLiteral("followContext"), QJsonObject::fromVariantMap(agent->followContext()));
                a.insert(QStringLiteral("selectedTrack"), QJsonObject::fromVariantMap(project->trackInfo(project->selectedTrackId())));
                a.insert(QStringLiteral("selectedClip"), QJsonObject::fromVariantMap(project->clipInfo(project->selectedClipId())));
                QJsonArray clientsArr;
                for (const auto& c : agent->clients()->rows()) {
                    clientsArr.append(QJsonObject{
                        {QStringLiteral("actor"), c.actor}, {QStringLiteral("clientId"), c.clientId},
                        {QStringLiteral("label"), c.label}, {QStringLiteral("profile"), c.profile},
                        {QStringLiteral("isLocal"), c.isLocal}, {QStringLiteral("connectedKnown"), c.connectedKnown},
                        {QStringLiteral("connected"), c.connected}, {QStringLiteral("operationCount"), c.operationCount},
                        {QStringLiteral("displayName"), agent->clients()->displayNameForActor(c.actor)},
                    });
                }
                a.insert(QStringLiteral("clients"), clientsArr);
                QJsonArray actArr;
                const auto& groups = agent->activity()->groups();
                for (int i = 0; i < groups.size(); ++i) {
                    const auto& g = groups.at(i);
                    QJsonObject go{
                        {QStringLiteral("actor"), g.actor}, {QStringLiteral("clientLabel"), g.clientLabel},
                        {QStringLiteral("kind"), daw::ui::activityKindKey(g.kind)}, {QStringLiteral("kindLabel"), daw::ui::activityKindLabel(g.kind)},
                        {QStringLiteral("operation"), g.operation}, {QStringLiteral("description"), g.description},
                        {QStringLiteral("detail"), g.detail}, {QStringLiteral("result"), daw::ui::activityResultKey(g.result)},
                        {QStringLiteral("resultLabel"), daw::ui::activityResultLabel(g.result)}, {QStringLiteral("severity"), g.severity},
                        {QStringLiteral("batch"), g.batch}, {QStringLiteral("batchItems"), g.batchItems},
                        {QStringLiteral("batchId"), g.batchId}, {QStringLiteral("opId"), g.opId},
                        {QStringLiteral("historical"), g.historical}, {QStringLiteral("mergedEvents"), g.mergedEvents},
                        {QStringLiteral("created"), g.created}, {QStringLiteral("updated"), g.updated},
                        {QStringLiteral("deleted"), g.deleted}, {QStringLiteral("totalChanges"), g.totalChanges},
                        {QStringLiteral("revision"), static_cast<double>(g.revision)},
                        {QStringLiteral("eventSeq"), static_cast<double>(g.eventSeq)},
                        {QStringLiteral("errorCode"), g.errorCode},
                    };
                    actArr.append(go);
                }
                a.insert(QStringLiteral("activity"), actArr);
                QJsonArray hlArr;
                for (const auto& h : agent->highlights()->entries()) {
                    hlArr.append(QJsonObject{
                        {QStringLiteral("entityType"), h.entityType},
                        {QStringLiteral("entityId"), static_cast<double>(h.entityId)},
                        {QStringLiteral("kind"), daw::ui::highlightKindKey(h.kind)},
                        {QStringLiteral("kindLabel"), daw::ui::highlightKindLabel(h.kind)},
                        {QStringLiteral("symbol"), daw::ui::highlightKindSymbol(h.kind)},
                        {QStringLiteral("description"), h.description},
                        {QStringLiteral("actor"), h.actor},
                        {QStringLiteral("revision"), static_cast<double>(h.revision)},
                        {QStringLiteral("eventSeq"), static_cast<double>(h.eventSeq)},
                    });
                }
                a.insert(QStringLiteral("highlights"), hlArr);
                {
                    a.insert(QStringLiteral("routingRevision"), routing->revision());
                    a.insert(QStringLiteral("routingNodeCount"), routing->nodeCount());
                    a.insert(QStringLiteral("routingConnectionCount"), routing->connectionCount());
                    a.insert(QStringLiteral("routingValid"), routing->valid());
                    a.insert(QStringLiteral("routingValidationText"), routing->validationText());
                    a.insert(QStringLiteral("routingSelectedNodeId"), routing->selectedNodeId());
                    a.insert(QStringLiteral("routingSelectedConnectionId"), routing->selectedConnectionId());
                    a.insert(QStringLiteral("routingSelectedNodeIds"), QJsonArray::fromStringList(routing->selectedNodeIds()));
                    a.insert(QStringLiteral("routingSelectedNode"), QJsonObject::fromVariantMap(routing->selectedNodeInfo()));
                    a.insert(QStringLiteral("routingSelectedConnection"), QJsonObject::fromVariantMap(routing->selectedConnectionInfo()));
                    a.insert(QStringLiteral("routingLatencySamples"), routing->outputLatencySamples());
                    a.insert(QStringLiteral("routingLatencyMs"), routing->outputLatencyMs());
                    a.insert(QStringLiteral("routingEngineSummary"), routing->engineSummary());
                    a.insert(QStringLiteral("routingEngine"), QJsonObject::fromVariantMap(routing->engineInfo()));
                    a.insert(QStringLiteral("routingLevelsRevision"), routing->levelsRevision());
                    a.insert(QStringLiteral("routingLevelsAvailable"), routing->levelsAvailable());
                    QJsonArray rnArr;
                    const QVariantList rnodes = routing->nodes();
                    for (const auto& nv : rnodes) {
                        const QVariantMap nm = nv.toMap();
                        const QString nid = nm.value(QStringLiteral("id")).toString();
                        QJsonObject no{
                            {QStringLiteral("id"), nid},
                            {QStringLiteral("name"), nm.value(QStringLiteral("name")).toString()},
                            {QStringLiteral("kind"), nm.value(QStringLiteral("kind")).toString()},
                            {QStringLiteral("type"), nm.value(QStringLiteral("type")).toString()},
                            {QStringLiteral("trackId"), static_cast<double>(nm.value(QStringLiteral("trackId")).toLongLong())},
                            {QStringLiteral("x"), nm.value(QStringLiteral("x")).toDouble()},
                            {QStringLiteral("y"), nm.value(QStringLiteral("y")).toDouble()},
                            {QStringLiteral("gainDb"), nm.value(QStringLiteral("gainDb")).toDouble()},
                            {QStringLiteral("pan"), nm.value(QStringLiteral("pan")).toDouble()},
                            {QStringLiteral("mute"), nm.value(QStringLiteral("mute")).toBool()},
                            {QStringLiteral("solo"), nm.value(QStringLiteral("solo")).toBool()},
                            {QStringLiteral("chainLatencySamples"), nm.value(QStringLiteral("chainLatencySamples")).toInt()},
                            {QStringLiteral("nodeLatencySamples"), nm.value(QStringLiteral("nodeLatencySamples")).toInt()},
                            {QStringLiteral("highlight"), QJsonObject::fromVariantMap(routing->highlightForNode(nid))},
                        };
                        const QVariantMap lv = routing->levelForNode(nid);
                        if (lv.value(QStringLiteral("available")).toBool()) {
                            no.insert(QStringLiteral("level"), QJsonObject{
                                {QStringLiteral("peakL"), lv.value(QStringLiteral("peakL")).toDouble()},
                                {QStringLiteral("peakR"), lv.value(QStringLiteral("peakR")).toDouble()},
                                {QStringLiteral("rms"), lv.value(QStringLiteral("rms")).toDouble()},
                                {QStringLiteral("peakLDb"), lv.value(QStringLiteral("peakLDb")).toDouble()},
                                {QStringLiteral("peakRDb"), lv.value(QStringLiteral("peakRDb")).toDouble()},
                                {QStringLiteral("clipped"), lv.value(QStringLiteral("clipped")).toBool()},
                            });
                        }
                        rnArr.append(no);
                    }
                    a.insert(QStringLiteral("routingNodes"), rnArr);
                    QJsonArray rcArr;
                    const QVariantList redges = routing->connections();
                    for (const auto& ev : redges) {
                        const QVariantMap em = ev.toMap();
                        const QString eid = em.value(QStringLiteral("id")).toString();
                        rcArr.append(QJsonObject{
                            {QStringLiteral("id"), eid},
                            {QStringLiteral("source"), em.value(QStringLiteral("source")).toString()},
                            {QStringLiteral("target"), em.value(QStringLiteral("target")).toString()},
                            {QStringLiteral("type"), em.value(QStringLiteral("type")).toString()},
                            {QStringLiteral("gainDb"), em.value(QStringLiteral("gainDb")).toDouble()},
                            {QStringLiteral("enabled"), em.value(QStringLiteral("enabled")).toBool()},
                            {QStringLiteral("sendMode"), em.value(QStringLiteral("sendMode")).toString()},
                            {QStringLiteral("targetEffectId"), static_cast<double>(em.value(QStringLiteral("targetEffectId")).toLongLong())},
                            {QStringLiteral("delaySamples"), static_cast<double>(routing->connectionDelay(eid))},
                            {QStringLiteral("highlight"), QJsonObject::fromVariantMap(routing->highlightForConnection(eid))},
                        });
                    }
                    a.insert(QStringLiteral("routingConnections"), rcArr);
                }
                {
                    a.insert(QStringLiteral("fxGridInstances"), QJsonArray::fromVariantList(fxGrid->instances()));
                    a.insert(QStringLiteral("fxGridCurrentInstanceId"), fxGrid->currentInstanceId());
                    a.insert(QStringLiteral("fxGridCurrentName"), fxGrid->currentInstanceName());
                    a.insert(QStringLiteral("fxGridBypass"), fxGrid->currentBypass());
                    a.insert(QStringLiteral("fxGridNodeCount"), fxGrid->nodeCount());
                    a.insert(QStringLiteral("fxGridConnectionCount"), fxGrid->connectionCount());
                    a.insert(QStringLiteral("fxGridMacroCount"), fxGrid->macros().size());
                    a.insert(QStringLiteral("fxGridValid"), fxGrid->valid());
                    a.insert(QStringLiteral("fxGridValidationText"), fxGrid->validationText());
                    a.insert(QStringLiteral("fxGridSelectedNodeId"), fxGrid->selectedNodeId());
                    a.insert(QStringLiteral("fxGridSelectedConnectionId"), fxGrid->selectedConnectionId());
                    a.insert(QStringLiteral("fxGridSelectedNode"), QJsonObject::fromVariantMap(fxGrid->selectedNodeInfo()));
                    a.insert(QStringLiteral("fxGridSelectedConnection"), QJsonObject::fromVariantMap(fxGrid->selectedConnectionInfo()));
                    a.insert(QStringLiteral("fxGridLatencySamples"), fxGrid->outputLatencySamples());
                    a.insert(QStringLiteral("fxGridLatencyMs"), fxGrid->outputLatencyMs());
                    a.insert(QStringLiteral("fxGridEngineSummary"), fxGrid->engineSummary());
                    a.insert(QStringLiteral("fxGridEngine"), QJsonObject::fromVariantMap(fxGrid->engineInfo()));
                    a.insert(QStringLiteral("fxGridLevelsAvailable"), fxGrid->levelsAvailable());
                    a.insert(QStringLiteral("fxGridLevelsRevision"), fxGrid->levelsRevision());
                    a.insert(QStringLiteral("fxGridPresetId"), fxGrid->presetId());
                    QJsonArray fxnArr;
                    const QVariantList fxnodes = fxGrid->nodes();
                    for (const auto& nv : fxnodes) {
                        const QVariantMap nm = nv.toMap();
                        const QString nid = nm.value(QStringLiteral("id")).toString();
                        QJsonObject no{
                            {QStringLiteral("id"), nid},
                            {QStringLiteral("name"), nm.value(QStringLiteral("name")).toString()},
                            {QStringLiteral("typeId"), nm.value(QStringLiteral("typeId")).toString()},
                            {QStringLiteral("category"), nm.value(QStringLiteral("category")).toString()},
                            {QStringLiteral("x"), nm.value(QStringLiteral("x")).toDouble()},
                            {QStringLiteral("y"), nm.value(QStringLiteral("y")).toDouble()},
                            {QStringLiteral("width"), nm.value(QStringLiteral("width")).toDouble()},
                            {QStringLiteral("height"), nm.value(QStringLiteral("height")).toDouble()},
                            {QStringLiteral("bypass"), nm.value(QStringLiteral("bypass")).toBool()},
                            {QStringLiteral("latencySamples"), nm.value(QStringLiteral("latencySamples")).toInt()},
                            {QStringLiteral("controls"), QJsonArray::fromVariantList(nm.value(QStringLiteral("controls")).toList())},
                            {QStringLiteral("highlight"), QJsonObject::fromVariantMap(fxGrid->highlightForNode(nid))},
                        };
                        const QVariantMap lv = fxGrid->levelForNode(nid);
                        if (lv.value(QStringLiteral("available")).toBool()) {
                            no.insert(QStringLiteral("level"), QJsonObject{
                                {QStringLiteral("peakL"), lv.value(QStringLiteral("peakL")).toDouble()},
                                {QStringLiteral("peakR"), lv.value(QStringLiteral("peakR")).toDouble()},
                                {QStringLiteral("rms"), lv.value(QStringLiteral("rms")).toDouble()},
                                {QStringLiteral("peakLDb"), lv.value(QStringLiteral("peakLDb")).toDouble()},
                                {QStringLiteral("peakRDb"), lv.value(QStringLiteral("peakRDb")).toDouble()},
                                {QStringLiteral("gainReductionDb"), lv.value(QStringLiteral("gainReductionDb")).toDouble()},
                                {QStringLiteral("clipped"), lv.value(QStringLiteral("clipped")).toBool()},
                                {QStringLiteral("hasWaveform"), lv.value(QStringLiteral("waveform")).toList().size() > 0},
                            });
                        }
                        fxnArr.append(no);
                    }
                    a.insert(QStringLiteral("fxGridNodes"), fxnArr);
                    QJsonArray fxcArr;
                    for (const auto& cv : fxGrid->connections()) {
                        const QVariantMap cm = cv.toMap();
                        const QString cid = cm.value(QStringLiteral("id")).toString();
                        fxcArr.append(QJsonObject{
                            {QStringLiteral("id"), cid},
                            {QStringLiteral("source"), cm.value(QStringLiteral("source")).toString()},
                            {QStringLiteral("target"), cm.value(QStringLiteral("target")).toString()},
                            {QStringLiteral("fromPort"), cm.value(QStringLiteral("fromPort")).toString()},
                            {QStringLiteral("toPort"), cm.value(QStringLiteral("toPort")).toString()},
                            {QStringLiteral("signalType"), cm.value(QStringLiteral("signalType")).toString()},
                            {QStringLiteral("feedback"), cm.value(QStringLiteral("feedback")).toBool()},
                            {QStringLiteral("feedbackGain"), cm.value(QStringLiteral("feedbackGain")).toDouble()},
                            {QStringLiteral("delaySamples"), cm.value(QStringLiteral("delaySamples")).toDouble()},
                            {QStringLiteral("highlight"), QJsonObject::fromVariantMap(fxGrid->highlightForConnection(cid))},
                        });
                    }
                    a.insert(QStringLiteral("fxGridConnections"), fxcArr);
                    a.insert(QStringLiteral("fxGridMacros"), QJsonArray::fromVariantList(fxGrid->macros()));
                }
                {
                    const double elapsedMs = perfStartNs > 0.0
                        ? static_cast<double>(frameClock.nsecsElapsed() - perfStartNs) / 1e6 : 0.0;
                    std::vector<double> sortedFrames = frameIntervalsMs;
                    std::sort(sortedFrames.begin(), sortedFrames.end());
                    double sumMs = 0.0;
                    for (double v : sortedFrames) sumMs += v;
                    const double avgMs = sortedFrames.empty() ? 0.0 : sumMs / static_cast<double>(sortedFrames.size());
                    const double p95Ms = sortedFrames.empty()
                        ? 0.0 : sortedFrames[std::min<size_t>(sortedFrames.size() - 1,
                            static_cast<size_t>(sortedFrames.size() * 0.95))];
                    const double maxMs = sortedFrames.empty() ? 0.0 : sortedFrames.back();
                    a.insert(QStringLiteral("perfElapsedMs"), elapsedMs);
                    a.insert(QStringLiteral("frameCount"), static_cast<double>(frameIntervalsMs.size()));
                    a.insert(QStringLiteral("fpsAvg"), elapsedMs > 0.0
                        ? static_cast<double>(frameIntervalsMs.size()) * 1000.0 / elapsedMs : 0.0);
                    a.insert(QStringLiteral("frameIntervalAvgMs"), avgMs);
                    a.insert(QStringLiteral("frameIntervalP95Ms"), p95Ms);
                    a.insert(QStringLiteral("frameIntervalMaxMs"), maxMs);
                }
                writeAck(a);
            } else if (action == QStringLiteral("perf_reset")) {
                resetFramePerf();
                writeAck(okAck());
            } else if (action == QStringLiteral("screenshot")) {
                const QString path = cmd.value(QStringLiteral("path")).toString();
                const int settle = std::max(0, cmd.value(QStringLiteral("settleMs")).toInt(80));
                if (path.isEmpty()) { failAck(QStringLiteral("falta path")); return; }
                QTimer::singleShot(settle, window, [window, path, idVal, writeAck]() {
                    const bool ok = saveWindowShot(window, path);
                    writeAck(QJsonObject{{QStringLiteral("id"), idVal}, {QStringLiteral("ok"), ok},
                                         {QStringLiteral("action"), QStringLiteral("screenshot")},
                                         {QStringLiteral("path"), path}});
                });
            } else if (action == QStringLiteral("set_mode")) {
                agent->setFollowMode(cmd.value(QStringLiteral("value")).toString());
                writeAck(okAck());
            } else if (action == QStringLiteral("set_surface")) {
                agent->setFollowSurface(cmd.value(QStringLiteral("value")).toString());
                writeAck(okAck());
            } else if (action == QStringLiteral("suspend")) {
                agent->suspendFollow();
                writeAck(okAck());
            } else if (action == QStringLiteral("resume")) {
                agent->resumeFollow();
                writeAck(okAck());
            } else if (action == QStringLiteral("notify_interaction")) {
                agent->notifyManualInteraction(cmd.value(QStringLiteral("kind")).toString());
                writeAck(okAck());
            } else if (action == QStringLiteral("follow_client")) {
                agent->followClient(cmd.value(QStringLiteral("actor")).toString());
                writeAck(okAck());
            } else if (action == QStringLiteral("open_editor")) {
                agent->openEditor(cmd.value(QStringLiteral("key")).toString());
                writeAck(okAck());
            } else if (action == QStringLiteral("select_track")) {
                project->selectTrack(static_cast<qint64>(cmd.value(QStringLiteral("id")).toDouble()));
                writeAck(okAck());
            } else if (action == QStringLiteral("select_clip")) {
                project->selectClip(static_cast<qint64>(cmd.value(QStringLiteral("id")).toDouble()));
                writeAck(okAck());
            } else if (action == QStringLiteral("clear_highlights")) {
                agent->clearHighlights();
                writeAck(okAck());
            } else if (action == QStringLiteral("resize")) {
                const int w = std::max(640, std::min(7680, cmd.value(QStringLiteral("width")).toInt(window->width())));
                const int h = std::max(480, std::min(4320, cmd.value(QStringLiteral("height")).toInt(window->height())));
                window->resize(w, h);
                QJsonObject a = okAck();
                a.insert(QStringLiteral("width"), window->width());
                a.insert(QStringLiteral("height"), window->height());
                writeAck(a);
            } else if (action == QStringLiteral("routing_select_node")) {
                agent->notifyManualInteraction(QStringLiteral("seleccion routing"));
                const QString nodeId = cmd.contains(QStringLiteral("nodeId")) ? cmd.value(QStringLiteral("nodeId")).toString()
                                                                              : cmd.value(QStringLiteral("id")).toString();
                routing->selectNode(nodeId, cmd.value(QStringLiteral("additive")).toBool(false));
                writeAck(okAck());
            } else if (action == QStringLiteral("routing_select_connection")) {
                agent->notifyManualInteraction(QStringLiteral("seleccion conexion routing"));
                const QString connId = cmd.contains(QStringLiteral("connectionId")) ? cmd.value(QStringLiteral("connectionId")).toString()
                                                                                    : cmd.value(QStringLiteral("id")).toString();
                routing->selectConnection(connId);
                writeAck(okAck());
            } else if (action == QStringLiteral("routing_select_nodes")) {
                QStringList ids;
                for (const auto& v : cmd.value(QStringLiteral("ids")).toArray()) ids << v.toString();
                agent->notifyManualInteraction(QStringLiteral("seleccion multiple routing"));
                routing->selectNodes(ids);
                writeAck(okAck());
            } else if (action == QStringLiteral("routing_clear_selection")) {
                routing->clearSelection();
                writeAck(okAck());
            } else if (action == QStringLiteral("routing_set_inspector")) {
                QObject* surface = root->findChild<QObject*>(QStringLiteral("routingGridSurface"));
                if (!surface) { failAck(QStringLiteral("superficie de routing no encontrada")); return; }
                surface->setProperty("inspectorVisible", cmd.value(QStringLiteral("visible")).toBool(true));
                writeAck(okAck());
            } else if (action == QStringLiteral("routing_refresh")) {
                routing->refresh();
                routing->refreshLatency();
                routing->refreshEngineInfo();
                routing->refreshLevels();
                writeAck(okAck());
            } else if (action == QStringLiteral("routing_fit") || action == QStringLiteral("routing_fit_selection") ||
                       action == QStringLiteral("routing_zoom_in") || action == QStringLiteral("routing_zoom_out") ||
                       action == QStringLiteral("routing_focus_entity") || action == QStringLiteral("routing_search")) {
                QObject* graph = root->findChild<QObject*>(QStringLiteral("routingGraphCanvas"));
                if (!graph) { failAck(QStringLiteral("canvas de routing no encontrado")); return; }
                bool invoked = false;
                if (action == QStringLiteral("routing_fit")) invoked = QMetaObject::invokeMethod(graph, "fitAll");
                else if (action == QStringLiteral("routing_fit_selection")) invoked = QMetaObject::invokeMethod(graph, "fitSelection");
                else if (action == QStringLiteral("routing_zoom_in")) invoked = QMetaObject::invokeMethod(graph, "zoomBy", Q_ARG(qreal, 1.25));
                else if (action == QStringLiteral("routing_zoom_out")) invoked = QMetaObject::invokeMethod(graph, "zoomBy", Q_ARG(qreal, 0.8));
                else if (action == QStringLiteral("routing_focus_entity")) {
                    const QString et = cmd.value(QStringLiteral("entityType")).toString(QStringLiteral("routing_node"));
                    const QString eid = cmd.contains(QStringLiteral("entityId")) ? cmd.value(QStringLiteral("entityId")).toString()
                                                                                 : cmd.value(QStringLiteral("id")).toString();
                    invoked = QMetaObject::invokeMethod(graph, "focusRoutingEntity", Q_ARG(QString, et), Q_ARG(QString, eid));
                } else if (action == QStringLiteral("routing_search")) {
                    const QString text = cmd.value(QStringLiteral("text")).toString();
                    graph->setProperty("searchText", text);
                    invoked = QMetaObject::invokeMethod(graph, "focusSearch", Q_ARG(QString, text));
                }
                QJsonObject a = okAck();
                a.insert(QStringLiteral("invoked"), invoked);
                writeAck(a);
            } else if (action == QStringLiteral("fxgrid_select_instance")) {
                fxGrid->selectInstance(cmd.value(QStringLiteral("instanceId")).toString());
                writeAck(okAck());
            } else if (action == QStringLiteral("fxgrid_select_node")) {
                agent->notifyManualInteraction(QStringLiteral("seleccion fx grid"));
                fxGrid->selectNode(cmd.value(QStringLiteral("nodeId")).toString(cmd.value(QStringLiteral("id")).toString()),
                                   cmd.value(QStringLiteral("additive")).toBool(false));
                writeAck(okAck());
            } else if (action == QStringLiteral("fxgrid_select_connection")) {
                agent->notifyManualInteraction(QStringLiteral("seleccion conexion fx grid"));
                fxGrid->selectConnection(cmd.value(QStringLiteral("connectionId")).toString(cmd.value(QStringLiteral("id")).toString()));
                writeAck(okAck());
            } else if (action == QStringLiteral("fxgrid_clear_selection")) {
                fxGrid->clearSelection();
                writeAck(okAck());
            } else if (action == QStringLiteral("fxgrid_set_inspector")) {
                QObject* surface = root->findChild<QObject*>(QStringLiteral("fxGridSurface"));
                if (!surface) { failAck(QStringLiteral("superficie fx grid no encontrada")); return; }
                surface->setProperty("inspectorVisible", cmd.value(QStringLiteral("visible")).toBool(true));
                writeAck(okAck());
            } else if (action == QStringLiteral("fxgrid_refresh")) {
                fxGrid->refresh();
                fxGrid->refreshInstances();
                fxGrid->refreshNodeTypes();
                fxGrid->refreshLatency();
                fxGrid->refreshEngineInfo();
                fxGrid->refreshLevels();
                writeAck(okAck());
            } else if (action == QStringLiteral("fxgrid_set_preset_path")) {
                QObject* surface = root->findChild<QObject*>(QStringLiteral("fxGridSurface"));
                if (!surface) { failAck(QStringLiteral("superficie fx grid no encontrada")); return; }
                surface->setProperty("presetPath", cmd.value(QStringLiteral("path")).toString());
                writeAck(okAck());
            } else if (action == QStringLiteral("fxgrid_set_macro_selected")) {
                QObject* surface = root->findChild<QObject*>(QStringLiteral("fxGridSurface"));
                if (!surface) { failAck(QStringLiteral("superficie fx grid no encontrada")); return; }
                surface->setProperty("selectedMacroId", cmd.value(QStringLiteral("macroId")).toString());
                writeAck(okAck());
            } else if (action == QStringLiteral("fxgrid_fit") || action == QStringLiteral("fxgrid_fit_selection") ||
                       action == QStringLiteral("fxgrid_zoom_in") || action == QStringLiteral("fxgrid_zoom_out") ||
                       action == QStringLiteral("fxgrid_focus_entity") || action == QStringLiteral("fxgrid_search")) {
                QObject* graph = root->findChild<QObject*>(QStringLiteral("fxGridGraphCanvas"));
                if (!graph) { failAck(QStringLiteral("canvas fx grid no encontrado")); return; }
                bool invoked = false;
                if (action == QStringLiteral("fxgrid_fit")) invoked = QMetaObject::invokeMethod(graph, "fitAll");
                else if (action == QStringLiteral("fxgrid_fit_selection")) invoked = QMetaObject::invokeMethod(graph, "fitSelection");
                else if (action == QStringLiteral("fxgrid_zoom_in")) invoked = QMetaObject::invokeMethod(graph, "zoomBy", Q_ARG(qreal, 1.25));
                else if (action == QStringLiteral("fxgrid_zoom_out")) invoked = QMetaObject::invokeMethod(graph, "zoomBy", Q_ARG(qreal, 0.8));
                else if (action == QStringLiteral("fxgrid_focus_entity")) {
                    const QString et = cmd.value(QStringLiteral("entityType")).toString(QStringLiteral("fxgrid_node"));
                    const QString eid = cmd.contains(QStringLiteral("entityId")) ? cmd.value(QStringLiteral("entityId")).toString()
                                                                                 : cmd.value(QStringLiteral("id")).toString();
                    invoked = QMetaObject::invokeMethod(graph, "focusRoutingEntity", Q_ARG(QString, et), Q_ARG(QString, eid));
                } else if (action == QStringLiteral("fxgrid_search")) {
                    const QString text = cmd.value(QStringLiteral("text")).toString();
                    graph->setProperty("searchText", text);
                    invoked = QMetaObject::invokeMethod(graph, "focusSearch", Q_ARG(QString, text));
                }
                QJsonObject a = okAck();
                a.insert(QStringLiteral("invoked"), invoked);
                writeAck(a);
            } else if (action == QStringLiteral("resync")) {
                controller.requestResync();
                writeAck(okAck());
            } else if (action == QStringLiteral("reconnect")) {
                controller.reconnectDaemon();
                writeAck(okAck());
            } else if (action == QStringLiteral("quit")) {
                writeAck(okAck());
                QTimer::singleShot(30, &app, []() { QCoreApplication::exit(0); });
            } else {
                failAck(QStringLiteral("accion desconocida: ") + action);
            }
        });
        validationTimer->start();
    }

    if (smokeTest) {
        bool bridgeReady = controller.client()->ready();
        if (!bridgeReady) {
            QEventLoop loop;
            QTimer timeout;
            timeout.setSingleShot(true);
            QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
            QObject::connect(controller.client(), &daw::ui::DispatcherClient::readyChanged, &loop, [&]() {
                if (controller.client()->ready()) loop.quit();
            });
            timeout.start(4000);
            loop.exec();
            bridgeReady = controller.client()->ready();
        }
        const QString objectName = root->property("objectName").toString();
        const QString title = root->property("title").toString();
        const QString qtRuntime = root->property("qtVersion").toString();
        const bool ok = bridgeReady && objectName == QLatin1String("phaseTwoShell") &&
                        title == QLatin1String("DAWAI Studio") && qtRuntime == QString::fromLatin1(qVersion());
        if (!ok) {
            QTextStream err(stderr);
            err << "SMOKE FAIL bridgeReady=" << bridgeReady << " objectName='" << objectName
                << "' title='" << title << "' qt='" << qtRuntime << "'\n";
        } else {
            QTextStream out(stdout);
            out << "SMOKE OK DAWAI Studio " << appVersion() << " (Qt " << qVersion()
                << ", modulo QML Dawai.Studio, puente listo, shell Fase 2)\n";
        }
        if (window) window->close();
        controller.stop();
        return ok ? 0 : 1;
    }

    if (!screenshotPath.isEmpty()) {
        auto* poll = new QTimer(&app);
        poll->setInterval(50);
        auto* waited = new int(0);
        QObject::connect(poll, &QTimer::timeout, &app, [&, poll, waited]() {
            *waited += 50;
            const bool ready = controller.client()->ready();
            const bool loaded = projectPath.isEmpty() || controller.project()->refreshCount() > 0;
            if ((ready && loaded) || *waited >= 6000) {
                poll->stop();
                QTimer::singleShot(screenshotDelayMs, window, [window, screenshotPath]() {
                    const bool ok = saveWindowShot(window, screenshotPath);
                    QCoreApplication::exit(ok ? 0 : 1);
                });
            }
        });
        poll->start();
    }

    const int rc = app.exec();
    controller.stop();
    return rc;
}
