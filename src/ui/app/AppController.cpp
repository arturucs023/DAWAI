#include "ui/app/AppController.hpp"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>

namespace daw::ui {

AppController::AppController(QObject* parent)
    : QObject(parent) {
    m_client = new DispatcherClient(this);
    m_editorBridge = new PluginEditorBridge(this);
    m_client->setEditorBridge(m_editorBridge, m_editorBridge->gate());
    m_toasts = new ToastModel(this);
    m_workspace = new WorkspaceState(this);
    m_meter = new MeterBridge(this);
    m_project = new ProjectController(m_client, this);
    m_transport = new TransportController(m_client, m_meter, this);
    m_agent = new AgentActivityController(m_client, m_project, m_workspace, this);
    m_routing = new RoutingController(m_client, m_project, m_workspace, this);
    m_routing->setAgentActivity(m_agent);
    m_fxGrid = new FxGridController(m_client, m_project, m_workspace, this);
    m_fxGrid->setAgentActivity(m_agent);
    connect(m_transport, &TransportController::playingChanged, m_routing, [this]() {
        if (m_transport && m_routing) m_routing->setPlaying(m_transport->playing());
        if (m_transport && m_fxGrid) m_fxGrid->setPlaying(m_transport->playing());
    });
    connect(m_transport, &TransportController::audioStatusChanged, m_routing, [this]() {
        if (m_routing) m_routing->refreshEngineInfo();
        if (m_fxGrid) m_fxGrid->refreshEngineInfo();
    });
    connect(m_client, &DispatcherClient::replyFinished, this, &AppController::onReplyFinished);
    connect(m_client, &DispatcherClient::connectionStateChanged, this, &AppController::onConnectionStateChanged);
    connect(m_client, &DispatcherClient::resyncRequired, this, &AppController::onResyncRequired);
    connect(m_client, &DispatcherClient::actionFinished, this, &AppController::onActionFinished);
    connect(m_client, &DispatcherClient::authorizedSessionsReceived, this, &AppController::onAuthorizedSessions);
    connect(m_project, &ProjectController::resyncRequested, this, &AppController::onProjectResyncRequested);
    connect(m_project, &ProjectController::conflictDetected, this, &AppController::onConflictDetected);
    connect(m_agent, &AgentActivityController::conflictObserved, this, [this](const QString& message) {
        if (!m_toasts) return;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - m_lastConflictToastMs < 400) return;
        m_lastConflictToastMs = now;
        m_toasts->add(message.isEmpty() ? QStringLiteral("Conflicto de revision reportado por el servidor") : message,
                      QStringLiteral("warning"), QStringLiteral("STALE_REVISION"), 4200);
    });
}

AppController::~AppController() {
    // Detiene los hilos (join) antes de que se destruyan los hijos. En modo
    // conectado esto solo desconecta la GUI: la sesion sigue en el daemon.
    if (m_client) m_client->stop();
}

void AppController::start(const DispatcherClient::StartOptions& options) {
    m_connectedMode = false;
    m_lastConnectionState.clear();
    m_everConnected = false;
    m_wasReconnecting = false;
    if (m_agent) m_agent->resetForSession(QStringLiteral("standalone"));
    if (m_routing) m_routing->reset();
    if (m_fxGrid) m_fxGrid->reset();
    emit connectedModeChanged();
    m_client->start(options);
}

void AppController::startConnected(const DaemonConnectionOptions& options) {
    m_connectedMode = true;
    m_lastConnectionState.clear();
    m_everConnected = false;
    m_wasReconnecting = false;
    if (m_agent) m_agent->resetForSession(QStringLiteral("connect"));
    if (m_routing) m_routing->reset();
    if (m_fxGrid) m_fxGrid->reset();
    emit connectedModeChanged();
    m_client->startConnected(options);
}

void AppController::stop() {
    if (m_client) m_client->stop();
}

