// Fase 2B.2: benchmark manual de la capa Qt conectada (sin CTest por defecto).
// Mide IPC Studio<->daemon, latencia MCP->GUI (proceso MCP real), tasa de
// actualizacion visual incremental, reconnect/resync, tamano ChangeSet y
// CPU/memoria en reposo del proceso Studio. Salida JSON por stdout.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <functional>

#include "client/CoreClient.hpp"
#include "ipc/Security.hpp"
#include "json/Json.hpp"
#include "ui/app/AppController.hpp"

using namespace daw::ui;
namespace json = daw::json;

namespace {
bool pumpUntil(const std::function<bool()>& pred, int timeoutMs = 10000) {
    QElapsedTimer t; t.start();
    while (!pred() && t.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 0);
        QThread::yieldCurrentThread();
    }
    QCoreApplication::processEvents(QEventLoop::AllEvents, 0);
    return pred();
}
void sleepIdle(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}
double pct(QList<double> v, double p) {
    if (v.isEmpty()) return 0.0;
    std::sort(v.begin(), v.end());
    int idx = std::min<int>(v.size() - 1, std::max<int>(0, int(std::llround(p / 100.0 * (v.size() - 1)))));
    return v[idx];
}
double avg(const QList<double>& v) {
    if (v.isEmpty()) return 0.0;
    double s = 0; for (double x : v) s += x; return s / v.size();
}
QString exePath(const QString& name) {
    const QString dir = QCoreApplication::applicationDirPath();
    for (const QString& rel : {QStringLiteral("/") + name, QStringLiteral("/../core-release/Release/") + name})
        if (QFileInfo::exists(QDir::cleanPath(dir + rel))) return QDir::cleanPath(dir + rel);
    return {};
}
QString writeFile(const QString& p, const QString& c) {
    QFile f(p); if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return {}; f.write(c.toUtf8()); return p;
}
QString readAll(const QString& p) {
    QFile f(p); if (!f.open(QIODevice::ReadOnly)) return {}; return QString::fromUtf8(f.readAll());
}
double procCpuSeconds(HANDLE h) {
    FILETIME c, e, k, u;
    if (!GetProcessTimes(h, &c, &e, &k, &u)) return 0.0;
    ULARGE_INTEGER kk, uu;
    kk.LowPart = k.dwLowDateTime; kk.HighPart = k.dwHighDateTime;
    uu.LowPart = u.dwLowDateTime; uu.HighPart = u.dwHighDateTime;
    return double(kk.QuadPart + uu.QuadPart) / 1e7;
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("DAWAI-Bench"));
    QCoreApplication::setApplicationName(QStringLiteral("dawai-studio-bench"));

    const QString coreExe = exePath(QStringLiteral("dawai-core.exe"));
    const QString dawExe = exePath(QStringLiteral("daw.exe"));
    if (coreExe.isEmpty() || dawExe.isEmpty()) { fprintf(stderr, "faltan exes\n"); return 2; }
    const QString root = QDir::tempPath() + QStringLiteral("/dawai-sbench-") +
                         QString::fromStdString(daw::ipc::generateSecureToken(5));
    QDir().mkpath(root);
    const QString pipe = QStringLiteral("dawai-sbench-") + QString::fromStdString(daw::ipc::generateSecureToken(4));
    const QString tokenFile = root + QStringLiteral("/daemon.token");
    QProcess daemon;
    daemon.start(coreExe, {QStringLiteral("--pipe"), pipe, QStringLiteral("--token-file"), tokenFile});
    daemon.waitForStarted(5000);
    if (!pumpUntil([&]() { return !readAll(tokenFile).trimmed().isEmpty(); }, 6000)) {
        fprintf(stderr, "daemon no arranco\n");
        return 2;
    }

    AppController studio;
    DaemonConnectionOptions o;
    o.pipeName = pipe;
    o.daemonTokenFile = tokenFile;
    o.sessionTokenFile = root + QStringLiteral("/session.token");
    o.resumeTokenFile = root + QStringLiteral("/studio.resume");
    o.createSession = true;
    o.sessionName = QStringLiteral("Bench Studio");
    o.audio = false;
    o.clientLabel = QStringLiteral("bench-studio");
    studio.startConnected(o);
    const bool ready = pumpUntil([&]() { return studio.client()->ready() &&
                                                studio.client()->connectionState() == QStringLiteral("connected"); }, 12000);
    if (!ready) {
        fprintf(stderr, "studio no listo: %s\n", qPrintable(studio.client()->connectionDetail()));
        studio.stop();
        daemon.kill();
        return 1;
    }
    pumpUntil([&]() { return studio.project()->refreshCount() >= 1; });
    const QString sessionId = studio.client()->sessionId();

    daw::client::CoreClient ext;
    std::string err;
    if (!ext.connect(pipe.toStdString(), readAll(tokenFile).trimmed().toStdString(), "bench-ext", err)) {
        fprintf(stderr, "ext connect fail %s\n", err.c_str());
        return 1;
    }
    daw::client::Reply ar;
    ext.attachSession(sessionId.toStdString(), readAll(o.sessionTokenFile).trimmed().toStdString(), "bench-ext", ar);
    auto call = [&](const std::string& cmd, const json::Value& params) {
        daw::client::RequestOptions ro; daw::client::Reply r;
        ext.request(cmd, params, ro, r); return r;
    };
    json::Value tp = json::Value::object();
    tp.set("kind", json::Value::str("midi")); tp.set("name", json::Value::str("GUI Track"));
    auto rt = call("track.create", tp);
    const qint64 trackId = rt.result.find("id")->asInt();
    json::Value cp = json::Value::object();
    cp.set("trackId", json::Value::integer(trackId)); cp.set("name", json::Value::str("GUI Clip"));
    cp.set("lengthTicks", json::Value::integer(15360));
    auto rc = call("midi.create_clip", cp);
    const qint64 clipId = rc.result.find("id")->asInt();
    json::Value cmds = json::Value::array();
    for (int i = 0; i < 100; ++i) {
        json::Value c = json::Value::object();
        c.set("command", json::Value::str("midi.add_note"));
        json::Value np = json::Value::object();
        np.set("trackId", json::Value::integer(trackId)); np.set("clipId", json::Value::integer(clipId));
        np.set("pitch", json::Value::integer(48 + (i % 24))); np.set("startTick", json::Value::integer(i * 120));
        np.set("lengthTicks", json::Value::integer(110)); np.set("velocity", json::Value::integer(100));
        c.set("params", np); cmds.push(c);
    }
    json::Value bp = json::Value::object(); bp.set("commands", cmds);
    call("system.batch", bp);
    pumpUntil([&]() { return studio.project()->trackCount() == 1 && studio.project()->clipCount() == 1; });
    studio.project()->selectTrack(trackId);
    studio.project()->selectClip(clipId);
    pumpUntil([&]() { return studio.project()->noteCount() == 100; });
    int resets = 0;
    QObject::connect(studio.project()->tracks(), &QAbstractItemModel::modelReset, [&]() { ++resets; });
    QObject::connect(studio.project()->clips(), &QAbstractItemModel::modelReset, [&]() { ++resets; });
    QObject::connect(studio.project()->notes(), &QAbstractItemModel::modelReset, [&]() { ++resets; });
    int csCount = 0;
    qint64 csLastSize = 0;
    QObject::connect(studio.client(), &DispatcherClient::changeSetReceived, [&](const QByteArray& bytes) {
        ++csCount; csLastSize = bytes.size();
    });
    const quint64 refreshBase = studio.project()->refreshCount();

    // 1) IPC Studio<->daemon.
    QList<double> ipc;
    for (int i = 0; i < 200; ++i) {
        bool done = false;
        QElapsedTimer t; t.start();
        studio.client()->requestObject(QStringLiteral("system.info"), RequestOptions{}, [&](const BridgeReply&) { done = true; });
        pumpUntil([&]() { return done; }, 3000);
        ipc.append(t.nsecsElapsed() / 1e6);
    }

    // 2) Latencia MCP->GUI (proceso MCP real).
    QProcess mcp;
    mcp.start(dawExe, {QStringLiteral("mcp"), QStringLiteral("--connect"), QStringLiteral("--pipe"), pipe,
                       QStringLiteral("--token-file"), tokenFile, QStringLiteral("--session"), sessionId,
                       QStringLiteral("--session-token-file"), o.sessionTokenFile,
                       QStringLiteral("--label"), QStringLiteral("bench-mcp")});
    mcp.waitForStarted(5000);
    QByteArray mbuf;
    int nextId = 0;
    auto mcpSend = [&](const QJsonObject& req) {
        mcp.write(QJsonDocument(req).toJson(QJsonDocument::Compact) + "\n");
        mcp.waitForBytesWritten(500);
    };
    auto mcpReadId = [&](int id) {
        QElapsedTimer t; t.start();
        auto drain = [&]() -> bool {
            while (mbuf.contains('\n')) {
                int idx = mbuf.indexOf('\n');
                QByteArray line = mbuf.left(idx); mbuf.remove(0, idx + 1);
                QJsonDocument d = QJsonDocument::fromJson(line);
                if (d.isObject() && d.object().contains(QStringLiteral("id")) &&
                    d.object().value(QStringLiteral("id")).toInt() == id) return true;
            }
            return false;
        };
        while (t.elapsed() < 5000) {
            if (mcp.bytesAvailable() > 0) mbuf.append(mcp.readAllStandardOutput());
            if (drain()) return;
            if (mcp.bytesAvailable() == 0) mcp.waitForReadyRead(5);
        }
    };
    mcpSend(QJsonObject{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")}, {QStringLiteral("id"), 1},
                        {QStringLiteral("method"), QStringLiteral("initialize")},
                        {QStringLiteral("params"), QJsonObject{{QStringLiteral("protocolVersion"), QStringLiteral("2025-03-26")}}}});
    nextId = 1;
    mcpReadId(nextId);
    mcp.write("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n");
    QList<double> mcpGui;
    for (int i = 0; i < 25; ++i) {
        const QString name = QStringLiteral("MCP Rename %1").arg(i);
        QJsonObject req;
        req.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
        req.insert(QStringLiteral("id"), ++nextId);
        req.insert(QStringLiteral("method"), QStringLiteral("tools/call"));
        QJsonObject prm;
        prm.insert(QStringLiteral("name"), QStringLiteral("track.update"));
        prm.insert(QStringLiteral("arguments"), QJsonObject{{QStringLiteral("trackId"), trackId},
                                                            {QStringLiteral("name"), name}});
        req.insert(QStringLiteral("params"), prm);
        QElapsedTimer t; t.start();
        mcpSend(req);
        pumpUntil([&]() {
            const int r = studio.project()->tracks()->rowForId(trackId);
            return r >= 0 && studio.project()->tracks()->rows().at(r).name == name;
        }, 3000);
        mcpGui.append(t.nsecsElapsed() / 1e6);
        mcpReadId(nextId);
    }

    // 3) Tasa de actualizacion visual incremental.
    const auto notes = studio.project()->notes()->rows();
    QList<double> noteLat;
    QList<double> csSizes;
    for (int i = 0; i < 50; ++i) {
        const qint64 nid = notes.at(i % notes.size()).id;
        json::Value up = json::Value::object();
        up.set("trackId", json::Value::integer(trackId)); up.set("clipId", json::Value::integer(clipId));
        up.set("noteId", json::Value::integer(nid)); up.set("velocity", json::Value::integer(50 + (i % 60)));
        const int before = csCount;
        QElapsedTimer t; t.start();
        auto r = call("midi.update_note", up);
        pumpUntil([&]() { return csCount > before; }, 2000);
        noteLat.append(t.nsecsElapsed() / 1e6);
        csSizes.append(double(csLastSize));
        if (!r.ok) fprintf(stderr, "note update fail %s\n", r.error.code.c_str());
    }
    int dataChanges = 0;
    QObject::connect(studio.project()->notes(), &QAbstractItemModel::dataChanged,
                     [&](const QModelIndex&, const QModelIndex&, const QList<int>&) { ++dataChanges; });
    json::Value batchCmds = json::Value::array();
    for (int i = 0; i < std::min<int>(100, notes.size()); ++i) {
        json::Value c = json::Value::object();
        c.set("command", json::Value::str("midi.update_note"));
        json::Value np = json::Value::object();
        np.set("trackId", json::Value::integer(trackId)); np.set("clipId", json::Value::integer(clipId));
        np.set("noteId", json::Value::integer(notes.at(i).id));
        np.set("velocity", json::Value::integer(10 + (i % 30)));
        c.set("params", np); batchCmds.push(c);
    }
    json::Value bparams = json::Value::object(); bparams.set("commands", batchCmds);
    const int dBefore = dataChanges;
    const int csBeforeBatch = csCount;
    QElapsedTimer vt; vt.start();
    auto rb = call("system.batch", bparams);
    const bool batchDelivered = pumpUntil([&]() { return dataChanges >= dBefore + 100; }, 3000);
    const double visualBatchMs = vt.nsecsElapsed() / 1e6;
    const double visualRate = 100.0 / (visualBatchMs / 1000.0);
    if (!batchDelivered || !rb.ok) {
        fprintf(stderr, "[sbench] visualBatch incomplete ok=%d code=%s dataChanges=%d/%d csDelta=%d\n",
                int(rb.ok), rb.error.code.c_str(), dataChanges - dBefore, 100, csCount - csBeforeBatch);
    }
    const quint64 refreshAfterEdits = studio.project()->refreshCount();
    const int resetsBeforeResync = resets;

    // 4) Reconnect / resync.
    int snapshotsReceived = 0;
    QObject::connect(studio.client(), &DispatcherClient::snapshotReceived, [&](const QByteArray&) { ++snapshotsReceived; });
    const int snapBeforeReconnect = snapshotsReceived;
    QElapsedTimer rtimer; rtimer.start();
    studio.reconnectDaemon();
    pumpUntil([&]() { return snapshotsReceived > snapBeforeReconnect && studio.client()->ready() &&
                             studio.client()->connectionState() == QStringLiteral("connected"); }, 8000);
    const double reconnectMs = rtimer.nsecsElapsed() / 1e6;
    const int snapBeforeResync = snapshotsReceived;
    QElapsedTimer st; st.start();
    studio.requestResync();
    pumpUntil([&]() { return snapshotsReceived > snapBeforeResync; }, 5000);
    const double resyncMs = st.nsecsElapsed() / 1e6;

    // 5) Reposo: CPU/memoria del proceso Studio durante 2 s con event loop normal.
    HANDLE self = GetCurrentProcess();
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    GetProcessMemoryInfo(self, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));
    const double cpu1 = procCpuSeconds(self);
    sleepIdle(2000);
    const double cpu2 = procCpuSeconds(self);
    const double idleCpuPct = (cpu2 - cpu1) / 2.0 * 100.0;

    QJsonObject out;
    out.insert(QStringLiteral("ipcStudioDaemonMs"), QJsonObject{
        {QStringLiteral("avg"), avg(ipc)}, {QStringLiteral("p50"), pct(ipc, 50)}, {QStringLiteral("p95"), pct(ipc, 95)}});
    out.insert(QStringLiteral("mcpToGuiMs"), QJsonObject{
        {QStringLiteral("avg"), avg(mcpGui)}, {QStringLiteral("p50"), pct(mcpGui, 50)},
        {QStringLiteral("p95"), pct(mcpGui, 95)}, {QStringLiteral("samples"), mcpGui.size()}});
    out.insert(QStringLiteral("singleNoteChangeSetBytes"), QJsonObject{
        {QStringLiteral("avg"), avg(csSizes)}, {QStringLiteral("max"), *std::max_element(csSizes.begin(), csSizes.end())}});
    out.insert(QStringLiteral("singleNoteRequestToModelMs"), QJsonObject{
        {QStringLiteral("avg"), avg(noteLat)}, {QStringLiteral("p95"), pct(noteLat, 95)}});
    out.insert(QStringLiteral("visualBatch"), QJsonObject{
        {QStringLiteral("changes"), 100}, {QStringLiteral("ms"), visualBatchMs},
        {QStringLiteral("updatesPerSecond"), visualRate}});
    out.insert(QStringLiteral("modelResetsDuringEdits"), resetsBeforeResync);
    out.insert(QStringLiteral("modelResetsIncludingResync"), resets);
    out.insert(QStringLiteral("fullRefreshesDuringEdits"), double(refreshAfterEdits - refreshBase));
    out.insert(QStringLiteral("reconnectMs"), reconnectMs);
    out.insert(QStringLiteral("resyncSnapshotMs"), resyncMs);
    out.insert(QStringLiteral("studioIdle"), QJsonObject{
        {QStringLiteral("workingSetBytes"), double(pmc.WorkingSetSize)},
        {QStringLiteral("cpuPercentOver2s"), idleCpuPct}});
    const QByteArray jsonBytes = QJsonDocument(out).toJson(QJsonDocument::Indented);
    const QString outPath = qEnvironmentVariable("DAWAI_BENCH_STUDIO_OUT");
    if (!outPath.isEmpty()) { QFile f(outPath); if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(jsonBytes); }
    fprintf(stderr, "RESULT STUDIO BENCH JSON:\n%s\n", jsonBytes.constData());
    fflush(stderr);

    mcp.closeWriteChannel();
    mcp.waitForFinished(3000);
    ext.disconnect();
    studio.closeRemoteSession();
    pumpUntil([&]() { return studio.client()->connectionState() == QStringLiteral("session_closed"); }, 4000);
    studio.stop();
    daw::client::CoreClient closer;
    if (closer.connect(pipe.toStdString(), readAll(tokenFile).trimmed().toStdString(), "closer", err)) {
        daw::client::Reply sh; closer.shutdownDaemon(sh); closer.disconnect();
    }
    daemon.waitForFinished(5000);
    if (daemon.state() != QProcess::NotRunning) daemon.kill();
    QDir(root).removeRecursively();
    return resetsBeforeResync == 0 ? 0 : 1;
}
