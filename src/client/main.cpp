// dawai-client: small CLI over CoreClient for the shared-core daemon (Fase 2B.1).
#include "client/CoreClient.hpp"
#include "json/Json.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using daw::client::CoreClient;
using daw::client::Reply;
using daw::client::RequestOptions;

namespace {

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

bool readFileTrim(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    out = trim(ss.str());
    return true;
}

bool writeFile(const std::string& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << content;
    return true;
}

void printReply(const Reply& r) {
    daw::json::Value j = daw::json::Value::object();
    j.set("ok", daw::json::Value::boolean(r.ok));
    if (r.ok) j.set("result", r.result);
    else {
        daw::json::Value e = daw::json::Value::object();
        e.set("code", daw::json::Value::str(r.error.code));
        e.set("message", daw::json::Value::str(r.error.message));
        if (!r.error.field.empty()) e.set("field", daw::json::Value::str(r.error.field));
        j.set("error", std::move(e));
    }
    j.set("revision", daw::json::Value::integer(r.revision));
    j.set("stateVersion", daw::json::Value::integer(r.stateVersion));
    j.set("eventSeq", daw::json::Value::integer(r.eventSeq));
    if (r.idempotentReplay) j.set("idempotentReplay", daw::json::Value::boolean(true));
    std::cout << daw::json::stringify(j, true) << "\n";
}

void printHelp() {
    std::cout <<
        "dawai-client - cliente CLI de dawai-core (Fase 2B.2)\n"
        "Uso:\n"
        "  dawai-client --pipe NOMBRE --token-file RUTA [--session ID --session-token-file RUTA]\n"
        "               [--resume-token-file RUTA] [--profile P] [--label L] COMANDO ...\n\n"
        "Comandos:\n"
        "  create-session [--name NOMBRE] [--audio] [--token-out RUTA] [--resume-token-out RUTA]\n"
        "  session-info                 Identidad, perfil, revision, eventSeq y capabilities\n"
        "  request COMANDO [PARAMS_JSON] [--expected-revision N] [--op-id ID] [--simulate]\n"
        "  grant-path RUTA [--ttl SEGUNDOS]\n"
        "  revoke-path GRANT_ID\n"
        "  list-grants\n"
        "  issue-token --profile owner|editor|restricted [--label L] --token-out RUTA\n"
        "  poll-events [--since N] [--limit N]\n"
        "  snapshot                     Snapshot completo coherente (revision + eventSeq)\n"
        "  telemetry                    Telemetria de la sesion (posicion, tempo, audio, peak)\n"
        "  list-sessions [FICHERO_TOKEN...]  Lista solo sesiones autorizadas por esos tokens\n"
        "  detach                       Desadjunta el cliente sin cerrar la sesion\n"
        "  close-session\n"
        "  shutdown-daemon\n\n"
        "Los tokens se leen de ficheros y nunca se escriben en logs.\n";
}

} // namespace

