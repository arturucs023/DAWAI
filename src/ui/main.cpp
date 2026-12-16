// DAWAI Studio - punto de entrada de la interfaz Qt 6 / QML (Fase 2).
// Crea la raiz de composicion (AppController: DispatcherClient + ControlWorker
// en hilo de control + modelos/controladores + design system) y carga el
// modulo QML Dawai.Studio. No contiene logica musical ni toca el Dispatcher
// directamente: todo pasa por la capa de presentacion.
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMetaObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QString>
#include <QTextStream>
#include <QTimer>
#include <QUrl>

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
    out << "DAWAI Studio " << appVersion() << " - interfaz Qt 6 / QML (Fase 2)\n"
        << "Uso: dawai-studio.exe [opciones] [proyecto.daw.json]\n"
        << "  --project <ruta>     Carga un proyecto .daw.json al iniciar (via dispatcher)\n"
        << "  --no-audio           Inicia el puente sin motor WASAPI (util en pruebas)\n"
        << "  --dev-gallery        Abre la galeria de componentes (solo desarrollo)\n"
        << "  --screenshot <png>   Captura la ventana real y sale\n"
        << "  --smoke-test         Verifica modulo QML y arranque del puente (sin audio) y sale\n"
        << "  --version            Muestra version de la app y de Qt\n";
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
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("DAWAI"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("dawai.local"));
    QCoreApplication::setApplicationName(QStringLiteral("DAWAI Studio"));
    QCoreApplication::setApplicationVersion(appVersion());

    bool smokeTest = false;
    bool galleryMode = false;
    bool noAudio = false;
    QString screenshotPath;
    QString projectPath;

    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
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
        else if (arg == QLatin1String("--screenshot") && i + 1 < argc) screenshotPath = QString::fromLocal8Bit(argv[++i]);
        else if (arg == QLatin1String("--project") && i + 1 < argc) projectPath = QString::fromLocal8Bit(argv[++i]);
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
    controller.start(startOptions);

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
                QTimer::singleShot(800, window, [window, screenshotPath]() {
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
