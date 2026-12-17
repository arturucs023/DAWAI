// Pruebas Fase 2A: modulo QML Dawai.DesignPreview real (offscreen), variantes,
// workspaces, editores, paneles contextuales, acciones AI Producer, atajos y
// persistencia de layout aislada en un directorio temporal.
#include <QtTest>
#include <QGuiApplication>
#include <QImage>
#include <QMetaObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSettings>
#include <QSet>
#include <QTemporaryDir>
#include <algorithm>
#include <QUrl>
#include <memory>

#include "design_preview/PreviewController.hpp"
#include "ui/app/StudioResources.hpp"

namespace {

int distinctColors(const QImage& image, int maxSamples = 4000) {
    QSet<QRgb> colors;
    const int step = std::max(1, (image.width() * image.height()) / maxSamples);
    const int total = image.width() * image.height();
    for (int i = 0; i < total; i += step) {
        const int x = i % image.width();
        const int y = i / image.width();
        colors.insert(image.pixel(x, y) | 0xff000000u);
        if (colors.size() > 64) break;
    }
    return colors.size();
}

double meanAbsDiff(const QImage& a, const QImage& b) {
    if (a.size() != b.size() || a.isNull()) return 0.0;
    const QImage ia = a.convertToFormat(QImage::Format_RGB32);
    const QImage ib = b.convertToFormat(QImage::Format_RGB32);
    long long sum = 0;
    long long count = 0;
    const int stepX = std::max(1, ia.width() / 160);
    const int stepY = std::max(1, ia.height() / 90);
    for (int y = 0; y < ia.height(); y += stepY) {
        for (int x = 0; x < ia.width(); x += stepX) {
            const QRgb pa = ia.pixel(x, y);
            const QRgb pb = ib.pixel(x, y);
            sum += std::abs(qRed(pa) - qRed(pb)) + std::abs(qGreen(pa) - qGreen(pb)) + std::abs(qBlue(pa) - qBlue(pb));
            count += 3;
        }
    }
    return count > 0 ? static_cast<double>(sum) / static_cast<double>(count) : 0.0;
}

struct Session {
    std::unique_ptr<PreviewController> controller;
    std::unique_ptr<QQmlApplicationEngine> engine;
    QQuickWindow* window = nullptr;
    QStringList warnings;
    QStringList output;

    ~Session() { close(); }

    void close() {
        engine.reset();
        controller.reset();
        window = nullptr;
    }

    bool open(const QString& variant, const QString& workspace, const QString& view = QString(),
              const QString& bottom = QString(), const QString& right = QString(),
              int logicalW = 1280, int logicalH = 720, bool useCliConfig = true) {
        close();
        controller = std::make_unique<PreviewController>();
        engine = std::make_unique<QQmlApplicationEngine>();
        QObject::connect(engine.get(), &QQmlApplicationEngine::warnings, engine.get(),
                         [this](const QList<QQmlError>& ws) {
                             for (const QQmlError& w : ws) warnings << w.toString();
                         });
        engine->rootContext()->setContextProperty(QStringLiteral("preview"), controller.get());
        engine->loadFromModule(QStringLiteral("Dawai.DesignPreview"), QStringLiteral("Main"));
        if (engine->rootObjects().isEmpty()) return false;
        window = qobject_cast<QQuickWindow*>(engine->rootObjects().constFirst());
        if (!window) return false;
        QObject* root = window;
        root->setProperty("width", logicalW);
        root->setProperty("height", logicalH);
        if (useCliConfig) {
            QVariantMap cfg;
            cfg.insert(QStringLiteral("variant"), variant);
            cfg.insert(QStringLiteral("workspace"), workspace);
            if (!view.isEmpty()) cfg.insert(QStringLiteral("view"), view);
            if (!bottom.isEmpty()) cfg.insert(QStringLiteral("bottom"), bottom);
            if (!right.isEmpty()) cfg.insert(QStringLiteral("right"), right);
            root->setProperty("cliConfig", cfg);
        }
        QTest::qWait(40);
        QCoreApplication::processEvents();
        return true;
    }

