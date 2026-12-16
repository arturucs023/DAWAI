// Prueba Qt (Qt Test): version de Qt enlazada, recursos del modulo QML,
// fuente Inter, iconos Lucide y arranque real del shell Fase 2 con puente.
#include <QtTest>
#include <QFile>
#include <QFontDatabase>
#include <QMetaObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>

#include "ui/app/AppController.hpp"
#include "ui/app/StudioResources.hpp"
#include "ui/items/SvgIconItem.hpp"

class StudioSmokeTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        const QString family = daw::ui::registerStudioFonts();
        QVERIFY2(!family.isEmpty(), "No se pudo registrar Inter desde los recursos del modulo");
    }

    void qtVersionMatchesExpected() {
        QCOMPARE(QString::fromLatin1(qVersion()), QStringLiteral(DAWAI_QT_EXPECTED_VERSION));
    }

    void bundledResourcesExist() {
        QVERIFY2(QFile::exists(QStringLiteral(":/qt/qml/Dawai/Studio/assets/fonts/InterVariable.ttf")),
                 "Falta InterVariable.ttf en recursos del modulo");
        QVERIFY(QFile::exists(QStringLiteral(":/qt/qml/Dawai/Studio/assets/fonts/OFL.txt")));
        QVERIFY2(QFile::exists(QStringLiteral(":/qt/qml/Dawai/Studio/assets/icons/lucide/play.svg")),
                 "Falta play.svg (Lucide) en recursos del modulo");
        QVERIFY(QFile::exists(QStringLiteral(":/qt/qml/Dawai/Studio/assets/icons/lucide/LICENSE")));
        QVERIFY(QFile::exists(QStringLiteral(":/qt/qml/Dawai/Studio/Main.qml")));
        QVERIFY(QFontDatabase::families().contains(QStringLiteral("Inter")) ||
                !daw::ui::registerStudioFonts().isEmpty());
    }

    void svgIconRendersWithColor() {
        QVERIFY(!daw::ui::SvgIconItem::iconPath(QStringLiteral("play")).isEmpty());
        QVERIFY(daw::ui::SvgIconItem::iconPath(QStringLiteral("no-existe")).isEmpty());
        const QImage img = daw::ui::SvgIconItem::renderIcon(QStringLiteral("play"), QColor(0xFF, 0x8F, 0x2B),
                                                             QSizeF(16, 16), 1.43);
        QVERIFY(!img.isNull());
        int colored = 0;
        for (int y = 0; y < img.height(); ++y) {
            for (int x = 0; x < img.width(); ++x) {
                const QColor c = img.pixelColor(x, y);
                if (c.alpha() > 128 && c.red() > 200 && c.green() > 90 && c.green() < 190 && c.blue() < 90) ++colored;
            }
        }
        QVERIFY2(colored > 10, "El icono SVG no se rasterizo con el color solicitado");
    }

    void loadsShellModuleAndBridge() {
        daw::ui::AppController controller;
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty(QStringLiteral("app"), &controller);
        daw::ui::DispatcherClient::StartOptions opts;
        opts.audio = false;
        opts.previewAudio = false;
        controller.start(opts);
        engine.loadFromModule("Dawai.Studio", "Main");
        QVERIFY2(!engine.rootObjects().isEmpty(), "Main.qml no produjo objeto raiz");
        QTRY_VERIFY_WITH_TIMEOUT(controller.client()->ready(), 5000);
        QObject* root = engine.rootObjects().constFirst();
        QCOMPARE(root->property("objectName").toString(), QStringLiteral("phaseTwoShell"));
        QCOMPARE(root->property("title").toString(), QStringLiteral("DAWAI Studio"));
        if (auto* window = qobject_cast<QQuickWindow*>(root)) window->close();
        controller.stop();
    }
};

QTEST_MAIN(StudioSmokeTest)
#include "tst_studio_smoke.moc"
