#pragma once
// Session and token manager for the shared-core daemon (Fase 2B.1).
// Authentication is separated from transport: the daemon token authenticates a
// connection; per-session tokens authorize attach/profile; permissions and
// path grants are enforced server-side.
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

class SessionManager {
public:
    explicit SessionManager(std::vector<std::string> initialAllowedDirs = {});

    bool createSession(const std::string& name, bool audio, CreateSessionResult& out, std::string& error);
    bool attachSession(const std::string& sessionId, const std::string& sessionToken,
                       const std::string& label, ClientIdentity& identity, std::string& error);
    bool issueToken(const std::string& sessionId, const std::string& profileName,
                    const std::string& label, std::string& tokenOut, std::string& error);
    bool closeSession(const std::string& sessionId, std::string& error);
    void shutdownAll();
    void pruneIdle(int64_t timeoutSeconds);

    std::shared_ptr<ProjectSession> findSession(const std::string& sessionId) const;
    std::vector<SessionInfo> listSessions() const;
    size_t sessionCount() const;
    const std::vector<std::string>& initialAllowedDirs() const { return initialAllowedDirs_; }

private:
    struct TokenEntry {
        std::string profile;
        std::string label;
    };
    struct Record {
        std::shared_ptr<ProjectSession> session;
        std::unordered_map<std::string, TokenEntry> tokens;
    };

    mutable std::mutex mutex_;
    std::unordered_map<std::string, std::shared_ptr<Record>> records_;
    std::vector<std::string> initialAllowedDirs_;
};

} // namespace daw::core::session