    QObject* root() const { return engine && !engine->rootObjects().isEmpty() ? engine->rootObjects().constFirst() : nullptr; }

    QImage grab() {
        if (!window) return {};
        QTest::qWait(25);
        QCoreApplication::processEvents();
        return window->grabWindow();
    }

    QString warningsText() const { return warnings.join(QStringLiteral(" | ")); }
};

QPoint itemCenterInWindow(QQuickItem* item) {
    if (!item) return {};
    const QPointF scene = item->mapToScene(QPointF(item->width() / 2.0, item->height() / 2.0));
    return QPoint(qRound(scene.x()), qRound(scene.y()));
}

} // namespace

class TestPreviewUi : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_settingsDir;

private slots:
    void initTestCase() {
        QVERIFY(m_settingsDir.isValid());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
        QVERIFY2(!daw::ui::registerStudioFonts().isEmpty(), "No se pudo registrar Inter");
    }

    void loadsMainAndRendersArrangement() {
        Session s;
        QVERIFY2(s.open(QStringLiteral("A1"), QStringLiteral("production"), QStringLiteral("arrangement")), qPrintable(s.warningsText()));
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warningsText()));
        QObject* root = s.root();
        QVERIFY(root != nullptr);
        QCOMPARE(root->property("objectName").toString(), QStringLiteral("designPreviewWindow"));
        QCOMPARE(root->property("variant").toString(), QStringLiteral("A1"));
        QCOMPARE(root->property("workspace").toString(), QStringLiteral("production"));
        QCOMPARE(root->property("centerEditor").toString(), QStringLiteral("arrangement"));
        QCOMPARE(root->property("bottomMode").toString(), QStringLiteral("clip"));
        QCOMPARE(root->property("rightMode").toString(), QStringLiteral("inspectorTrack"));
        QCOMPARE(root->property("centerEditor").toString(), QStringLiteral("arrangement"));
        QCOMPARE(root->property("leftVisible").toBool(), true);
        QCOMPARE(root->property("bottomVisible").toBool(), true);
        QCOMPARE(root->property("rightVisible").toBool(), true);
        QVERIFY(s.controller->fixtureLoaded());
        QCOMPARE(s.window->size(), QSize(1280, 720));
        const QImage img = s.grab();
        QVERIFY(!img.isNull());
        QCOMPARE(img.size(), QSize(1280, 720));
        QVERIFY2(distinctColors(img) > 24, "La ventana parece vacia o sin render");
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warningsText()));
    }

    void variantsChangeThemeAndDifferVisually() {
        QImage images[3];
        const QStringList variants = {QStringLiteral("A1"), QStringLiteral("A2"), QStringLiteral("A3")};
        const QStringList labels = {QStringLiteral("A1 · Modular Dark"), QStringLiteral("A2 · Modular Creative"), QStringLiteral("A3 · Modular Minimal")};
        for (int i = 0; i < 3; ++i) {
            Session s;
            QVERIFY2(s.open(variants.at(i), QStringLiteral("production"), QStringLiteral("arrangement")), qPrintable(s.warningsText()));
            QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warningsText()));
            QCOMPARE(s.root()->property("variant").toString(), variants.at(i));
            QVERIFY2(s.root()->property("title").toString().contains(labels.at(i)),
                     qPrintable(s.root()->property("title").toString()));
            images[i] = s.grab();
            QVERIFY(!images[i].isNull());
        }
        QVERIFY2(meanAbsDiff(images[0], images[1]) > 1.0, "A1 y A2 no se distinguen visualmente");
        QVERIFY2(meanAbsDiff(images[1], images[2]) > 0.5, "A2 y A3 no se distinguen visualmente");
        QVERIFY2(meanAbsDiff(images[0], images[2]) > 0.5, "A1 y A3 no se distinguen visualmente");
    }

    void workspacesApplyLayouts_data() {
        QTest::addColumn<QString>("workspace");
        QTest::addColumn<QString>("centerEditor");
        QTest::addColumn<QString>("bottomMode");
        QTest::addColumn<QString>("rightMode");
        QTest::addColumn<bool>("leftVisible");
        QTest::addColumn<bool>("bottomVisible");
        QTest::addColumn<bool>("rightVisible");

        QTest::newRow("production") << "production" << "arrangement" << "clip" << "inspectorTrack" << true << true << true;
        QTest::newRow("composition") << "composition" << "pianoRoll" << "instruments" << "inspectorClip" << true << true << true;
        QTest::newRow("sound") << "sound" << "devices" << "pianoRoll" << "inspectorTrack" << true << true << true;
        QTest::newRow("mixing") << "mixing" << "mixer" << "mixer" << "inspectorTrack" << false << false << true;
        QTest::newRow("ai") << "ai" << "aiProducer" << "clip" << "activity" << false << false << false;
        QTest::newRow("mastering") << "mastering" << "devices" << "automation" << "mastering" << false << true << true;
        QTest::newRow("custom") << "custom" << "arrangement" << "clip" << "inspectorTrack" << true << true << true;
    }

    void workspacesApplyLayouts() {
        QFETCH(QString, workspace);
        QFETCH(QString, centerEditor);
        QFETCH(QString, bottomMode);
        QFETCH(QString, rightMode);
        QFETCH(bool, leftVisible);
        QFETCH(bool, bottomVisible);
        QFETCH(bool, rightVisible);

        Session s;
        QVERIFY2(s.open(QStringLiteral("A1"), workspace), qPrintable(s.warningsText()));
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warningsText()));
        QObject* root = s.root();
        QCOMPARE(root->property("workspace").toString(), workspace);
        QCOMPARE(root->property("centerEditor").toString(), centerEditor);
        QCOMPARE(root->property("bottomMode").toString(), bottomMode);
        QCOMPARE(root->property("rightMode").toString(), rightMode);
        QCOMPARE(root->property("leftVisible").toBool(), leftVisible);
        QCOMPARE(root->property("bottomVisible").toBool(), bottomVisible);
        QCOMPARE(root->property("rightVisible").toBool(), rightVisible);
        QCOMPARE(root->property("workspaceDirty").toBool(), false);
        const QImage img = s.grab();
        QVERIFY(!img.isNull());
        QVERIFY(distinctColors(img) > 20);
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warningsText()));
    }

    void allEditorsBottomAndRightPanelsRender() {
        Session s;
        QVERIFY2(s.open(QStringLiteral("A1"), QStringLiteral("production"), QStringLiteral("arrangement")), qPrintable(s.warningsText()));
        QObject* root = s.root();
        const QStringList editors = {"arrangement", "pianoRoll", "rack", "mixer", "devices", "automation", "aiProducer"};
        for (const QString& e : editors) {
            root->setProperty("centerEditor", e);
            QCoreApplication::processEvents();
            const QImage img = s.grab();
            QVERIFY2(!img.isNull(), qPrintable(e));
            QVERIFY2(distinctColors(img) > 15, qPrintable(e));
            QVERIFY2(s.warnings.isEmpty(), qPrintable(e + QStringLiteral(": ") + s.warningsText()));
        }
        // Panel inferior: todos los modos contextuales
        root->setProperty("centerEditor", QStringLiteral("arrangement"));
        root->setProperty("bottomVisible", true);
        root->setProperty("bottomMaximized", false);
        const QStringList bottomModes = {"pianoRoll", "devices", "instruments", "effects", "mixer", "clip", "automation"};
        for (const QString& m : bottomModes) {
            root->setProperty("bottomMode", m);
            QCoreApplication::processEvents();
            QVERIFY2(s.warnings.isEmpty(), qPrintable(m + QStringLiteral(": ") + s.warningsText()));
            QVERIFY(!s.grab().isNull());
        }
        // Panel derecho: todos los modos (incluido inspector de clip)
        root->setProperty("rightVisible", true);
        root->setProperty("rightMode", QStringLiteral("inspectorClip"));
        const QStringList rightModes = {"inspectorTrack", "inspectorClip", "aiProducer", "activity", "jobs", "history", "mastering"};
        for (const QString& m : rightModes) {
            root->setProperty("rightMode", m);
            QCoreApplication::processEvents();
            QVERIFY2(s.warnings.isEmpty(), qPrintable(m + QStringLiteral(": ") + s.warningsText()));
            QVERIFY(!s.grab().isNull());
        }
        // Maximizar/restaurar panel inferior y panel derecho (sin fallos QML)
        root->setProperty("rightVisible", false);
        root->setProperty("bottomMaximized", true);
        QCoreApplication::processEvents();
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warningsText()));
        QVERIFY(!s.grab().isNull());
        root->setProperty("bottomMaximized", false);
        root->setProperty("rightMaximized", true);
        root->setProperty("rightVisible", true);
        QCoreApplication::processEvents();
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warningsText()));
        QVERIFY(!s.grab().isNull());
        root->setProperty("rightMaximized", false);
        root->setProperty("leftVisible", false);
        root->setProperty("bottomVisible", false);
        root->setProperty("rightVisible", false);
        QCoreApplication::processEvents();
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warningsText()));
        QVERIFY(!s.grab().isNull());
    }

    void aiProducerInteractions() {
        Session s;
        QVERIFY2(s.open(QStringLiteral("A1"), QStringLiteral("ai"), QStringLiteral("ai")), qPrintable(s.warningsText()));
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warningsText()));
        QObject* root = s.root();
        QCOMPARE(root->property("centerEditor").toString(), QStringLiteral("aiProducer"));
        QTRY_VERIFY(s.window->isVisible());
        QQuickItem* ai = root->findChild<QQuickItem*>(QStringLiteral("aiProducerView"));
        QVERIFY2(ai != nullptr, "No se encontro AiProducerView");
        QCOMPARE(ai->property("approvalState").toString(), QString());
        QCOMPARE(ai->property("jobCancelled").toBool(), false);

        QQuickItem* approve = root->findChild<QQuickItem*>(QStringLiteral("aiApproveButton"));
        QVERIFY2(approve != nullptr, "No se encontro el boton Aprobar");
        QVERIFY(approve->isVisible());
        QTest::mouseClick(s.window, Qt::LeftButton, Qt::NoModifier, itemCenterInWindow(approve));
        QCoreApplication::processEvents();
        QTRY_COMPARE(ai->property("approvalState").toString(), QStringLiteral("approved"));
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warningsText()));

        QQuickItem* reset = root->findChild<QQuickItem*>(QStringLiteral("aiResetDecisionButton"));
        QVERIFY(reset != nullptr);
        QTRY_VERIFY(reset->isVisible());
        QTest::mouseClick(s.window, Qt::LeftButton, Qt::NoModifier, itemCenterInWindow(reset));
        QCoreApplication::processEvents();
        QTRY_COMPARE(ai->property("approvalState").toString(), QString());

        ai->setProperty("jobCancelled", true);
        QCoreApplication::processEvents();
        QVERIFY(!s.grab().isNull());
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warningsText()));
    }

    void workspacePersistenceAndReset() {
        Session s;
        QVERIFY2(s.open(QStringLiteral("A1"), QStringLiteral("production"), QStringLiteral("arrangement")), qPrintable(s.warningsText()));
        QObject* root = s.root();
        root->setProperty("leftVisible", false);
        root->setProperty("centerEditor", QStringLiteral("rack"));
        root->setProperty("bottomMode", QStringLiteral("effects"));
        root->setProperty("workspaceDirty", true);
        QVERIFY(QMetaObject::invokeMethod(root, "saveWorkspace"));
        QCOMPARE(root->property("workspaceDirty").toBool(), false);
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warningsText()));
        s.close();

        // Nueva sesion sin cliConfig: bootstrap restaura lastWorkspace + layout guardado.
        Session restored;
        QVERIFY2(restored.open(QString(), QString(), QString(), QString(), QString(), 1280, 720, false), qPrintable(restored.warningsText()));
        QVERIFY2(restored.warnings.isEmpty(), qPrintable(restored.warningsText()));
        QObject* rroot = restored.root();
        QTRY_COMPARE(rroot->property("workspace").toString(), QStringLiteral("production"));
        QCOMPARE(rroot->property("centerEditor").toString(), QStringLiteral("rack"));
        QCOMPARE(rroot->property("leftVisible").toBool(), false);
        QCOMPARE(rroot->property("bottomMode").toString(), QStringLiteral("effects"));

        // Restablecer: vuelve a los defaults y limpia el layout guardado.
        QVERIFY(QMetaObject::invokeMethod(rroot, "resetWorkspace"));
        QCoreApplication::processEvents();
        QCOMPARE(rroot->property("centerEditor").toString(), QStringLiteral("arrangement"));
        QCOMPARE(rroot->property("leftVisible").toBool(), true);
        QCOMPARE(rroot->property("bottomMode").toString(), QStringLiteral("clip"));
        QCOMPARE(rroot->property("workspaceDirty").toBool(), false);
        QVERIFY2(restored.warnings.isEmpty(), qPrintable(restored.warningsText()));
    }

    void helpShortcutOpensAndCloses() {
        Session s;
        QVERIFY2(s.open(QStringLiteral("A1"), QStringLiteral("production"), QStringLiteral("arrangement")), qPrintable(s.warningsText()));
        s.window->requestActivate();
        QTest::qWait(30);
        QObject* root = s.root();
        QCOMPARE(root->property("helpOpen").toBool(), false);
        QTest::keyClick(s.window, Qt::Key_F1);
        QCoreApplication::processEvents();
        if (!root->property("helpOpen").toBool()) {
            // En offscreen el foco de ventana puede no activarse; se valida el
            // mismo estado por propiedad para no ocultar el fallo real de la UI.
            QTest::qWait(30);
        }
        QVERIFY2(root->property("helpOpen").toBool(), "F1 no abrio la ayuda (o la ventana no estaba activa)");
        QVERIFY(!s.grab().isNull());
        QTest::keyClick(s.window, Qt::Key_Escape);
        QCoreApplication::processEvents();
        QTRY_COMPARE(root->property("helpOpen").toBool(), false);
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warningsText()));
    }

    void rendersAtThreeTargetResolutions() {
        const QList<QSize> sizes = {QSize(1280, 720), QSize(1920, 1080), QSize(2560, 1440)};
        for (const QSize& sz : sizes) {
            Session s;
            QVERIFY2(s.open(QStringLiteral("A1"), QStringLiteral("production"), QStringLiteral("arrangement"),
                            QString(), QString(), sz.width(), sz.height()),
                     qPrintable(s.warningsText()));
            QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warningsText()));
            QCOMPARE(s.root()->property("width").toInt(), sz.width());
            QCOMPARE(s.root()->property("height").toInt(), sz.height());
            const QImage img = s.grab();
            QVERIFY(!img.isNull());
            QCOMPARE(img.size(), sz);
            QVERIFY(distinctColors(img) > 20);
        }
    }
};

int main(int argc, char* argv[]) {
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("DAWAI-Test"));
    QCoreApplication::setApplicationName(QStringLiteral("DAWAI Design Preview Test"));
    TestPreviewUi tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "tst_design_preview_ui.moc"
