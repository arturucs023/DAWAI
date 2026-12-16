// Pruebas Qt de modelos, controladores y gestion de errores (Fase 2):
// modelos reactivos, refresco incremental, seleccion, toasts de error,
// transporte sin audio, MeterBridge, WorkspaceState y coalescencia de refrescos.
#include <QtTest>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <cmath>

#include "json/Json.hpp"
#include "ui/app/AppController.hpp"
#include "ui/app/MeterBridge.hpp"
#include "ui/app/WorkspaceState.hpp"
#include "ui/models/ClipListModel.hpp"
#include "ui/models/MidiNoteModel.hpp"
#include "ui/models/TrackListModel.hpp"

using namespace daw::ui;
namespace json = daw::json;

namespace {

json::Value obj() { return json::Value::object(); }
json::Value kv(std::initializer_list<std::pair<const char*, json::Value>> items) {
    json::Value v = json::Value::object();
    for (const auto& it : items) v.set(it.first, it.second);
    return v;
}

bool waitFor(const std::function<bool()>& pred, int timeoutMs = 6000) {
    QElapsedTimer t;
    t.start();
    while (!pred() && t.elapsed() < timeoutMs) QTest::qWait(5);
    return pred();
}

BridgeReply callP(DispatcherClient& client, const QString& command, const json::Value& params,
                  const RequestOptions& options = {}, int timeoutMs = 5000) {
    BridgeReply reply;
    bool done = false;
    client.request(command, params, options, [&](const BridgeReply& r) {
        reply = r;
        done = true;
    });
    if (!waitFor([&]() { return done; }, timeoutMs)) {
        reply = BridgeReply{};
        reply.ok = false;
        reply.errorCode = QStringLiteral("TEST_TIMEOUT");
        reply.errorMessage = QStringLiteral("timeout esperando respuesta del puente");
    }
    return reply;
}

qint64 idOf(const BridgeReply& reply) {
    auto parsed = json::parse(std::string(reply.resultJson.constData(), static_cast<size_t>(reply.resultJson.size())));
    if (!parsed.value) return 0;
    const auto* id = parsed.value->find("id");
    return (id && id->isNumber()) ? id->asInt() : 0;
}

void startController(AppController& app) {
    DispatcherClient::StartOptions opts;
    opts.audio = false;
    opts.previewAudio = false;
    opts.telemetryIntervalMs = 15;
    app.start(opts);
    QVERIFY2(waitFor([&]() { return app.client()->ready(); }, 5000), "El puente no llego a ready");
}

bool loadFixture(AppController& app, const QString& path) {
    const int before = static_cast<int>(app.project()->refreshCount());
    app.project()->loadProject(path);
    return waitFor([&]() {
        return static_cast<int>(app.project()->refreshCount()) > before && app.project()->trackCount() == 2;
    });
}

bool selectClipByName(AppController& app, const QString& name, qint64& clipIdOut) {
    const auto& rows = app.project()->clips()->rows();
    for (const auto& r : rows) {
        if (r.name == name) {
            clipIdOut = r.id;
            app.project()->selectClip(r.id);
            return true;
        }
    }
    return false;
}

bool selectTrackByName(AppController& app, const QString& name, qint64& trackIdOut) {
    const auto& rows = app.project()->tracks()->rows();
    for (const auto& r : rows) {
        if (r.name == name) {
            trackIdOut = r.id;
            app.project()->selectTrack(r.id);
            return true;
        }
    }
    return false;
}

} // namespace

