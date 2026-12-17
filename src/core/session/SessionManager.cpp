#include "core/session/SessionManager.hpp"
#include "ipc/Security.hpp"
#include <algorithm>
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
                                   const std::string& label, ClientIdentity& identity, std::string& error,
                                   const std::string& resumeTokenIn,
                                   std::string* resumeTokenOut, bool* resumed) {
    std::shared_ptr<ProjectSession> session;
    TokenEntry entry;
    LogicalClient client;
    std::string resumeToken = resumeTokenIn;
    bool wasResumed = false;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        auto it = records_.find(sessionId);
        if (it == records_.end()) { error = "sesion no encontrada"; return false; }
        bool found = false;
        for (const auto& kv : it->second->tokens) {
            if (daw::ipc::constantTimeEquals(kv.first, sessionToken)) {
                entry = kv.second;
                found = true;
                break;
            }
        }
        if (!found) { error = "token de sesion invalido"; return false; }
        session = it->second->session;
        if (!session || session->isClosing()) { error = "la sesion esta cerrada"; return false; }
        if (!resumeTokenIn.empty()) {
            bool matched = false;
            for (auto& kv : it->second->clients) {
                if (daw::ipc::constantTimeEquals(kv.first, resumeTokenIn)) {
                    if (!daw::ipc::constantTimeEquals(kv.second.boundToken, sessionToken) ||
                        kv.second.profile != entry.profile) {
                        error = "token de reanudacion invalido para esta credencial";
                        return false;
                    }
                    client = kv.second;
                    if (!label.empty()) kv.second.label = label;
                    client.label = label.empty() ? client.label : label;
                    matched = true;
                    wasResumed = true;
                    break;
                }
            }
            if (!matched) { error = "token de reanudacion invalido"; return false; }
        } else {
            if (it->second->clients.size() >= 256) { error = "demasiados clientes en la sesion"; return false; }
            client.clientId = "cli_" + daw::ipc::generateSecureToken(8);
            client.actor = "client:" + client.clientId;
            client.profile = entry.profile;
            client.label = label;
            client.boundToken = sessionToken;
            resumeToken = daw::ipc::generateSecureToken(32);
            if (resumeToken.empty()) { error = "no se pudo generar token de reanudacion"; return false; }
            it->second->clients[resumeToken] = client;
        }
        it->second->activeByClient[client.clientId]++;
    }
    ProfileSpec profile;
    if (!profileFromName(client.profile, profile)) { error = "perfil invalido"; return false; }
    identity.sessionId = sessionId;
    identity.clientId = client.clientId;
    identity.label = client.label;
    identity.profile = profile.name;
    identity.permissions = profile.permissions;
    identity.canManageSession = profile.canManageSession;
    identity.canGrantPaths = profile.canGrantPaths;
    identity.actor = client.actor;
    if (resumeTokenOut) *resumeTokenOut = resumeToken;
    if (resumed) *resumed = wasResumed;
    session->addClient();
    if (session->isClosing() || !findSession(sessionId)) {
        session->removeClient();
        releaseClientConnection(sessionId, client.clientId);
        error = "la sesion esta cerrada";
        return false;
    }
    return true;
}

void SessionManager::releaseClientConnection(const std::string& sessionId, const std::string& clientId) {
    std::lock_guard<std::mutex> lk(mutex_);
    auto it = records_.find(sessionId);
    if (it == records_.end() || clientId.empty()) return;
    auto& counts = it->second->activeByClient;
    auto c = counts.find(clientId);
    if (c == counts.end()) return;
    if (--c->second <= 0) counts.erase(c);
}

std::vector<std::string> SessionManager::activeLogicalClients(const std::string& sessionId) const {
    std::vector<std::string> out;
    std::lock_guard<std::mutex> lk(mutex_);
    auto it = records_.find(sessionId);
    if (it == records_.end()) return out;
    for (const auto& kv : it->second->activeByClient) {
        if (kv.second > 0) out.push_back(kv.first);
    }
    return out;
}

