// DAWAI Design Preview (Fase 2A): entorno de prototipado visual aislado.
// Ejecutable de DESARROLLO con datos DEMO etiquetados; no es el producto final,
// no usa el Dispatcher/WasapiEngine ni modifica proyectos del usuario.
// Permite explorar las variantes modulares A1/A2/A3, vistas y workspaces, y
// capturar la ventana real con --screenshot. No se instala ni se despliega.
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMetaObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <QTimer>
#include <QVariantMap>
#include <algorithm>

#include "PreviewController.hpp"
#include "ui/app/StudioResources.hpp"

#ifndef DAWAI_STUDIO_VERSION
#define DAWAI_STUDIO_VERSION "0.1.0"
#endif

namespace {

void printHelp() {
    QTextStream out(stdout);
    out << "DAWAI Design Preview " << DAWAI_STUDIO_VERSION << " — prototipos visuales Fase 2A (DEMO)\n"
        << "Uso: dawai-design-preview.exe [opciones]\n"
        << "  --variant A1|A2|A3        Variante modular (A1 Dark, A2 Creative, A3 Minimal; def. A1)\n"
        << "  --view <vista>            arrangement|pianoRoll|rack|mixer|devices|ai|automation\n"
        << "  --workspace <ws>          production|composition|sound|mixing|ai|mastering|custom\n"
        << "                            (si se indica --view y no --workspace, se usa el workspace\n"
        << "                            por defecto de la vista)\n"
        << "  --bottom <modo>           none|pianoRoll|devices|instruments|effects|mixer|clip|automation\n"
        << "  --right <modo>            none|inspectorTrack|inspectorClip|aiProducer|activity|jobs|history|mastering\n"
        << "  --size WxH                Tamano de ventana (def. 1280x720); ej. 1920x1080, 2560x1440\n"
        << "  --scale S                 Factor de escala Qt para validar DPI (1, 1.25, 1.5, 2)\n"
        << "  --fixture <ruta>          Fixture .daw.json real a leer (def. tests/fixtures/phase2_demo.daw.json)\n"
        << "  --screenshot <ruta.png>   Captura la ventana real y sale\n"
        << "  --delay <ms>              Espera antes de capturar (def. 800)\n"
        << "  --help | --version\n\n"
        << "Sin argumentos se abre la exploracion interactiva y se restauran las preferencias\n"
        << "guardadas (variante/workspace/layout en QSettings del prototipo).\n"
        << "Con argumentos se aplican los valores indicados (sin cargar layouts guardados), para\n"
        << "capturas reproducibles. Atajos utiles: F1 ayuda, F2 barra dev, Ctrl+Alt+S guardar\n"
        << "workspace, Ctrl+Alt+R restablecer workspace.\n\n"
        << "Ejemplos:\n"
        << "  dawai-design-preview.exe\n"
        << "  dawai-design-preview.exe --variant A2 --workspace mixing --size 1920x1080\n"
        << "  dawai-design-preview.exe --variant A1 --view arrangement --size 2560x1440 --screenshot out.png\n";
}

QString argValue(const QStringList& args, const QString& name, const QString& def = QString()) {
    const int idx = args.indexOf(name);
    if (idx >= 0 && idx + 1 < args.size()) return args.at(idx + 1);
    return def;
}

QString normalizeVariant(const QString& raw) {
    const QString u = raw.trimmed().toUpper();
    if (u == QStringLiteral("A2") || u == QStringLiteral("CREATIVE") || u == QStringLiteral("MODULAR-CREATIVE")) return QStringLiteral("A2");
    if (u == QStringLiteral("A3") || u == QStringLiteral("MINIMAL") || u == QStringLiteral("MODULAR-MINIMAL")) return QStringLiteral("A3");
    return QStringLiteral("A1");
}

QString canonicalView(const QString& raw) {
    const QString l = raw.trimmed().toLower();
    if (l == QStringLiteral("pianoroll") || l == QStringLiteral("piano-roll") || l == QStringLiteral("piano")) return QStringLiteral("pianoRoll");
    if (l == QStringLiteral("rack") || l == QStringLiteral("channelrack") || l == QStringLiteral("channel-rack")) return QStringLiteral("rack");
    if (l == QStringLiteral("mixer")) return QStringLiteral("mixer");
    if (l == QStringLiteral("devices") || l == QStringLiteral("devicerack") || l == QStringLiteral("device-rack")) return QStringLiteral("devices");
    if (l == QStringLiteral("ai") || l == QStringLiteral("aiproducer") || l == QStringLiteral("ai-producer") || l == QStringLiteral("aiproduction")) return QStringLiteral("ai");
    if (l == QStringLiteral("automation")) return QStringLiteral("automation");
    if (l == QStringLiteral("arrangement") || l == QStringLiteral("arrange")) return QStringLiteral("arrangement");
    return QString();
}

QString defaultWorkspaceForView(const QString& view) {
    if (view == QStringLiteral("pianoRoll")) return QStringLiteral("composition");
    if (view == QStringLiteral("rack")) return QStringLiteral("composition");
    if (view == QStringLiteral("mixer")) return QStringLiteral("mixing");
    if (view == QStringLiteral("devices")) return QStringLiteral("sound");
    if (view == QStringLiteral("ai") || view == QStringLiteral("aiProducer")) return QStringLiteral("ai");
    if (view == QStringLiteral("automation")) return QStringLiteral("composition");
    return QStringLiteral("production");
}

QString normalizeWorkspace(const QString& raw) {
    const QString l = raw.trimmed().toLower();
    if (l == QStringLiteral("production") || l == QStringLiteral("composition") || l == QStringLiteral("sound") ||
        l == QStringLiteral("mixing") || l == QStringLiteral("ai") || l == QStringLiteral("mastering") ||
        l == QStringLiteral("custom")) return l;
    return QString();
}

} // namespace

