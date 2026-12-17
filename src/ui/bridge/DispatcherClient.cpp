#include "ui/bridge/DispatcherClient.hpp"
#include "ui/bridge/InProcessTransport.hpp"
#include "ui/bridge/IpcTransport.hpp"

#include <QCoreApplication>
#include <QMetaObject>
#include <QThread>

namespace daw::ui {

DispatcherClient::DispatcherClient(QObject* parent)
    : QObject(parent) {
    qRegisterMetaType<BridgeReply>("daw::ui::BridgeReply");
    qRegisterMetaType<ConnectionState>("daw::ui::ConnectionState");
}

DispatcherClient::~DispatcherClient() {
    stop();
}

void DispatcherClient::setEditorBridge(QObject* host, std::shared_ptr<EditorGate> gate) {
    m_editorHost = host;
    m_editorGate = std::move(gate);
}

void DispatcherClient::attachTransport(CommandTransport* transport) {
    m_transport = transport;
    connect(transport, &CommandTransport::initialized, this, &DispatcherClient::onTransportInitialized);
    connect(transport, &CommandTransport::replyReady, this, &DispatcherClient::onTransportReply);
    connect(transport, &CommandTransport::telemetryUpdated, this, &DispatcherClient::onTransportTelemetry);
    connect(transport, &CommandTransport::connectionStateChanged, this, &DispatcherClient::onTransportState);
    connect(transport, &CommandTransport::revisionChanged, this, &DispatcherClient::onTransportRevision);
    connect(transport, &CommandTransport::eventSeqChanged, this, &DispatcherClient::onTransportEventSeq);
    connect(transport, &CommandTransport::sessionInfoChanged, this, &DispatcherClient::onTransportSessionInfo);
    connect(transport, &CommandTransport::changeSetReceived, this, &DispatcherClient::onTransportChangeSet);
    connect(transport, &CommandTransport::snapshotReceived, this, &DispatcherClient::onTransportSnapshot);
    connect(transport, &CommandTransport::resyncRequired, this, &DispatcherClient::onTransportResyncRequired);
    connect(transport, &CommandTransport::authorizedSessionsReceived, this, &DispatcherClient::onTransportAuthorizedSessions);
    connect(transport, &CommandTransport::actionFinished, this, &DispatcherClient::onTransportActionFinished);
    connect(transport, &CommandTransport::eventReceived, this, &DispatcherClient::eventReceived);
    connect(transport, &CommandTransport::sessionClientsReceived, this, &DispatcherClient::sessionClientsReceived);
    connect(transport, &CommandTransport::eventHistoryReceived, this, &DispatcherClient::eventHistoryReceived);
}

void DispatcherClient::start(const StartOptions& options) {
    if (m_started) return;
    if (m_transport) {
        m_transport->stop();
        m_transport->deleteLater();
        m_transport = nullptr;
    }
    m_started = true;
    m_closing = false;
    m_ready = false;
    m_audioReady = false;
    m_audioError.clear();
    m_deviceName.clear();
    m_stateVersion = 0;
    m_revision = 0;
    m_eventSeq = 0;
    m_sessionId.clear();
    m_profile.clear();
    m_actor.clear();
    m_transportMode = QStringLiteral("inprocess");
    m_connectionState = ConnectionState::Standalone;
    m_connectionDetail.clear();
    emit transportModeChanged();
    emit connectionStateChanged();
    emit revisionChanged();
    emit eventSeqChanged();
    emit sessionInfoChanged();
    emit readyChanged();
    emit closingChanged();

    StandaloneTransportOptions t;
    t.audio = options.audio;
    t.previewAudio = options.previewAudio;
    t.telemetryIntervalMs = options.telemetryIntervalMs;
    t.editorTimeoutMs = options.editorTimeoutMs;
    t.initialAllowedDirs = options.initialAllowedDirs;
    t.editorGate = m_editorGate;
    t.editorHost = m_editorHost;
    auto* transport = new InProcessTransport(this);
    attachTransport(transport);
    transport->startStandalone(t);
}

void DispatcherClient::startConnected(const DaemonConnectionOptions& options) {
    if (m_started) return;
    if (m_transport) {
        m_transport->stop();
        m_transport->deleteLater();
        m_transport = nullptr;
    }
    m_started = true;
    m_closing = false;
    m_ready = false;
    m_audioReady = false;
    m_audioError.clear();
    m_deviceName.clear();
    m_stateVersion = 0;
    m_revision = 0;
    m_eventSeq = 0;
    m_sessionId.clear();
    m_profile.clear();
    m_actor.clear();
    m_transportMode = QStringLiteral("ipc");
    m_connectionState = ConnectionState::Connecting;
    m_connectionDetail.clear();
    emit transportModeChanged();
    emit connectionStateChanged();
    emit revisionChanged();
    emit eventSeqChanged();
    emit sessionInfoChanged();
    emit readyChanged();
    emit closingChanged();

    auto* transport = new IpcTransport(this);
    attachTransport(transport);
    transport->startConnected(options);
}

void DispatcherClient::stop() {
    if (!m_started) return;
    if (!m_closing) {
        m_closing = true;
        emit closingChanged();
    }
    cancelPending();
    if (m_transport) m_transport->stop();
    if (m_ready) {
        m_ready = false;
        emit readyChanged();
    }
    if (m_transportMode == QStringLiteral("ipc")) {
        setConnectionState(ConnectionState::Disconnected, QStringLiteral("cliente desconectado (sesion conservada en el daemon)"));
    }
    m_started = false;
}

void DispatcherClient::reconnect() {
    if (m_transport && m_transport->isIpc()) m_transport->reconnect();
}

void DispatcherClient::closeRemoteSession() {
    if (m_transport && m_transport->isIpc()) m_transport->closeSession();
}

void DispatcherClient::shutdownRemoteDaemon() {
    if (m_transport && m_transport->isIpc()) m_transport->shutdownDaemon();
}

void DispatcherClient::requestResync() {
    if (m_transport && m_transport->isIpc()) m_transport->requestResync();
}

void DispatcherClient::queryAuthorizedSessions(const QString& sessionTokenFile) {
    if (auto* ipc = dynamic_cast<IpcTransport*>(m_transport)) ipc->querySessions(sessionTokenFile);
}

void DispatcherClient::refreshSessionClients() {
    if (m_transport) m_transport->requestSessionClients();
}

void DispatcherClient::requestEventHistory(int limit) {
    if (m_transport) m_transport->requestEventHistory(limit);
}

QThread* DispatcherClient::workerThread() {
    if (auto* ipc = dynamic_cast<IpcTransport*>(m_transport)) return ipc->workerThread();
    if (auto* inp = dynamic_cast<InProcessTransport*>(m_transport)) return inp->workerThread();
    return nullptr;
}

void DispatcherClient::postPending(const PendingRequest& req) {
    if (!m_transport) return;
    TransportRequest tr;
    tr.id = req.id;
    tr.command = req.command;
    tr.paramsJson = req.paramsJson;
    tr.confirmedDestructive = req.confirmedDestructive;
    tr.userConfirmed = req.userConfirmed;
    tr.simulate = req.simulate;
    tr.notifyOnError = req.notifyOnError;
    tr.grantDirectory = req.grantDirectory;
    tr.coalesceKey = req.coalesceKey;
    tr.priority = req.priority;
    tr.expectedRevision = req.expectedRevision;
    tr.opId = req.opId;
    tr.token = req.token;
    m_transport->send(tr);
}

quint64 DispatcherClient::request(const QString& command, const daw::json::Value& params,
                                  const RequestOptions& options, ReplyCallback callback) {
    if (m_closing) {
        const quint64 id = m_nextId++;
        deliverLocalReply(id, true, QStringLiteral("CANCELLED"),
                          QStringLiteral("el cliente se esta cerrando"), false, std::move(callback));
        return id;
    }
    if (!m_started) {
        const quint64 id = m_nextId++;
        deliverLocalReply(id, false, QStringLiteral("INVALID_OPERATION"),
                          QStringLiteral("DispatcherClient no iniciado"), options.notifyOnError, std::move(callback));
        return id;
    }
    if (m_pending.size() >= 256) {
        const quint64 id = m_nextId++;
        deliverLocalReply(id, false, QStringLiteral("QUEUE_FULL"),
                          QStringLiteral("demasiadas peticiones pendientes en el cliente"), options.notifyOnError,
                          std::move(callback));
        return id;
    }

    PendingRequest req;
    req.id = m_nextId++;
    req.command = command;
    req.paramsJson = QByteArray::fromStdString(daw::json::stringify(params));
    req.confirmedDestructive = options.confirmedDestructive;
    req.userConfirmed = options.userConfirmed;
    req.simulate = options.simulate;
    req.notifyOnError = options.notifyOnError;
    req.grantDirectory = options.grantDirectory;
    req.coalesceKey = options.coalesceKey;
    req.priority = options.priority;
    req.expectedRevision = options.expectedRevision;
    req.opId = options.opId;
    req.callback = std::move(callback);
    req.token = std::make_shared<CancelToken>();

    if (!options.coalesceKey.isEmpty()) {
        auto it = m_coalesce.find(options.coalesceKey);
        if (it != m_coalesce.end()) {
            const quint64 oldId = it.value();
            if (m_pending.contains(oldId)) {
                PendingRequest old = m_pending.take(oldId);
                old.token->cancelled.store(true, std::memory_order_release);
                m_unpostedOrder.removeAll(oldId);
                ++m_coalescedCount;
                emit countersChanged();
                deliverLocalReply(oldId, true, QStringLiteral("CANCELLED"),
                                  QStringLiteral("solicitud sustituida por una mas reciente"), false,
                                  std::move(old.callback));
            }
            m_coalesce.erase(it);
        }
        m_coalesce.insert(options.coalesceKey, req.id);
    }

    const quint64 id = req.id;
    m_pending.insert(id, std::move(req));
    if (m_ready && m_transport && m_transport->ready()) {
        postPending(m_pending[id]);
    } else {
        m_unpostedOrder.append(id);
    }
    emit pendingCountChanged();
    return id;
}

quint64 DispatcherClient::requestObject(const QString& command, const RequestOptions& options,
                                        ReplyCallback callback) {
    return request(command, daw::json::Value::object(), options, std::move(callback));
}

void DispatcherClient::grantDirectory(const QString& directory) {
    const QString trimmed = directory.trimmed();
    if (trimmed.isEmpty() || !m_started || m_closing) return;
    if (!m_ready || !m_transport || !m_transport->ready()) {
        m_unpostedDirs.append(trimmed);
        return;
    }
    m_transport->grantDirectory(trimmed);
}

void DispatcherClient::cancelPending() {
    if (m_pending.isEmpty()) return;
    const QList<quint64> ids = m_pending.keys();
    for (quint64 id : ids) {
        auto it = m_pending.find(id);
        if (it == m_pending.end()) continue;
        PendingRequest req = it.value();
        m_pending.erase(it);
        req.token->cancelled.store(true, std::memory_order_release);
        m_unpostedOrder.removeAll(id);
        if (!req.coalesceKey.isEmpty() && m_coalesce.value(req.coalesceKey) == id) {
            m_coalesce.remove(req.coalesceKey);
        }
        deliverLocalReply(id, true, QStringLiteral("CANCELLED"), QStringLiteral("cancelada por el cliente"),
                          false, std::move(req.callback));
    }
    m_unpostedOrder.clear();
    if (m_transport) m_transport->cancelPending();
    emit pendingCountChanged();
}

void DispatcherClient::deliverLocalReply(quint64 id, bool cancelled, const QString& code, const QString& message,
                                         bool notifyOnError, ReplyCallback callback) {
    BridgeReply reply;
    reply.id = id;
    reply.ok = false;
    reply.cancelled = cancelled;
    reply.notifyOnError = notifyOnError;
    reply.errorCode = code;
    reply.errorMessage = message;
    reply.stateVersion = m_stateVersion;
    reply.revision = m_revision;
    reply.eventSeq = m_eventSeq;
    reply.durationMs = 0.0;
    QMetaObject::invokeMethod(
        this,
        [this, reply, cb = std::move(callback)]() {
            ++m_completedCount;
            emit countersChanged();
            if (cb) cb(reply);
            emit replyFinished(reply);
        },
        Qt::QueuedConnection);
}

void DispatcherClient::failAllPending(const QString& code, const QString& message) {
    if (m_pending.isEmpty()) return;
    const QList<quint64> ids = m_pending.keys();
    for (quint64 id : ids) {
        auto it = m_pending.find(id);
        if (it == m_pending.end()) continue;
        PendingRequest req = it.value();
        m_pending.erase(it);
        m_unpostedOrder.removeAll(id);
        if (!req.coalesceKey.isEmpty() && m_coalesce.value(req.coalesceKey) == id)
            m_coalesce.remove(req.coalesceKey);
        deliverLocalReply(id, false, code, message, req.notifyOnError, std::move(req.callback));
    }
    emit pendingCountChanged();
}

void DispatcherClient::setReady(bool ready) {
    if (m_ready == ready) return;
    m_ready = ready;
    emit readyChanged();
}

void DispatcherClient::setConnectionState(ConnectionState state, const QString& detail) {
    if (m_connectionState == state && m_connectionDetail == detail) return;
    m_connectionState = state;
    m_connectionDetail = detail;
    emit connectionStateChanged();
}

void DispatcherClient::onTransportInitialized(bool audioReady, const QString& deviceName, const QString& audioError) {
    if (m_closing || !m_started) return;
    m_audioReady = audioReady;
    m_deviceName = deviceName;
    m_audioError = audioError;
    emit audioStatusChanged();
    setReady(true);
    for (const QString& dir : m_unpostedDirs) {
        if (m_transport) m_transport->grantDirectory(dir);
    }
    m_unpostedDirs.clear();
    const QList<quint64> order = m_unpostedOrder;
    m_unpostedOrder.clear();
    for (quint64 id : order) {
        auto it = m_pending.find(id);
        if (it != m_pending.end()) postPending(it.value());
    }
}

void DispatcherClient::onTransportReply(const BridgeReply& reply) {
    auto it = m_pending.find(reply.id);
    if (it == m_pending.end()) return; // respuesta de una solicitud cancelada localmente
    PendingRequest req = it.value();
    m_pending.erase(it);
    m_unpostedOrder.removeAll(reply.id);
    if (!req.coalesceKey.isEmpty() && m_coalesce.value(req.coalesceKey) == reply.id) {
        m_coalesce.remove(req.coalesceKey);
    }
    bool changed = false;
    if (reply.stateVersion != m_stateVersion) {
        m_stateVersion = reply.stateVersion;
        changed = true;
    }
    if (reply.revision != m_revision && reply.revision != 0) {
        m_revision = reply.revision;
        emit revisionChanged();
    }
    if (reply.eventSeq != m_eventSeq && reply.eventSeq > m_eventSeq) {
        m_eventSeq = reply.eventSeq;
        emit eventSeqChanged();
    }
    if (changed) emit stateVersionChanged();
    ++m_completedCount;
    emit countersChanged();
    emit pendingCountChanged();
    if (req.callback) req.callback(reply);
    emit replyFinished(reply);
}

void DispatcherClient::onTransportTelemetry(qint64 positionTicks, bool positionKnown, bool playing, double tempoBpm,
                                            double outputPeak, bool audioReady, int sampleRate, int channels,
                                            const QString& deviceName, const QString& audioError) {
    bool audioChanged = false;
    if (m_audioReady != audioReady) { m_audioReady = audioReady; audioChanged = true; }
    if (m_deviceName != deviceName) { m_deviceName = deviceName; audioChanged = true; }
    if (m_audioError != audioError) { m_audioError = audioError; audioChanged = true; }
    if (audioChanged) emit audioStatusChanged();
    emit telemetryUpdated(positionTicks, positionKnown, playing, tempoBpm, outputPeak, audioReady,
                          sampleRate, channels, deviceName, audioError);
}

void DispatcherClient::onTransportState(int state, const QString& detail) {
    const ConnectionState st = static_cast<ConnectionState>(state);
    setConnectionState(st, detail);
    if (st == ConnectionState::Connected) {
        if (!m_ready && m_transport && m_transport->ready()) {
            // Resync/reconexion sin initialized nuevo: reanudar cola pendiente.
            m_ready = true;
            emit readyChanged();
            for (const QString& dir : m_unpostedDirs) if (m_transport) m_transport->grantDirectory(dir);
            m_unpostedDirs.clear();
            const QList<quint64> order = m_unpostedOrder;
            m_unpostedOrder.clear();
            for (quint64 id : order) {
                auto it = m_pending.find(id);
                if (it != m_pending.end()) postPending(it.value());
            }
        }
    } else if (st == ConnectionState::Reconnecting || st == ConnectionState::Connecting) {
        setReady(false);
    } else if (st == ConnectionState::AuthError) {
        setReady(false);
        failAllPending(QStringLiteral("AUTH_FAILED"), detail.isEmpty() ? QStringLiteral("autenticacion fallida") : detail);
    } else if (st == ConnectionState::VersionIncompatible) {
        setReady(false);
        failAllPending(QStringLiteral("PROTOCOL_VERSION_UNSUPPORTED"), detail);
    } else if (st == ConnectionState::SessionClosed) {
        setReady(false);
        failAllPending(QStringLiteral("SESSION_CLOSED"), detail.isEmpty() ? QStringLiteral("sesion cerrada") : detail);
    } else if (st == ConnectionState::DaemonUnavailable) {
        setReady(false);
        failAllPending(QStringLiteral("DAEMON_UNAVAILABLE"), detail.isEmpty() ? QStringLiteral("daemon no disponible") : detail);
    } else if (st == ConnectionState::Disconnected) {
        setReady(false);
        if (!m_closing) failAllPending(QStringLiteral("DISCONNECTED"), detail);
    } else if (st == ConnectionState::Error) {
        setReady(false);
        failAllPending(QStringLiteral("TRANSPORT_ERROR"), detail);
    }
}

void DispatcherClient::onTransportRevision(qint64 revision) {
    if (revision == m_revision) return;
    m_revision = revision;
    if (revision > m_stateVersion) {
        m_stateVersion = revision;
        emit stateVersionChanged();
    }
    emit revisionChanged();
}

void DispatcherClient::onTransportEventSeq(qint64 eventSeq) {
    if (eventSeq == m_eventSeq) return;
    m_eventSeq = eventSeq;
    emit eventSeqChanged();
}

void DispatcherClient::onTransportSessionInfo(const QString& sessionId, const QString& profile, const QString& actor) {
    if (m_sessionId == sessionId && m_profile == profile && m_actor == actor) return;
    m_sessionId = sessionId;
    m_profile = profile;
    m_actor = actor;
    emit sessionInfoChanged();
}

void DispatcherClient::onTransportChangeSet(const QByteArray& eventJson) {
    emit changeSetReceived(eventJson);
}

void DispatcherClient::onTransportSnapshot(const QByteArray& snapshotJson) {
    emit snapshotReceived(snapshotJson);
}

void DispatcherClient::onTransportResyncRequired(const QString& reason) {
    emit resyncRequired(reason);
}

void DispatcherClient::onTransportAuthorizedSessions(const QByteArray& sessionsJson) {
    emit authorizedSessionsReceived(sessionsJson);
}

void DispatcherClient::onTransportActionFinished(const QString& action, bool ok, const QString& errorCode,
                                                 const QString& errorMessage) {
    emit actionFinished(action, ok, errorCode, errorMessage);
}

} // namespace daw::ui
