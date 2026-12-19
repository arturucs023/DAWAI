// Fase 2B.2: pruebas de sincronizacion compartida (ChangeSets, batches,
// snapshots, eventos push, gap/resync, resume de identidad, idempotencia,
// conflictos, permisos, session.list, shutdown y backpressure). C++20, sin Qt.
// Usa ProjectSession y daemon real (named pipes reales), sin mocks.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "client/CoreClient.hpp"
#include "client/SessionEventStream.hpp"
#include "core/Commands.hpp"
#include "core/session/ChangeSet.hpp"
#include "core/session/EventJournal.hpp"
#include "core/session/IdempotencyCache.hpp"
#include "core/session/ProjectSession.hpp"
#include "core/session/SessionManager.hpp"
#include "ipc/NamedPipeTransport_Win32.hpp"
#include "ipc/Protocol.hpp"
#include "ipc/Security.hpp"
#include "json/Json.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
namespace json = daw::json;
using namespace daw::core;
using daw::client::CoreClient;
using daw::client::Reply;
using daw::client::RequestOptions;
using daw::core::session::ProjectSession;
using daw::core::session::ProjectSessionConfig;
using daw::core::session::RequestInput;
using daw::core::session::SessionManager;

namespace {

int g_ok = 0;
int g_fail = 0;
std::mutex g_outMutex;

void check(bool cond, const std::string& msg) {
    std::lock_guard<std::mutex> lk(g_outMutex);
    if (cond) ++g_ok;
    else { ++g_fail; std::cerr << "FAIL: " << msg << "\n"; }
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

std::string readText(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string trimFile(const fs::path& p) { return trim(readText(p)); }

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

fs::path uniqueTempDir(const std::string& prefix) {
    wchar_t buf[MAX_PATH + 1] = {};
    DWORD n = GetTempPathW(MAX_PATH, buf);
    fs::path base = (n > 0) ? fs::path(std::wstring(buf, n)) : fs::temp_directory_path();
    for (int i = 0; i < 20; ++i) {
        fs::path d = base / (prefix + "-" + std::to_string(GetCurrentProcessId()) + "-" +
                             daw::ipc::generateSecureToken(6));
        std::error_code ec;
        if (fs::create_directory(d, ec) && !ec) return d;
    }
    return base / (prefix + "-fallback");
}

fs::path exeDir() {
    wchar_t buf[MAX_PATH * 4] = {};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 4);
    if (n == 0) return fs::current_path();
    return fs::path(std::wstring(buf, n)).parent_path();
}

std::wstring quoteWinArg(const std::wstring& a) {
    if (a.find_first_of(L" \t\n\v\"") == std::wstring::npos) return a;
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') ++backslashes;
        else if (c == L'"') { out.append(backslashes * 2 + 1, L'\\'); out.push_back(L'"'); backslashes = 0; }
        else { out.append(backslashes, L'\\'); backslashes = 0; out.push_back(c); }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

struct ChildProcess {
    PROCESS_INFORMATION pi{};
    bool started = false;
    bool start(const fs::path& exe, const std::vector<std::wstring>& args, const fs::path& logFile) {
        std::wstring cmd = quoteWinArg(exe.wstring());
        for (const auto& a : args) { cmd.push_back(L' '); cmd += quoteWinArg(a); }
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        HANDLE log = CreateFileW(logFile.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                 CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                 OPEN_EXISTING, 0, nullptr);
        if (log == INVALID_HANDLE_VALUE || nul == INVALID_HANDLE_VALUE) return false;
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = nul;
        si.hStdOutput = log;
        si.hStdError = log;
        std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
        mutableCmd.push_back(L'\0');
        BOOL ok = CreateProcessW(exe.c_str(), mutableCmd.data(), nullptr, nullptr, TRUE,
                                 CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
        CloseHandle(log);
        CloseHandle(nul);
        started = ok != FALSE;
        return started;
    }
    bool wait(DWORD timeoutMs, DWORD& exitCode) {
        if (!started) return false;
        DWORD w = WaitForSingleObject(pi.hProcess, timeoutMs);
        if (w != WAIT_OBJECT_0) {
            TerminateProcess(pi.hProcess, 124);
            WaitForSingleObject(pi.hProcess, 2000);
            exitCode = 124;
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess); started = false;
            return false;
        }
        GetExitCodeProcess(pi.hProcess, &exitCode);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        started = false;
        return true;
    }
    ~ChildProcess() {
        if (started) {
            TerminateProcess(pi.hProcess, 99);
            WaitForSingleObject(pi.hProcess, 3000);
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
            started = false;
        }
    }
};

struct DaemonFixture {
    fs::path root, tokenFile, logFile;
    std::string pipe, token;
    ChildProcess proc;

    bool start(const std::string& prefix) {
        root = uniqueTempDir(prefix);
        tokenFile = root / "daemon.token";
        logFile = root / "daemon.log";
        pipe = "dawai-core-" + daw::ipc::generateSecureToken(6);
        std::vector<std::wstring> args = {L"--pipe", utf8ToWide(pipe), L"--token-file", tokenFile.wstring()};
        if (!proc.start(exeDir() / "dawai-core.exe", args, logFile)) return false;
        for (int i = 0; i < 150; ++i) {
            if (fs::exists(tokenFile)) {
                token = trimFile(tokenFile);
                if (!token.empty()) return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return false;
    }
    bool connect(CoreClient& c, const std::string& name) {
        std::string err;
        for (int i = 0; i < 120; ++i) {
            if (c.connect(pipe, token, name, err)) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        return false;
    }
    ~DaemonFixture() {
        if (proc.started) {
            CoreClient c;
            if (connect(c, "shutdown-cleanup")) {
                // best-effort: kills below if still running
            }
        }
    }
};

json::Value obj() { return json::Value::object(); }

json::Value params1(const char* k, const json::Value& v) {
    json::Value o = obj();
    o.set(k, v);
    return o;
}
json::Value params2(const char* k1, const json::Value& v1, const char* k2, const json::Value& v2) {
    json::Value o = obj();
    o.set(k1, v1);
    o.set(k2, v2);
    return o;
}
json::Value params3(const char* k1, const json::Value& v1, const char* k2, const json::Value& v2,
                    const char* k3, const json::Value& v3) {
    json::Value o = obj();
    o.set(k1, v1); o.set(k2, v2); o.set(k3, v3);
    return o;
}

struct TestIdentity {
    static daw::core::session::ClientIdentity owner(const std::string& sid = "ses_direct") {
        daw::core::session::ClientIdentity id;
        id.sessionId = sid;
        id.clientId = "cli_direct1";
        id.label = "direct";
        id.profile = "owner";
        id.actor = "client:cli_direct1";
        id.permissions = {"read", "edit", "delete", "file", "export"};
        id.canManageSession = true;
        id.canGrantPaths = true;
        return id;
    }
};

RequestInput req(const std::string& command, const json::Value& params) {
    RequestInput in;
    in.identity = TestIdentity::owner();
    in.command = command;
    in.params = params;
    return in;
}

std::string eventType(const json::Value& ev) {
    const auto* t = ev.find("type");
    return t && t->isString() ? t->asString() : std::string();
}
int64_t eventSeq(const json::Value& ev) {
    const auto* s = ev.find("seq");
    return s && s->isNumber() ? s->asInt() : 0;
}
bool hasTopic(const json::Value& ev, const std::string& topic) {
    const auto* t = ev.find("topics");
    if (!t || !t->isArray()) return false;
    for (const auto& x : t->asArray()) if (x.isString() && x.asString() == topic) return true;
    return false;
}

// ---------------------------------------------------------------------------
// A. EventJournal: orden, dedupe por cursor, gap por eviccion.
// ---------------------------------------------------------------------------
void testEventJournal() {
    daw::core::session::EventJournal j(4);
    for (int i = 1; i <= 3; ++i) {
        daw::core::session::EventRecord e;
        e.type = "command";
        e.revision = i;
        auto st = j.append(e);
        check(st.seq == i, "journal asigna seq incremental");
    }
    auto all = j.since(0, 100);
    check(all.size() == 3 && all[0].seq == 1 && all[2].seq == 3, "journal since devuelve orden");
    auto again = j.since(1, 100);
    check(again.size() == 2 && again[0].seq == 2, "journal since cursor no duplica seq anterior");
    check(!j.hasGapSince(0), "journal sin gap cuando todo disponible");
    for (int i = 4; i <= 8; ++i) {
        daw::core::session::EventRecord e;
        e.type = "command";
        e.revision = i;
        j.append(e);
    }
    check(j.firstAvailableSeq() == 5, "journal firstAvailable tras eviccion");
    check(j.hasGapSince(0) && j.hasGapSince(3) && !j.hasGapSince(4),
          "journal detecta gap si se pidio eviccionado");
    check(!j.hasGapSince(5), "journal sin gap desde firstAvailable");
    bool gap = false;
    auto empty = j.waitSince(0, 10, 5, gap);
    check(gap && empty.empty(), "journal waitSince marca gap sin historia incompleta");
    auto ok = j.waitSince(7, 10, 5, gap);
    check(!gap && ok.size() == 1 && ok[0].seq == 8, "journal waitSince entrega pendientes");

    daw::core::session::EventJournal j2(4);
    daw::core::session::EventRecord cs;
    cs.type = "changeset";
    cs.changeSet = obj();
    auto stamped = j2.append(cs);
    const auto* es = stamped.changeSet.find("eventSeq");
    check(es && es->isNumber() && es->asInt() == stamped.seq, "journal sella changeSet.eventSeq");
}

// ---------------------------------------------------------------------------
// B. ProjectSession: ChangeSets autoritativos, batch, simulate, fallo,
//    idempotencia, conflicto, snapshot paginado/coherente.
// ---------------------------------------------------------------------------
void testProjectSessionChangeSets() {
    ProjectSessionConfig cfg;
    cfg.name = "sync-direct";
    cfg.audio = false;
    ProjectSession session("ses_direct", cfg);
    std::string err;
    check(session.start(err), "ProjectSession inicia: " + err);

    RequestInput in = req("track.create", params2("kind", json::Value::str("midi"), "name", json::Value::str("Lead")));
    in.opId = "op_track_1";
    auto r1 = session.submit(in);
    check(r1.ok && r1.revision == 1, "track.create ok revision 1");
    check(r1.eventSeq == 1, "track.create genera evento seq 1");
    int64_t trackId = 0;
    if (r1.result.isObject() && r1.result.find("id")) trackId = r1.result.find("id")->asInt();
    check(trackId > 0, "track.create devuelve id");

    auto evs1 = session.pollEvents(0, 100);
    check(evs1.size() == 1 && evs1[0].type == "changeset", "mutacion confirmada emite solo changeset");
    const json::Value& ev1 = evs1[0].changeSet;
    check(ev1.find("sessionId") && ev1.find("sessionId")->asString() == "ses_direct", "changeset.sessionId");
    check(ev1.find("previousRevision") && ev1.find("previousRevision")->asInt() == 0 &&
          ev1.find("revision") && ev1.find("revision")->asInt() == 1, "changeset previous/new revision");
    check(ev1.find("actor") && ev1.find("actor")->asString() == "client:cli_direct1", "changeset actor servidor");
    check(ev1.find("clientId") && ev1.find("clientId")->asString() == "cli_direct1", "changeset clientId");
    check(ev1.find("opId") && ev1.find("opId")->asString() == "op_track_1", "changeset opId");
    check(ev1.find("command") && ev1.find("command")->asString() == "track.create", "changeset command");
    const auto* changes = ev1.find("changes");
    bool foundTrackCreate = false;
    if (changes && changes->isArray()) {
        for (const auto& ch : changes->asArray()) {
            const auto* tp = ch.find("topic");
            const auto* kd = ch.find("kind");
            const auto* id = ch.find("id");
            const auto* data = ch.find("data");
            if (tp && tp->asString() == "track" && kd && kd->asString() == "created" &&
                id && id->asInt() == trackId && data && data->find("name") &&
                data->find("name")->asString() == "Lead" && data->find("kind") &&
                data->find("kind")->asString() == "midi") {
                foundTrackCreate = true;
            }
        }
    }
    check(foundTrackCreate, "changeset deriva datos autoritativos de la pista creada");
    check(std::find(evs1[0].topics.begin(), evs1[0].topics.end(), "track") != evs1[0].topics.end(),
          "changeset topics incluye track");

    // ChangeSet derivado del estado (no de params): update con nombre real.
    auto r2 = session.submit(req("track.update", params2("trackId", json::Value::integer(trackId),
                                                          "name", json::Value::str("Lead Renombrado"))));
    check(r2.ok && r2.revision == 2, "track.update revision 2");
    auto evs2 = session.pollEvents(1, 100);
    check(evs2.size() == 1 && evs2[0].changeSet.find("previousRevision")->asInt() == 1 &&
          evs2[0].changeSet.find("revision")->asInt() == 2, "update changeset revision 1->2");
    bool updOk = false;
    for (const auto& ch : evs2[0].changeSet.find("changes")->asArray()) {
        const auto* tp = ch.find("topic");
        const auto* kd = ch.find("kind");
        if (tp && tp->asString() == "track" && kd && kd->asString() == "updated" &&
            ch.find("data") && ch.find("data")->find("name") &&
            ch.find("data")->find("name")->asString() == "Lead Renombrado") updOk = true;
    }
    check(updOk, "changeset updated usa nombre autoritativo");

    // Idempotencia: replay mismo opId no muta ni duplica changeset.
    auto replay = session.submit(in);
    check(replay.ok && replay.idempotentReplay && replay.revision == 2, "replay idempotente conserva revision");
    check(replay.eventSeq == 3, "replay emite evento command de replay");
    auto evs3 = session.pollEvents(2, 100);
    check(evs3.size() == 1 && evs3[0].type == "command" && evs3[0].idempotentReplay,
          "replay no emite changeset ni mutacion visual duplicada");
    RequestInput conflict = in;
    conflict.params = params2("kind", json::Value::str("audio"), "name", json::Value::str("Otro"));
    auto rconf = session.submit(conflict);
    check(!rconf.ok && rconf.error.code == "IDEMPOTENCY_CONFLICT", "opId reutilizado con distinto payload se rechaza");

    // Simulate: sin revision, sin changeset.
    RequestInput sim = req("track.create", params2("kind", json::Value::str("midi"), "name", json::Value::str("Sim")));
    sim.simulate = true;
    const int64_t seqBeforeSim = session.eventSeq();
    auto rsim = session.submit(sim);
    check(rsim.ok && rsim.revision == 2, "simulate no cambia revision");
    check(session.revision() == 2, "simulate no muta sesion");
    auto evSim = session.pollEvents(seqBeforeSim, 100);
    check(evSim.size() == 1 && evSim[0].type == "command" && evSim[0].ok &&
          evSim[0].command == "track.create", "simulate emite command event sin changeset");

    // Fallo de validacion: sin revision ni changeset.
    auto rbad = session.submit(req("transport.set_tempo", params1("bpm", json::Value::number(9999.0))));
    check(!rbad.ok && rbad.revision == 2, "fallo de validacion no cambia revision");
    auto evsBad = session.pollEvents(rbad.eventSeq - 1, 100);
    check(!evsBad.empty() && evsBad.back().type == "command" && !evsBad.back().ok &&
          evsBad.back().errorCode == "VALIDATION_OUT_OF_RANGE", "fallo emite command event con error");

    // Batch atomico: un cambio de revision, un changeset con batch flags.
    json::Value cmds = json::Value::array();
    json::Value c1 = obj();
    c1.set("command", json::Value::str("track.create"));
    c1.set("params", params2("kind", json::Value::str("midi"), "name", json::Value::str("Batch A")));
    cmds.push(c1);
    json::Value c2 = obj();
    c2.set("command", json::Value::str("transport.set_tempo"));
    c2.set("params", params1("bpm", json::Value::number(128.0)));
    cmds.push(c2);
    const int64_t seqBeforeBatch = session.eventSeq();
    auto rb = session.submit(req("system.batch", params1("commands", cmds)));
    check(rb.ok && rb.revision == 3, "batch ok incrementa revision una vez");
    auto evBatch = session.pollEvents(seqBeforeBatch, 100);
    check(evBatch.size() == 1 && evBatch[0].type == "changeset", "batch emite un unico changeset");
    const json::Value& bcs = evBatch[0].changeSet;
    check(bcs.find("batch") && bcs.find("batch")->asBool() &&
          bcs.find("batchStart") && bcs.find("batchStart")->asBool() &&
          bcs.find("batchEnd") && bcs.find("batchEnd")->asBool() &&
          bcs.find("batchItems") && bcs.find("batchItems")->asInt() == 2,
          "changeset batchStart/batchEnd/batchItems");
    bool hasTempo = false, hasNewTrack = false;
    for (const auto& ch : bcs.find("changes")->asArray()) {
        const auto* tp = ch.find("topic");
        const auto* kd = ch.find("kind");
        if (tp && tp->asString() == "project" && kd && kd->asString() == "updated" &&
            ch.find("data") && ch.find("data")->find("tempoBpm") &&
            ch.find("data")->find("tempoBpm")->asDouble() == 128.0) hasTempo = true;
        if (tp && tp->asString() == "track" && kd && kd->asString() == "created") hasNewTrack = true;
    }
    check(hasTempo && hasNewTrack, "batch changeset agrupa cambios de varios topics");

    // Batch con fallo: rollback total, sin revision ni changeset.
    json::Value badCmds = json::Value::array();
    json::Value b1 = obj();
    b1.set("command", json::Value::str("track.create"));
    b1.set("params", params2("kind", json::Value::str("midi"), "name", json::Value::str("No debe existir")));
    badCmds.push(b1);
    json::Value b2 = obj();
    b2.set("command", json::Value::str("transport.set_tempo"));
    b2.set("params", params1("bpm", json::Value::number(9999.0)));
    badCmds.push(b2);
    const int64_t seqBeforeBadBatch = session.eventSeq();
    auto rbadBatch = session.submit(req("system.batch", params1("commands", badCmds)));
    check(!rbadBatch.ok && rbadBatch.failedIndex == 1 && rbadBatch.revision == 3,
          "batch fallido hace rollback y reporta failedIndex");
    auto evBadBatch = session.pollEvents(seqBeforeBadBatch, 100);
    check(evBadBatch.size() == 1 && evBadBatch[0].type == "command" && !evBadBatch[0].ok,
          "batch fallido no emite changeset");
    auto listAfterBad = session.submit(req("track.list", obj()));
    bool noMustExist = true;
    if (listAfterBad.result.isObject()) {
        const auto* arr = listAfterBad.result.find("tracks");
        if (arr && arr->isArray()) {
            for (const auto& t : arr->asArray()) {
                if (t.find("name") && t.find("name")->asString() == "No debe existir") noMustExist = false;
            }
        }
    }
    check(noMustExist, "batch fallido no deja pista parcial");

    // Conflicto expectedRevision.
    RequestInput stale = req("track.create", params2("kind", json::Value::str("midi"), "name", json::Value::str("Stale")));
    stale.expectedRevision = 1;
    auto rs = session.submit(stale);
    check(!rs.ok && rs.error.code == "STALE_REVISION" && rs.error.field == "expectedRevision" &&
          rs.revision == 3, "expectedRevision obsoleta se rechaza sin sobrescribir");
    RequestInput fresh = req("track.create", params2("kind", json::Value::str("midi"), "name", json::Value::str("Fresh")));
    fresh.expectedRevision = 3;
    auto rf = session.submit(fresh);
    check(rf.ok && rf.revision == 4, "expectedRevision correcta permite mutar");

    // Topics separados y telemetria fuera del journal.
    const int64_t seqBeforeTel = session.eventSeq();
    auto tel = session.telemetryJson();
    check(tel.isObject() && tel.find("revision") && tel.find("revision")->asInt() == 4 &&
          tel.find("audioReady") && !tel.find("audioReady")->asBool() &&
          tel.find("tempoBpm") && tel.find("tempoBpm")->asDouble() == 128.0 &&
          tel.find("eventSeq"), "telemetria expone estado y revision");
    check(session.eventSeq() == seqBeforeTel, "telemetria no genera eventos persistentes");

    // Snapshot paginado con limite de bytes y coherencia revision/eventSeq.
    for (int i = 0; i < 4; ++i) {
        auto rt = session.submit(req("track.create", params2("kind", json::Value::str("midi"),
                                                             "name", json::Value::str("Extra " + std::to_string(i)))));
        (void)rt;
    }
    auto full = session.submitSnapshot(0, 0, 8u * 1024u * 1024u);
    check(full.ok && full.result.isObject(), "snapshot completo ok");
    int64_t totalTracks = full.result.find("trackCount") ? full.result.find("trackCount")->asInt() : 0;
    int64_t fullRev = full.revision, fullSeq = full.eventSeq;
    check(totalTracks >= 6, "snapshot cuenta todas las pistas");
    int64_t offset = 0;
    int pages = 0;
    std::vector<int64_t> collectedIds;
    bool coherent = true;
    while (pages < 200) {
        auto page = session.submitSnapshot(offset, 0, 1400);
        if (!page.ok) { coherent = false; break; }
        if (page.revision != fullRev || page.eventSeq != fullSeq) { coherent = false; break; }
        const json::Value* proj = page.result.find("project");
        if (!proj) { coherent = false; break; }
        if (const auto* tr = proj->find("tracks"); tr && tr->isArray()) {
            for (const auto& t : tr->asArray()) collectedIds.push_back(t.find("id")->asInt());
        }
        ++pages;
        if (page.result.find("complete") && page.result.find("complete")->asBool()) break;
        const auto* next = page.result.find("nextTrackOffset");
        if (!next || next->asInt() <= offset) { coherent = false; break; }
        offset = next->asInt();
    }
    check(coherent && pages > 1 && static_cast<int64_t>(collectedIds.size()) == totalTracks,
          "snapshot paginado reconstruye todas las pistas sin perdida");
    // Mutacion entre paginas: revision cambia y un cliente debe reintentar resync.
    auto p1 = session.submitSnapshot(0, 1, 4096);
    auto rm = session.submit(req("transport.set_tempo", params1("bpm", json::Value::number(130.0))));
    (void)rm;
    auto p2 = session.submitSnapshot(1, 0, 4096);
    check(p1.ok && p2.ok && p1.revision != p2.revision, "mutacion entre paginas cambia revision (cliente debe resync)");

    session.stop();
}

void testIdempotencyCacheTtl() {
    daw::core::session::IdempotencyCache cache(8, 1);
    daw::core::session::CachedReply c;
    c.ok = true;
    c.resultJson = "{}";
    cache.store("s", "c", "op", "fp", c);
    daw::core::session::CachedReply out;
    check(cache.lookup("s", "c", "op", "fp", out) == daw::core::session::IdempotencyCache::Lookup::Hit,
          "idempotencia hit en TTL");
    check(cache.lookup("s", "c", "op", "other", out) == daw::core::session::IdempotencyCache::Lookup::Conflict,
          "idempotencia conflicto de fingerprint");
    std::this_thread::sleep_for(std::chrono::milliseconds(1150));
    check(cache.lookup("s", "c", "op", "fp", out) == daw::core::session::IdempotencyCache::Lookup::Miss,
          "idempotencia expira por TTL (sin garantia exactly-once tras expirar)");
}

// ---------------------------------------------------------------------------
// C. Daemon real: protocolo v1, capabilities, push stream, resume, conflictos,
//    permisos, session.list, shutdown, telemetria, sin fugas de tokens.
// ---------------------------------------------------------------------------
struct EventCollector {
    std::mutex m;
    std::condition_variable cv;
    std::vector<json::Value> events;
    std::vector<json::Value> gaps;
    std::atomic<int> stateChanges{0};
    void onEvent(const json::Value& ev) {
        std::lock_guard<std::mutex> lk(m);
        events.push_back(ev);
        cv.notify_all();
    }
    bool waitEvents(size_t n, int timeoutMs = 5000) {
        std::unique_lock<std::mutex> lk(m);
        return cv.wait_for(lk, std::chrono::milliseconds(timeoutMs), [&]() { return events.size() >= n; });
    }
    size_t count() { std::lock_guard<std::mutex> lk(m); return events.size(); }
    std::vector<json::Value> snapshot() { std::lock_guard<std::mutex> lk(m); return events; }
};

std::optional<json::Value> rawExchange(daw::ipc::NamedPipeConnection& conn, json::Value msg) {
    std::string err;
    if (!conn.writeFrame(json::stringify(msg), err)) return std::nullopt;
    std::string frame;
    if (!conn.readFrame(frame, err)) return std::nullopt;
    json::Value out;
    if (!daw::ipc::parseJsonUtf8(frame, out, err)) return std::nullopt;
    return out;
}
std::optional<json::Value> rawRead(daw::ipc::NamedPipeConnection& conn) {
    std::string frame, err;
    if (!conn.readFrame(frame, err)) return std::nullopt;
    json::Value out;
    if (!daw::ipc::parseJsonUtf8(frame, out, err)) return std::nullopt;
    return out;
}
json::Value rawHelloMsg(const std::string& token, int64_t id) {
    json::Value m = obj();
    m.set("type", json::Value::str("hello"));
    m.set("id", json::Value::integer(id));
    m.set("protocol", json::Value::integer(daw::ipc::kProtocolVersion));
    m.set("token", json::Value::str(token));
    m.set("clientName", json::Value::str("raw"));
    return m;
}

void testDaemonSharedSession() {
    DaemonFixture fx;
    check(fx.start("dawai-sync"), "daemon real arranca");
    if (!fx.token.empty()) check(fx.token.size() >= 32, "token daemon generado");

    // Protocolo v1 + capabilities (compatibilidad cliente v1 ignora extras).
    {
        std::string err;
        auto raw = daw::ipc::NamedPipeConnection::connect(fx.pipe, 5000, err);
        check(raw != nullptr, "conexion raw al pipe");
        if (raw) {
            auto hello = rawExchange(*raw, rawHelloMsg(fx.token, 1));
            check(hello.has_value() && hello->find("ok") && hello->find("ok")->asBool(), "hello v1 ok");
            if (hello) {
                const auto* res = hello->find("result");
                check(res && res->find("protocol") && res->find("protocol")->asInt() == 1,
                      "protocolo sigue siendo v1");
                bool capsOk = true;
                for (const char* need : {"sessions.v1", "events.poll.v1", "changesets.v1", "subscriptions.v1",
                                         "snapshot.v1", "resume.v1", "session.list.v1", "telemetry.v1"}) {
                    bool found = false;
                    if (res && res->find("capabilities") && res->find("capabilities")->isArray()) {
                        for (const auto& c : res->find("capabilities")->asArray())
                            if (c.isString() && c.asString() == need) found = true;
                    }
                    if (!found) capsOk = false;
                }
                check(capsOk, "hello anuncia capabilities 2B.2 sin cambiar protocolo");
            }
            raw->close();
        }
    }

    CoreClient owner;
    check(fx.connect(owner, "owner-test"), "owner conecta al daemon");
    Reply cr;
    check(owner.createSession("Sync Session", false, cr) && cr.ok, "session.create ok");
    const std::string sid = owner.sessionId();
    const std::string stoken = owner.sessionToken();
    const std::string rtoken = owner.resumeToken();
    check(sid.rfind("ses_", 0) == 0, "sessionId generado por servidor");
    check(stoken.size() >= 32 && rtoken.size() >= 32, "sessionToken y resumeToken del servidor");
    check(owner.profile() == "owner", "perfil owner derivado por servidor");
    check(!owner.connectionId().empty() && owner.clientId().rfind("cli_", 0) == 0 &&
          owner.clientId() != owner.connectionId(), "connectionId/clienteId/actor separados");
    const auto ownerCaps = owner.capabilities();
    bool hasCaps = std::find(ownerCaps.begin(), ownerCaps.end(), "changesets.v1") != ownerCaps.end();
    check(hasCaps, "CoreClient conoce capabilities");

    // Push stream dedicado + orden + sin duplicados.
    EventCollector col;
    daw::client::SessionEventStream stream;
    daw::client::EventStreamCallbacks cb;
    cb.onEvent = [&col](const json::Value& ev) { col.onEvent(ev); };
    cb.onGap = [&col](const json::Value& msg) { std::lock_guard<std::mutex> lk(col.m); col.gaps.push_back(msg); };
    cb.onState = [&col](const std::string&, const std::string&) { col.stateChanges++; };
    std::string serr, scode;
    bool started = stream.start(fx.pipe, fx.token, sid, stoken, owner.resumeToken(), "owner-test.events",
                                0, {"*"}, cb, serr, &scode);
    check(started, "SessionEventStream arranca: " + serr + " (" + scode + ")");
    if (started) {
        Reply r;
        RequestOptions ro;
        json::Value p = params2("kind", json::Value::str("midi"), "name", json::Value::str("GuiTrack"));
        bool ok = owner.request("track.create", p, ro, r);
        check(ok && r.ok && r.revision == 1, "track.create via daemon");
        int64_t tid = r.result.isObject() && r.result.find("id") ? r.result.find("id")->asInt() : 0;
        check(tid > 0, "track id recibido");
        bool foundCs = false;
        for (int i = 0; i < 80 && !foundCs; ++i) {
            auto evs = col.snapshot();
            for (const auto& ev : evs) {
                if (eventType(ev) == "changeset" && ev.find("changeSet") &&
                    ev.find("changeSet")->find("revision")->asInt() == 1 &&
                    ev.find("changeSet")->find("command")->asString() == "track.create") foundCs = true;
            }
            if (!foundCs) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        auto eventsNow = col.snapshot();
        check(foundCs, "evento push contiene changeset autoritativo");
        // Segunda peticion: mutacion de tempo; verificamos secuencia global continua.
        json::Value tp = params1("bpm", json::Value::number(124.0));
        RequestOptions tro;
        Reply tr;
        check(owner.request("transport.set_tempo", tp, tro, tr) && tr.ok && tr.revision == 2,
              "transport.set_tempo via daemon");
        size_t wantCount = eventsNow.size() + 1;
        bool gotMore = false;
        for (int i = 0; i < 80 && !gotMore; ++i) {
            auto evs = col.snapshot();
            int64_t csRev = 0;
            for (const auto& ev : evs) {
                if (eventType(ev) == "changeset" && ev.find("changeSet") &&
                    ev.find("changeSet")->find("command")->asString() == "transport.set_tempo")
                    csRev = ev.find("changeSet")->find("revision")->asInt();
            }
            gotMore = (csRev == 2);
            if (!gotMore) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        check(gotMore, "stream recibe segundo evento");
        (void)wantCount;
        auto seqs = [&]() {
            auto evs = col.snapshot();
            std::vector<int64_t> out;
            for (const auto& e : evs) out.push_back(eventSeq(e));
            return out;
        }();
        bool orderedUnique = seqs.size() >= 2;
        for (size_t i = 1; i < seqs.size(); ++i)
            if (seqs[i] <= seqs[i - 1]) orderedUnique = false;
        check(orderedUnique, "eventos push ordenados por seq sin duplicados");

        // Poll events desde cursor: dedupe del cliente via cursor.
        Reply pr;
        RequestOptions pro;
        check(owner.pollEvents(0, 100, pr) && pr.ok, "events.poll via daemon");
        const auto* parr = pr.result.find("events");
        check(parr && parr->isArray() && parr->asArray().size() >= 2, "events.poll devuelve historia");
        if (parr && parr->isArray() && parr->asArray().size() >= 2) {
            int64_t lastSeqSeen = parr->asArray().back().find("seq")->asInt();
            Reply pr2;
            check(owner.pollEvents(lastSeqSeen, 100, pr2) && pr2.ok && pr2.result.find("events") &&
                  pr2.result.find("events")->asArray().empty(), "events.poll desde ultimo seq no duplica");
        }
    }

    // Telemetria (separada de mutaciones/eventos).
    {
        Reply t;
        check(owner.telemetryGet(t) && t.ok, "telemetry.get ok");
        check(t.result.isObject() && t.result.find("sessionId")->asString() == sid &&
              t.result.find("revision")->isNumber() && t.result.find("eventSeq")->isNumber() &&
              t.result.find("audioReady")->isBool() && !t.result.find("audioReady")->asBool() &&
              t.result.find("tempoBpm")->asDouble() == 124.0 &&
              t.result.find("outputPeak")->isNumber() && t.result.find("deviceName")->isString(),
              "telemetria expone campos reales (sin audio)");
    }

    // Conflicto de revision entre dos clientes (owner + editor).
    Reply it;
    check(owner.issueToken("editor", "editor-client", it) && it.ok && it.result.find("token"), "issue editor token");
    const std::string editorToken = it.result.find("token")->asString();
    CoreClient editor;
    check(fx.connect(editor, "editor-test"), "editor conecta");
    Reply ea;
    check(editor.attachSession(sid, editorToken, "editor-client", ea, "") && ea.ok, "editor attach ok");
    check(editor.profile() == "editor" && editor.clientId() != owner.clientId(), "editor identidad separada");
    {
        RequestOptions o;
        o.expectedRevision = 2;
        Reply ra, rb;
        json::Value p = params2("kind", json::Value::str("midi"), "name", json::Value::str("ConflictA"));
        check(owner.request("track.create", p, o, ra) && ra.ok && ra.revision == 3, "cliente A muta con revision 2");
        json::Value p2 = params2("kind", json::Value::str("midi"), "name", json::Value::str("ConflictB"));
        check(!editor.request("track.create", p2, o, rb) && rb.revision == 3, "cliente B con revision obsoleta falla");
        check(rb.error.code == "STALE_REVISION" && rb.error.field == "expectedRevision",
              "conflicto devuelve STALE_REVISION sin sobrescritura silenciosa");
        Reply pr;
        RequestOptions pro;
        owner.pollEvents(0, 200, pr);
        bool seenErrorTopic = false;
        if (pr.ok && pr.result.find("events") && pr.result.find("events")->isArray()) {
            for (const auto& ev : pr.result.find("events")->asArray()) {
                if (ev.find("errorCode") && ev.find("errorCode")->asString() == "STALE_REVISION" &&
                    hasTopic(ev, "errors")) seenErrorTopic = true;
            }
        }
        check(seenErrorTopic, "error de conflicto se registra en topic errors");
    }

    // Permisos y aprobaciones destructivas: editor no puede delete/track.delete
    // si no tiene permiso, ni cerrar sesion; owner destructivo exige confirm server.
    {
        RequestOptions o;
        Reply r1;
        json::Value delP = params1("trackId", json::Value::integer(1));
        editor.request("track.delete", delP, o, r1);
        check(!r1.ok && (r1.error.code == "PERMISSION_DENIED" || r1.error.code == "CONFIRMATION_REQUIRED"),
              "editor sin delete no puede borrar pista");
        Reply r2;
        check(!editor.closeSession(r2) && r2.error.code == "PERMISSION_DENIED", "editor no puede cerrar sesion");
        Reply r3;
        RequestOptions oo;
        owner.request("track.delete", delP, oo, r3);
        check(!r3.ok && r3.error.code == "CONFIRMATION_REQUIRED",
              "operacion destructiva remota exige confirmacion no disponible (2B.9)");
        Reply r4;
        check(!editor.issueToken("restricted", "x", r4) && r4.error.code == "PERMISSION_DENIED",
              "editor no puede emitir tokens");
        Reply r5;
        check(!editor.grantPath(fx.root.string(), 0, r5) && r5.error.code == "PERMISSION_DENIED",
              "editor no puede conceder rutas");
    }

    // Restricted profile: solo lectura.
    {
        Reply rt;
        check(owner.issueToken("restricted", "ro", rt) && rt.ok, "issue restricted token");
        CoreClient ro;
        check(fx.connect(ro, "restricted-test"), "restricted conecta");
        Reply ra;
        check(ro.attachSession(sid, rt.result.find("token")->asString(), "ro", ra, "") && ra.ok,
              "restricted attach");
        RequestOptions o;
        Reply rr;
        json::Value p = params2("kind", json::Value::str("midi"), "name", json::Value::str("NoPerm"));
        bool ok = ro.request("track.create", p, o, rr);
        check(!ok && rr.error.code == "PERMISSION_DENIED", "restricted no puede crear pista");
        Reply rlist;
        check(ro.request("track.list", obj(), o, rlist) && rlist.ok, "restricted puede leer");
        ro.disconnect();
    }

    // Resume de identidad logica: token de servidor ligado a credencial.
    {
        CoreClient b;
        check(fx.connect(b, "resume-test"), "cliente B conecta");
        Reply ba;
        check(b.attachSession(sid, editorToken, "client-B", ba, "") && ba.ok, "cliente B attach");
        const std::string bClientId = b.clientId();
        const std::string bActor = b.actor();
        const std::string bResume = b.resumeToken();
        const std::string bConn = b.connectionId();
        check(!bResume.empty() && bResume != bClientId, "resumeToken distinto de clientId");
        RequestOptions o;
        o.opId = "op_resume_1";
        Reply rb;
        json::Value p = params2("kind", json::Value::str("midi"), "name", json::Value::str("ResumeTrack"));
        check(b.request("track.create", p, o, rb) && rb.ok, "cliente B crea pista con opId");
        const int64_t revAfter = rb.revision;
        const int64_t tidAfter = rb.result.find("id")->asInt();
        b.disconnect(); // desconexion abrupta sin detach

        CoreClient c;
        check(fx.connect(c, "resume-test-2"), "cliente C reconecta");
        Reply ca;
        bool attachRes = c.attachSession(sid, editorToken, "client-B", ca, bResume);
        check(attachRes && ca.ok && c.lastResumed(), "resume con token de servidor reanuda cliente logico");
        check(c.clientId() == bClientId && c.actor() == bActor, "clientId/actor preservados al reanudar");
        check(c.connectionId() != bConn && !c.connectionId().empty(), "connectionId nuevo en reconexion");
        // Replay idempotente tras desconexion: misma identidad cliente -> replay.
        Reply replay;
        check(c.request("track.create", p, o, replay) && replay.ok && replay.idempotentReplay &&
              replay.revision == revAfter && replay.result.find("id")->asInt() == tidAfter,
              "replay idempotente tras reconexion no duplica mutacion");
        Reply conflict;
        o.simulate = false;
        json::Value p2 = params2("kind", json::Value::str("midi"), "name", json::Value::str("ResumeTrack2"));
        check(!c.request("track.create", p2, o, conflict) && conflict.error.code == "IDEMPOTENCY_CONFLICT",
              "mismo opId con otro payload tras reconexion = IDEMPOTENCY_CONFLICT");

        // Token de reanudacion no sirve con otra credencial (bound token/profile).
        CoreClient e;
        check(fx.connect(e, "resume-cross"), "cliente E conecta");
        Reply bad;
        bool badAttach = e.attachSession(sid, stoken, "intruso", bad, bResume);
        check(!badAttach && bad.error.code == "AUTH_FAILED",
              "resumeToken de editor no se puede usar con token owner");
        CoreClient d;
        check(fx.connect(d, "resume-wrong"), "cliente D conecta");
        Reply dbad;
        bool bad2 = d.attachSession(sid, editorToken, "intruso", dbad, "resume_falso_123");
        check(!bad2 && dbad.error.code == "AUTH_FAILED", "resumeToken inventado se rechaza");
        // session.attach no acepta clientId elegido por cliente.
        {
            std::string perr;
            auto raw = daw::ipc::NamedPipeConnection::connect(fx.pipe, 5000, perr);
            if (raw) {
                rawExchange(*raw, rawHelloMsg(fx.token, 1));
                json::Value att = obj();
                att.set("type", json::Value::str("session.attach"));
                att.set("id", json::Value::integer(2));
                att.set("sessionId", json::Value::str(sid));
                att.set("sessionToken", json::Value::str(stoken));
                att.set("clientId", json::Value::str("cli_elegido"));
                auto resp = rawExchange(*raw, att);
                check(resp && resp->find("ok") && !resp->find("ok")->asBool() &&
                      resp->find("error") && resp->find("error")->find("code") &&
                      resp->find("error")->find("code")->asString() == "VALIDATION_UNKNOWN_FIELD",
                      "cliente no puede elegir clientId en attach");
                raw->close();
            }
        }
    }

    // session.list: solo sesiones autorizadas por tokens (no filtra otras).
    const std::string editorTokenFinal = editorToken;
    {
        CoreClient other;
        check(fx.connect(other, "other-session"), "otra conexion");
        Reply oc;
        check(other.createSession("Otra Sesion", false, oc) && oc.ok, "segunda sesion creada");
        const std::string sid2 = other.sessionId();
        const std::string st2 = other.sessionToken();
        const std::string ownerTok = owner.sessionToken();
        std::vector<std::string> toks = {ownerTok};
        Reply l1;
        check(owner.listSessions(toks, l1) && l1.ok, "session.list con token propio ok");
        bool onlyOwn = true, leaked = false;
        std::string jsonStr;
        if (l1.ok && l1.result.isArray()) {
            jsonStr = json::stringify(l1.result);
            for (const auto& s : l1.result.asArray()) {
                if (s.find("sessionId") && s.find("sessionId")->asString() != sid) onlyOwn = false;
            }
        }
        if (jsonStr.find(st2) != std::string::npos || jsonStr.find(ownerTok) != std::string::npos ||
            jsonStr.find(fx.token) != std::string::npos) leaked = true;
        check(onlyOwn, "session.list no revela sesiones no autorizadas");
        check(!leaked, "session.list no filtra tokens");
        Reply l2;
        check(owner.listSessions({st2}, l2) && l2.ok && l2.result.isArray() &&
              l2.result.asArray().size() == 1 &&
              l2.result.asArray()[0].find("sessionId")->asString() == sid2,
              "session.list revela sesion cuyo token se posee");
        // Conexion con daemon token y sin sesion: sin tokens no lista nada.
        CoreClient bare;
        check(fx.connect(bare, "bare-list"), "conexion sin sesion");
        Reply l3;
        check(bare.listSessions({}, l3) && l3.ok && l3.result.isArray() && l3.result.asArray().empty(),
              "daemon token sin tokens de sesion no lista sesiones");
        // shutdown con otra sesion activa -> SESSION_BUSY; sin sesion -> PERMISSION_DENIED.
        Reply sh1;
        bool bareShutdown = bare.shutdownDaemon(sh1);
        check(!bareShutdown && sh1.error.code == "PERMISSION_DENIED",
              "daemon.shutdown con sesiones activas requiere owner");
        Reply osh;
        bool ownerShutdown = owner.shutdownDaemon(osh);
        // hay otra sesion activa (con su cliente owner attached) -> SESSION_BUSY
        check(!ownerShutdown && osh.error.code == "SESSION_BUSY",
              "owner no puede apagar daemon con otra sesion/cliente activo");
        Reply ocl;
        check(other.closeSession(ocl) && ocl.ok, "cerrar segunda sesion");
        other.disconnect();
        bare.disconnect();
    }

    // Sin fugas de tokens en eventos/telemetria/logs.
    {
        Reply pr;
        RequestOptions o;
        owner.pollEvents(0, 1000, pr);
        std::string eventsStr = pr.ok ? json::stringify(pr.result) : std::string();
        Reply tel;
        owner.telemetryGet(tel);
        std::string telStr = tel.ok ? json::stringify(tel.result) : std::string();
        std::string logStr = readText(fx.logFile);
        bool leak = eventsStr.find(stoken) != std::string::npos || eventsStr.find(rtoken) != std::string::npos ||
                    eventsStr.find(fx.token) != std::string::npos ||
                    telStr.find(stoken) != std::string::npos || telStr.find(fx.token) != std::string::npos ||
                    logStr.find(stoken) != std::string::npos || logStr.find(fx.token) != std::string::npos;
        check(!leak, "tokens no aparecen en eventos/telemetria/logs del daemon");
        (void)editorTokenFinal;
    }

    // Editor sigue attachado -> shutdown owner con otro cliente = SESSION_BUSY
    {
        Reply osh;
        bool ok = owner.shutdownDaemon(osh);
        check(!ok && osh.error.code == "SESSION_BUSY",
              "owner con otro cliente adjunto no puede apagar daemon");
    }
    // Cerrar sesion y apagar con daemon token (sin sesiones) ok.
    {
        editor.disconnect();
        Reply cl;
        check(owner.closeSession(cl) && cl.ok, "owner cierra su sesion");
        owner.disconnect();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        CoreClient closer;
        check(fx.connect(closer, "closer"), "conexion final");
        Reply sh;
        bool ok = closer.shutdownDaemon(sh);
        check(ok && sh.ok, "daemon.shutdown sin sesiones con daemon token ok");
        DWORD exitCode = 0;
        bool exited = fx.proc.wait(6000, exitCode);
        check(exited && exitCode == 0, "proceso daemon termina ordenadamente");
        closer.disconnect();
    }
}

// ---------------------------------------------------------------------------
// D. Gap por eviccion + slow subscriber no bloquea el hilo de control.
// ---------------------------------------------------------------------------
void testGapAndSlowClient() {
    DaemonFixture fx;
    check(fx.start("dawai-gap"), "daemon gap arranca");
    CoreClient owner;
    check(fx.connect(owner, "gap-owner"), "owner gap conecta");
    Reply cr;
    check(owner.createSession("Gap Session", false, cr) && cr.ok, "sesion gap creada");
    const std::string sid = owner.sessionId();
    const std::string stoken = owner.sessionToken();

    // Suscriptor raw que deja de leer (slow consumer) en un pipe dedicado.
    std::string perr;
    auto raw = daw::ipc::NamedPipeConnection::connect(fx.pipe, 5000, perr);
    check(raw != nullptr, "slow subscriber conecta");
    bool gapSeen = false;
    bool mainResponsive = false;
    if (raw) {
        auto h = rawExchange(*raw, rawHelloMsg(fx.token, 1));
        check(h && h->find("ok") && h->find("ok")->asBool(), "slow hello");
        json::Value att = obj();
        att.set("type", json::Value::str("session.attach"));
        att.set("id", json::Value::integer(2));
        att.set("sessionId", json::Value::str(sid));
        att.set("sessionToken", json::Value::str(stoken));
        att.set("label", json::Value::str("slow"));
        auto a = rawExchange(*raw, att);
        check(a && a->find("ok") && a->find("ok")->asBool(), "slow attach");
        json::Value sub = obj();
        sub.set("type", json::Value::str("events.subscribe"));
        sub.set("id", json::Value::integer(3));
        sub.set("sinceSeq", json::Value::integer(0));
        auto s = rawExchange(*raw, sub);
        check(s && s->find("ok") && s->find("ok")->asBool() &&
              s->find("result")->find("resyncRequired") && !s->find("result")->find("resyncRequired")->asBool(),
              "slow subscribe ok");
        // No leemos mas durante la rafaga: el pump del daemon se bloqueara en
        // writeFrame cuando el buffer del pipe se llene, sin bloquear el control
        // thread ni otros clientes.
        const auto t0 = std::chrono::steady_clock::now();
        bool allOk = true;
        for (int i = 0; i < 4600; ++i) {
            Reply r;
            RequestOptions o;
            if (!owner.request("system.info", obj(), o, r) || !r.ok) { allOk = false; break; }
        }
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() - t0).count();
        // El objetivo es detectar bloqueo del control thread por un suscriptor lento,
        // no medir rendimiento: 4600 roundtrips IPC con CRT Debug rozan 30 s en Debug.
#ifdef _DEBUG
        constexpr int64_t kSlowSubscriberBudgetMs = 60000;
#else
        constexpr int64_t kSlowSubscriberBudgetMs = 30000;
#endif
        mainResponsive = allOk && owner.isConnected() && elapsedMs < kSlowSubscriberBudgetMs;
        check(mainResponsive, "slow subscriber no bloquea peticiones del control thread ("
              + std::to_string(elapsedMs) + " ms)");
        // Reanudar lectura: el pump debe detectar eviccion y enviar event.gap.
        // Leemos en un hilo con timeout para que una regresion no cuelgue el test.
        std::atomic<bool> gapFound{false};
        std::atomic<bool> stopReader{false};
        std::atomic<int> framesRead{0};
        std::thread reader([&]() {
            int frames = 0;
            while (!stopReader.load(std::memory_order_acquire) && frames < 9000) {
                auto m = rawRead(*raw);
                if (!m) break;
                ++frames;
                framesRead.store(frames, std::memory_order_release);
                const auto* tv = m->find("type");
                if (!tv || !tv->isString()) continue;
                if (tv->asString() == "event.gap") { gapFound.store(true, std::memory_order_release); break; }
                if (tv->asString() == "event.session_closed") break;
            }
        });
        for (int i = 0; i < 200 && !gapFound.load(std::memory_order_acquire); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (!gapFound.load(std::memory_order_acquire)) {
            stopReader.store(true, std::memory_order_release);
            raw->close();
        }
        if (reader.joinable()) reader.join();
        gapSeen = gapFound.load(std::memory_order_acquire);
        check(gapSeen, "suscriptor lento recibe event.gap (resync obligatorio, no historia incompleta) tras "
              + std::to_string(framesRead.load()) + " frames");
        raw->close();
    }
    if (!gapSeen) {
        // Si la rafaga no supero el buffer (no deberia), forzamos eviccion adicional.
        for (int i = 0; i < 4600; ++i) { Reply r; RequestOptions o; owner.request("system.info", obj(), o, r); }
    }
    {
        Reply pr;
        RequestOptions o;
        check(owner.pollEvents(0, 100, pr) && pr.ok, "events.poll tras eviccion");
        check(pr.result.find("resyncRequired") && pr.result.find("resyncRequired")->asBool(),
              "events.poll indica resyncRequired al pedir historia eviccionada");
        check(pr.result.find("events") && pr.result.find("events")->isArray() &&
              pr.result.find("events")->asArray().empty(),
              "events.poll no devuelve historia incompleta como completa");
    }
    {
        EventCollector col;
        daw::client::SessionEventStream stream;
        daw::client::EventStreamCallbacks cb;
        cb.onEvent = [&col](const json::Value& e) { col.onEvent(e); };
        std::string serr, scode;
        bool ok = stream.start(fx.pipe, fx.token, sid, stoken, owner.resumeToken(), "late-sub",
                               0, {"*"}, cb, serr, &scode);
        check(!ok && scode == "RESYNC_REQUIRED", "suscripcion desde seq eviccionado exige RESYNC_REQUIRED");
    }
    // El owner puede pedir snapshot coherente tras eviccion y continuar.
    {
        json::Value snap;
        std::string ferr;
        check(owner.fetchSnapshot(snap, ferr, 3), "snapshot completo tras eviccion: " + ferr);
        check(snap.isObject() && snap.find("revision") && snap.find("eventSeq") &&
              snap.find("project")->isObject(), "snapshot incluye revision/eventSeq/proyecto");
    }
    Reply cl;
    owner.closeSession(cl);
    owner.disconnect();
    CoreClient closer;
    if (fx.connect(closer, "gap-closer")) {
        Reply sh;
        closer.shutdownDaemon(sh);
        DWORD code = 0;
        fx.proc.wait(5000, code);
        closer.disconnect();
    }
}

} // namespace

int main() {
    std::cout << std::unitbuf;
    std::cout << "[2b2] pruebas de sincronizacion compartida\n";
    testEventJournal();
    std::cout << "[2b2] journal ok\n";
    testProjectSessionChangeSets();
    std::cout << "[2b2] change sets ok\n";
    testIdempotencyCacheTtl();
    std::cout << "[2b2] idempotencia ok\n";
    testDaemonSharedSession();
    std::cout << "[2b2] daemon compartido ok\n";
    testGapAndSlowClient();
    std::cout << "[2b2] gap/slow ok\n";
    std::cout << "RESULTADO 2B2 sync: " << g_ok << " ok, " << g_fail << " fallos\n";
    return g_fail == 0 ? 0 : 1;
}