void AppController::connectToDaemon(const QString& pipeName, const QString& daemonTokenFile,
                                    const QString& sessionId, const QString& sessionTokenFile,
                                    const QString& resumeTokenFile, bool createSession,
                                    const QString& sessionName, bool audio, bool autoStartDaemon,
                                    const QString& label, const QString& profile) {
    DaemonConnectionOptions o;
    o.pipeName = pipeName.isEmpty() ? QStringLiteral("dawai-core") : pipeName;
    o.daemonTokenFile = daemonTokenFile;
    o.sessionId = sessionId;
    o.sessionTokenFile = sessionTokenFile;
    o.resumeTokenFile = resumeTokenFile;
    o.createSession = createSession;
    o.sessionName = sessionName.isEmpty() ? QStringLiteral("Untitled Session") : sessionName;
    o.audio = audio;
    o.autoStartDaemon = autoStartDaemon;
    o.clientLabel = label.isEmpty() ? QStringLiteral("dawai-studio") : label;
    o.expectedProfile = profile;
    if (m_agent) m_agent->resetForSession(QStringLiteral("connect"));
    if (m_client->transportMode() == QStringLiteral("ipc") && !m_client->closing()) {
        // Cambiar de sesion/daemon: detener transporte actual antes de crear otro.
        m_client->stop();
        m_client->startConnected(o);
    } else {
        startConnected(o);
    }
}

void AppController::reconnectDaemon() {
    if (m_client->isConnectedMode()) m_client->reconnect();
    else m_project->refreshAll();
}

void AppController::closeRemoteSession() {
    if (m_client->isConnectedMode()) m_client->closeRemoteSession();
}

void AppController::shutdownRemoteDaemon() {
    if (m_client->isConnectedMode()) m_client->shutdownRemoteDaemon();
}

void AppController::requestResync() {
    if (m_client->isConnectedMode()) m_client->requestResync();
    else m_project->refreshAll();
}

void AppController::queryAuthorizedSessions(const QString& sessionTokenFile) {
    if (m_client->isConnectedMode()) m_client->queryAuthorizedSessions(sessionTokenFile);
}

void AppController::authorizeDirectory(const QString& directory) {
    if (m_client) m_client->grantDirectory(directory);
}

void AppController::onReplyFinished(const BridgeReply& reply) {
    if (reply.ok || reply.cancelled || !reply.notifyOnError) return;
    const QString code = reply.errorCode.isEmpty() ? QStringLiteral("ERROR") : reply.errorCode;
    if (code == QStringLiteral("STALE_REVISION")) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - m_lastConflictToastMs < 300) return;
        m_lastConflictToastMs = now;
        if (m_toasts) {
            m_toasts->add(reply.errorMessage.isEmpty()
                              ? QStringLiteral("Conflicto de revision: el estado cambio; no se reintento automaticamente")
                              : (QStringLiteral("Conflicto de revision: ") + reply.errorMessage),
                          QStringLiteral("warning"), code, 4500);
        }
        return;
    }
    QString message = reply.errorMessage;
    if (message.isEmpty()) message = QStringLiteral("Comando rechazado por el dispatcher");
    if (m_connectedMode && code == QStringLiteral("CONFIRMATION_REQUIRED")) {
        message = QStringLiteral("Operacion destructiva: la aprobacion explicita no esta disponible para "
                                 "clientes remotos hasta la Fase 2B.9");
    } else if (code == QStringLiteral("OUTCOME_UNKNOWN")) {
        message = QStringLiteral("Resultado incierto: la conexion se perdio durante la operacion. "
                                 "Verifique el estado antes de reintentar.");
    } else if (m_connectedMode && code == QStringLiteral("PERMISSION_DENIED")) {
        message = QStringLiteral("Permiso denegado por la sesion: ") + message;
    }
    if (m_toasts) m_toasts->add(message + QStringLiteral("  [") + code + QStringLiteral("]"),
                                QStringLiteral("error"), code, 4500);
}