int main(int argc, char* argv[]) {
    QStringList rawArgs;
    for (int i = 1; i < argc; ++i) rawArgs.push_back(QString::fromLocal8Bit(argv[i]));

    // --scale debe aplicarse antes de crear QGuiApplication (equivale al escalado DPI de Qt).
    const QString scaleArg = argValue(rawArgs, QStringLiteral("--scale"));
    if (!scaleArg.isEmpty()) qputenv("QT_SCALE_FACTOR", scaleArg.toUtf8());

    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("DAWAI"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("dawai.local"));
    QCoreApplication::setApplicationName(QStringLiteral("DAWAI Design Preview"));
    QCoreApplication::setApplicationVersion(QStringLiteral(DAWAI_STUDIO_VERSION));

    if (rawArgs.contains(QStringLiteral("--help")) || rawArgs.contains(QStringLiteral("-h"))) {
        printHelp();
        return 0;
    }
    if (rawArgs.contains(QStringLiteral("--version"))) {
        QTextStream out(stdout);
        out << "DAWAI Design Preview " << DAWAI_STUDIO_VERSION << " (Qt " << qVersion() << ")\n";
        return 0;
    }

    const QString fontFamily = daw::ui::registerStudioFonts();
    if (fontFamily.isEmpty()) {
        QTextStream err(stderr);
        err << "dawai-design-preview: aviso: no se pudo registrar Inter desde el modulo QML\n";
    }

    const QString fixtureArg = argValue(rawArgs, QStringLiteral("--fixture"));
    PreviewController controller(fixtureArg);

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("preview"), &controller);
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, [](const QList<QQmlError>& warnings) {
        QTextStream err(stderr);
        for (const QQmlError& w : warnings) err << "QML WARNING: " << w.toString() << "\n";
    });
    engine.loadFromModule("Dawai.DesignPreview", "Main");
    if (engine.rootObjects().isEmpty()) {
        QTextStream err(stderr);
        err << "dawai-design-preview: no se pudo cargar el modulo QML Dawai.DesignPreview/Main\n";
        return 2;
    }
    QObject* root = engine.rootObjects().constFirst();
    auto* window = qobject_cast<QQuickWindow*>(root);
    if (!window) {
        QTextStream err(stderr);
        err << "dawai-design-preview: la raiz QML no es una ventana\n";
        return 2;
    }

    // Tamano de ventana antes de aplicar la configuracion CLI (los defaults de
    // workspace se calculan a partir del tamano de ventana).
    const QString sizeArg = argValue(rawArgs, QStringLiteral("--size"), QStringLiteral("1280x720"));
    const QStringList parts = sizeArg.toLower().split('x');
    int targetW = 1280;
    int targetH = 720;
    if (parts.size() == 2) {
        const int w = parts.at(0).toInt();
        const int h = parts.at(1).toInt();
        if (w >= 1024 && h >= 600 && w <= 7680 && h <= 4320) {
            targetW = w;
            targetH = h;
        }
    }
    root->setProperty("width", targetW);
    root->setProperty("height", targetH);
    window->resize(targetW, targetH);

    const QString variantArg = argValue(rawArgs, QStringLiteral("--variant"));
    const QString variant = normalizeVariant(variantArg.isEmpty() ? QStringLiteral("A1") : variantArg);
    const QString view = canonicalView(argValue(rawArgs, QStringLiteral("--view")));
    QString workspace = normalizeWorkspace(argValue(rawArgs, QStringLiteral("--workspace")));
    if (workspace.isEmpty()) workspace = view.isEmpty() ? QStringLiteral("production") : defaultWorkspaceForView(view);
    const QString bottomArg = argValue(rawArgs, QStringLiteral("--bottom")).trimmed();
    const QString rightArg = argValue(rawArgs, QStringLiteral("--right")).trimmed();

    // Con argumentos se entra en modo CLI reproducible (no se cargan layouts
    // guardados). Sin argumentos, Main.qml restaura las preferencias locales.
    if (!rawArgs.isEmpty()) {
        QVariantMap cli;
        cli.insert(QStringLiteral("variant"), variant);
        cli.insert(QStringLiteral("workspace"), workspace);
        if (!view.isEmpty()) cli.insert(QStringLiteral("view"), view);
        if (!bottomArg.isEmpty()) cli.insert(QStringLiteral("bottom"), bottomArg);
        else if (view == QStringLiteral("rack")) cli.insert(QStringLiteral("bottom"), QStringLiteral("pianoRoll"));
        if (!rightArg.isEmpty()) cli.insert(QStringLiteral("right"), rightArg);
        root->setProperty("cliConfig", cli);
    }

    const QString screenshotPath = argValue(rawArgs, QStringLiteral("--screenshot"));
    if (!screenshotPath.isEmpty()) {
        const int delayMs = std::max(150, argValue(rawArgs, QStringLiteral("--delay"), QStringLiteral("800")).toInt());
        QTimer::singleShot(delayMs, window, [window, screenshotPath, variant, workspace, view, targetW, targetH, scaleArg]() {
            const QString absolute = QFileInfo(screenshotPath).absoluteFilePath();
            QDir().mkpath(QFileInfo(absolute).absolutePath());
            const QImage image = window->grabWindow();
            const bool ok = !image.isNull() && image.save(absolute);
            QTextStream out(stdout);
            out << (ok ? "SCREENSHOT OK " : "SCREENSHOT FAIL ") << absolute << " " << image.width() << "x" << image.height()
                << " (logical " << targetW << "x" << targetH
                << ", scale " << (scaleArg.isEmpty() ? QStringLiteral("1") : scaleArg) << ")"
                << " variant=" << variant << " workspace=" << workspace
                << " view=" << (view.isEmpty() ? QStringLiteral("default") : view) << "\n";
            QCoreApplication::exit(ok ? 0 : 1);
        });
    }

    return app.exec();
}
