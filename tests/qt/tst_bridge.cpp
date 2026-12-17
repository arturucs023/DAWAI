// Pruebas Qt del puente C++/QML (Fase 2): hilo de control, cola priorizada,
// errores, permisos, allowDir, coalescencia, cancelacion, cierre limpio,
// editor sin deadlock y sincronizacion de estado.
#include <QtTest>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QThread>
#include <atomic>
#include <thread>

#include "json/Json.hpp"
#include "ui/bridge/ControlWorker.hpp"
#include "ui/bridge/DispatcherClient.hpp"
#include "ui/bridge/PermissionPolicy.hpp"
#include "ui/bridge/PluginEditorTypes.hpp"

using namespace daw::ui;
namespace json = daw::json;

namespace {

json::Value obj() { return json::Value::object(); }
json::Value kv(std::initializer_list<std::pair<const char*, json::Value>> items) {
    json::Value v = json::Value::object();
    for (const auto& it : items) v.set(it.first, it.second);
    return v;
}

bool waitFor(const std::function<bool()>& pred, int timeoutMs = 5000) {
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

BridgeReply call(DispatcherClient& client, const QString& command, const RequestOptions& options = {},
                 int timeoutMs = 5000) {
    return callP(client, command, obj(), options, timeoutMs);
}

json::Value parseReply(const BridgeReply& reply) {
    auto parsed = json::parse(std::string(reply.resultJson.constData(), static_cast<size_t>(reply.resultJson.size())));
    return parsed.value ? *parsed.value : json::Value::null();
}

qint64 idOf(const BridgeReply& reply) {
    const json::Value v = parseReply(reply);
    const auto* id = v.find("id");
    return (id && id->isNumber()) ? id->asInt() : 0;
}

qint64 lastNoteId(const BridgeReply& reply) {
    const json::Value v = parseReply(reply);
    const auto* notes = v.find("notes");
    if (!notes || !notes->isArray() || notes->asArray().empty()) return 0;
    const auto& last = notes->asArray().back();
    const auto* id = last.find("id");
    return (id && id->isNumber()) ? id->asInt() : 0;
}

void startNoAudio(DispatcherClient& client, int telemetryMs = 10) {
    DispatcherClient::StartOptions opts;
    opts.audio = false;
    opts.previewAudio = false;
    opts.telemetryIntervalMs = telemetryMs;
    client.start(opts);
}

} // namespace

class BridgeTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        qRegisterMetaType<BridgeReply>("daw::ui::BridgeReply");
    }

    void roundTripAndThreadAffinity() {
        DispatcherClient client;
        startNoAudio(client);
        QVERIFY(waitFor([&]() { return client.ready(); }));
        QVERIFY(client.workerThread() != nullptr);
        QVERIFY(client.workerThread() != QThread::currentThread());
        QVERIFY(client.workerThread()->isRunning());
        QVERIFY(!client.audioReady());

        const BridgeReply r = call(client, QStringLiteral("transport.get"));
        QVERIFY2(r.ok, qPrintable(r.errorCode + ": " + r.errorMessage));
        QCOMPARE(r.errorCode, QString());
        const json::Value j = parseReply(r);
        QVERIFY(j.find("tempoBpm") != nullptr);
        QCOMPARE(j.find("tempoBpm")->asDouble(), 120.0);
        QVERIFY(r.stateVersion >= 0);

        QThread* callbackThread = nullptr;
        bool done = false;
        client.requestObject(QStringLiteral("transport.get"), RequestOptions{}, [&](const BridgeReply& reply) {
            callbackThread = QThread::currentThread();
            done = reply.ok;
        });
        QVERIFY(waitFor([&]() { return done; }));
        QCOMPARE(callbackThread, QThread::currentThread());
        QCOMPARE(callbackThread, qApp->thread());

        client.stop();
        QVERIFY(!client.workerThread()->isRunning());
        QCOMPARE(client.pendingCount(), 0);
        QVERIFY(client.closing());
    }

    void requestBeforeStartAndAfterCloseFailGracefully() {
        DispatcherClient client;
        BridgeReply before;
        bool beforeDone = false;
        client.requestObject(QStringLiteral("transport.get"), RequestOptions{}, [&](const BridgeReply& r) {
            before = r;
            beforeDone = true;
        });
        QVERIFY(waitFor([&]() { return beforeDone; }));
        QVERIFY(!before.ok);
        QCOMPARE(before.errorCode, QStringLiteral("INVALID_OPERATION"));

        startNoAudio(client);
        QVERIFY(waitFor([&]() { return client.ready(); }));
        client.stop();

        BridgeReply after;
        bool afterDone = false;
        client.requestObject(QStringLiteral("transport.get"), RequestOptions{}, [&](const BridgeReply& r) {
            after = r;
            afterDone = true;
        });
        QVERIFY(waitFor([&]() { return afterDone; }));
        QVERIFY(!after.ok);
        QVERIFY(after.cancelled);
    }

    void errorsAndValidation() {
        DispatcherClient client;
        startNoAudio(client);
        QVERIFY(waitFor([&]() { return client.ready(); }));
        const qint64 v0 = client.stateVersion();

        const BridgeReply unsupported = call(client, QStringLiteral("no.existe"));
        QVERIFY(!unsupported.ok);
        QCOMPARE(unsupported.errorCode, QStringLiteral("UNSUPPORTED"));

        const BridgeReply badTempo = callP(client, QStringLiteral("transport.set_tempo"),
                                           kv({{"bpm", json::Value::number(9999.0)}}));
        QVERIFY(!badTempo.ok);
        QCOMPARE(badTempo.errorCode, QStringLiteral("VALIDATION_OUT_OF_RANGE"));
        QCOMPARE(client.stateVersion(), v0);
    }

    void permissionsConfirmationAndSimulate() {
        DispatcherClient client;
        startNoAudio(client);
        QVERIFY(waitFor([&]() { return client.ready(); }));

        const BridgeReply tr = callP(client, QStringLiteral("track.create"),
                                     kv({{"kind", json::Value::str("midi")}, {"name", json::Value::str("Pista")}}));
        QVERIFY2(tr.ok, qPrintable(tr.errorCode));
        const qint64 trackId = idOf(tr);
        QVERIFY(trackId > 0);

        const BridgeReply cr = callP(client, QStringLiteral("midi.create_clip"),
                                     kv({{"trackId", json::Value::integer(trackId)},
                                         {"name", json::Value::str("Clip")}, {"lengthTicks", json::Value::integer(3840)}}));
        QVERIFY2(cr.ok, qPrintable(cr.errorCode));
        const qint64 clipId = idOf(cr);
        QVERIFY(clipId > 0);

        json::Value noteParams = kv({{"trackId", json::Value::integer(trackId)},
                                     {"clipId", json::Value::integer(clipId)},
                                     {"pitch", json::Value::integer(60)},
                                     {"startTick", json::Value::integer(0)},
                                     {"lengthTicks", json::Value::integer(240)},
                                     {"velocity", json::Value::integer(100)}});
        const BridgeReply nr = callP(client, QStringLiteral("midi.add_note"), noteParams);
        QVERIFY2(nr.ok, qPrintable(nr.errorCode));
        // midi.add_note devuelve el clip completo; el id de la nota nueva es el ultimo de notes.
        const qint64 noteId = lastNoteId(nr);
        QVERIFY(noteId > 0);

        // Borrar sin confirmacion explicita: la politica no concede delete.
        const BridgeReply denied = callP(client, QStringLiteral("midi.delete_note"),
                                         kv({{"trackId", json::Value::integer(trackId)},
                                             {"clipId", json::Value::integer(clipId)},
                                             {"noteId", json::Value::integer(noteId)}}));
        QVERIFY(!denied.ok);
        QCOMPARE(denied.errorCode, QStringLiteral("PERMISSION_DENIED"));

        // Con confirmacion explicita (confirmedDestructive) se concede delete+confirm.
        RequestOptions confirmOpts;
        confirmOpts.confirmedDestructive = true;
        const BridgeReply deleted = callP(client, QStringLiteral("midi.delete_note"),
                                          kv({{"trackId", json::Value::integer(trackId)},
                                              {"clipId", json::Value::integer(clipId)},
                                              {"noteId", json::Value::integer(noteId)}}),
                                          confirmOpts);
        QVERIFY2(deleted.ok, qPrintable(deleted.errorCode));

        // track.delete sin confirmar falla; confirmado funciona.
        const BridgeReply trackDenied = callP(client, QStringLiteral("track.delete"),
                                              kv({{"trackId", json::Value::integer(trackId)}}));
        QVERIFY(!trackDenied.ok);
        QCOMPARE(trackDenied.errorCode, QStringLiteral("PERMISSION_DENIED"));

        // Dry-run (simulate) no muta ni cambia stateVersion.
        const qint64 vBefore = client.stateVersion();
        RequestOptions simOpts;
        simOpts.simulate = true;
        const BridgeReply sim = callP(client, QStringLiteral("transport.set_tempo"),
                                      kv({{"bpm", json::Value::number(140.0)}}), simOpts);
        QVERIFY2(sim.ok, qPrintable(sim.errorCode));
        QCOMPARE(client.stateVersion(), vBefore);
        const BridgeReply tg = call(client, QStringLiteral("transport.get"));
        QCOMPARE(parseReply(tg).find("tempoBpm")->asDouble(), 120.0);

        const BridgeReply trackDeleted = callP(client, QStringLiteral("track.delete"),
                                               kv({{"trackId", json::Value::integer(trackId)}}), confirmOpts);
        QVERIFY2(trackDeleted.ok, qPrintable(trackDeleted.errorCode));
    }

    void allowDirAndUserConfirmation() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path = temp.filePath(QStringLiteral("proyecto_prueba.daw.json"));
        json::Value saveParams = kv({{"path", json::Value::str(path.toStdString())}});

        DispatcherClient client;
        startNoAudio(client);
        QVERIFY(waitFor([&]() { return client.ready(); }));

        // Sin concesion de directorio: PERMISSION_DENIED (el temp esta fuera del cwd).
        const BridgeReply denied = callP(client, QStringLiteral("project.save"), saveParams);
        QVERIFY(!denied.ok);
        QCOMPARE(denied.errorCode, QStringLiteral("PERMISSION_DENIED"));
        QVERIFY(!QFile::exists(path));

        // Con grantDirectory en la misma solicitud: se concede y guarda.
        RequestOptions saveOpts;
        saveOpts.grantDirectory = temp.path();
        const BridgeReply saved = callP(client, QStringLiteral("project.save"), saveParams, saveOpts);
        QVERIFY2(saved.ok, qPrintable(saved.errorCode + " " + saved.errorMessage));
        QVERIFY(QFile::exists(path));

        // project.load sobre proyecto no vacio exige confirmacion del usuario.
        const BridgeReply tc = callP(client, QStringLiteral("track.create"),
                                     kv({{"kind", json::Value::str("midi")}, {"name", json::Value::str("X")}}));
        QVERIFY(tc.ok);
        const BridgeReply loadNoConfirm = callP(client, QStringLiteral("project.load"), saveParams);
        QVERIFY(!loadNoConfirm.ok);
        QCOMPARE(loadNoConfirm.errorCode, QStringLiteral("CONFIRMATION_REQUIRED"));
        RequestOptions loadOpts;
        loadOpts.userConfirmed = true;
        const BridgeReply loaded = callP(client, QStringLiteral("project.load"), saveParams, loadOpts);
        QVERIFY2(loaded.ok, qPrintable(loaded.errorCode));

        // grantDirectory() publico: se procesa con prioridad alta antes del comando siguiente.
        QTemporaryDir temp2;
        QVERIFY(temp2.isValid());
        const QString path2 = temp2.filePath(QStringLiteral("segundo.daw.json"));
        client.grantDirectory(temp2.path());
        const BridgeReply saved2 = callP(client, QStringLiteral("project.save"),
                                         kv({{"path", json::Value::str(path2.toStdString())}}));
        QVERIFY2(saved2.ok, qPrintable(saved2.errorCode + " " + saved2.errorMessage));
        QVERIFY(QFile::exists(path2));
    }

    void coalescingBurstConverges() {
        DispatcherClient client;
        startNoAudio(client);
        QVERIFY(waitFor([&]() { return client.ready(); }));

        constexpr int kN = 250;
        std::atomic<int> callbacks{0};
        std::atomic<int> canceled{0};
        std::atomic<int> okCount{0};
        std::atomic<int> badErrors{0};
        std::atomic<bool> allGuiThread{true};
        QThread* guiThread = QThread::currentThread();
        const double lastBpm = 100.0 + (kN - 1) * 0.5;
        for (int i = 0; i < kN; ++i) {
            const double bpm = 100.0 + i * 0.5;
            RequestOptions opts;
            opts.coalesceKey = QStringLiteral("test:tempo");
            opts.priority = RequestPriority::Interactive;
            opts.notifyOnError = true;
            client.request(QStringLiteral("transport.set_tempo"),
                           kv({{"bpm", json::Value::number(bpm)}}), opts, [&](const BridgeReply& r) {
                               if (QThread::currentThread() != guiThread) allGuiThread.store(false);
                               if (r.cancelled) canceled.fetch_add(1);
                               else if (r.ok) okCount.fetch_add(1);
                               else badErrors.fetch_add(1);
                               callbacks.fetch_add(1);
                           });
        }
        QVERIFY2(waitFor([&]() { return callbacks.load() == kN; }, 10000),
                 qPrintable(QStringLiteral("callbacks=%1").arg(callbacks.load())));
        QVERIFY(allGuiThread.load());
        QVERIFY2(client.coalescedCount() > 0, "La rafaga no llego a coalescer ninguna solicitud");
        QCOMPARE(canceled.load() + okCount.load(), kN);
        QCOMPARE(badErrors.load(), 0);
        QCOMPARE(client.pendingCount(), 0);

        const BridgeReply tg = call(client, QStringLiteral("transport.get"));
        QVERIFY(tg.ok);
        const double finalBpm = parseReply(tg).find("tempoBpm")->asDouble();
        QVERIFY2(qAbs(finalBpm - lastBpm) < 0.001, qPrintable(QStringLiteral("tempo final=%1 esperado=%2").arg(finalBpm).arg(lastBpm)));
    }

    void cancelPendingSettlesCallbacksAndKeepsWorkerHealthy() {
        DispatcherClient client;
        startNoAudio(client);
        QVERIFY(waitFor([&]() { return client.ready(); }));

        constexpr int kN = 200;
        std::atomic<int> callbacks{0};
        std::atomic<int> canceled{0};
        std::atomic<int> okCount{0};
        for (int i = 0; i < kN; ++i) {
            RequestOptions opts;
            opts.priority = RequestPriority::Background;
            opts.notifyOnError = false;
            client.requestObject(QStringLiteral("track.list"), opts, [&](const BridgeReply& r) {
                if (r.cancelled) canceled.fetch_add(1);
                else if (r.ok) okCount.fetch_add(1);
                callbacks.fetch_add(1);
            });
        }
        client.cancelPending();
        QCOMPARE(client.pendingCount(), 0);
        QVERIFY2(waitFor([&]() { return callbacks.load() == kN; }, 5000),
                 qPrintable(QStringLiteral("callbacks=%1 de %2").arg(callbacks.load()).arg(kN)));
        QCOMPARE(canceled.load() + okCount.load(), kN);

        // El worker sigue sano tras cancelar.
        const BridgeReply tg = call(client, QStringLiteral("transport.get"));
        QVERIFY2(tg.ok, qPrintable(tg.errorCode));
    }

    void cleanShutdownWithQueuedBurst() {
        std::atomic<int> callbacks{0};
        QThread* workerThread = nullptr;
        {
            DispatcherClient client;
            startNoAudio(client);
            QVERIFY(waitFor([&]() { return client.ready(); }));
            workerThread = client.workerThread();
            constexpr int kN = 500;
            for (int i = 0; i < kN; ++i) {
                RequestOptions opts;
                opts.priority = RequestPriority::Background;
                opts.notifyOnError = false;
                client.requestObject(QStringLiteral("track.list"), opts, [&](const BridgeReply&) {
                    callbacks.fetch_add(1);
                });
            }
            QElapsedTimer t;
            t.start();
            client.stop();
            const qint64 elapsed = t.elapsed();
            QVERIFY2(elapsed < 5000, qPrintable(QStringLiteral("stop tardo %1 ms").arg(elapsed)));
            QVERIFY(!workerThread->isRunning());
            QCOMPARE(client.pendingCount(), 0);
            client.stop(); // idempotente
            QVERIFY2(waitFor([&]() { return callbacks.load() == kN; }, 5000),
                     qPrintable(QStringLiteral("callbacks=%1 de %2").arg(callbacks.load()).arg(kN)));
            QVERIFY(!workerThread->isRunning());
        }
    }

    void editorHookNoDeadlockAndWaitHelper() {
        // 1) Helper de espera: timeout, cancelacion por abortFlag y exito.
        {
            auto state = std::make_shared<EditorCallState>();
            std::string err;
            bool ok = true;
            QElapsedTimer t;
            t.start();
            std::thread th([&]() { ok = waitForEditorCall(state, nullptr, 80, err); });
            th.join();
            QVERIFY(!ok);
            QVERIFY(err.find("tiempo de espera") != std::string::npos);
            QVERIFY(t.elapsed() < 2000);
        }
        {
            auto state = std::make_shared<EditorCallState>();
            auto abortFlag = std::make_shared<std::atomic<bool>>(false);
            std::string err;
            bool ok = true;
            QElapsedTimer t;
            t.start();
            std::thread th([&]() { ok = waitForEditorCall(state, abortFlag, 3000, err); });
            QTest::qWait(40);
            abortFlag->store(true);
            th.join();
            QVERIFY(!ok);
            QVERIFY(err.find("cancelada") != std::string::npos);
            QVERIFY(t.elapsed() < 2000);
        }
        {
            auto state = std::make_shared<EditorCallState>();
            std::string err;
            bool ok = false;
            std::thread th([&]() { ok = waitForEditorCall(state, nullptr, 2000, err); });
            QTest::qWait(30);
            {
                std::lock_guard<std::mutex> lk(state->mutex);
                state->done = true;
                state->ok = true;
            }
            state->cv.notify_all();
            th.join();
            QVERIFY(ok);
        }

        // 2) plugin.open_editor/close_editor sin motor no se quedan colgados.
        DispatcherClient client;
        startNoAudio(client);
        QVERIFY(waitFor([&]() { return client.ready(); }));
        const BridgeReply tr = callP(client, QStringLiteral("track.create"),
                                     kv({{"kind", json::Value::str("midi")}, {"name", json::Value::str("P")}}));
        QVERIFY(tr.ok);
        const qint64 trackId = idOf(tr);
        QElapsedTimer t;
        t.start();
        const BridgeReply open = callP(client, QStringLiteral("plugin.open_editor"),
                                       kv({{"trackId", json::Value::integer(trackId)}, {"effectId", json::Value::integer(0)}}));
        QVERIFY(!open.ok);
        QCOMPARE(open.errorCode, QStringLiteral("TRANSPORT_ERROR"));
        QVERIFY(t.elapsed() < 1500);
        const BridgeReply close = callP(client, QStringLiteral("plugin.close_editor"),
                                        kv({{"trackId", json::Value::integer(trackId)}, {"effectId", json::Value::integer(0)}}));
        QVERIFY(close.ok);
        QVERIFY(t.elapsed() < 2500);
    }

    void concurrentAsyncMutationsStayConsistent() {
        DispatcherClient client;
        startNoAudio(client);
        QVERIFY(waitFor([&]() { return client.ready(); }));
        QThread* guiThread = QThread::currentThread();
        std::atomic<bool> allGui{true};

        constexpr int kTracks = 12;
        std::atomic<int> created{0};
        std::atomic<int> failed{0};
        for (int i = 0; i < kTracks; ++i) {
            RequestOptions opts;
            opts.priority = RequestPriority::Interactive;
            client.request(QStringLiteral("track.create"),
                           kv({{"kind", json::Value::str(i % 2 ? "audio" : "midi")},
                               {"name", json::Value::str(("Pista " + std::to_string(i)).c_str())}}),
                           opts, [&](const BridgeReply& r) {
                               if (QThread::currentThread() != guiThread) allGui.store(false);
                               if (r.ok) created.fetch_add(1);
                               else failed.fetch_add(1);
                           });
        }
        QVERIFY2(waitFor([&]() { return created.load() + failed.load() == kTracks; }, 8000),
                 qPrintable(QStringLiteral("created=%1 failed=%2").arg(created.load()).arg(failed.load())));
        QVERIFY(allGui.load());
        QCOMPARE(failed.load(), 0);

        const BridgeReply pg = call(client, QStringLiteral("project.get"));
        QVERIFY(pg.ok);
        const json::Value proj = parseReply(pg);
        QCOMPARE(static_cast<int>(proj.find("tracks")->asArray().size()), kTracks);
        QCOMPARE(client.stateVersion(), pg.stateVersion);
        QCOMPARE(client.stateVersion(), static_cast<qint64>(kTracks));

        // Mezcla de comandos sin esperar: el estado final refleja la ultima mutacion.
        std::atomic<int> tempDone{0};
        for (int i = 0; i < 40; ++i) {
            RequestOptions opts;
            opts.priority = RequestPriority::Normal;
            client.request(QStringLiteral("transport.set_tempo"), kv({{"bpm", json::Value::number(90.0 + i)}}), opts,
                           [&](const BridgeReply&) { tempDone.fetch_add(1); });
        }
        QVERIFY(waitFor([&]() { return tempDone.load() == 40; }, 8000));
        const BridgeReply tg = call(client, QStringLiteral("transport.get"));
        QVERIFY(tg.ok);
        const double finalBpm = parseReply(tg).find("tempoBpm")->asDouble();
        QVERIFY2(qAbs(finalBpm - 129.0) < 0.001, qPrintable(QStringLiteral("tempo final=%1").arg(finalBpm)));
        QVERIFY(client.stateVersion() >= kTracks + 40);
    }

    void permissionPolicyDirect() {
        daw::core::Dispatcher dispatcher;
        RequestOptions plain;
        const PermissionDecision d1 = PermissionPolicy::build(dispatcher, QStringLiteral("track.create"), plain);
        QVERIFY(!d1.deleteGranted);
        QVERIFY(!d1.context.confirm);
        QVERIFY(d1.context.hasPermission("read"));
        QVERIFY(d1.context.hasPermission("edit"));
        QVERIFY(d1.context.hasPermission("file"));
        QVERIFY(d1.context.hasPermission("export"));
        QVERIFY(!d1.context.hasPermission("delete"));

        RequestOptions confirmed;
        confirmed.confirmedDestructive = true;
        const PermissionDecision d2 = PermissionPolicy::build(dispatcher, QStringLiteral("track.delete"), confirmed);
        QVERIFY(d2.deleteGranted);
        QVERIFY(d2.confirmGranted);
        QVERIFY(d2.context.hasPermission("delete"));
        QVERIFY(d2.context.confirm);

        RequestOptions userOk;
        userOk.userConfirmed = true;
        const PermissionDecision d3 = PermissionPolicy::build(dispatcher, QStringLiteral("project.load"), userOk);
        QVERIFY(!d3.context.hasPermission("delete"));
        QVERIFY(d3.context.confirm);
        QVERIFY(PermissionPolicy::requiresDeletePermission(dispatcher, QStringLiteral("midi.delete_note")));
        QVERIFY(PermissionPolicy::isDestructive(dispatcher, QStringLiteral("track.delete")));
        QVERIFY(!PermissionPolicy::isDestructive(dispatcher, QStringLiteral("track.create")));
    }
};

QTEST_MAIN(BridgeTest)
#include "tst_bridge.moc"