std::vector<ClientPresence> SessionManager::listClientPresence(const std::string& sessionId) const {
    std::vector<ClientPresence> out;
    std::lock_guard<std::mutex> lk(mutex_);
    auto it = records_.find(sessionId);
    if (it == records_.end()) return out;
    for (const auto& kv : it->second->clients) {
        const LogicalClient& c = kv.second;
        ClientPresence p;
        p.clientId = c.clientId;
        p.actor = c.actor;
        p.profile = c.profile;
        p.label = c.label;
        auto a = it->second->activeByClient.find(c.clientId);
        p.activeConnections = a == it->second->activeByClient.end() ? 0 : a->second;
        p.connected = p.activeConnections > 0;
        bool duplicate = false;
        for (const auto& existing : out) {
            if (existing.clientId == p.clientId) { duplicate = true; break; }
        }
        if (!duplicate) out.push_back(std::move(p));
    }
    std::sort(out.begin(), out.end(), [](const ClientPresence& a, const ClientPresence& b) {
        if (a.connected != b.connected) return a.connected > b.connected;
        return a.clientId < b.clientId;
    });
    return out;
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
        if (s->isDirty()) continue;
        if (s->isAudioPlaying()) continue;
        if (s->hasActiveJobs()) continue;
        if (now - s->lastActivityMs() < timeoutSeconds * 1000) continue;
        std::string err;
        closeSession(c.first, err);
    }
}

std::vector<AuthorizedSession> SessionManager::listAuthorizedSessions(
    const std::vector<std::string>& sessionTokens) const {
    struct Pending {
        std::shared_ptr<ProjectSession> session;
        std::string profile;
        std::string label;
    };
    std::vector<Pending> pending;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        for (const auto& kv : records_) {
            const auto& rec = kv.second;
            bool authorized = false;
            std::string profile, label;
            for (const auto& token : sessionTokens) {
                if (token.empty()) continue;
                for (const auto& tk : rec->tokens) {
                    if (daw::ipc::constantTimeEquals(tk.first, token)) {
                        authorized = true;
                        profile = tk.second.profile;
                        label = tk.second.label;
                        break;
                    }
                }
                if (authorized) break;
            }
            if (authorized && rec->session) pending.push_back({rec->session, profile, label});
        }
    }
    std::vector<AuthorizedSession> out;
    for (const auto& p : pending) {
        out.push_back(AuthorizedSession{p.session->info(), p.profile, p.label});
    }
    return out;
}

bool SessionManager::canShutdown(const std::string& sessionId, const std::string& requesterClientId,
                                 bool isOwner, std::string& errorCode,
                                 std::string& errorMessage) const {
    struct Pending {
        std::string id;
        std::shared_ptr<ProjectSession> session;
        std::vector<std::string> activeClients;
    };
    std::vector<Pending> sessions;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (records_.empty()) return true;
        if (!isOwner || sessionId.empty()) {
            errorCode = "PERMISSION_DENIED";
            errorMessage = "apagar el daemon con sesiones activas requiere autorizacion owner";
            return false;
        }
        for (const auto& kv : records_) {
            Pending p;
            p.id = kv.first;
            p.session = kv.second->session;
            for (const auto& c : kv.second->activeByClient) {
                if (c.second > 0) p.activeClients.push_back(c.first);
            }
            sessions.push_back(std::move(p));
        }
    }
    bool requesterFound = false;
    for (const auto& p : sessions) {
        if (!p.session) continue;
        const bool own = (p.id == sessionId);
        if (own) requesterFound = true;
        bool onlyRequester = own;
        if (own) {
            for (const auto& cid : p.activeClients) {
                if (cid != requesterClientId) { onlyRequester = false; break; }
            }
            if (requesterClientId.empty()) onlyRequester = false;
        } else {
            onlyRequester = p.activeClients.empty();
        }
        if (!onlyRequester || p.session->isAudioPlaying() ||
            p.session->hasActiveJobs() || p.session->isDirty()) {
            errorCode = "SESSION_BUSY";
            errorMessage = own ? "la sesion tiene otros clientes, cambios sin guardar, jobs o reproduccion activos"
                               : "otra sesion activa tiene clientes, cambios sin guardar, jobs o reproduccion";
            return false;
        }
    }
    if (!requesterFound) {
        errorCode = "SESSION_NOT_FOUND";
        errorMessage = "sesion del solicitante no encontrada";
        return false;
    }
    return true;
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
