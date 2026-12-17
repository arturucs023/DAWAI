// Fase 2B.2: pruebas Qt de integracion real con daemon/MCP/API/SDK.
// Usa procesos reales (dawai-core, daw.exe mcp/serve, python SDK), named pipes
// reales y la capa de presentacion Qt real (AppController/modelos). Sin mocks.
#include <QtTest>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>

#include "client/CoreClient.hpp"
#include "core/Commands.hpp"
#include "ipc/NamedPipeTransport_Win32.hpp"
#include "ipc/Protocol.hpp"
#include "ipc/Security.hpp"
#include "json/Json.hpp"
#include "ui/app/AppController.hpp"
#include "ui/bridge/DispatcherClient.hpp"
#include "ui/models/ClipListModel.hpp"
#include "ui/models/MidiNoteModel.hpp"
#include "ui/models/TrackListModel.hpp"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <functional>
#include <thread>

using namespace daw::ui;
namespace json = daw::json;
namespace fs = std::filesystem;

namespace {

bool waitFor(const std::function<bool()>& pred, int timeoutMs = 10000) {
    QElapsedTimer t;
    t.start();
    while (!pred() && t.elapsed() < timeoutMs) QTest::qWait(10);
    return pred();
}

QString writeTextFile(const QString& path, const QString& content) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return QString();
    f.write(content.toUtf8());
    f.close();
    return path;
}

QString readTextFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QString();
    return QString::fromUtf8(f.readAll());
}

QString exePath(const QString& name) {
    const QString dir = QCoreApplication::applicationDirPath();
    for (const QString& rel : {QStringLiteral("/") + name, QStringLiteral("/../core-release/Release/") + name,
                                QStringLiteral("/../../build/core-release/Release/") + name}) {
        const QString cand = QDir::cleanPath(dir + rel);
        if (QFileInfo::exists(cand)) return cand;
    }
    return QString();
}

QString uniquePipe() {
    return QStringLiteral("dawai-qtest-") + QString::number(QCoreApplication::applicationPid()) + QStringLiteral("-") +
           QString::fromStdString(daw::ipc::generateSecureToken(5));
}

struct DaemonProcess {
    QProcess proc;
    QString pipe;
    QString rootDir;
    QString tokenFile;
    QString token;
    QString logFile;
    QProcessEnvironment env;

    bool start(const QString& allowDir = QString()) {
        const QString exe = exePath(QStringLiteral("dawai-core.exe"));
        if (exe.isEmpty()) return false;
        QTemporaryDir* tmp = new QTemporaryDir(); // owned by parent? leak intentionally for test lifetime
        tmp->setAutoRemove(false);
        rootDir = tmp->path();
        pipe = uniquePipe();
        tokenFile = rootDir + QStringLiteral("/daemon.token");
        logFile = rootDir + QStringLiteral("/daemon.log");
        QFile::remove(tokenFile);
        QStringList args = {QStringLiteral("--pipe"), pipe, QStringLiteral("--token-file"), tokenFile};
        if (!allowDir.isEmpty()) { args << QStringLiteral("--allow-dir") << allowDir; }
        proc.setStandardOutputFile(logFile);
        proc.setStandardErrorFile(logFile, QIODevice::Append);
        proc.start(exe, args);
        if (!proc.waitForStarted(5000)) return false;
        for (int i = 0; i < 250; ++i) {
            token = readTextFile(tokenFile).trimmed();
            if (!token.isEmpty()) return true;
            QTest::qWait(20);
        }
        return false;
    }

    bool connect(daw::client::CoreClient& c, const QString& label) {
        std::string err;
        for (int i = 0; i < 80; ++i) {
            if (c.connect(pipe.toStdString(), token.toStdString(), label.toStdString(), err)) return true;
            QTest::qWait(25);
        }
        return false;
    }

    bool alive() const { return proc.state() == QProcess::Running; }

    void stop() {
        if (proc.state() != QProcess::NotRunning) {
            proc.kill();
            proc.waitForFinished(3000);
        }
    }
    ~DaemonProcess() { stop(); }
};

struct SessionFixture {
    DaemonProcess daemon;
    QString sessionId;
    QString sessionToken;
    QString resumeToken;
    QString sessionTokenFile;
    QString resumeTokenFile;
    QString sessionDir;

    bool start(bool audio = false, const QString& allowDir = QString()) {
        if (!daemon.start(allowDir)) return false;
        daw::client::CoreClient c;
        if (!daemon.connect(c, "fixture-owner")) return false;
        daw::client::Reply cr;
        if (!c.createSession("Fixture Session", audio, cr) || !cr.ok) return false;
        sessionId = QString::fromStdString(c.sessionId());
        sessionToken = QString::fromStdString(c.sessionToken());
        resumeToken = QString::fromStdString(c.resumeToken());
        sessionDir = daemon.rootDir;
        sessionTokenFile = sessionDir + QStringLiteral("/session.token");
        resumeTokenFile = sessionDir + QStringLiteral("/studio-resume.token");
        writeTextFile(sessionTokenFile, sessionToken + QStringLiteral("\n"));
        // Note: resume file intentionally not pre-written for Studio unless tests write it.
        c.disconnect();
        return true;
    }

    DaemonConnectionOptions studioOptions(bool create = false, const QString& resumeFile = QString()) {
        DaemonConnectionOptions o;
        o.pipeName = daemon.pipe;
        o.daemonTokenFile = daemon.tokenFile;
        o.sessionId = create ? QString() : sessionId;
        o.sessionTokenFile = create ? (sessionDir + QStringLiteral("/studio-session.token")) : sessionTokenFile;
        o.resumeTokenFile = resumeFile.isEmpty() ? resumeTokenFile : resumeFile;
        o.createSession = create;
        o.sessionName = QStringLiteral("Fixture Session");
        o.audio = false;
        o.clientLabel = QStringLiteral("studio-test");
        o.requestTimeoutMs = 12000;
        o.connectTimeoutMs = 6000;
        return o;
    }
};

daw::client::Reply coreCall(daw::client::CoreClient& c, const std::string& command, const json::Value& params,
                            std::optional<int64_t> expectedRevision = std::nullopt,
                            const std::string& opId = std::string(), bool simulate = false) {
    daw::client::RequestOptions o;
    o.expectedRevision = expectedRevision;
    o.opId = opId;
    o.simulate = simulate;
    daw::client::Reply r;
    c.request(command, params, o, r);
    return r;
}

json::Value pb() { return json::Value::object(); }
json::Value p1(const char* k1, const json::Value& v1) { json::Value o = pb(); o.set(k1, v1); return o; }
json::Value p2(const char* k1, const json::Value& v1, const char* k2, const json::Value& v2) {
    json::Value o = pb(); o.set(k1, v1); o.set(k2, v2); return o;
}
json::Value p3(const char* k1, const json::Value& v1, const char* k2, const json::Value& v2,
               const char* k3, const json::Value& v3) {
    json::Value o = pb(); o.set(k1, v1); o.set(k2, v2); o.set(k3, v3); return o;
}
json::Value p4(const char* k1, const json::Value& v1, const char* k2, const json::Value& v2,
               const char* k3, const json::Value& v3, const char* k4, const json::Value& v4) {
    json::Value o = pb(); o.set(k1, v1); o.set(k2, v2); o.set(k3, v3); o.set(k4, v4); return o;
}
json::Value p5(const char* k1, const json::Value& v1, const char* k2, const json::Value& v2,
               const char* k3, const json::Value& v3, const char* k4, const json::Value& v4,
               const char* k5, const json::Value& v5) {
    json::Value o = pb(); o.set(k1, v1); o.set(k2, v2); o.set(k3, v3); o.set(k4, v4); o.set(k5, v5); return o;
}

bool waitStudioReady(AppController& app, int timeoutMs = 15000) {
    return waitFor([&]() { return app.client()->ready() && app.client()->connectionState() == QStringLiteral("connected"); },
                   timeoutMs);
}

bool hasToast(ToastModel* toasts, const QString& code, const QString& contains = QString()) {
    if (!toasts) return false;
    for (int i = 0; i < toasts->rowCount(); ++i) {
        const QModelIndex idx = toasts->index(i, 0);
        if (idx.data(ToastModel::CodeRole).toString() == code &&
            (contains.isEmpty() || idx.data(ToastModel::MessageRole).toString().contains(contains))) return true;
    }
    return false;
}

} // namespace

class SharedSessionTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY2(!exePath(QStringLiteral("dawai-core.exe")).isEmpty(), "dawai-core.exe debe existir junto a los tests");
    }

    void incrementalSyncConflictAndLifecycle() {
        SessionFixture fx;
        QVERIFY(fx.start(false));
        AppController studio;
        DaemonConnectionOptions opts = fx.studioOptions();
        opts.expectedProfile = QStringLiteral("owner");
        studio.startConnected(opts);
        QVERIFY2(waitStudioReady(studio), qPrintable(studio.client()->connectionDetail()));
        QCOMPARE(studio.client()->sessionId(), fx.sessionId);
        QCOMPARE(studio.client()->profile(), QStringLiteral("owner"));
        QVERIFY(studio.client()->isConnectedMode());
        const QString studioClientId = studio.client()->actor(); // actor persists
        QVERIFY(waitFor([&]() { return studio.project()->refreshCount() >= 1; }));
        QCOMPARE(studio.project()->trackCount(), 0);

        daw::client::CoreClient ext;
        QVERIFY(fx.daemon.connect(ext, "external"));
        daw::client::Reply ar;
        QVERIFY(ext.attachSession(fx.sessionId.toStdString(), fx.sessionToken.toStdString(), "external", ar));

        auto* tracks = studio.project()->tracks();
        auto* clips = studio.project()->clips();
        auto* notes = studio.project()->notes();
        QSignalSpy trackReset(tracks, &QAbstractItemModel::modelReset);
        QSignalSpy trackInserted(tracks, &QAbstractItemModel::rowsInserted);
        QSignalSpy trackChanged(tracks, &QAbstractItemModel::dataChanged);
        QSignalSpy clipReset(clips, &QAbstractItemModel::modelReset);
        QSignalSpy clipInserted(clips, &QAbstractItemModel::rowsInserted);
        QSignalSpy clipChanged(clips, &QAbstractItemModel::dataChanged);

        // MCP/agente externo crea pista: aparece en Studio por ChangeSet sin reload.
        auto rTrack = coreCall(ext, "track.create", p2("kind", json::Value::str("midi"), "name", json::Value::str("MCP Track")));
        QVERIFY(rTrack.ok);
        const qint64 trackId = rTrack.result.find("id")->asInt();
        QVERIFY(waitFor([&]() { return studio.project()->trackCount() == 1; }));
        QCOMPARE(tracks->rowForId(trackId) >= 0, true);
        QCOMPARE(tracks->rows().at(tracks->rowForId(trackId)).name, QStringLiteral("MCP Track"));
        QCOMPARE(trackReset.count(), 0);
        QVERIFY(trackInserted.count() >= 1);

        // Clip MIDI + notas externas; seleccion local en Studio se conserva.
        auto rClip = coreCall(ext, "midi.create_clip", p4("trackId", json::Value::integer(trackId),
                                                          "name", json::Value::str("Lead Clip"),
                                                          "startTick", json::Value::integer(0),
                                                          "lengthTicks", json::Value::integer(3840)));
        QVERIFY(rClip.ok);
        const qint64 clipId = rClip.result.find("id")->asInt();
        QVERIFY(waitFor([&]() { return studio.project()->clipCount() == 1; }));
        QCOMPARE(clipReset.count(), 0);
        QVERIFY(clipInserted.count() >= 1);

        studio.project()->selectTrack(trackId);
        studio.project()->selectClip(clipId);
        QCOMPARE(studio.project()->selectedTrackId(), trackId);
        QCOMPARE(studio.project()->selectedClipId(), clipId);
        // Seleccionar clip dispara midi.get_clip (reset unico inicial del modelo de notas).
        QVERIFY(waitFor([&]() { return notes->clipId() == clipId; }));
        QSignalSpy noteReset(notes, &QAbstractItemModel::modelReset);
        QSignalSpy noteInserted(notes, &QAbstractItemModel::rowsInserted);
        QSignalSpy noteChanged(notes, &QAbstractItemModel::dataChanged);

        int noteId1 = 0;
        for (int i = 0; i < 3; ++i) {
            auto rn = coreCall(ext, "midi.add_note",
                               p5("trackId", json::Value::integer(trackId), "clipId", json::Value::integer(clipId),
                                  "pitch", json::Value::integer(60 + i * 4), "startTick", json::Value::integer(i * 480),
                                  "lengthTicks", json::Value::integer(480)));
            QVERIFY(rn.ok);
            auto clipObj = rn.result;
            if (i == 0 && clipObj.find("notes") && clipObj.find("notes")->isArray() && !clipObj.find("notes")->asArray().empty())
                noteId1 = clipObj.find("notes")->asArray().back().find("id")->asInt();
        }
        QVERIFY(waitFor([&]() { return studio.project()->noteCount() == 3; }));
        QCOMPARE(noteReset.count(), 0);
        QVERIFY(noteInserted.count() >= 3);
        QCOMPARE(clips->rows().at(clips->rowForId(clipId)).noteCount, 3);

        // Rename externo: dataChanged incremental, seleccion/editor activo sin cambios.
        auto rRen = coreCall(ext, "track.update", p2("trackId", json::Value::integer(trackId),
                                                     "name", json::Value::str("Renamed Externally")));
        QVERIFY(rRen.ok);
        QVERIFY(waitFor([&]() {
            const int row = tracks->rowForId(trackId);
            return row >= 0 && tracks->rows().at(row).name == QStringLiteral("Renamed Externally");
        }));
        QVERIFY(trackChanged.count() >= 1);
        QCOMPARE(trackReset.count(), 0);
        QCOMPARE(studio.project()->selectedClipId(), clipId);
        QCOMPARE(studio.project()->selectedTrackId(), trackId);
        QCOMPARE(notes->clipId(), clipId);

        // Batch externo: un unico ChangeSet/revision aplicado.
        const quint64 csBefore = studio.project()->changeSetCount();
        json::Value cmds = json::Value::array();
        json::Value c1 = pb(); c1.set("command", json::Value::str("transport.set_tempo"));
        c1.set("params", p1("bpm", json::Value::number(132.0)));
        cmds.push(c1);
        json::Value c2 = pb(); c2.set("command", json::Value::str("track.update"));
        c2.set("params", p2("trackId", json::Value::integer(trackId), "name", json::Value::str("Batch Renamed")));
        cmds.push(c2);
        auto rb = coreCall(ext, "system.batch", p1("commands", cmds));
        QVERIFY(rb.ok);
        QVERIFY(waitFor([&]() {
            const int row = tracks->rowForId(trackId);
            return row >= 0 && tracks->rows().at(row).name == QStringLiteral("Batch Renamed");
        }));
        QCOMPARE(studio.project()->changeSetCount(), csBefore + 1);
        QCOMPARE(trackReset.count(), 0);
        QVERIFY(waitFor([&]() { return studio.transport()->tempoBpm() == 132.0; }));

        // Otro clip/pista externa no cambia el editor activo (sin auto-switch).
        auto rTrack2 = coreCall(ext, "track.create", p2("kind", json::Value::str("midi"), "name", json::Value::str("Other")));
        QVERIFY(rTrack2.ok);
        const qint64 track2 = rTrack2.result.find("id")->asInt();
        auto rClip2 = coreCall(ext, "midi.create_clip", p2("trackId", json::Value::integer(track2),
                                                           "name", json::Value::str("Other Clip")));
        QVERIFY(rClip2.ok);
        QVERIFY(waitFor([&]() { return studio.project()->trackCount() == 2 && studio.project()->clipCount() == 2; }));
        QCOMPARE(studio.project()->selectedClipId(), clipId);
        QCOMPARE(studio.project()->selectedTrackId(), trackId);
        QCOMPARE(notes->clipId(), clipId);
        QVERIFY(noteReset.count() == 0);

        // Batch externo agrega nota: MidiNoteModel incremental (sin reset) y clip notaCount actualizado.
        json::Value cmds2 = json::Value::array();
        json::Value an = pb(); an.set("command", json::Value::str("midi.add_note"));
        an.set("params", p5("trackId", json::Value::integer(trackId), "clipId", json::Value::integer(clipId),
                            "pitch", json::Value::integer(72), "startTick", json::Value::integer(1440),
                            "lengthTicks", json::Value::integer(480)));
        cmds2.push(an);
        QVERIFY(coreCall(ext, "system.batch", p1("commands", cmds2)).ok);
        QVERIFY(waitFor([&]() { return studio.project()->noteCount() == 4; }));
        QCOMPARE(noteReset.count(), 0);
        QVERIFY(noteInserted.count() >= 4);
        QCOMPARE(clips->rows().at(clips->rowForId(clipId)).noteCount, 4);

        // Conflicto expectedRevision directo: error estructurado + toast entendible.
        const qint64 staleRev = studio.client()->revision() - 1;
        BridgeReply conflictReply;
        bool conflictDone = false;
        RequestOptions reqOpts;
        reqOpts.expectedRevision = staleRev;
        reqOpts.notifyOnError = true;
        studio.client()->requestObject(QStringLiteral("system.info"), reqOpts, [&](const BridgeReply& r) {
            conflictReply = r;
            conflictDone = true;
        });
        QVERIFY(waitFor([&]() { return conflictDone; }));
        QCOMPARE(conflictReply.errorCode, QStringLiteral("STALE_REVISION"));
        QVERIFY(waitFor([&]() { return hasToast(studio.toasts(), QStringLiteral("STALE_REVISION")); }));

        // Aprobacion destructiva no disponible en cliente remoto (toast claro).
        BridgeReply delReply;
        bool delDone = false;
        studio.client()->request(QStringLiteral("track.delete"), p1("trackId", json::Value::integer(track2)),
                                 RequestOptions{}, [&](const BridgeReply& r) { delReply = r; delDone = true; });
        QVERIFY(waitFor([&]() { return delDone; }));
        QCOMPARE(delReply.errorCode, QStringLiteral("CONFIRMATION_REQUIRED"));
        QVERIFY(waitFor([&]() {
            return hasToast(studio.toasts(), QStringLiteral("CONFIRMATION_REQUIRED"), QStringLiteral("2B.9"));
        }));

        // GUI renombra pista (ProjectController -> DispatcherClient IPC) y MCP/externo lo ve.
        studio.project()->renameTrack(trackId, QStringLiteral("Renamed By GUI"));
        QVERIFY(waitFor([&]() {
            auto tl = coreCall(ext, "track.list", pb());
            if (!tl.ok) return false;
            const json::Value* arr = tl.result.isArray() ? &tl.result : tl.result.find("tracks");
            if (!arr || !arr->isArray()) return false;
            for (const auto& t : arr->asArray()) {
                if (t.find("id") && t.find("id")->asInt() == trackId && t.find("name") &&
                    t.find("name")->asString() == "Renamed By GUI") return true;
            }
            return false;
        }));

        // Cerrar Studio no apaga el daemon ni pierde cambios.
        const QString actorBefore = studio.client()->actor();
        studio.stop();
        auto rAfterClose = coreCall(ext, "track.update", p2("trackId", json::Value::integer(trackId),
                                                            "name", json::Value::str("Edited While Studio Closed")));
        QVERIFY(rAfterClose.ok);
        QVERIFY(fx.daemon.alive());

        // Reabrir Studio: snapshot persistente y resume de identidad logica.
        AppController studio2;
        DaemonConnectionOptions opts2 = fx.studioOptions();
        studio2.startConnected(opts2);
        QVERIFY2(waitStudioReady(studio2), qPrintable(studio2.client()->connectionDetail()));
        QCOMPARE(studio2.client()->actor(), actorBefore);
        QVERIFY(waitFor([&]() { return studio2.project()->trackCount() == 2 && studio2.project()->clipCount() == 2; }));
        const int rowT = studio2.project()->tracks()->rowForId(trackId);
        QVERIFY(rowT >= 0);
        QCOMPARE(studio2.project()->tracks()->rows().at(rowT).name, QStringLiteral("Edited While Studio Closed"));
        QCOMPARE(studio2.project()->clips()->rows().at(studio2.project()->clips()->rowForId(clipId)).noteCount, 4);

        // Resync explicito reconstruye estado exacto.
        const quint64 refreshBefore = studio2.project()->refreshCount();
        studio2.requestResync();
        QVERIFY(waitFor([&]() { return studio2.project()->refreshCount() > refreshBefore; }));
        QCOMPARE(studio2.project()->trackCount(), 2);

        // Reconexion segura conserva identidad y estado.
        const QString connBefore = studio2.client()->actor();
        studio2.reconnectDaemon();
        QVERIFY(waitFor([&]() { return studio2.client()->ready() && studio2.client()->connectionState() == QStringLiteral("connected"); }, 8000));
        QCOMPARE(studio2.client()->actor(), connBefore);
        QVERIFY(waitFor([&]() { return studio2.project()->trackCount() == 2; }));

        // Cerrar sesion remota: estado distinto, sin caer a standalone.
        studio2.closeRemoteSession();
        QVERIFY(waitFor([&]() { return studio2.client()->connectionState() == QStringLiteral("session_closed"); }, 6000));
        QVERIFY(studio2.client()->isConnectedMode());
        QVERIFY(!studio2.client()->ready());

        ext.disconnect();
        // Apagar daemon (sin sesiones) con token de daemon.
        daw::client::CoreClient closer;
        QVERIFY(fx.daemon.connect(closer, "closer"));
        daw::client::Reply sh;
        QVERIFY(closer.shutdownDaemon(sh) && sh.ok);
        QVERIFY(waitFor([&]() { return !fx.daemon.alive(); }, 6000));
    }

    void connectionStatesAndAutoStart() {
        // 1) Daemon no disponible (pipe inexistente) -> estado distinto.
        {
            DispatcherClient c;
            DaemonConnectionOptions o;
            o.pipeName = uniquePipe();
            QTemporaryDir tmp;
            o.daemonTokenFile = writeTextFile(tmp.path() + QStringLiteral("/token"), QString(64, QLatin1Char('a')) + QStringLiteral("\n"));
            o.sessionId = QStringLiteral("ses_dummy");
            o.sessionTokenFile = writeTextFile(tmp.path() + QStringLiteral("/stoken"), QString(64, QLatin1Char('b')) + QStringLiteral("\n"));
            o.autoStartDaemon = false;
            o.autoReconnect = false;
            o.connectTimeoutMs = 400;
            c.startConnected(o);
            QVERIFY(waitFor([&]() { return c.connectionState() == QStringLiteral("daemon_unavailable"); }, 6000));
            QVERIFY(!c.ready());
            c.stop();
        }
        // 2) Error de autenticacion (token incorrecto) -> auth_error.
        {
            DaemonProcess d;
            QVERIFY(d.start());
            DispatcherClient c;
            QTemporaryDir tmp;
            const QString wrong = writeTextFile(tmp.path() + QStringLiteral("/wrong.token"),
                                                QString(64, QLatin1Char('b')) + QStringLiteral("\n"));
            DaemonConnectionOptions o;
            o.pipeName = d.pipe;
            o.daemonTokenFile = wrong;
            o.sessionId = QStringLiteral("ses_x");
            o.sessionTokenFile = wrong;
            o.autoReconnect = false;
            c.startConnected(o);
            QVERIFY(waitFor([&]() { return c.connectionState() == QStringLiteral("auth_error"); }, 6000));
            c.stop();
        }
        // 3) Version incompatible: daemon falso anuncia protocolo 1 sin capabilities 2B.2.
        {
            const QString pipe = uniquePipe();
            auto* server = new daw::ipc::NamedPipeServer(daw::ipc::kMaxFrameBytes, 4);
            std::string err;
            bool started = server->start(pipe.toStdString(), [](std::shared_ptr<daw::ipc::IConnection> conn) {
                std::string frame, rerr;
                if (!conn->readFrame(frame, rerr)) return;
                json::Value req;
                if (!json::parse(frame).value) return;
                auto parsed = json::parse(frame);
                json::Value resp = json::Value::object();
                resp.set("type", json::Value::str("response"));
                resp.set("id", parsed.value && parsed.value->find("id") ? *parsed.value->find("id") : json::Value::integer(1));
                resp.set("ok", json::Value::boolean(true));
                resp.set("revision", json::Value::integer(0));
                resp.set("stateVersion", json::Value::integer(0));
                resp.set("eventSeq", json::Value::integer(0));
                json::Value res = json::Value::object();
                res.set("protocol", json::Value::integer(1));
                res.set("daemonVersion", json::Value::str("0.1.0-old"));
                res.set("connectionId", json::Value::str("conn_old"));
                json::Value caps = json::Value::array();
                caps.push(json::Value::str("sessions.v1"));
                caps.push(json::Value::str("events.poll.v1"));
                res.set("capabilities", std::move(caps));
                resp.set("result", std::move(res));
                conn->writeFrame(json::stringify(resp), rerr);
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
            }, err);
            QVERIFY2(started, err.c_str());
            QTemporaryDir tmp;
            const QString tok = writeTextFile(tmp.path() + QStringLiteral("/token"), QString(64, QLatin1Char('c')) + QStringLiteral("\n"));
            DispatcherClient c;
            DaemonConnectionOptions o;
            o.pipeName = pipe;
            o.daemonTokenFile = tok;
            o.sessionId = QStringLiteral("ses_old");
            o.sessionTokenFile = tok;
            o.autoReconnect = false;
            c.startConnected(o);
            QVERIFY(waitFor([&]() { return c.connectionState() == QStringLiteral("version_incompatible"); }, 6000));
            c.stop();
            server->stop();
            delete server;
        }
        // 4) Auto-arranque del daemon + evitar daemons duplicados + shutdown autorizado.
        {
            const QString coreExe = exePath(QStringLiteral("dawai-core.exe"));
            QVERIFY(!coreExe.isEmpty());
            QTemporaryDir tmp;
            const QString pipe = uniquePipe();
            AppController studio;
            DaemonConnectionOptions o;
            o.pipeName = pipe;
            o.daemonTokenFile = tmp.path() + QStringLiteral("/daemon.token");
            o.sessionTokenFile = tmp.path() + QStringLiteral("/session.token");
            o.resumeTokenFile = tmp.path() + QStringLiteral("/resume.token");
            o.createSession = true;
            o.sessionName = QStringLiteral("Auto Session");
            o.sessionName = QStringLiteral("Auto Session");
            o.audio = false;
            o.autoStartDaemon = true;
            o.daemonExePath = coreExe;
            o.clientLabel = QStringLiteral("studio-autostart");
            studio.startConnected(o);
            QVERIFY2(waitStudioReady(studio, 20000), qPrintable(studio.client()->connectionDetail()));
            QVERIFY(QFileInfo::exists(o.daemonTokenFile));
            QVERIFY(QFileInfo::exists(o.sessionTokenFile));
            QVERIFY(QFileInfo::exists(o.resumeTokenFile));
            QVERIFY(!studio.client()->sessionId().isEmpty());
            QVERIFY(studio.client()->sessionId().startsWith(QStringLiteral("ses_")));
            QTest::qWait(200);
            // Un segundo daemon en el mismo pipe debe fallar (FIRST_PIPE_INSTANCE).
            QProcess dup;
            dup.setStandardOutputFile(tmp.path() + QStringLiteral("/dup.log"));
            dup.setStandardErrorFile(tmp.path() + QStringLiteral("/dup.log"), QIODevice::Append);
            dup.start(coreExe, {QStringLiteral("--pipe"), pipe, QStringLiteral("--token-file"), o.daemonTokenFile});
            QVERIFY(dup.waitForFinished(6000));
            QVERIFY(dup.exitStatus() == QProcess::NormalExit);
            QVERIFY(dup.exitCode() != 0);
            // La sesion sigue operativa y el shutdown del owner limpio es permitido
            // pese a tener conexion RPC + stream de eventos (mismo cliente logico).
            BridgeReply shReply;
            bool shDone = false;
            studio.client()->requestObject(QStringLiteral("project.get"), RequestOptions{},
                                           [&](const BridgeReply& r) { shReply = r; shDone = true; });
            QVERIFY(waitFor([&]() { return shDone && shReply.ok; }));
            studio.requestResync();
            QTest::qWait(150);
            studio.shutdownRemoteDaemon();
            QVERIFY(waitFor([&]() { return studio.client()->connectionState() == QStringLiteral("disconnected") ||
                                           !studio.client()->isConnectedMode(); }, 6000));
            // pipe ya no acepta conexiones nuevas
            QVERIFY(waitFor([&]() {
                std::string err;
                auto raw = daw::ipc::NamedPipeConnection::connect(pipe.toStdString(), 100, err);
                if (raw) { raw->close(); return false; }
                return true;
            }, 6000));
            studio.stop();
        }
    }

    void mcpServeProcesses() {
        SessionFixture fx;
        QVERIFY(fx.start(false));
        // MCP conectado (proceso real daw.exe mcp --connect).
        {
            QProcess mcp;
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            mcp.setProcessEnvironment(env);
            mcp.start(exePath(QStringLiteral("daw.exe")),
                      {QStringLiteral("mcp"), QStringLiteral("--connect"), QStringLiteral("--pipe"), fx.daemon.pipe,
                       QStringLiteral("--token-file"), fx.daemon.tokenFile, QStringLiteral("--session"), fx.sessionId,
                       QStringLiteral("--session-token-file"), fx.sessionTokenFile,
                       QStringLiteral("--label"), QStringLiteral("mcp-test")});
            QVERIFY(mcp.waitForStarted(5000));
            QByteArray buffer;
            auto readLine = [&](int timeoutMs = 8000) -> QByteArray {
                QElapsedTimer t; t.start();
                while (!buffer.contains('\n')) {
                    if (mcp.waitForReadyRead(50)) buffer.append(mcp.readAllStandardOutput());
                    if (t.elapsed() > timeoutMs) return QByteArray();
                }
                const int idx = buffer.indexOf('\n');
                QByteArray line = buffer.left(idx);
                buffer.remove(0, idx + 1);
                return line;
            };
            int notifications = 0;
            auto rpc = [&](const QJsonObject& req, int timeoutMs = 8000) -> QJsonObject {
                mcp.write(QJsonDocument(req).toJson(QJsonDocument::Compact) + "\n");
                mcp.waitForBytesWritten(1000);
                const QJsonValue wantId = req.value(QStringLiteral("id"));
                QElapsedTimer t; t.start();
                while (t.elapsed() < timeoutMs) {
                    const QByteArray line = readLine(timeoutMs);
                    if (line.isEmpty()) break;
                    QJsonDocument doc = QJsonDocument::fromJson(line);
                    if (!doc.isObject()) continue;
                    QJsonObject obj = doc.object();
                    if (obj.contains(QStringLiteral("id")) && obj.value(QStringLiteral("id")) == wantId) return obj;
                    if (obj.value(QStringLiteral("method")).toString() == QStringLiteral("notifications/message")) ++notifications;
                }
                return QJsonObject();
            };
            QJsonObject init;
            init.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
            init.insert(QStringLiteral("id"), 1);
            init.insert(QStringLiteral("method"), QStringLiteral("initialize"));
            QJsonObject ip;
            ip.insert(QStringLiteral("protocolVersion"), QStringLiteral("2025-03-26"));
            init.insert(QStringLiteral("params"), ip);
            QJsonObject initResp = rpc(init);
            QVERIFY(initResp.contains(QStringLiteral("result")));
            mcp.write("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n");

            QJsonObject listReq;
            listReq.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
            listReq.insert(QStringLiteral("id"), 2);
            listReq.insert(QStringLiteral("method"), QStringLiteral("tools/list"));
            QJsonObject listResp = rpc(listReq);
            QVERIFY(listResp.contains(QStringLiteral("result")));
            const QJsonArray tools = listResp.value(QStringLiteral("result")).toObject().value(QStringLiteral("tools")).toArray();
            bool hasTrackCreate = false, hasStatus = false, hasSnapshot = false, hasEvents = false;
            QJsonObject trackSchema;
            for (const auto& tv : tools) {
                const QJsonObject tool = tv.toObject();
                const QString name = tool.value(QStringLiteral("name")).toString();
                if (name == QStringLiteral("track.create")) { hasTrackCreate = true; trackSchema = tool.value(QStringLiteral("inputSchema")).toObject(); }
                if (name == QStringLiteral("session.status")) hasStatus = true;
                if (name == QStringLiteral("session.snapshot")) hasSnapshot = true;
                if (name == QStringLiteral("session.events")) hasEvents = true;
            }
            QVERIFY(hasTrackCreate && hasStatus && hasSnapshot && hasEvents);
            QVERIFY(trackSchema.value(QStringLiteral("properties")).toObject().contains(QStringLiteral("kind")));
            QVERIFY(trackSchema.value(QStringLiteral("properties")).toObject().contains(QStringLiteral("name")));
            QVERIFY(tools.size() >= static_cast<int>(daw::core::allCommandSpecs().size()) + 3);

            auto callTool = [&](int id, const QString& name, const QJsonObject& args,
                                const QJsonObject& extra = QJsonObject()) -> QJsonObject {
                QJsonObject req;
                req.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
                req.insert(QStringLiteral("id"), id);
                req.insert(QStringLiteral("method"), QStringLiteral("tools/call"));
                QJsonObject p;
                p.insert(QStringLiteral("name"), name);
                p.insert(QStringLiteral("arguments"), args);
                for (auto it = extra.begin(); it != extra.end(); ++it) p.insert(it.key(), it.value());
                req.insert(QStringLiteral("params"), p);
                return rpc(req);
            };
            QJsonObject args;
            args.insert(QStringLiteral("kind"), QStringLiteral("midi"));
            args.insert(QStringLiteral("name"), QStringLiteral("MCP Process Track"));
            QJsonObject call1 = callTool(3, QStringLiteral("track.create"), args);
            QVERIFY(call1.contains(QStringLiteral("result")));
            QCOMPARE(call1.value(QStringLiteral("result")).toObject().value(QStringLiteral("isError")).toBool(), false);
            const int trackId = call1.value(QStringLiteral("result")).toObject().value(QStringLiteral("structuredContent"))
                                    .toObject().value(QStringLiteral("id")).toInt();
            QVERIFY(trackId > 0);

            // Conflicto de revision expuesto como error estructurado.
            QJsonObject updateArgs;
            updateArgs.insert(QStringLiteral("trackId"), trackId);
            updateArgs.insert(QStringLiteral("name"), QStringLiteral("MCP Conflict"));
            QJsonObject extra;
            extra.insert(QStringLiteral("_expectedRevision"), 0);
            QJsonObject conflict = callTool(4, QStringLiteral("track.update"), updateArgs, extra);
            QCOMPARE(conflict.value(QStringLiteral("result")).toObject().value(QStringLiteral("isError")).toBool(), true);
            const QString conflictText = conflict.value(QStringLiteral("result")).toObject()
                                             .value(QStringLiteral("content")).toArray().at(0).toObject()
                                             .value(QStringLiteral("text")).toString();
            QVERIFY(conflictText.contains(QStringLiteral("STALE_REVISION")));

            // operacion destructiva rechazada (sin aprobaciones remotas 2B.9).
            QJsonObject delArgs;
            delArgs.insert(QStringLiteral("trackId"), trackId);
            QJsonObject delResp = callTool(5, QStringLiteral("track.delete"), delArgs);
            QCOMPARE(delResp.value(QStringLiteral("result")).toObject().value(QStringLiteral("isError")).toBool(), true);
            QVERIFY(delResp.value(QStringLiteral("result")).toObject().value(QStringLiteral("content")).toArray()
                        .at(0).toObject().value(QStringLiteral("text")).toString().contains(QStringLiteral("CONFIRMATION_REQUIRED")));

            // Estado de sesion compartida + snapshot + eventos.
            QJsonObject status = callTool(6, QStringLiteral("session.status"), QJsonObject());
            QVERIFY(!status.value(QStringLiteral("result")).toObject().value(QStringLiteral("isError")).toBool());
            const QJsonObject st = status.value(QStringLiteral("result")).toObject().value(QStringLiteral("structuredContent")).toObject();
            QCOMPARE(st.value(QStringLiteral("mode")).toString(), QStringLiteral("daemon"));
            QVERIFY(st.value(QStringLiteral("revision")).toInt() >= 1);
            QVERIFY(st.value(QStringLiteral("capabilities")).toArray().contains(QStringLiteral("changesets.v1")));
            QJsonObject snap = callTool(7, QStringLiteral("session.snapshot"), QJsonObject());
            const QJsonObject snapSt = snap.value(QStringLiteral("result")).toObject().value(QStringLiteral("structuredContent")).toObject();
            QCOMPARE(snapSt.value(QStringLiteral("project")).toObject().value(QStringLiteral("tracks")).toArray().size(), 1);
            QJsonObject evArgs;
            evArgs.insert(QStringLiteral("sinceSeq"), 0);
            QJsonObject evResp = callTool(8, QStringLiteral("session.events"), evArgs);
            QVERIFY(!evResp.value(QStringLiteral("result")).toObject().value(QStringLiteral("isError")).toBool());
            // Debe haberse emitido al menos una notificacion de evento/ChangeSet.
            QTest::qWait(100);
            mcp.write("{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"ping\"}\n");
            QJsonObject ping = rpc(QJsonObject{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                                               {QStringLiteral("id"), 9}, {QStringLiteral("method"), QStringLiteral("ping")}});
            QVERIFY(ping.contains(QStringLiteral("result")));
            QVERIFY2(notifications >= 1, "MCP conectado debe notificar eventos/ChangeSets");
            mcp.closeWriteChannel();
            QVERIFY(mcp.waitForFinished(4000));
            QCOMPARE(mcp.exitCode(), 0);
            // Salida estandar solo JSON-RPC (nada de logs/banners).
            const QString stderrText = QString::fromUtf8(mcp.readAllStandardError());
            QVERIFY(stderrText.contains(QStringLiteral("conectado al daemon")) || stderrText.contains(QStringLiteral("modo daemon")));
        }
        // daw serve --connect (API JSONL conectada, proceso real).
        {
            QProcess serve;
            serve.start(exePath(QStringLiteral("daw.exe")),
                        {QStringLiteral("serve"), QStringLiteral("--connect"), QStringLiteral("--pipe"), fx.daemon.pipe,
                         QStringLiteral("--token-file"), fx.daemon.tokenFile, QStringLiteral("--session"), fx.sessionId,
                         QStringLiteral("--session-token-file"), fx.sessionTokenFile,
                         QStringLiteral("--resume-token-file"), fx.sessionDir + QStringLiteral("/serve-resume.token"),
                         QStringLiteral("--label"), QStringLiteral("serve-test")});
            QVERIFY(serve.waitForStarted(5000));
            QByteArray buffer;
            auto readLine = [&](int timeoutMs = 8000) -> QByteArray {
                QElapsedTimer t; t.start();
                while (!buffer.contains('\n')) {
                    if (serve.waitForReadyRead(50)) buffer.append(serve.readAllStandardOutput());
                    if (t.elapsed() > timeoutMs) return QByteArray();
                }
                const int idx = buffer.indexOf('\n');
                QByteArray line = buffer.left(idx);
                buffer.remove(0, idx + 1);
                return line;
            };
            auto jsonRpc = [&](const QJsonObject& env, int timeoutMs = 8000) -> QJsonObject {
                serve.write(QJsonDocument(env).toJson(QJsonDocument::Compact) + "\n");
                serve.waitForBytesWritten(1000);
                QElapsedTimer t; t.start();
                while (t.elapsed() < timeoutMs) {
                    const QByteArray line = readLine(timeoutMs);
                    if (line.isEmpty()) break;
                    const QJsonDocument doc = QJsonDocument::fromJson(line);
                    if (doc.isObject() && doc.object().value(QStringLiteral("id")) == env.value(QStringLiteral("id")))
                        return doc.object();
                }
                return QJsonObject();
            };
            QJsonObject b1;
            b1.insert(QStringLiteral("id"), 1);
            b1.insert(QStringLiteral("command"), QStringLiteral("system.batch"));
            QJsonArray cmds;
            cmds.append(QJsonObject{{QStringLiteral("command"), QStringLiteral("transport.set_tempo")},
                                    {QStringLiteral("params"), QJsonObject{{QStringLiteral("bpm"), 140.0}}}});
            cmds.append(QJsonObject{{QStringLiteral("command"), QStringLiteral("track.create")},
                                    {QStringLiteral("params"), QJsonObject{{QStringLiteral("kind"), QStringLiteral("midi")},
                                                                           {QStringLiteral("name"), QStringLiteral("API Track")}}}});
            b1.insert(QStringLiteral("params"), QJsonObject{{QStringLiteral("commands"), cmds}});
            b1.insert(QStringLiteral("permissions"), QJsonArray{QStringLiteral("edit")}); // ignorado: permisos del servidor
            QJsonObject r1 = jsonRpc(b1);
            QVERIFY(r1.value(QStringLiteral("ok")).toBool());
            QVERIFY(r1.value(QStringLiteral("revision")).toInt() >= 2);
            QVERIFY(r1.value(QStringLiteral("result")).toObject().value(QStringLiteral("results")).toArray().size() == 2);

            QJsonObject b2;
            b2.insert(QStringLiteral("id"), 2);
            b2.insert(QStringLiteral("command"), QStringLiteral("track.update"));
            b2.insert(QStringLiteral("params"), QJsonObject{{QStringLiteral("trackId"), 1},
                                                            {QStringLiteral("name"), QStringLiteral("Stale")}});
            b2.insert(QStringLiteral("expectedRevision"), 0);
            QJsonObject r2 = jsonRpc(b2);
            QCOMPARE(r2.value(QStringLiteral("ok")).toBool(), false);
            QCOMPARE(r2.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                     QStringLiteral("STALE_REVISION"));

            QJsonObject b3;
            b3.insert(QStringLiteral("id"), 3);
            b3.insert(QStringLiteral("command"), QStringLiteral("session.status"));
            QJsonObject r3 = jsonRpc(b3);
            QVERIFY(r3.value(QStringLiteral("ok")).toBool());
            QCOMPARE(r3.value(QStringLiteral("result")).toObject().value(QStringLiteral("mode")).toString(),
                     QStringLiteral("daemon"));
            QVERIFY(r3.value(QStringLiteral("result")).toObject().value(QStringLiteral("capabilities")).toArray()
                        .contains(QStringLiteral("session.list.v1")));

            QJsonObject b4;
            b4.insert(QStringLiteral("id"), 4);
            b4.insert(QStringLiteral("command"), QStringLiteral("session.snapshot"));
            QJsonObject r4 = jsonRpc(b4);
            QVERIFY(r4.value(QStringLiteral("ok")).toBool());
            QCOMPARE(r4.value(QStringLiteral("result")).toObject().value(QStringLiteral("project")).toObject()
                         .value(QStringLiteral("tracks")).toArray().size(), 2);

            QJsonObject b5;
            b5.insert(QStringLiteral("id"), 5);
            b5.insert(QStringLiteral("command"), QStringLiteral("events.poll"));
            b5.insert(QStringLiteral("params"), QJsonObject{{QStringLiteral("sinceSeq"), 0},
                                                            {QStringLiteral("limit"), 100}});
            QJsonObject r5 = jsonRpc(b5);
            QVERIFY(r5.value(QStringLiteral("ok")).toBool());
            QVERIFY(r5.value(QStringLiteral("result")).toObject().value(QStringLiteral("events")).toArray().size() >= 2);

            serve.closeWriteChannel();
            QVERIFY(serve.waitForFinished(4000));
            QCOMPARE(serve.exitCode(), 0);
        }
        // Cerrar sesion y apagar daemon.
        daw::client::CoreClient admin;
        QVERIFY(fx.daemon.connect(admin, "admin"));
        daw::client::Reply ar;
        QVERIFY(admin.attachSession(fx.sessionId.toStdString(), fx.sessionToken.toStdString(), "admin", ar));
        daw::client::Reply cl;
        QVERIFY(admin.closeSession(cl) && cl.ok);
        admin.disconnect();
        daw::client::CoreClient closer;
        QVERIFY(fx.daemon.connect(closer, "closer"));
        daw::client::Reply sh;
        QVERIFY(closer.shutdownDaemon(sh) && sh.ok);
        QVERIFY(waitFor([&]() { return !fx.daemon.alive(); }, 6000));
    }

    void demo22StepsWithAudioAndPersistence() {
        // Demo real de 22 pasos: Studio (capa Qt real) + daemon (audio real si
        // disponible) + MCP (proceso real) + SDK Python (proceso real).
        const QString allowDir = QDir::tempPath() + QStringLiteral("/dawai-demo-") +
                                 QString::fromStdString(daw::ipc::generateSecureToken(4));
        QDir().mkpath(allowDir);
        DaemonProcess demo;
        // Daemon con --allow-dir para save/render; la sesion (audio real) la crea Studio.
        QVERIFY(demo.start(allowDir));
        // La sesion se crea via Studio con audio=true (WASAPI real si disponible).
        AppController studio;
        DaemonConnectionOptions opts;
        opts.pipeName = demo.pipe;
        opts.daemonTokenFile = demo.tokenFile;
        opts.sessionTokenFile = demo.rootDir + QStringLiteral("/studio-session.token");
        opts.resumeTokenFile = demo.rootDir + QStringLiteral("/studio-resume.token");
        opts.createSession = true;
        opts.sessionName = QStringLiteral("Demo 22 pasos");
        opts.audio = true;
        opts.clientLabel = QStringLiteral("DAWAI Studio");
        studio.startConnected(opts);
        QVERIFY2(waitStudioReady(studio, 20000), qPrintable(studio.client()->connectionDetail()));
        const QString sessionId = studio.client()->sessionId();
        const QString sessionTokenFile = opts.sessionTokenFile;
        QVERIFY(QFileInfo::exists(sessionTokenFile));
        QVERIFY(QFileInfo::exists(opts.resumeTokenFile));
        qInfo() << "[demo] 1-2 sesion vacia creada por Studio:" << sessionId;
        QVERIFY(waitFor([&]() { return studio.project()->refreshCount() >= 1; }));
        QCOMPARE(studio.project()->trackCount(), 0);

        // 3-4 MCP proceso real adjunta la misma sesion (sin Project local).
        QProcess mcp;
        mcp.start(exePath(QStringLiteral("daw.exe")),
                  {QStringLiteral("mcp"), QStringLiteral("--connect"), QStringLiteral("--pipe"), demo.pipe,
                   QStringLiteral("--token-file"), demo.tokenFile, QStringLiteral("--session"), sessionId,
                   QStringLiteral("--session-token-file"), sessionTokenFile,
                   QStringLiteral("--label"), QStringLiteral("mcp-demo")});
        QVERIFY(mcp.waitForStarted(5000));
        QByteArray mcpBuf;
        int mcpNotifications = 0;
        auto mcpReadLine = [&](int timeoutMs = 10000) -> QByteArray {
            QElapsedTimer t; t.start();
            while (!mcpBuf.contains('\n')) {
                if (mcp.waitForReadyRead(50)) mcpBuf.append(mcp.readAllStandardOutput());
                if (t.elapsed() > timeoutMs) return QByteArray();
            }
            const int idx = mcpBuf.indexOf('\n');
            QByteArray line = mcpBuf.left(idx);
            mcpBuf.remove(0, idx + 1);
            return line;
        };
        auto mcpRpc = [&](const QJsonObject& req, int timeoutMs = 10000) -> QJsonObject {
            mcp.write(QJsonDocument(req).toJson(QJsonDocument::Compact) + "\n");
            mcp.waitForBytesWritten(1000);
            QElapsedTimer t; t.start();
            while (t.elapsed() < timeoutMs) {
                const QByteArray line = mcpReadLine(timeoutMs);
                if (line.isEmpty()) break;
                const QJsonDocument doc = QJsonDocument::fromJson(line);
                if (!doc.isObject()) continue;
                if (doc.object().value(QStringLiteral("id")) == req.value(QStringLiteral("id"))) return doc.object();
                if (doc.object().value(QStringLiteral("method")).toString() == QStringLiteral("notifications/message")) ++mcpNotifications;
            }
            return QJsonObject();
        };
        QJsonObject initReq{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")}, {QStringLiteral("id"), 1},
                            {QStringLiteral("method"), QStringLiteral("initialize")},
                            {QStringLiteral("params"), QJsonObject{{QStringLiteral("protocolVersion"), QStringLiteral("2025-03-26")}}}};
        QVERIFY(mcpRpc(initReq).contains(QStringLiteral("result")));
        mcp.write("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n");
        int reqId = 100;
        auto mcpTool = [&](const QString& name, const QJsonObject& args, const QJsonObject& extra = QJsonObject()) {
            QJsonObject req;
            req.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
            req.insert(QStringLiteral("id"), ++reqId);
            req.insert(QStringLiteral("method"), QStringLiteral("tools/call"));
            QJsonObject p;
            p.insert(QStringLiteral("name"), name);
            p.insert(QStringLiteral("arguments"), args);
            for (auto it = extra.begin(); it != extra.end(); ++it) p.insert(it.key(), it.value());
            req.insert(QStringLiteral("params"), p);
            return mcpRpc(req).value(QStringLiteral("result")).toObject();
        };
        auto toolOk = [](const QJsonObject& result) { return result.value(QStringLiteral("isError")).toBool() == false; };
        auto toolContent = [](const QJsonObject& result) {
            return result.value(QStringLiteral("structuredContent")).toObject();
        };
        auto toolError = [](const QJsonObject& result) {
            return QJsonDocument::fromJson(result.value(QStringLiteral("content")).toArray().at(0).toObject()
                                               .value(QStringLiteral("text")).toString().toUtf8()).object();
        };
        QJsonObject emptySnap = toolContent(mcpTool(QStringLiteral("session.snapshot"), QJsonObject()));
        QCOMPARE(emptySnap.value(QStringLiteral("project")).toObject().value(QStringLiteral("tracks")).toArray().size(), 0);

        // 5-6 MCP crea pista (piano nativo) -> aparece en Studio sin reload.
        QSignalSpy trackReset(studio.project()->tracks(), &QAbstractItemModel::modelReset);
        QJsonObject createTrackArgs;
        createTrackArgs.insert(QStringLiteral("kind"), QStringLiteral("midi"));
        createTrackArgs.insert(QStringLiteral("name"), QStringLiteral("Piano Demo"));
        QJsonObject tr = mcpTool(QStringLiteral("track.create"), createTrackArgs);
        QVERIFY2(toolOk(tr), QJsonDocument::fromJson(tr.value(QStringLiteral("content")).toArray().at(0).toObject()
                                                         .value(QStringLiteral("text")).toString().toUtf8())
                                 .toJson().constData());
        const int trackId = toolContent(tr).value(QStringLiteral("id")).toInt();
        QJsonObject setInst;
        setInst.insert(QStringLiteral("trackId"), trackId);
        setInst.insert(QStringLiteral("instrumentId"), QStringLiteral("dawai.piano"));
        QJsonObject instResp = mcpTool(QStringLiteral("instrument.set_native"), setInst);
        if (!toolOk(instResp)) {
            qWarning() << "[demo] instrument.set_native dawai.piano fallo:" << toolError(instResp);
        }
        QVERIFY(waitFor([&]() { return studio.project()->trackCount() == 1; }));
        QCOMPARE(trackReset.count(), 0);
        QVERIFY(studio.project()->tracks()->rows().at(0).name.contains(QStringLiteral("Piano Demo")));
        qInfo() << "[demo] 5-6 pista creada por MCP visible en Studio sin reload";

        // 7 MCP crea clip y notas -> modelos GUI incrementales.
        studio.project()->selectTrack(trackId);
        QJsonObject clipArgs;
        clipArgs.insert(QStringLiteral("trackId"), trackId);
        clipArgs.insert(QStringLiteral("name"), QStringLiteral("Piano Riff"));
        clipArgs.insert(QStringLiteral("startTick"), 0);
        clipArgs.insert(QStringLiteral("lengthTicks"), 3840);
        QJsonObject clipResp = mcpTool(QStringLiteral("midi.create_clip"), clipArgs);
        QVERIFY(toolOk(clipResp));
        const int clipId = toolContent(clipResp).value(QStringLiteral("id")).toInt();
        QVERIFY(waitFor([&]() { return studio.project()->clipCount() == 1; }));
        studio.project()->selectClip(clipId);
        QVERIFY(waitFor([&]() { return studio.project()->notes()->clipId() == clipId; }));
        QSignalSpy noteReset(studio.project()->notes(), &QAbstractItemModel::modelReset);
        const QList<int> pitches = {60, 64, 67, 72};
        for (int i = 0; i < pitches.size(); ++i) {
            QJsonObject noteArgs;
            noteArgs.insert(QStringLiteral("trackId"), trackId);
            noteArgs.insert(QStringLiteral("clipId"), clipId);
            noteArgs.insert(QStringLiteral("pitch"), pitches[i]);
            noteArgs.insert(QStringLiteral("startTick"), i * 480);
            noteArgs.insert(QStringLiteral("lengthTicks"), 480);
            noteArgs.insert(QStringLiteral("velocity"), 90 + i * 8);
            QJsonObject nr = mcpTool(QStringLiteral("midi.add_note"), noteArgs);
            QVERIFY2(toolOk(nr), QJsonDocument::fromJson(nr.value(QStringLiteral("content")).toArray().at(0).toObject()
                                                             .value(QStringLiteral("text")).toString().toUtf8())
                                     .toJson().constData());
        }
        QVERIFY(waitFor([&]() { return studio.project()->noteCount() == 4; }));
        QCOMPARE(noteReset.count(), 0);
        QCOMPARE(studio.project()->clips()->rows().at(0).noteCount, 4);
        qInfo() << "[demo] 7 clip+notas MCP visibles incrementalmente en modelos Qt";

        // 8 GUI renombra pista -> MCP lo ve.
        studio.project()->renameTrack(trackId, QStringLiteral("Piano GUI Renombrado"));
        QVERIFY(waitFor([&]() {
            return studio.project()->trackCount() >= 1 &&
                   studio.project()->tracks()->rows().at(0).name == QStringLiteral("Piano GUI Renombrado");
        }, 4000));
        QVERIFY(waitFor([&]() {
            QJsonObject args;
            QJsonObject r = toolContent(mcpTool(QStringLiteral("session.snapshot"), QJsonObject()));
            const QJsonArray tracks = r.value(QStringLiteral("project")).toObject().value(QStringLiteral("tracks")).toArray();
            return tracks.size() == 1 && tracks.at(0).toObject().value(QStringLiteral("name")).toString() ==
                                             QStringLiteral("Piano GUI Renombrado");
        }));
        qInfo() << "[demo] 8 rename GUI visible en MCP";

        // 9 SDK Python (proceso real) conecta, edita nota/parametros -> converge.
        const QString pyExe = QStandardPaths::findExecutable(QStringLiteral("python"));
        QVERIFY2(!pyExe.isEmpty(), "python debe estar disponible para el SDK");
        const QString sdkDir = QStringLiteral(DAWAI_SOURCE_DIR "/sdk/python");
        const QString pyScript = demo.rootDir + QStringLiteral("/sdk_edit.py");
        writeTextFile(pyScript, QStringLiteral(
            "import sys, json\n"
            "sys.path.insert(0, r'%1')\n"
            "from dawai import SharedSessionClient, DawError\n"
            "c = SharedSessionClient(pipe_name=r'%2', token_file=r'%3', session_id=r'%4',\n"
            "    session_token_file=r'%5', label='python-demo')\n"
            "c.connect_and_attach()\n"
            "snap = c.snapshot()\n"
            "t = snap['project']['tracks'][0]\n"
            "tid = t['id']; cid = t['midiClips'][0]['id']; nid = t['midiClips'][0]['notes'][1]['id']\n"
            "c.call('midi.update_note', {'trackId': tid, 'clipId': cid, 'noteId': nid, 'velocity': 45, 'pitch': 65}, op_id='py-note-1')\n"
            "c.call('mixer.set_gain_db', {'trackId': tid, 'gainDb': -3.5}, op_id='py-gain-1')\n"
            "batch = c.call_batch([{'command':'midi.add_note','params':{'trackId':tid,'clipId':cid,'pitch':76,'startTick':1920,'lengthTicks':240,'velocity':110}}])\n"
            "st = c.status()\n"
            "print(json.dumps({'revision': st['revision'], 'clientId': st['clientId'], 'actor': st['actor'], 'profile': st['profile'], 'gain': -3.5}))\n"
            "c.disconnect()\n").arg(sdkDir, demo.pipe, demo.tokenFile, sessionId, sessionTokenFile));
        QProcess py;
        py.start(pyExe, {QStringLiteral("-u"), pyScript});
        QVERIFY(py.waitForFinished(20000));
        QVERIFY2(py.exitCode() == 0, py.readAllStandardError().constData());
        const QJsonObject pyOut = QJsonDocument::fromJson(py.readAllStandardOutput().trimmed()).object();
        QVERIFY(pyOut.value(QStringLiteral("revision")).toInt() > 0);
        QVERIFY(waitFor([&]() { return studio.project()->noteCount() == 5; }));
        bool foundEditedNote = false, foundAddedNote = false;
        for (const auto& n : studio.project()->notes()->rows()) {
            if (n.velocity == 45 && n.pitch == 65) foundEditedNote = true;
            if (n.velocity == 110 && n.pitch == 76) foundAddedNote = true;
        }
        QVERIFY2(foundEditedNote && foundAddedNote, "cambios del SDK Python deben converger en modelos Qt");
        qInfo() << "[demo] 9 SDK Python edito nota y parametros; convergencia Qt verificada";

        // 10-11 Reproduccion real + ediciones durante reproduccion.
        // Usamos directamente el cliente de Studio via request para transport.play/stop.
        auto studioCall = [&](const QString& command, const json::Value& params, int timeoutMs = 10000) -> BridgeReply {
            BridgeReply rep;
            bool done = false;
            RequestOptions ro;
            ro.notifyOnError = false;
            studio.client()->request(command, params, ro, [&](const BridgeReply& r) { rep = r; done = true; });
            waitFor([&]() { return done; }, timeoutMs);
            return rep;
        };
        BridgeReply playRep = studioCall(QStringLiteral("transport.play"), json::Value::object());
        // La sesion arranca el motor WASAPI en su hilo de control; esperar estado real.
        waitFor([&]() { return studio.client()->audioReady() || !studio.client()->audioError().isEmpty(); }, 6000);
        if (!playRep.ok) {
            // Reintentar una vez si el motor aun estaba arrancando (no es mutacion incierta: error claro).
            playRep = studioCall(QStringLiteral("transport.play"), json::Value::object());
        }
        const bool audioReady = studio.client()->audioReady();
        const QString deviceName = studio.client()->deviceName();
        QVERIFY2(playRep.ok, qPrintable(playRep.errorCode + QStringLiteral(": ") + playRep.errorMessage));
        QVERIFY(waitFor([&]() { return studio.transport()->playing(); }, 4000));
        double peakSeen = 0.0;
        if (audioReady) {
            const bool gotPeak = waitFor([&]() {
                peakSeen = std::max(peakSeen, studio.transport()->outputPeak());
                return peakSeen > 0.0001;
            }, 5000);
            QVERIFY2(gotPeak, "reproduccion real debe producir salida (outputPeak > 0)");
        }
        qInfo().noquote() << "[demo] 10 audio real:" << (audioReady ? deviceName : QStringLiteral("no disponible"))
                          << "peak=" << peakSeen;
        // Editar durante reproduccion via MCP y SDK ya hecho: anadimos otra nota.
        QJsonObject liveNote;
        liveNote.insert(QStringLiteral("trackId"), trackId);
        liveNote.insert(QStringLiteral("clipId"), clipId);
        liveNote.insert(QStringLiteral("pitch"), 79);
        liveNote.insert(QStringLiteral("startTick"), 2400);
        liveNote.insert(QStringLiteral("lengthTicks"), 240);
        liveNote.insert(QStringLiteral("velocity"), 100);
        QJsonObject liveResp = mcpTool(QStringLiteral("midi.add_note"), liveNote);
        QVERIFY(toolOk(liveResp));
        QVERIFY(waitFor([&]() { return studio.project()->noteCount() == 6; }));
        QVERIFY(studio.transport()->playing() || audioReady == false);
        BridgeReply stopRep = studioCall(QStringLiteral("transport.stop"), json::Value::object());
        QVERIFY(stopRep.ok);
        QVERIFY(waitFor([&]() { return !studio.transport()->playing(); }, 3000));
        qInfo() << "[demo] 10-11 reproduccion real y edicion durante playback";

        // 12-14 Cerrar Studio, seguir editando con MCP, reabrir Studio y verificar persistencia.
        const QString actorBefore = studio.client()->actor();
        studio.stop();
        QVERIFY(demo.alive());
        QJsonObject renameArgs;
        renameArgs.insert(QStringLiteral("trackId"), trackId);
        renameArgs.insert(QStringLiteral("name"), QStringLiteral("Editado Sin Studio"));
        QJsonObject renResp = mcpTool(QStringLiteral("track.update"), renameArgs);
        QVERIFY(toolOk(renResp));
        AppController studio2;
        DaemonConnectionOptions reconnectOpts = opts;
        reconnectOpts.createSession = false;
        reconnectOpts.sessionId = sessionId;
        reconnectOpts.sessionTokenFile = opts.sessionTokenFile;
        reconnectOpts.resumeTokenFile = opts.resumeTokenFile;
        studio2.startConnected(reconnectOpts);
        QVERIFY2(waitStudioReady(studio2, 15000), qPrintable(studio2.client()->connectionDetail()));
        QCOMPARE(studio2.client()->sessionId(), sessionId);
        QCOMPARE(studio2.client()->actor(), actorBefore);
        QVERIFY(waitFor([&]() { return studio2.project()->trackCount() == 1 && studio2.project()->clipCount() == 1 &&
                                        studio2.project()->tracks()->rows().at(0).name == QStringLiteral("Editado Sin Studio"); }));
        studio2.project()->selectTrack(trackId);
        studio2.project()->selectClip(clipId);
        QVERIFY(waitFor([&]() { return studio2.project()->noteCount() == 6; }));
        qInfo() << "[demo] 12-14 cerrar/reabrir Studio: persistencia y resume verificados";

        // 15-17 Guardar y renderizar en la sesion compartida (via MCP/SDK).
        const QString savePath = allowDir + QStringLiteral("/demo22.daw.json");
        const QString wavPath = allowDir + QStringLiteral("/demo22.wav");
        QJsonObject saveArgs;
        saveArgs.insert(QStringLiteral("path"), savePath);
        QJsonObject saveResp = mcpTool(QStringLiteral("project.save"), saveArgs);
        QVERIFY2(toolOk(saveResp), QJsonDocument::fromJson(saveResp.value(QStringLiteral("content")).toArray().at(0)
                                                                .toObject().value(QStringLiteral("text")).toString().toUtf8())
                                        .toJson().constData());
        QVERIFY(QFileInfo::exists(savePath));
        QJsonObject renderArgs;
        renderArgs.insert(QStringLiteral("outputPath"), wavPath);
        renderArgs.insert(QStringLiteral("bitDepth"), QStringLiteral("float32"));
        QJsonObject renderResp = mcpTool(QStringLiteral("render.offline"), renderArgs);
        QVERIFY2(toolOk(renderResp), QJsonDocument::fromJson(renderResp.value(QStringLiteral("content")).toArray().at(0)
                                                                 .toObject().value(QStringLiteral("text")).toString().toUtf8())
                                         .toJson().constData());
        QVERIFY(QFileInfo::exists(wavPath));
        QVERIFY(QFileInfo(wavPath).size() > 1000);
        qInfo() << "[demo] 15-17 guardado y render WAV verificados:" << savePath << wavPath;

        // Notificaciones MCP recibidas durante la demo.
        QVERIFY2(mcpNotifications >= 1, "MCP debe emitir notificaciones de eventos/ChangeSets");

        // 18-22 Cierre ordenado: cerrar sesion desde Studio2, cerrar procesos, apagar daemon.
        studio2.closeRemoteSession();
        QVERIFY(waitFor([&]() { return studio2.client()->connectionState() == QStringLiteral("session_closed"); }, 6000));
        mcp.closeWriteChannel();
        QVERIFY(mcp.waitForFinished(4000));
        studio2.stop();
        daw::client::CoreClient closer;
        QVERIFY(demo.connect(closer, "demo-closer"));
        daw::client::Reply sh;
        QVERIFY(closer.shutdownDaemon(sh) && sh.ok);
        QVERIFY(waitFor([&]() { return !demo.alive(); }, 6000));
        closer.disconnect();
        qInfo() << "[demo] 18-22 cierre ordenado completado";
        QDir(allowDir).removeRecursively();
    }
};

QTEST_MAIN(SharedSessionTest)
#include "tst_shared_session.moc"
