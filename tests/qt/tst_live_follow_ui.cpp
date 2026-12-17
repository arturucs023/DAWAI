// Prueba Qt/QML de Fase 2B.3: FollowValidationSurface carga en el shell real
// con AppController y refleja datos reales del proyecto/controlador (sin demo).
#include <QtTest>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>

#include "json/Json.hpp"
#include "ui/app/AppController.hpp"
#include "ui/app/AgentActivityController.hpp"
#include "ui/app/ProjectController.hpp"
#include "ui/app/StudioResources.hpp"
#include "ui/models/MidiNoteModel.hpp"

namespace {

QByteArray snapshotWithNotes() {
    QJsonArray notes;
    QJsonObject n1{{"id", 1}, {"pitch", 60}, {"startTick", 0}, {"lengthTicks", 240}, {"velocity", 100}, {"channel", 0}, {"probability", 100}};
    QJsonObject n2{{"id", 2}, {"pitch", 64}, {"startTick", 240}, {"lengthTicks", 240}, {"velocity", 110}, {"channel", 0}, {"probability", 100}};
    notes.append(n1);
    notes.append(n2);
    QJsonObject clip{{"id", 100}, {"trackId", 10}, {"kind", "midi"}, {"name", "UI Clip"},
                     {"startTick", 0}, {"lengthTicks", 7680}, {"noteCount", 2}, {"notes", notes}};
    QJsonArray clips; clips.append(clip);
    QJsonObject track{{"id", 10}, {"name", "Piano UI"}, {"kind", "midi"}, {"color", "#52A2F0"},
                      {"gainDb", -2.0}, {"pan", 0.0}, {"mute", false}, {"solo", false},
                      {"midiClipCount", 1}, {"audioClipCount", 0}, {"midiClips", clips}, {"audioClips", QJsonArray()}};
    QJsonArray tracks; tracks.append(track);
    QJsonObject project{{"id", 1}, {"name", "UI Session"}, {"masterGainDb", 0.0}, {"tracks", tracks}};
    QJsonObject snap{{"sessionId", "ses_ui"}, {"revision", 1}, {"eventSeq", 1}, {"project", project}};
    return QJsonDocument(snap).toJson(QJsonDocument::Compact);
}

} // namespace

class LiveFollowUiTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { daw::ui::registerStudioFonts(); }

    void surfaceLoadsAndBindsRealProjectData() {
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
        QObject* surface = root->findChild<QObject*>(QStringLiteral("followValidationSurface"));
        QVERIFY2(surface != nullptr, "FollowValidationSurface no esta en el shell");
        QVERIFY(controller.agentActivity() != nullptr);

        // Datos reales via ProjectController (snapshot autoritativo).
        controller.project()->applySnapshotBytes(snapshotWithNotes());
        controller.agentActivity()->setLocalIdentity(QStringLiteral("client:cli_ui"), QStringLiteral("cli_ui"), QStringLiteral("owner"));
        controller.agentActivity()->setCoalesceWindowMs(0);
        // Limpiar seleccion persistida de sesiones previas y seleccionar pista/clip.
        controller.project()->selectTrack(10);
        controller.project()->selectClip(100);
        // Poblar el modelo de notas como haria la respuesta real midi.get_clip
        // (en standalone el ControlWorker tiene su propio proyecto vacio; en
        // sesion compartida esta respuesta llega del daemon).
        auto parsed = daw::json::parse(R"({"id":100,"name":"UI Clip","startTick":0,"lengthTicks":7680,"notes":[{"id":1,"pitch":60,"startTick":0,"lengthTicks":240,"velocity":100,"channel":0,"probability":100},{"id":2,"pitch":64,"startTick":240,"lengthTicks":240,"velocity":110,"channel":0,"probability":100}]})");
        QVERIFY(parsed.value.has_value());
        controller.project()->notes()->resetFromClipJson(100, *parsed.value);
        QTRY_COMPARE_WITH_TIMEOUT(controller.project()->noteCount(), 2, 2000);
        QTRY_COMPARE_WITH_TIMEOUT(surface->property("selectedTrackData").toMap().value(QStringLiteral("name")).toString(),
                                  QStringLiteral("Piano UI"), 2000);
        QTRY_COMPARE_WITH_TIMEOUT(surface->property("selectedClipData").toMap().value(QStringLiteral("name")).toString(),
                                  QStringLiteral("UI Clip"), 2000);

        // Cambio de modo y superficie reflejados en el controlador y en la superficie QML.
        controller.agentActivity()->setFollowMode(QStringLiteral("overview"));
        QCOMPARE(controller.agentActivity()->activeEditor(), QStringLiteral("overview"));
        controller.agentActivity()->setFollowSurface(QStringLiteral("highlights_only"));
        QCOMPARE(controller.agentActivity()->followSurface(), QStringLiteral("highlights_only"));
        // Pausa/resume visual desde el contrato QML.
        controller.agentActivity()->toggleSuspend();
        QVERIFY(controller.agentActivity()->suspended());
        controller.agentActivity()->toggleSuspend();
        QVERIFY(!controller.agentActivity()->suspended());
        // Un evento externo simulado no debe romper la superficie ni crear highlights falsos.
        const QByteArray simEvent = QByteArrayLiteral("{\"seq\":2,\"revision\":1,\"type\":\"command\",\"command\":\"midi.add_note\",\"actor\":\"client:cli_mcp\",\"clientId\":\"cli_mcp\",\"ok\":true,\"details\":{\"simulate\":true}}");
        controller.agentActivity()->onRawEvent(simEvent);
        QCOMPARE(controller.agentActivity()->activity()->count(), 2); // snapshot resync + simulacion
        const auto& last = controller.agentActivity()->activity()->groups().last();
        QCOMPARE(last.result, daw::ui::ActivityResult::Simulated);
        QVERIFY(controller.agentActivity()->highlights()->count() == 0);

        if (auto* window = qobject_cast<QQuickWindow*>(root)) window->close();
        controller.stop();
    }
};

int main(int argc, char** argv) {
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QGuiApplication app(argc, argv);
    LiveFollowUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "tst_live_follow_ui.moc"
