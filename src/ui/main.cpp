// DAWAI Studio - punto de entrada de la interfaz Qt 6 / QML (Fase 1).
// Andamiaje minimo: demuestra la integracion Qt 6.12.1 + CMake + QML module +
// despliegue. Las vistas definitivas se diseñan en la Fase 2A e implementan a
// partir de la Fase 3; aqui no hay controles que simulen funcionalidad.
#include <QGuiApplication>
#include <QImage>
#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QQmlApplicationEngine>
#include <QString>
#include <QTextStream>
#include <QTimer>
#include <QUrl>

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

} // namespace

int main(int argc, char* argv[]) {
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("DAWAI"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("dawai.local"));
    QCoreApplication::setApplicationName(QStringLiteral("DAWAI Studio"));
    QCoreApplication::setApplicationVersion(appVersion());

    bool smokeTest = false;
    QString screenshotPath;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QLatin1String("--version")) {
            QTextStream out(stdout);
            out << "DAWAI Studio " << appVersion() << " (Qt " << qVersion()
                << ", build Qt " << buildQtVersion() << ", MSVC 2022 x64)\n";
            return 0;
        }
        if (arg == QLatin1String("--help") || arg == QLatin1String("-h")) {
            QTextStream out(stdout);
            out << "DAWAI Studio " << appVersion() << " - interfaz Qt 6 / QML (Fase 1)\n"
                << "Uso: dawai-studio.exe [--version] [--smoke-test] [--screenshot <ruta.png>]\n";
            return 0;
        }
        if (arg == QLatin1String("--smoke-test")) smokeTest = true;
        if (arg == QLatin1String("--screenshot") && i + 1 < argc) screenshotPath = QString::fromLocal8Bit(argv[++i]);
    }

    QQmlApplicationEngine engine;
    engine.loadFromModule("Dawai.Studio", "Main");
    if (engine.rootObjects().isEmpty()) {
        QTextStream err(stderr);
        err << "dawai-studio: no se pudo cargar el modulo QML Dawai.Studio/Main\n";
        return 2;
    }
    QObject* root = engine.rootObjects().first();
    applyRuntimeInfo(root);

    if (smokeTest) {
        const QString objectName = root->property("objectName").toString();
        const QString title = root->property("title").toString();
        const QString qtRuntime = root->property("qtVersion").toString();
        if (objectName != QLatin1String("phaseOneScaffold") || title != QLatin1String("DAWAI Studio") ||
            qtRuntime != QString::fromLatin1(qVersion())) {
            QTextStream err(stderr);
            err << "SMOKE FAIL objectName='" << objectName << "' title='" << title
                << "' qt='" << qtRuntime << "'\n";
            return 1;
        }
        if (auto* window = qobject_cast<QQuickWindow*>(root)) window->close();
        QTextStream out(stdout);
        out << "SMOKE OK DAWAI Studio " << appVersion() << " (Qt " << qVersion()
            << ", modulo QML Dawai.Studio cargado)\n";
        return 0;
    }

    if (!screenshotPath.isEmpty()) {
        auto* window = qobject_cast<QQuickWindow*>(root);
        if (!window) {
            QTextStream err(stderr);
            err << "dawai-studio: la raiz QML no es una ventana\n";
            return 2;
        }
        const QString absolute = QFileInfo(screenshotPath).absoluteFilePath();
        QDir().mkpath(QFileInfo(absolute).absolutePath());
        QTimer::singleShot(900, window, [window, absolute]() {
            const QImage image = window->grabWindow();
            const bool ok = !image.isNull() && image.save(absolute);
            QTextStream out(stdout);
            out << (ok ? "SCREENSHOT OK " : "SCREENSHOT FAIL ") << absolute
                << " " << image.width() << "x" << image.height() << "\n";
            QCoreApplication::exit(ok ? 0 : 1);
        });
    }

    return app.exec();
}