int main(int argc, char** argv) {
    std::string pipeName = "dawai-core";
    std::string tokenFile;
    std::string sessionId;
    std::string sessionTokenFile;
    std::vector<std::string> sessionTokenFiles;
    std::string resumeTokenFile;
    std::string expectedProfile;
    std::string label = "cli";
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--help" || a == "-h") { printHelp(); return 0; }
        if (a == "--pipe" && i + 1 < argc) { pipeName = argv[++i]; continue; }
        if (a == "--token-file" && i + 1 < argc) { tokenFile = argv[++i]; continue; }
        if (a == "--session" && i + 1 < argc) { sessionId = argv[++i]; continue; }
        if (a == "--session-token-file" && i + 1 < argc) {
            sessionTokenFile = argv[++i];
            sessionTokenFiles.push_back(sessionTokenFile);
            continue;
        }
        if (a == "--resume-token-file" && i + 1 < argc) { resumeTokenFile = argv[++i]; continue; }
        if (a == "--profile" && i + 1 < argc) { expectedProfile = argv[++i]; continue; }
        if (a == "--label" && i + 1 < argc) { label = argv[++i]; continue; }
        args.push_back(a);
    }
    if (args.empty()) { printHelp(); return 2; }
    const std::string cmd = args[0];
    if (tokenFile.empty()) { std::cerr << "falta --token-file\n"; return 2; }
    std::string daemonToken;
    if (!readFileTrim(tokenFile, daemonToken) || daemonToken.empty()) {
        std::cerr << "no se pudo leer token-file\n";
        return 2;
    }

    CoreClient client;
    std::string err;
    if (!client.connect(pipeName, daemonToken, "dawai-client", err)) {
        std::cerr << "no se pudo conectar al daemon: " << err << "\n";
        return 1;
    }

    if (cmd == "create-session") {
        std::string name = "Untitled Session";
        bool audio = false;
        std::string tokenOut;
        std::string resumeTokenOut;
        for (size_t i = 1; i < args.size(); ++i) {
            if (args[i] == "--name" && i + 1 < args.size()) name = args[++i];
            else if (args[i] == "--audio") audio = true;
            else if (args[i] == "--token-out" && i + 1 < args.size()) tokenOut = args[++i];
            else if (args[i] == "--resume-token-out" && i + 1 < args.size()) resumeTokenOut = args[++i];
        }
        Reply r;
        if (!client.createSession(name, audio, r)) { printReply(r); return 1; }
        const std::string sessionToken = client.sessionToken();
        const std::string resumeToken = client.resumeToken();
        if (!tokenOut.empty()) {
            if (!writeFile(tokenOut, sessionToken + "\n")) {
                std::cerr << "no se pudo escribir token-out\n";
                return 1;
            }
        }
        if (!resumeTokenOut.empty()) {
            if (!writeFile(resumeTokenOut, resumeToken + "\n")) {
                std::cerr << "no se pudo escribir resume-token-out\n";
                return 1;
            }
        }
        daw::json::Value out = daw::json::Value::object();
        out.set("sessionId", daw::json::Value::str(client.sessionId()));
        out.set("clientId", daw::json::Value::str(client.clientId()));
        out.set("connectionId", daw::json::Value::str(client.connectionId()));
        out.set("actor", daw::json::Value::str(client.actor()));
        out.set("profile", daw::json::Value::str(client.profile()));
        out.set("resumeToken", daw::json::Value::str(resumeTokenOut.empty() ? resumeToken : "<written-to-file>"));
        if (tokenOut.empty()) out.set("sessionToken", daw::json::Value::str(sessionToken));
        if (!tokenOut.empty()) out.set("tokenFile", daw::json::Value::str(tokenOut));
        if (!resumeTokenOut.empty()) out.set("resumeTokenFile", daw::json::Value::str(resumeTokenOut));
        out.set("revision", daw::json::Value::integer(r.revision));
        out.set("eventSeq", daw::json::Value::integer(r.eventSeq));
        Reply summary;
        summary.ok = true;
        summary.result = out;
        summary.revision = r.revision;
        summary.stateVersion = r.stateVersion;
        summary.eventSeq = r.eventSeq;
        printReply(summary);
        client.disconnect();
        return 0;
    }

    if (cmd == "list-sessions") {
        std::vector<std::string> tokens;
        auto addTokenFile = [&](const std::string& path) {
            std::string tok;
            if (readFileTrim(path, tok) && !tok.empty()) tokens.push_back(tok);
        };
        for (const auto& f : sessionTokenFiles) addTokenFile(f);
        for (size_t i = 1; i < args.size(); ++i) addTokenFile(args[i]);
        Reply r;
        bool ok = client.listSessions(tokens, r);
        printReply(r);
        client.disconnect();
        return ok ? 0 : 1;
    }

    if (cmd == "shutdown-daemon") {
        Reply r;
        bool ok = client.shutdownDaemon(r);
        printReply(r);
        client.disconnect();
        return ok ? 0 : 1;
    }

    // Remaining commands require a session attach.
    if (sessionId.empty() || sessionTokenFile.empty()) {
        std::cerr << "faltan --session y --session-token-file\n";
        return 2;
    }
    std::string sessionToken;
    if (!readFileTrim(sessionTokenFile, sessionToken) || sessionToken.empty()) {
        std::cerr << "no se pudo leer session-token-file\n";
        return 2;
    }
    std::string resumeToken;
    if (!resumeTokenFile.empty()) {
        std::error_code ec;
        if (fs::exists(resumeTokenFile, ec)) {
            if (!readFileTrim(resumeTokenFile, resumeToken) || resumeToken.empty()) {
                std::cerr << "no se pudo leer resume-token-file\n";
                return 2;
            }
        }
    }
    Reply ar;
    if (!client.attachSession(sessionId, sessionToken, label, ar, resumeToken)) {
        printReply(ar);
        client.disconnect();
        return 1;
    }
    if (!expectedProfile.empty() && client.profile() != expectedProfile) {
        std::cerr << "el perfil de la sesion ('" << client.profile() << "') no coincide con --profile '"
                  << expectedProfile << "'\n";
        client.disconnect();
        return 1;
    }
    if (!resumeTokenFile.empty() && !writeFile(resumeTokenFile, client.resumeToken() + "\n")) {
        std::cerr << "no se pudo actualizar resume-token-file\n";
        client.disconnect();
        return 1;
    }

    Reply r;
    bool ok = false;
    if (cmd == "request") {
        if (args.size() < 2) { std::cerr << "uso: request COMANDO [PARAMS_JSON] ...\n"; return 2; }
        const std::string command = args[1];
        std::string paramsStr = "{}";
        RequestOptions opts;
        for (size_t i = 2; i < args.size(); ++i) {
            if (args[i] == "--expected-revision" && i + 1 < args.size()) {
                try { opts.expectedRevision = std::stoll(args[++i]); } catch (...) { std::cerr << "expected-revision invalido\n"; return 2; }
            } else if (args[i] == "--op-id" && i + 1 < args.size()) {
                opts.opId = args[++i];
            } else if (args[i] == "--simulate") {
                opts.simulate = true;
            } else if (paramsStr == "{}") {
                paramsStr = args[i];
            } else {
                std::cerr << "argumento no reconocido: " << args[i] << "\n";
                return 2;
            }
        }
        auto parsed = daw::json::parse(paramsStr);
        if (!parsed.value || !parsed.value->isObject()) {
            std::cerr << "params JSON invalido (debe ser objeto)\n";
            return 2;
        }
        ok = client.request(command, *parsed.value, opts, r);
    } else if (cmd == "grant-path") {
        if (args.size() < 2) { std::cerr << "falta ruta\n"; return 2; }
        int64_t ttl = 0;
        for (size_t i = 2; i < args.size(); ++i) {
            if (args[i] == "--ttl" && i + 1 < args.size()) {
                try { ttl = std::stoll(args[++i]); } catch (...) { ttl = -1; }
            }
        }
        if (ttl < 0) { std::cerr << "ttl invalido\n"; return 2; }
        ok = client.grantPath(args[1], ttl, r);
    } else if (cmd == "revoke-path") {
        if (args.size() < 2) { std::cerr << "falta grantId\n"; return 2; }
        ok = client.revokePath(args[1], r);
    } else if (cmd == "list-grants") {
        ok = client.listGrants(r);
    } else if (cmd == "issue-token") {
        std::string profile, tokenOut;
        for (size_t i = 1; i < args.size(); ++i) {
            if (args[i] == "--profile" && i + 1 < args.size()) profile = args[++i];
            else if (args[i] == "--label" && i + 1 < args.size()) label = args[++i];
            else if (args[i] == "--token-out" && i + 1 < args.size()) tokenOut = args[++i];
        }
        if (profile.empty() || tokenOut.empty()) { std::cerr << "faltan --profile/--token-out\n"; return 2; }
        ok = client.issueToken(profile, label, r);
        if (ok) {
            const auto* tv = r.result.find("token");
            if (!tv || !tv->isString() || !writeFile(tokenOut, tv->asString() + "\n")) {
                std::cerr << "no se pudo escribir token-out\n";
                return 1;
            }
            daw::json::Value summary = daw::json::Value::object();
            summary.set("profile", daw::json::Value::str(profile));
            summary.set("tokenFile", daw::json::Value::str(tokenOut));
            r.result = std::move(summary);
        }
    } else if (cmd == "session-info") {
        ok = client.sessionInfo(r);
        if (ok && r.result.isObject()) {
            r.result.set("clientId", daw::json::Value::str(client.clientId()));
            r.result.set("connectionId", daw::json::Value::str(client.connectionId()));
            r.result.set("actor", daw::json::Value::str(client.actor()));
            r.result.set("profile", daw::json::Value::str(client.profile()));
            r.result.set("resumed", daw::json::Value::boolean(client.lastResumed()));
            r.result.set("revision", daw::json::Value::integer(client.revision()));
            r.result.set("eventSeq", daw::json::Value::integer(client.eventSeq()));
            daw::json::Value caps = daw::json::Value::array();
            for (const auto& c : client.capabilities()) caps.push(daw::json::Value::str(c));
            r.result.set("capabilities", std::move(caps));
        }
    } else if (cmd == "telemetry") {
        ok = client.telemetryGet(r);
    } else if (cmd == "snapshot") {
        daw::json::Value snap;
        std::string ferr;
        ok = client.fetchSnapshot(snap, ferr, 3);
        r = Reply{};
        r.ok = ok;
        if (ok) {
            r.result = snap;
            if (const auto* rv = snap.find("revision"); rv && rv->isNumber()) r.revision = rv->asInt();
            if (const auto* sv = snap.find("stateVersion"); sv && sv->isNumber()) r.stateVersion = sv->asInt();
            if (const auto* es = snap.find("eventSeq"); es && es->isNumber()) r.eventSeq = es->asInt();
        } else {
            r.error.code = "SNAPSHOT_FAILED";
            r.error.message = ferr;
        }
    } else if (cmd == "detach") {
        ok = client.detachSession(r);
    } else if (cmd == "poll-events") {
        int64_t since = 0, limit = 100;
        for (size_t i = 1; i < args.size(); ++i) {
            if (args[i] == "--since" && i + 1 < args.size()) { try { since = std::stoll(args[++i]); } catch (...) {} }
            else if (args[i] == "--limit" && i + 1 < args.size()) { try { limit = std::stoll(args[++i]); } catch (...) {} }
        }
        ok = client.pollEvents(since, static_cast<size_t>(limit > 0 ? limit : 100), r);
    } else if (cmd == "close-session") {
        ok = client.closeSession(r);
    } else {
        std::cerr << "comando desconocido: " << cmd << "\n";
        printHelp();
        client.disconnect();
        return 2;
    }
    printReply(r);
    client.disconnect();
    return ok ? 0 : 1;
}
