#pragma once
// Session and token manager for the shared-core daemon (Fase 2B.1/2B.2).
// Authentication is separated from transport; logical client identities are
// resumable via server-issued resume tokens bound to the session credential.
#include "core/session/ProjectSession.hpp"
#include "core/session/SessionTypes.hpp"
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace daw::core::session {

struct CreateSessionResult {
    SessionId sessionId;
    std::string sessionToken;
};

struct AuthorizedSession {
    SessionInfo info;
    std::string profile;
    std::string label;
};

class SessionManager {
public:
    explicit SessionManager(std::vector<std::string> initialAllowedDirs = {});

    bool createSession(const std::string& name, bool audio, CreateSessionResult& out, std::string& error);
    bool attachSession(const std::string& sessionId, const std::string& sessionToken,
                       const std::string& label, ClientIdentity& identity, std::string& error,
                       const std::string& resumeTokenIn = std::string(),
                       std::string* resumeTokenOut = nullptr, bool* resumed = nullptr);
    bool issueToken(const std::string& sessionId, const std::string& profileName,
                    const std::string& label, std::string& tokenOut, std::string& error);
    bool closeSession(const std::string& sessionId, std::string& error);
    void shutdownAll();
    void pruneIdle(int64_t timeoutSeconds);
    std::vector<AuthorizedSession> listAuthorizedSessions(const std::vector<std::string>& sessionTokens) const;
    bool canShutdown(const std::string& sessionId, const std::string& requesterClientId, bool isOwner,
                     std::string& errorCode, std::string& errorMessage) const;
    // Decrements the active-connection count for a logical client (called on
    // detach or connection cleanup). Logical clients survive reconnects via
    // resumeToken, so multiple connections (RPC + event stream) may share one.
    void releaseClientConnection(const std::string& sessionId, const std::string& clientId);
    std::vector<std::string> activeLogicalClients(const std::string& sessionId) const;
    // Presencia de clientes logicos (conectados y recientes) para Live Follow.
    std::vector<ClientPresence> listClientPresence(const std::string& sessionId) const;

    std::shared_ptr<ProjectSession> findSession(const std::string& sessionId) const;
    std::vector<SessionInfo> listSessions() const;
    size_t sessionCount() const;
    const std::vector<std::string>& initialAllowedDirs() const { return initialAllowedDirs_; }

private:
    struct TokenEntry {
        std::string profile;
        std::string label;
    };
    struct LogicalClient {
        std::string clientId;
        std::string actor;
        std::string profile;
        std::string label;
        std::string boundToken;
    };
    struct Record {
        std::shared_ptr<ProjectSession> session;
        std::unordered_map<std::string, TokenEntry> tokens;
        std::unordered_map<std::string, LogicalClient> clients; // resumeToken -> logical client
        std::unordered_map<std::string, int> activeByClient;    // clientId -> active connections
    };

    mutable std::mutex mutex_;
    std::unordered_map<std::string, std::shared_ptr<Record>> records_;
    std::vector<std::string> initialAllowedDirs_;
};

} // namespace daw::core::session
