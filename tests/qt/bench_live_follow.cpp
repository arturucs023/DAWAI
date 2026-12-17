// Fase 2B.3: benchmark de Live Agent Follow en la capa de presentacion Qt.
// Mide snapshot/ChangeSet con 50 pistas/300 clips/20.000 notas, latencia
// ChangeSet->highlight/navegacion, agrupacion de 200/1000 operaciones, CPU y
// memoria del proceso, y cotas de modelos. Salida JSON por stdout.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>
#include <vector>

#include "json/Json.hpp"
#include "ui/app/AgentActivityController.hpp"
#include "ui/app/ProjectController.hpp"
#include "ui/app/WorkspaceState.hpp"
#include "ui/bridge/DispatcherClient.hpp"
#include "ui/models/MidiNoteModel.hpp"

using namespace daw::ui;

namespace {

double pct(std::vector<double> v, double p) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    const int idx = std::min<int>(static_cast<int>(v.size()) - 1,
                                  std::max<int>(0, static_cast<int>(std::llround(p / 100.0 * (v.size() - 1)))));
    return v[static_cast<size_t>(idx)];
}
double avg(const std::vector<double>& v) {
    if (v.empty()) return 0.0;
    double s = 0; for (double x : v) s += x; return s / v.size();
}
double procCpuSeconds() {
    FILETIME c, e, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return 0.0;
    ULARGE_INTEGER kk, uu;
    kk.LowPart = k.dwLowDateTime; kk.HighPart = k.dwHighDateTime;
    uu.LowPart = u.dwLowDateTime; uu.HighPart = u.dwHighDateTime;
    return double(kk.QuadPart + uu.QuadPart) / 1e7;
}
double workingSetMb() {
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc)))
        return 0.0;
    return double(pmc.WorkingSetSize) / (1024.0 * 1024.0);
}
void sleepIdle(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}
std::string noteJson(int id, int pitch, int start, int len, int vel) {
    std::ostringstream o;
    o << "{\"id\":" << id << ",\"pitch\":" << pitch << ",\"startTick\":" << start
      << ",\"lengthTicks\":" << len << ",\"velocity\":" << vel << ",\"channel\":0,\"probability\":100}";
    return o.str();
}
std::string clipJsonFor(int clipId, int noteCount, int idBase) {
    std::ostringstream o;
    o << "{\"id\":" << clipId << ",\"name\":\"CBench\",\"startTick\":0,\"lengthTicks\":15360,\"notes\":[";
    for (int i = 0; i < noteCount; ++i) {
        if (i) o << ",";
        o << noteJson(idBase + i, 36 + (i % 48), (i * 120) % 15000, 100, 40 + (i % 88));
    }
    o << "]}";
    return o.str();
}
std::string buildSnapshotJson(int tracks, int clipsPerTrack, int totalNotes) {
    const int clipCount = tracks * clipsPerTrack;
    std::vector<int> counts(static_cast<size_t>(clipCount), 0);
    for (int n = 0; n < totalNotes; ++n) counts[static_cast<size_t>(n % clipCount)]++;
    // Asignar ids de nota por clip.
    std::vector<int> nextNoteBase(static_cast<size_t>(clipCount), 0);
    int acc = 100000;
    for (int c = 0; c < clipCount; ++c) { nextNoteBase[static_cast<size_t>(c)] = acc; acc += counts[static_cast<size_t>(c)]; }
    std::ostringstream o;
    o << "{\"revision\":1,\"eventSeq\":1,\"project\":{\"id\":1,\"name\":\"Bench Live Follow\","
         "\"masterGainDb\":0,\"tracks\":[";
    for (int ti = 0; ti < tracks; ++ti) {
        if (ti) o << ",";
        o << "{\"id\":" << (ti + 1) << ",\"name\":\"T" << ti << "\",\"kind\":\"midi\","
          << "\"color\":\"#52A2F0\",\"gainDb\":0,\"pan\":0,\"mute\":false,\"solo\":false,"
          << "\"instrument\":{\"kind\":\"dawai.piano\",\"preset\":\"Grand\"},"
          << "\"midiClipCount\":" << clipsPerTrack << ",\"audioClipCount\":0,\"midiClips\":[";
        for (int k = 0; k < clipsPerTrack; ++k) {
            const int ci = ti * clipsPerTrack + k;
            if (k) o << ",";
            o << "{\"id\":" << (1000 + ci) << ",\"name\":\"C" << ti << "-" << k << "\","
              << "\"startTick\":" << (k * 15360) << ",\"lengthTicks\":15360,\"notes\":[";
            const int base = nextNoteBase[static_cast<size_t>(ci)];
            const int cnt = counts[static_cast<size_t>(ci)];
            for (int i = 0; i < cnt; ++i) {
                if (i) o << ",";
                o << noteJson(base + i, 36 + ((base + i) % 48), (i * 120) % 15000, 100, 40 + ((base + i) % 88));
            }
            o << "]}";
        }
        o << "],\"audioClips\":[]}";
    }
    o << "]}}";
    return o.str();
}
std::string changeSetEvent(int seq, int rev, const std::string& command, const std::string& actor,
                           const std::string& clientId, const std::string& changesJson,
                           const std::string& opId = "", bool batch = false, int batchItems = 0,
                           long long ts = 1800000000000LL) {
    std::ostringstream o;
    o << "{\"seq\":" << seq << ",\"revision\":" << rev << ",\"previousRevision\":" << (rev - 1)
      << ",\"type\":\"changeset\",\"command\":\"" << command << "\",\"actor\":\"" << actor
      << "\",\"clientId\":\"" << clientId << "\",\"ok\":true,\"timestampMs\":" << ts
      << ",\"changeSet\":{\"revision\":" << rev << ",\"actor\":\"" << actor << "\",\"clientId\":\""
      << clientId << "\",\"command\":\"" << command << "\",\"batch\":" << (batch ? "true" : "false");
    if (batch) o << ",\"batchItems\":" << batchItems;
    if (!opId.empty()) o << ",\"opId\":\"" << opId << "\"";
    o << ",\"requiresRefresh\":false,\"changes\":[" << changesJson << "]}}";
    return o.str();
}
std::string notesCreateChanges(int seqBase, int count, int trackId, int clipId, int clipNoteCount) {
    std::ostringstream o;
    for (int i = 0; i < count; ++i) {
        if (i) o << ",";
        const int id = 500000 + seqBase * 1000 + i;
        o << "{\"topic\":\"notes\",\"entity\":\"note\",\"kind\":\"created\",\"id\":" << id
          << ",\"trackId\":" << trackId << ",\"clipId\":" << clipId << ",\"data\":{"
          << "\"id\":" << id << ",\"pitch\":" << (48 + (i % 24)) << ",\"startTick\":" << ((i * 40) % 15000)
          << ",\"lengthTicks\":30,\"velocity\":90,\"channel\":0,\"probability\":100}}";
    }
    o << ",{\"topic\":\"clip\",\"entity\":\"clip\",\"kind\":\"updated\",\"id\":" << clipId
      << ",\"trackId\":" << trackId << ",\"clipId\":" << clipId
      << ",\"fields\":[\"noteCount\"],\"data\":{\"id\":" << clipId << ",\"trackId\":" << trackId
      << ",\"kind\":\"midi\",\"name\":\"CBench\",\"startTick\":0,\"lengthTicks\":15360,\"noteCount\":"
      << clipNoteCount << "}}";
    return o.str();
}
std::string noteUpdateChange(int noteId, int trackId, int clipId, int velocity) {
    std::ostringstream o;
    o << "{\"topic\":\"notes\",\"entity\":\"note\",\"kind\":\"updated\",\"id\":" << noteId
      << ",\"trackId\":" << trackId << ",\"clipId\":" << clipId
      << ",\"fields\":[\"velocity\"],\"data\":{\"id\":" << noteId << ",\"pitch\":60,\"startTick\":0,"
      << "\"lengthTicks\":100,\"velocity\":" << velocity << ",\"channel\":0,\"probability\":100}}";
    return o.str();
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("DAWAI-Bench"));
    QCoreApplication::setApplicationName(QStringLiteral("dawai-live-follow-bench"));

    QTemporaryDir dir;
    if (!dir.isValid()) { fprintf(stderr, "temp dir fail\n"); return 2; }
    QSettings* settings = new QSettings(dir.filePath(QStringLiteral("ws.ini")), QSettings::IniFormat);
    DispatcherClient client;
    ProjectController project(&client);
    WorkspaceState workspace(settings);
    AgentActivityController agent(&client, &project, &workspace);
    agent.setLocalIdentity(QStringLiteral("client:cli_studio"), QStringLiteral("cli_studio"), QStringLiteral("owner"));
    agent.setCoalesceWindowMs(800);
    agent.setHighlightDurationMs(60000);
    const std::string mcpActor = "client:cli_mcp";
    const std::string csJson = "{\"sessionId\":\"ses_bench\",\"clients\":["
        "{\"clientId\":\"cli_studio\",\"actor\":\"client:cli_studio\",\"profile\":\"owner\",\"label\":\"DAWAI Studio\",\"connected\":true,\"activeConnections\":1},"
        "{\"clientId\":\"cli_mcp\",\"actor\":\"client:cli_mcp\",\"profile\":\"editor\",\"label\":\"MCP Agent\",\"connected\":true,\"activeConnections\":2}]}";
    agent.onClientsReceived(QByteArray::fromStdString(csJson));
    agent.followClient(QStringLiteral("client:cli_mcp"));

    QJsonObject out;
    const double memBefore = workingSetMb();

    // 1) Snapshot 50 pistas / 300 clips / 20.000 notas.
    const std::string snap = buildSnapshotJson(50, 6, 20000);
    QElapsedTimer t;
    t.start();
    project.applySnapshotBytes(QByteArray::fromStdString(snap));
    const double snapshotApplyMs = t.nsecsElapsed() / 1e6;
    const int tracks = project.trackCount();
    const int clips = project.clipCount();
    if (tracks != 50 || clips != 300) {
        fprintf(stderr, "snapshot inesperado tracks=%d clips=%d\n", tracks, clips);
        return 1;
    }
    // Seleccionar primer clip y cargar sus notas (bloque con 67 notas + 4000 creadas despues).
    project.selectTrack(1);
    project.selectClip(1000);
    const std::string clipJson = clipJsonFor(1000, 67, 100000);
    {
        auto parsed = daw::json::parse(clipJson);
        project.notes()->resetFromClipJson(1000, *parsed.value);
    }
    const int initialClipNotes = project.noteCount();

    // 2) Latencia ChangeSet->highlight para lots de 200 notas (20 lotes).
    std::vector<double> batchTotalMs, batchAgentMs, batchHighlightOnlyUs;
    std::vector<double> navigationMs;
    int seq = 100;
    int rev = 100;
    long long ts = 1800000100000LL;
    int clipNoteCount = initialClipNotes;
    for (int b = 0; b < 10; ++b) {
        seq++; rev++; ts += 1000;
        const int notes = 200;
        const std::string changes = notesCreateChanges(b, notes, 1, 1000, clipNoteCount + notes);
        clipNoteCount += notes;
        const std::string ev = changeSetEvent(seq, rev, "system.batch", mcpActor, "cli_mcp", changes,
                                              "bench-batch-" + std::to_string(b), true, notes, ts);
        const int appliedBefore = project.changeSetCount();
        QElapsedTimer bt; bt.start();
        project.applyChangeSetBytes(QByteArray::fromStdString(ev));
        batchTotalMs.push_back(bt.nsecsElapsed() / 1e6);
        if (project.changeSetCount() > appliedBefore) {
            batchAgentMs.push_back(agent.lastChangeSetProcessingMs());
        }
        // Verificar que el highlight agregado de notas se actualizo.
        HighlightEntry h;
        if (agent.highlights()->find(QStringLiteral("notes"), 1000, h)) {
            batchHighlightOnlyUs.push_back(agent.lastChangeSetProcessingMs() * 1000.0);
        }
    }
    // Eventos de cambio de dominio (navegacion semantica) para medir latencia.
    auto applyNavEvent = [&](const std::string& command, const std::string& changes, const std::string& opId) {
        seq++; rev++; ts += 1000;
        const std::string ev = changeSetEvent(seq, rev, command, mcpActor, "cli_mcp", changes, opId, false, 0, ts);
        QElapsedTimer nt; nt.start();
        project.applyChangeSetBytes(QByteArray::fromStdString(ev));
        navigationMs.push_back(nt.nsecsElapsed() / 1e6);
    };
    // Mixer -> cambio de dominio a Mixer.
    {
        std::ostringstream ch;
        ch << "{\"topic\":\"track\",\"entity\":\"track\",\"kind\":\"updated\",\"id\":1,\"trackId\":1,"
           << "\"fields\":[\"gainDb\"],\"data\":{\"id\":1,\"name\":\"T0\",\"kind\":\"midi\",\"gainDb\":-3.0,"
           << "\"pan\":0.0,\"mute\":false,\"solo\":false}}";
        applyNavEvent("mixer.set_gain_db", ch.str(), "bench-mixer-1");
    }
    // Device Rack.
    {
        std::ostringstream ch;
        ch << "{\"topic\":\"track\",\"entity\":\"track\",\"kind\":\"updated\",\"id\":1,\"trackId\":1,"
           << "\"fields\":[\"instrument\"],\"data\":{\"id\":1,\"name\":\"T0\",\"kind\":\"midi\","
           << "\"instrument\":{\"kind\":\"dawai.piano\",\"preset\":\"Mellow\",\"params\":[{\"id\":40,\"value\":0.3}]}}},"
           << "{\"topic\":\"instrument\",\"entity\":\"instrument\",\"kind\":\"updated\",\"id\":1,\"trackId\":1,"
           << "\"data\":{\"kind\":\"dawai.piano\",\"preset\":\"Mellow\",\"params\":[{\"id\":40,\"value\":0.3}]}}";
        applyNavEvent("instrument.set_params", ch.str(), "bench-inst-1");
    }
    // Piano Roll.
    {
        seq++; rev++; ts += 1000;
        const std::string changes = noteUpdateChange(100000, 1, 1000, 99);
        const std::string ev = changeSetEvent(seq, rev, "midi.update_note", mcpActor, "cli_mcp", changes,
                                              "bench-nav-notes", false, 0, ts);
        QElapsedTimer nt; nt.start();
        project.applyChangeSetBytes(QByteArray::fromStdString(ev));
        navigationMs.push_back(nt.nsecsElapsed() / 1e6);
    }

    // 3) Agrupacion: 1000 actualizaciones rapidas de nota -> un grupo live.
    const int groupsBefore1000 = agent.activity()->count();
    const int seqStart = seq + 1;
    const int revStart = rev + 1;
    seq += 1000; rev += 1000;
    const long long tsBase = ts + 1000;
    std::vector<double> singleMs;
    singleMs.reserve(1000);
    const int noteIdForUpdate = 100000;
    for (int i = 0; i < 1000; ++i) {
        const std::string changes = noteUpdateChange(noteIdForUpdate, 1, 1000, 40 + (i % 80));
        const std::string ev = changeSetEvent(seqStart + i, revStart + i, "midi.update_note", mcpActor, "cli_mcp",
                                              changes, "", false, 0, tsBase + i);
        QElapsedTimer st; st.start();
        project.applyChangeSetBytes(QByteArray::fromStdString(ev));
        singleMs.push_back(st.nsecsElapsed() / 1e6);
    }
    const int groupsAfter1000 = agent.activity()->count();
    const int newGroups = groupsAfter1000 - groupsBefore1000;
    const int noteHlCount = [&]() {
        int n = 0;
        for (const auto& h : agent.highlights()->entries())
            if (h.entityType == QStringLiteral("notes")) ++n;
        return n;
    }();
    // 1000 eventos simulate/error/conflict (sin highlights).
    const int hlBeforeCmd = agent.highlights()->count();
    std::vector<double> cmdMs;
    cmdMs.reserve(1000);
    for (int i = 0; i < 1000; ++i) {
        std::ostringstream ev;
        const long long cseq = seq + 1 + i;
        if (i % 3 == 0) {
            ev << "{\"seq\":" << cseq << ",\"revision\":" << rev << ",\"type\":\"command\",\"command\":\"midi.add_note\","
               << "\"actor\":\"" << mcpActor << "\",\"clientId\":\"cli_mcp\",\"ok\":true,"
               << "\"timestampMs\":" << (tsBase + 5000 + i) << ",\"details\":{\"simulate\":true}}";
        } else if (i % 3 == 1) {
            ev << "{\"seq\":" << cseq << ",\"revision\":" << rev << ",\"type\":\"command\",\"command\":\"midi.update_note\","
               << "\"actor\":\"" << mcpActor << "\",\"clientId\":\"cli_mcp\",\"ok\":false,\"errorCode\":\"STALE_REVISION\","
               << "\"timestampMs\":" << (tsBase + 5000 + i) << ",\"details\":{\"expectedRevision\":1}}";
        } else {
            ev << "{\"seq\":" << cseq << ",\"revision\":" << rev << ",\"type\":\"command\",\"command\":\"midi.add_note\","
               << "\"actor\":\"" << mcpActor << "\",\"clientId\":\"cli_mcp\",\"ok\":false,\"errorCode\":\"PERMISSION_DENIED\","
               << "\"timestampMs\":" << (tsBase + 5000 + i) << ",\"details\":{}}";
        }
        QElapsedTimer ct; ct.start();
        agent.onRawEvent(QByteArray::fromStdString(ev.str()));
        cmdMs.push_back(ct.nsecsElapsed() / 1e6);
        // Limitar highlights de conflicto para no medir saturacion; el modelo esta acotado.
    }
    // 4) CPU/memoria en reposo (1.5 s) y durante trabajo intenso.
    QElapsedTimer idleTimer; idleTimer.start();
    const double cpuIdle0 = procCpuSeconds();
    sleepIdle(1500);
    const double cpuIdle1 = procCpuSeconds();
    const double idleCpuPct = (cpuIdle1 - cpuIdle0) / (idleTimer.nsecsElapsed() / 1e9) * 100.0;
    const double memAfter = workingSetMb();

    // Intenso: 200 lotes de 50 notas = 10k cambios en bucle (solo capa Qt).
    QElapsedTimer intenseTimer; intenseTimer.start();
    const double cpuInt0 = procCpuSeconds();
    std::vector<double> intenseMs;
    for (int b = 0; b < 50; ++b) {
        seq++; rev++; ts += 1000;
        const std::string changes = notesCreateChanges(100 + b, 50, 1, 1000, clipNoteCount + 50);
        clipNoteCount += 50;
        const std::string ev = changeSetEvent(seq, rev, "system.batch", mcpActor, "cli_mcp", changes,
                                              "bench-intense-" + std::to_string(b), true, 50, ts);
        QElapsedTimer it; it.start();
        project.applyChangeSetBytes(QByteArray::fromStdString(ev));
        intenseMs.push_back(it.nsecsElapsed() / 1e6);
    }
    const double cpuInt1 = procCpuSeconds();
    const double intenseCpuPct = (cpuInt1 - cpuInt0) / (intenseTimer.nsecsElapsed() / 1e9) * 100.0;
    const double memPeak = workingSetMb();

    QJsonObject outBatch{
        {QStringLiteral("batches"), static_cast<int>(batchTotalMs.size())},
        {QStringLiteral("totalMsAvg"), avg(batchTotalMs)},
        {QStringLiteral("totalMsP95"), pct(batchTotalMs, 95)},
        {QStringLiteral("agentProcessingMsAvg"), avg(batchAgentMs)},
        {QStringLiteral("agentProcessingMsP95"), pct(batchAgentMs, 95)},
        {QStringLiteral("highlightUpdateMsAvg"), avg(batchHighlightOnlyUs) / 1000.0},
    };
    QJsonObject outNav{
        {QStringLiteral("samples"), static_cast<int>(navigationMs.size())},
        {QStringLiteral("msAvg"), avg(navigationMs)},
        {QStringLiteral("msP95"), pct(navigationMs, 95)},
        {QStringLiteral("msMax"), navigationMs.empty() ? 0.0 : *std::max_element(navigationMs.begin(), navigationMs.end())},
    };
    QJsonObject outGroup{
        {QStringLiteral("events"), 1000},
        {QStringLiteral("activityGroupsAdded"), newGroups},
        {QStringLiteral("coalescedEvents"), static_cast<double>(agent.coalescedEvents())},
        {QStringLiteral("notesHighlights"), noteHlCount},
        {QStringLiteral("highlightsCount"), agent.highlights()->count()},
        {QStringLiteral("activityCount"), agent.activity()->count()},
        {QStringLiteral("totalMs"), [&]() { double s = 0; for (double x : singleMs) s += x; return s; }()},
        {QStringLiteral("msAvg"), avg(singleMs)},
        {QStringLiteral("msP95"), pct(singleMs, 95)},
    };
    QJsonObject outOut{
        {QStringLiteral("tracks"), tracks},
        {QStringLiteral("clips"), clips},
        {QStringLiteral("notesInProject"), 20000},
        {QStringLiteral("snapshotJsonBytes"), static_cast<double>(snap.size())},
        {QStringLiteral("snapshotApplyMs"), snapshotApplyMs},
        {QStringLiteral("initialClipNotesLoaded"), initialClipNotes},
        {QStringLiteral("batch200ChangeSetToHighlight"), outBatch},
        {QStringLiteral("semanticNavigationLatency"), outNav},
        {QStringLiteral("grouping1000Events"), outGroup},
        {QStringLiteral("commandEvents1000"), QJsonObject{
            {QStringLiteral("msAvg"), avg(cmdMs)},
            {QStringLiteral("msP95"), pct(cmdMs, 95)},
            {QStringLiteral("highlightsBefore"), hlBeforeCmd},
            {QStringLiteral("highlightsAfter"), agent.highlights()->count()},
            {QStringLiteral("conflictHighlights"), [&]() {
                int n = 0; for (const auto& h : agent.highlights()->entries())
                    if (h.kind == HighlightKind::Conflict) ++n; return n; }()},
        }},
        {QStringLiteral("intenseBatches"), QJsonObject{
            {QStringLiteral("count"), 50},
            {QStringLiteral("msAvg"), avg(intenseMs)},
            {QStringLiteral("msP95"), pct(intenseMs, 95)},
            {QStringLiteral("totalMs"), [&]() { double s = 0; for (double x : intenseMs) s += x; return s; }()},
            {QStringLiteral("cpuPercent"), intenseCpuPct},
        }},
        {QStringLiteral("process"),
         QJsonObject{
             {QStringLiteral("idleCpuPercentOver1_5s"), idleCpuPct},
             {QStringLiteral("workingSetStartMb"), memBefore},
             {QStringLiteral("workingSetAfterMb"), memAfter},
             {QStringLiteral("workingSetPeakMb"), memPeak},
             {QStringLiteral("maxActivityEntries"), agent.maxActivityEntries()},
             {QStringLiteral("maxHighlightEntries"), agent.maxHighlightEntries()},
             {QStringLiteral("activityCountFinal"), agent.activity()->count()},
             {QStringLiteral("highlightCountFinal"), agent.highlights()->count()},
         }},
    };
    Q_UNUSED(out);
    QTextStream(stdout) << QJsonDocument(outOut).toJson(QJsonDocument::Indented);
    return 0;
}