void AppController::onConnectionStateChanged() {
    const QString state = m_client->connectionState();
    const QString detail = m_client->connectionDetail();
    const QString label = m_client->connectionStateLabel();
    if (state == m_lastConnectionState) return;
    const QString prev = m_lastConnectionState;
    m_lastConnectionState = state;
    if (state == QStringLiteral("connected")) {
        if (m_wasReconnecting && m_everConnected && m_toasts) {
            m_toasts->add(QStringLiteral("Conexion restablecida con el daemon"), QStringLiteral("success"),
                          QStringLiteral("RECONNECTED"), 2500);
        }
        m_everConnected = true;
        m_wasReconnecting = false;
        return;
    }
    if (state == QStringLiteral("reconnecting") || state == QStringLiteral("connecting")) {
        if (state == QStringLiteral("reconnecting")) m_wasReconnecting = true;
        return;
    }
    if (!m_toasts) return;
    auto add = [&](const QString& severity, const QString& code) {
        QString msg = detail.isEmpty() ? label : (label + QStringLiteral(": ") + detail);
        m_toasts->add(msg, severity, code, 5000);
    };
    if (state == QStringLiteral("auth_error")) add(QStringLiteral("error"), QStringLiteral("AUTH_FAILED"));
    else if (state == QStringLiteral("daemon_unavailable")) add(QStringLiteral("error"), QStringLiteral("DAEMON_UNAVAILABLE"));
    else if (state == QStringLiteral("version_incompatible")) add(QStringLiteral("error"), QStringLiteral("PROTOCOL_VERSION_UNSUPPORTED"));
    else if (state == QStringLiteral("session_closed")) add(QStringLiteral("warning"), QStringLiteral("SESSION_CLOSED"));
    else if (state == QStringLiteral("disconnected") && prev != QStringLiteral("standalone")) add(QStringLiteral("info"), QStringLiteral("DISCONNECTED"));
    else if (state == QStringLiteral("error")) add(QStringLiteral("error"), QStringLiteral("TRANSPORT_ERROR"));
}

void AppController::onResyncRequired(const QString& reason) {
    // En IPC el propio IpcWorker ya ejecuta fetchSnapshot+reapertura del stream
    // tras un gap; aqui solo informamos al usuario (evita resync duplicado).
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_toasts && now - m_lastResyncToastMs > 1500) {
        m_lastResyncToastMs = now;
        m_toasts->add(QStringLiteral("Resincronizando estado con el daemon (%1)").arg(reason),
                      QStringLiteral("warning"), QStringLiteral("RESYNC_REQUIRED"), 3000);
    }
}

void AppController::onProjectResyncRequested(const QString& reason) {
    if (m_client->isConnectedMode()) {
        // ChangeSet demasiado grande o reset de proyecto: pedir snapshot coherente.
        m_client->requestResync();
    } else {
        m_project->refreshAll();
    }
    onResyncRequired(reason);
}

void AppController::onActionFinished(const QString& action, bool ok, const QString& errorCode,
                                     const QString& errorMessage) {
    if (!m_toasts) return;
    if (!ok) {
        const QString code = errorCode.isEmpty() ? QStringLiteral("TRANSPORT_ERROR") : errorCode;
        QString msg = errorMessage.isEmpty() ? QStringLiteral("La accion fallo") : errorMessage;
        if (code == QStringLiteral("SESSION_BUSY")) {
            msg = QStringLiteral("No se puede apagar el daemon: la sesion tiene cambios sin guardar, "
                                 "otros clientes, jobs o reproduccion activos");
        } else if (code == QStringLiteral("PERMISSION_DENIED")) {
            msg = QStringLiteral("Permiso denegado: se requiere autorizacion owner");
        }
        m_toasts->add(msg + QStringLiteral("  [") + code + QStringLiteral("]"), QStringLiteral("error"), code, 4500);
        return;
    }
    if (action == QStringLiteral("close_session")) {
        m_toasts->add(QStringLiteral("Sesion cerrada en el daemon"), QStringLiteral("info"),
                      QStringLiteral("SESSION_CLOSED"), 3000);
    } else if (action == QStringLiteral("shutdown_daemon")) {
        m_toasts->add(QStringLiteral("Daemon apagado"), QStringLiteral("info"),
                      QStringLiteral("DAEMON_SHUTDOWN"), 3000);
    } else if (action == QStringLiteral("grant_path")) {
        m_toasts->add(QStringLiteral("Directorio autorizado para la sesion"), QStringLiteral("success"),
                      QStringLiteral("GRANT_PATH"), 2000);
    }
}

void AppController::onConflictDetected(const QString& message) {
    if (!m_toasts) return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastConflictToastMs < 300) return;
    m_lastConflictToastMs = now;
    m_toasts->add(message.isEmpty() ? QStringLiteral("Conflicto de revision: estado desactualizado")
                                    : message,
                  QStringLiteral("warning"), QStringLiteral("STALE_REVISION"), 4500);
}

void AppController::onAuthorizedSessions(const QByteArray& sessionsJson) {
    m_authorizedSessionsJson = QString::fromUtf8(sessionsJson);
    emit authorizedSessionsChanged();
}

} // namespace daw::ui
