#include "core/session/SessionManager.hpp"
#include "ipc/Security.hpp"
#include <chrono>
#include <vector>

namespace daw::core::session {

SessionManager::SessionManager(std::vector<std::string> initialAllowedDirs)
    : initialAllowedDirs_(std::move(initialAllowedDirs)) {}

bool SessionManager::createSession(const std::string& name, bool audio, CreateSessionResult& out,
                                   std::string& error) {
    std::string id;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (records_.size() >= 32) { error = "demasiadas sesiones activas"; return false; }
        for (int attempt = 0; attempt < 8; ++attempt) {
            id = "ses_" + daw::ipc::generateSecureToken(8);
            if (!records_.count(id)) break;
            id.clear();
        }
    }
    if (id.empty()) { error = "no se pudo generar id de sesion"; return false; }
    ProjectSessionConfig cfg;
    cfg.name = name.empty() ? "Untitled Session" : name;
    cfg.audio = audio;
    cfg.initialAllowedDirs = initialAllowedDirs_;
    auto session = std::make_shared<ProjectSession>(id, cfg);
    if (!session->start(error)) return false;
    std::string token = daw::ipc::generateSecureToken(32);
    if (token.empty()) { session->stop(); error = "no se pudo generar token de sesion"; return false; }
    auto rec = std::make_shared<Record>();
    rec->session = session;
    rec->tokens[token] = TokenEntry{"owner", "owner"};
    {
        std::lock_guard<std::mutex> lk(mutex_);
        records_[id] = rec;
    }
    out.sessionId = id;
    out.sessionToken = token;
    return true;
}

bool SessionManager::attachSession(const std::string& sessionId, const std::string& sessionToken,
                                   const std::string& label, ClientIdentity& identity, std::string& error) {
    std::shared_ptr<ProjectSession> session;
    TokenEntry entry;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        auto it = records_.find(sessionId);
        if (it == records_.end()) { error = "sesion no encontrada"; return false; }
        bool found = false;
        for (const auto& kv : it->second->tokens) {
            if (daw::ipc::constantTimeEquals(kv.first, sessionToken)) {
                entry = kv.second;
                found = true;
            }
        }
        if (!found) { error = "token de sesion invalido"; return false; }
        session = it->second->session;
    }
    if (!session || session->isClosing()) { error = "la sesion esta cerrada"; return false; }
    ProfileSpec profile;
    if (!profileFromName(entry.profile, profile)) { error = "perfil invalido"; return false; }
    std::string clientId = "cli_" + daw::ipc::generateSecureToken(8);
    identity.sessionId = sessionId;
    identity.clientId = clientId;
    identity.label = label;
    identity.profile = profile.name;
    identity.permissions = profile.permissions;
    identity.canManageSession = profile.canManageSession;
    identity.canGrantPaths = profile.canGrantPaths;
    // Effective actor identity is always server-derived; the client-supplied
    // label is metadata only and cannot impersonate another actor.
    identity.actor = "client:" + clientId;
    session->addClient();
    if (session->isClosing() || !findSession(sessionId)) {
        session->removeClient();
        error = "la sesion esta cerrada";
        return false;
    }
    return true;
}

bool SessionManager::issueToken(const std::string& sessionId, const std::string& profileName,
                                const std::string& label, std::string& tokenOut, std::string& error) {
    ProfileSpec profile;
    if (!profileFromName(profileName, profile)) {
        error = "perfil desconocido (owner|editor|restricted)";
        return false;
    }
    std::lock_guard<std::mutex> lk(mutex_);
    auto it = records_.find(sessionId);
    if (it == records_.end()) { error = "sesion no encontrada"; return false; }
    if (it->second->tokens.size() >= 128) { error = "demasiados tokens en la sesion"; return false; }
    std::string token = daw::ipc::generateSecureToken(32);
    if (token.empty()) { error = "no se pudo generar token"; return false; }
    it->second->tokens[token] = TokenEntry{profile.name, label};
    tokenOut = token;
    return true;
}

bool SessionManager::closeSession(const std::string& sessionId, std::string& error) {
    std::shared_ptr<ProjectSession> session;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        auto it = records_.find(sessionId);
        if (it == records_.end()) { error = "sesion no encontrada"; return false; }
        session = it->second->session;
        records_.erase(it);
    }
    if (session) session->stop();
    return true;
}

void SessionManager::shutdownAll() {
    std::vector<std::shared_ptr<ProjectSession>> sessions;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        for (auto& kv : records_) sessions.push_back(kv.second->session);
        records_.clear();
    }
    for (auto& s : sessions) {
        if (s) s->stop();
    }
}

void SessionManager::pruneIdle(int64_t timeoutSeconds) {
    if (timeoutSeconds <= 0) return;
    std::vector<std::pair<std::string, std::shared_ptr<ProjectSession>>> candidates;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        for (const auto& kv : records_) candidates.push_back({kv.first, kv.second->session});
    }
    const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch()).count();
    for (const auto& c : candidates) {
        auto& s = c.second;
        if (!s) continue;
        if (s->isClosing()) continue;
        if (s->clientCount() > 0) continue;
        if (s->isDirty()) continue;             // never discard unsaved changes silently
        if (s->isAudioPlaying()) continue;
        if (s->hasActiveJobs()) continue;
        if (now - s->lastActivityMs() < timeoutSeconds * 1000) continue;
        std::string err;
        closeSession(c.first, err);
    }
}

std::shared_ptr<ProjectSession> SessionManager::findSession(const std::string& sessionId) const {
    std::lock_guard<std::mutex> lk(mutex_);
    auto it = records_.find(sessionId);
    return it == records_.end() ? nullptr : it->second->session;
}

std::vector<SessionInfo> SessionManager::listSessions() const {
    std::vector<std::shared_ptr<ProjectSession>> sessions;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        for (const auto& kv : records_) sessions.push_back(kv.second->session);
    }
    std::vector<SessionInfo> out;
    for (const auto& s : sessions) if (s) out.push_back(s->info());
    return out;
}

size_t SessionManager::sessionCount() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return records_.size();
}

} // namespace daw::core::session