class ModelsTest : public QObject {
    Q_OBJECT

private:
    QTemporaryDir* m_temp = nullptr;
    QString m_fixturePath;

private slots:
    void initTestCase() {
        m_temp = new QTemporaryDir();
        QVERIFY(m_temp->isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("DAWAI-Test"));
        QCoreApplication::setApplicationName(QStringLiteral("dawai-studio-tests"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_temp->filePath(QStringLiteral("settings")));

        // Fixture reproducible creado con el Dispatcher real (no datos ficticios en modelos).
        m_fixturePath = m_temp->filePath(QStringLiteral("fixture_fase2.daw.json"));
        DispatcherClient seed;
        DispatcherClient::StartOptions opts;
        opts.audio = false;
        opts.previewAudio = false;
        seed.start(opts);
        QVERIFY(waitFor([&]() { return seed.ready(); }));
        QVERIFY(callP(seed, QStringLiteral("project.create"),
                      kv({{"name", json::Value::str("Demo Fase 2")}, {"tempoBpm", json::Value::number(120.0)}})).ok);
        QVERIFY(callP(seed, QStringLiteral("transport.set_tempo"), kv({{"bpm", json::Value::number(128.0)}})).ok);

        const BridgeReply t1 = callP(seed, QStringLiteral("track.create"),
                                     kv({{"kind", json::Value::str("midi")}, {"name", json::Value::str("Bateria")}}));
        QVERIFY(t1.ok);
        const qint64 bateriaId = idOf(t1);
        const BridgeReply c1 = callP(seed, QStringLiteral("midi.create_clip"),
                                     kv({{"trackId", json::Value::integer(bateriaId)}, {"name", json::Value::str("Beat")},
                                         {"startTick", json::Value::integer(0)}, {"lengthTicks", json::Value::integer(3840)}}));
        QVERIFY(c1.ok);
        const qint64 beatId = idOf(c1);
        QVERIFY(callP(seed, QStringLiteral("midi.add_note"),
                      kv({{"trackId", json::Value::integer(bateriaId)}, {"clipId", json::Value::integer(beatId)},
                          {"pitch", json::Value::integer(36)}, {"startTick", json::Value::integer(0)},
                          {"lengthTicks", json::Value::integer(240)}, {"velocity", json::Value::integer(100)}})).ok);
        QVERIFY(callP(seed, QStringLiteral("midi.add_note"),
                      kv({{"trackId", json::Value::integer(bateriaId)}, {"clipId", json::Value::integer(beatId)},
                          {"pitch", json::Value::integer(38)}, {"startTick", json::Value::integer(480)},
                          {"lengthTicks", json::Value::integer(240)}, {"velocity", json::Value::integer(96)}})).ok);

        const BridgeReply t2 = callP(seed, QStringLiteral("track.create"),
                                     kv({{"kind", json::Value::str("midi")}, {"name", json::Value::str("Bajo")}}));
        QVERIFY(t2.ok);
        const qint64 bajoId = idOf(t2);
        QVERIFY(callP(seed, QStringLiteral("midi.create_clip"),
                      kv({{"trackId", json::Value::integer(bajoId)}, {"name", json::Value::str("Bajo Clip")},
                          {"startTick", json::Value::integer(0)}, {"lengthTicks", json::Value::integer(1920)}})).ok);

        RequestOptions saveOpts;
        saveOpts.grantDirectory = m_temp->path();
        const BridgeReply saved = callP(seed, QStringLiteral("project.save"),
                                        kv({{"path", json::Value::str(m_fixturePath.toStdString())}}), saveOpts);
        QVERIFY2(saved.ok, qPrintable(saved.errorCode + " " + saved.errorMessage));
        QVERIFY(QFileInfo::exists(m_fixturePath));
        seed.stop();
    }

    void cleanupTestCase() {
        delete m_temp;
        m_temp = nullptr;
    }

    void loadProjectPopulatesModelsAndSelection() {
        AppController app;
        startController(app);
        QVERIFY2(loadFixture(app, m_fixturePath), "No se cargo el fixture en los modelos");
        auto* project = app.project();
        QCOMPARE(project->projectName(), QStringLiteral("Demo Fase 2"));
        QCOMPARE(project->trackCount(), 2);
        QCOMPARE(project->clipCount(), 2);
        QCOMPARE(project->tracks()->rowCount(), 2);
        QCOMPARE(project->clips()->rowCount(), 2);
        QCOMPARE(project->trackClips()->count(), 0); // sin pista seleccionada aun
        QCOMPARE(project->selectedTrackId(), qint64(0));
        QCOMPARE(project->selectedClipId(), qint64(0));

        const auto& trows = project->tracks()->rows();
        QCOMPARE(trows.at(0).name, QStringLiteral("Bateria"));
        QCOMPARE(trows.at(0).kind, QStringLiteral("midi"));
        QCOMPARE(trows.at(0).midiClipCount, 1);
        QCOMPARE(trows.at(1).name, QStringLiteral("Bajo"));
        QCOMPARE(project->tracks()->data(project->tracks()->index(0, 0), TrackListModel::NameRole).toString(),
                 QStringLiteral("Bateria"));
        QCOMPARE(project->tracks()->data(project->tracks()->index(0, 0), TrackListModel::TrackIdRole).toLongLong(),
                 trows.at(0).id);

        qint64 bateriaId = 0;
        QVERIFY(selectTrackByName(app, QStringLiteral("Bateria"), bateriaId));
        QCOMPARE(project->selectedTrackId(), bateriaId);
        QCOMPARE(project->trackClips()->trackId(), bateriaId);
        QCOMPARE(project->trackClips()->count(), 1);
        QCOMPARE(project->trackClips()->data(project->trackClips()->index(0, 0), ClipListModel::NameRole).toString(),
                 QStringLiteral("Beat"));

        qint64 beatId = 0;
        QVERIFY(selectClipByName(app, QStringLiteral("Beat"), beatId));
        QVERIFY(waitFor([&]() { return project->noteCount() == 2; }));
        QCOMPARE(project->selectedClipId(), beatId);
        QCOMPARE(project->selectedClipKind(), QStringLiteral("midi"));
        QCOMPARE(project->selectedClipName(), QStringLiteral("Beat"));
        const auto& nrows = project->notes()->rows();
        QCOMPARE(nrows.size(), 2);
        QCOMPARE(nrows.at(0).pitch, 36);
        QCOMPARE(nrows.at(1).pitch, 38);
        QCOMPARE(nrows.at(1).velocity, 96);
        QCOMPARE(project->notes()->clipId(), beatId);

        // Cambiar de pista limpia la seleccion de clip incompatible.
        qint64 bajoId = 0;
        QVERIFY(selectTrackByName(app, QStringLiteral("Bajo"), bajoId));
        QCOMPARE(project->selectedClipId(), qint64(0));
        QCOMPARE(project->noteCount(), 0);
        QCOMPARE(project->trackClips()->count(), 1);
        QCOMPARE(project->trackClips()->data(project->trackClips()->index(0, 0), ClipListModel::NameRole).toString(),
                 QStringLiteral("Bajo Clip"));
        app.stop();
    }

    void incrementalNoteEditsDoNotReloadProject() {
        AppController app;
        startController(app);
        QVERIFY(loadFixture(app, m_fixturePath));
        auto* project = app.project();
        qint64 trackId = 0;
        QVERIFY(selectTrackByName(app, QStringLiteral("Bateria"), trackId));
        qint64 clipId = 0;
        QVERIFY(selectClipByName(app, QStringLiteral("Beat"), clipId));
        QVERIFY(waitFor([&]() { return project->noteCount() == 2; }));

        const quint64 refreshBefore = project->refreshCount();
        const qint64 versionBefore = app.client()->stateVersion();
        QSignalSpy trackResetSpy(project->tracks(), &QAbstractItemModel::modelReset);
        QSignalSpy clipResetSpy(project->clips(), &QAbstractItemModel::modelReset);

        project->addNoteToSelectedClip(40, 960, 240, 110);
        QVERIFY2(waitFor([&]() { return project->noteCount() == 3; }),
                 "La nota nueva no se reflejo en MidiNoteModel");
        QCOMPARE(project->refreshCount(), refreshBefore); // sin project.get
        QCOMPARE(trackResetSpy.count(), 0);
        QCOMPARE(clipResetSpy.count(), 0);
        QCOMPARE(app.client()->stateVersion(), versionBefore + 1);

        qint64 newNoteId = 0;
        for (const auto& r : project->notes()->rows()) {
            if (r.pitch == 40) {
                newNoteId = r.id;
                QCOMPARE(r.velocity, 110);
                QCOMPARE(r.startTick, qint64(960));
            }
        }
        QVERIFY(newNoteId > 0);

        project->deleteNoteFromSelectedClip(newNoteId);
        QVERIFY2(waitFor([&]() { return project->noteCount() == 2; }),
                 "La nota borrada no desaparecio de MidiNoteModel");
        QCOMPARE(project->refreshCount(), refreshBefore);
        QCOMPARE(trackResetSpy.count(), 0);
        QCOMPARE(clipResetSpy.count(), 0);
        QCOMPARE(app.client()->stateVersion(), versionBefore + 2);

        // El estado real del proyecto coincide con el modelo (consulta al dispatcher).
        const BridgeReply clip = callP(*app.client(), QStringLiteral("midi.get_clip"),
                                       kv({{"trackId", json::Value::integer(trackId)},
                                           {"clipId", json::Value::integer(clipId)}}));
        QVERIFY(clip.ok);
        auto parsed = json::parse(std::string(clip.resultJson.constData(), static_cast<size_t>(clip.resultJson.size())));
        QVERIFY(parsed.value);
        QCOMPARE(static_cast<int>(parsed.value->find("notes")->asArray().size()), 2);
        app.stop();
    }

    void createTrackIncrementalAndToastHandling() {
        AppController app;
        startController(app);
        auto* project = app.project();
        QCOMPARE(project->trackCount(), 0);
        QCOMPARE(app.client()->stateVersion(), qint64(0));

        project->createTrack(QStringLiteral("midi"), QStringLiteral("Nueva"));
        QVERIFY2(waitFor([&]() { return project->trackCount() == 1; }), "track.create no actualizo TrackListModel");
        QCOMPARE(project->tracks()->rows().at(0).name, QStringLiteral("Nueva"));
        QCOMPARE(project->refreshCount(), quint64(0)); // upsert incremental, sin project.get
        QCOMPARE(app.client()->stateVersion(), qint64(1));
        QCOMPARE(app.toasts()->count(), 0);

        // Error real del dispatcher (audio deshabilitado) -> toast de error.
        const BridgeReply play = callP(*app.client(), QStringLiteral("transport.play"), obj(),
                                       RequestOptions{}, 5000);
        QVERIFY(!play.ok);
        QCOMPARE(play.errorCode, QStringLiteral("TRANSPORT_ERROR"));
        QVERIFY(waitFor([&]() { return app.toasts()->count() >= 1; }));
        bool foundToast = false;
        for (int i = 0; i < app.toasts()->rowCount(); ++i) {
            const QModelIndex idx = app.toasts()->index(i, 0);
            if (idx.data(ToastModel::CodeRole).toString() == QStringLiteral("TRANSPORT_ERROR")) {
                foundToast = true;
                QCOMPARE(idx.data(ToastModel::SeverityRole).toString(), QStringLiteral("error"));
                QVERIFY(idx.data(ToastModel::MessageRole).toString().contains(QStringLiteral("TRANSPORT_ERROR")));
            }
        }
        QVERIFY(foundToast);
        const int toastCountAfterError = app.toasts()->count();

        // Una solicitud sustituida por coalescencia se cancela sin generar toast.
        std::atomic<int> cbCount{0};
        std::atomic<int> cancelledCount{0};
        RequestOptions readOpts;
        readOpts.coalesceKey = QStringLiteral("test:read");
        readOpts.notifyOnError = true;
        for (int i = 0; i < 2; ++i) {
            app.client()->requestObject(QStringLiteral("project.get"), readOpts, [&](const BridgeReply& r) {
                if (r.cancelled) cancelledCount.fetch_add(1);
                cbCount.fetch_add(1);
            });
        }
        QVERIFY(waitFor([&]() { return cbCount.load() == 2; }));
        QVERIFY(cancelledCount.load() >= 1);
        QTest::qWait(60);
        QCOMPARE(app.toasts()->count(), toastCountAfterError);
        app.stop();
    }

    void invalidProjectLoadShowsToast() {
        AppController app;
        startController(app);
        const QString missing = QDir(QDir::tempPath()).filePath(QStringLiteral("dawai_no_existe_fase2.daw.json"));
        if (QFileInfo::exists(missing)) QFile::remove(missing);
        app.project()->loadProject(missing);
        QVERIFY(waitFor([&]() { return app.toasts()->count() >= 1; }));
        bool found = false;
        for (int i = 0; i < app.toasts()->rowCount(); ++i) {
            const QModelIndex idx = app.toasts()->index(i, 0);
            if (idx.data(ToastModel::CodeRole).toString() == QStringLiteral("IO_ERROR")) found = true;
        }
        QVERIFY2(found, "No se mostro toast IO_ERROR al cargar un proyecto inexistente");
        QCOMPARE(app.project()->projectName(), QStringLiteral("Untitled"));
        QCOMPARE(app.project()->trackCount(), 0);
        app.stop();
    }

    void transportControllerWithoutAudio() {
        AppController app;
        startController(app);
        auto* transport = app.transport();
        QVERIFY(transport != nullptr);
        QVERIFY(!transport->audioReady());
        QVERIFY(waitFor([&]() { return qAbs(transport->tempoBpm() - 120.0) < 0.01; }));

        transport->setTempo(132.5);
        QVERIFY2(waitFor([&]() { return qAbs(transport->tempoBpm() - 132.5) < 0.01; }),
                 qPrintable(QStringLiteral("tempo=%1").arg(transport->tempoBpm())));
        QVERIFY(app.client()->stateVersion() >= 1);

        transport->seekTick(1920);
        QVERIFY2(waitFor([&]() { return transport->positionTicks() == 1920; }),
                 qPrintable(QStringLiteral("position=%1").arg(transport->positionTicks())));

        transport->play();
        QVERIFY(waitFor([&]() { return app.toasts()->count() >= 1; }));
        QVERIFY(!transport->playing());
        int errorToasts = 0;
        for (int i = 0; i < app.toasts()->rowCount(); ++i) {
            if (app.toasts()->index(i, 0).data(ToastModel::CodeRole).toString() == QStringLiteral("TRANSPORT_ERROR"))
                ++errorToasts;
        }
        QVERIFY(errorToasts >= 1);
        const int toastsBeforeStop = app.toasts()->count();
        transport->stop();
        QTest::qWait(80);
        QCOMPARE(app.toasts()->count(), toastsBeforeStop); // stop sin error no genera toast

        // MeterBridge: ataque, dB, peak-hold y caida (unidad aislada).
        MeterBridge meter;
        meter.setTelemetry(100, true, false, 120.0, 0.5, true, 48000, 2, QStringLiteral("dev"), QString());
        QVERIFY(qAbs(meter.outputPeakDb() - (-6.0206)) < 0.05);
        QVERIFY(qAbs(meter.peakHoldDb() - (-6.0206)) < 0.05);
        QCOMPARE(meter.positionTicks(), qint64(100));
        QVERIFY(meter.positionKnown());
        QVERIFY(!meter.playing());
        QCOMPARE(meter.tempoBpm(), 120.0);
        QTest::qWait(140);
        meter.setTelemetry(200, true, true, 121.0, 0.1, true, 48000, 2, QStringLiteral("dev"), QString());
        const double decayed = meter.outputPeakDb();
        QVERIFY2(decayed < -6.1 && decayed > -12.0, qPrintable(QStringLiteral("displayDb=%1").arg(decayed)));
        QVERIFY(meter.peakHoldDb() >= decayed);
        QCOMPARE(meter.positionTicks(), qint64(200));
        QVERIFY(meter.playing());
        QCOMPARE(meter.tempoBpm(), 121.0);
        meter.applyTransportSnapshot(false, 999, 120.0, 48000);
        QVERIFY(!meter.playing());
        QCOMPARE(meter.tempoBpm(), 120.0);
        app.stop();
    }

    void workspaceStatePersistsAndClamps() {
        const QString iniPath = m_temp->filePath(QStringLiteral("workspace_test.ini"));
        {
            WorkspaceState ws(new QSettings(iniPath, QSettings::IniFormat));
            QSignalSpy viewSpy(&ws, &WorkspaceState::activeViewChanged);
            QSignalSpy widthSpy(&ws, &WorkspaceState::leftPanelWidthChanged);
            QCOMPARE(ws.activeView(), QStringLiteral("shell"));
            QCOMPARE(ws.theme(), QStringLiteral("dark"));
            QCOMPARE(ws.windowWidth(), 1280);
            ws.setActiveView(QStringLiteral("arrangement"));
            ws.setWindowWidth(1600);
            ws.setWindowHeight(900);
            ws.setLeftPanelWidth(9999); // clamp a 640
            ws.setRightPanelWidth(320);
            ws.setPreferredDevice(QStringLiteral("Salida 1"));
            ws.setValue(QStringLiteral("extra/key"), 42);
            QCOMPARE(ws.leftPanelWidth(), 640);
            QCOMPARE(viewSpy.count(), 1);
            QCOMPARE(widthSpy.count(), 1);
            ws.setActiveView(QStringLiteral("arrangement")); // sin cambio -> sin señal
            QCOMPARE(viewSpy.count(), 1);
        }
        {
            WorkspaceState ws(new QSettings(iniPath, QSettings::IniFormat));
            QCOMPARE(ws.activeView(), QStringLiteral("arrangement"));
            QCOMPARE(ws.theme(), QStringLiteral("dark"));
            QCOMPARE(ws.windowWidth(), 1600);
            QCOMPARE(ws.windowHeight(), 900);
            QCOMPARE(ws.leftPanelWidth(), 640);
            QCOMPARE(ws.rightPanelWidth(), 320);
            QCOMPARE(ws.preferredDevice(), QStringLiteral("Salida 1"));
            QCOMPARE(ws.value(QStringLiteral("extra/key")).toInt(), 42);
            ws.setTheme(QStringLiteral("light"));
            QCOMPARE(ws.theme(), QStringLiteral("light"));
        }
        {
            WorkspaceState ws(new QSettings(iniPath, QSettings::IniFormat));
            // Tema claro aun no validado: loadDefaults lo normaliza a oscuro.
            QCOMPARE(ws.theme(), QStringLiteral("dark"));
            ws.setWindowWidth(10); // clamp a 960
            QCOMPARE(ws.windowWidth(), 960);
        }
    }

    void refreshAllCoalescesAndIgnoresStaleGeneration() {
        AppController app;
        startController(app);
        QVERIFY(loadFixture(app, m_fixturePath));
        auto* project = app.project();
        const quint64 before = project->refreshCount();
        const qint64 versionBefore = app.client()->stateVersion();
        project->refreshAll();
        project->refreshAll();
        QVERIFY2(waitFor([&]() { return project->refreshCount() == before + 1; }),
                 qPrintable(QStringLiteral("refreshCount=%1 before=%2").arg(project->refreshCount()).arg(before)));
        QTest::qWait(120);
        QCOMPARE(project->refreshCount(), before + 1);
        QCOMPARE(app.client()->stateVersion(), versionBefore);
        QCOMPARE(project->trackCount(), 2);
        QVERIFY(app.client()->coalescedCount() >= 1);
        app.stop();
    }
};

QTEST_MAIN(ModelsTest)
#include "tst_models.moc"
