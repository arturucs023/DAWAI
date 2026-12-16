// Prueba Qt (Qt Test): version de Qt enlazada y carga de Main.qml desde fuente.
#include <QtTest>
#include <QMetaObject>
#include <QQmlApplicationEngine>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QUrl>

class StudioSmokeTest : public QObject {
    Q_OBJECT

private slots:
    void qtVersionMatchesExpected() {
        QCOMPARE(QString::fromLatin1(qVersion()), QStringLiteral(DAWAI_QT_EXPECTED_VERSION));
    }

    void loadsMainQmlWithoutWarnings() {
        QQmlApplicationEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);

        const QUrl url = QUrl::fromLocalFile(QStringLiteral(DAWAI_UI_QML_DIR "/Main.qml"));
        engine.load(url);
        QVERIFY2(!engine.rootObjects().isEmpty(), "Main.qml no produjo objeto raiz");
        for (const auto& w : warnings) {
            qWarning() << "QML warning:" << w;
        }
        QVERIFY2(warnings.isEmpty(), "Main.qml emitio warnings de QML");

        QObject* root = engine.rootObjects().constFirst();
        QCOMPARE(root->property("objectName").toString(), QStringLiteral("phaseOneScaffold"));
        QCOMPARE(root->property("title").toString(), QStringLiteral("DAWAI Studio"));
        QCOMPARE(root->property("appName").toString(), QStringLiteral("DAWAI Studio"));
        if (auto* window = qobject_cast<QQuickWindow*>(root)) window->close();
    }
};

QTEST_MAIN(StudioSmokeTest)
#include "tst_studio_smoke.moc"
