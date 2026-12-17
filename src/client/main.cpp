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
        "dawai-client - cliente CLI de dawai-core (Fase 2B.1)\n"
        "Uso:\n"
        "  dawai-client --pipe NOMBRE --token-file RUTA [--session ID --session-token-file RUTA] [--label L] COMANDO ...\n\n"
        "Comandos:\n"
        "  create-session [--name NOMBRE] [--audio] [--token-out RUTA]\n"
        "  request COMANDO [PARAMS_JSON] [--expected-revision N] [--op-id ID] [--simulate]\n"
        "  grant-path RUTA [--ttl SEGUNDOS]\n"
        "  revoke-path GRANT_ID\n"
        "  list-grants\n"
        "  issue-token --profile owner|editor|restricted [--label L] --token-out RUTA\n"
        "  poll-events [--since N] [--limit N]\n"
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
    std::string label = "cli";
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--help" || a == "-h") { printHelp(); return 0; }
        if (a == "--pipe" && i + 1 < argc) { pipeName = argv[++i]; continue; }
        if (a == "--token-file" && i + 1 < argc) { tokenFile = argv[++i]; continue; }
        if (a == "--session" && i + 1 < argc) { sessionId = argv[++i]; continue; }
        if (a == "--session-token-file" && i + 1 < argc) { sessionTokenFile = argv[++i]; continue; }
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
        for (size_t i = 1; i < args.size(); ++i) {
            if (args[i] == "--name" && i + 1 < args.size()) name = args[++i];
            else if (args[i] == "--audio") audio = true;
            else if (args[i] == "--token-out" && i + 1 < args.size()) tokenOut = args[++i];
        }
        Reply r;
        if (!client.createSession(name, audio, r)) { printReply(r); return 1; }
        std::string sessionToken = client.sessionToken();
        if (!tokenOut.empty()) {
            if (!writeFile(tokenOut, sessionToken + "\n")) {
                std::cerr << "no se pudo escribir token-out\n";
                return 1;
            }
        }
        daw::json::Value out = r.result;
        if (!tokenOut.empty()) {
            // Avoid printing the credential when the caller asked for a token file.
            daw::json::Value summary = daw::json::Value::object();
            summary.set("sessionId", daw::json::Value::str(client.sessionId()));
            summary.set("clientId", daw::json::Value::str(client.clientId()));
            summary.set("actor", daw::json::Value::str(client.actor()));
            summary.set("profile", daw::json::Value::str(client.profile()));
            summary.set("revision", daw::json::Value::integer(r.revision));
            out = std::move(summary);
        } else if (out.isObject()) {
            out.set("sessionToken", daw::json::Value::str(sessionToken));
        }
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
    Reply ar;
    if (!client.attachSession(sessionId, sessionToken, label, ar)) {
        printReply(ar);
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
