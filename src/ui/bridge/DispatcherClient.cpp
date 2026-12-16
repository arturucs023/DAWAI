#include "ui/bridge/DispatcherClient.hpp"

#include <QCoreApplication>
#include <QMetaObject>
#include <QThread>

namespace daw::ui {

DispatcherClient::DispatcherClient(QObject* parent)
    : QObject(parent) {
    qRegisterMetaType<BridgeReply>("daw::ui::BridgeReply");
}

DispatcherClient::~DispatcherClient() {
    stop();
}

void DispatcherClient::setEditorBridge(QObject* host, std::shared_ptr<EditorGate> gate) {
    m_editorHost = host;
    m_editorGate = std::move(gate);
}

void DispatcherClient::start(const StartOptions& options) {
    if (m_started) return;
    m_started = true;
    m_closing = false;
    m_ready = false;
    m_audioReady = false;
    m_audioError.clear();
    m_deviceName.clear();
    m_stateVersion = 0;
    m_abortFlag = std::make_shared<std::atomic<bool>>(false);

    ControlWorker::Options workerOptions;
    workerOptions.audio = options.audio;
    workerOptions.previewAudio = options.previewAudio;
    workerOptions.telemetryIntervalMs = options.telemetryIntervalMs;
    workerOptions.editorTimeoutMs = options.editorTimeoutMs;
    workerOptions.initialAllowedDirs = options.initialAllowedDirs;
    workerOptions.editorGate = m_editorGate;
    workerOptions.editorHost = m_editorHost;
    workerOptions.abortFlag = m_abortFlag;

    m_worker = new ControlWorker(workerOptions);
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::started, m_worker, &ControlWorker::initialize);
    connect(m_worker, &ControlWorker::initialized, this, &DispatcherClient::onInitialized, Qt::QueuedConnection);
    connect(m_worker, &ControlWorker::replyReady, this, &DispatcherClient::onReply, Qt::QueuedConnection);
    connect(m_worker, &ControlWorker::telemetryUpdated, this, &DispatcherClient::telemetryUpdated, Qt::QueuedConnection);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread.start();
}

void DispatcherClient::stop() {
    if (!m_started) return;
    if (m_closing && !m_thread.isRunning()) return;
    if (!m_closing) {
        m_closing = true;
        emit closingChanged();
    }
    if (m_abortFlag) m_abortFlag->store(true, std::memory_order_release);
    cancelPending();
    if (m_thread.isRunning()) {
        if (m_worker) {
            QMetaObject::invokeMethod(m_worker, &ControlWorker::shutdown, Qt::QueuedConnection);
        }
        m_thread.wait();
    }
    m_worker = nullptr;
    if (m_ready) {
        m_ready = false;
        emit readyChanged();
    }
}

void DispatcherClient::postPending(const PendingRequest& req) {
    if (!m_worker) return;
    auto* ev = new CommandEvent(commandEventType());
    ev->id = req.id;
    ev->commandUtf8 = req.command.toUtf8();
    ev->paramsJson = req.paramsJson;
    ev->confirmedDestructive = req.confirmedDestructive;
    ev->userConfirmed = req.userConfirmed;
    ev->simulate = req.simulate;
    ev->notifyOnError = req.notifyOnError;
    ev->grantDirectory = req.grantDirectory;
    ev->token = req.token;
    QCoreApplication::postEvent(m_worker, ev, static_cast<int>(req.priority));
}

quint64 DispatcherClient::request(const QString& command, const daw::json::Value& params,
                                  const RequestOptions& options, ReplyCallback callback) {
    if (!m_started) {
        const quint64 id = m_nextId++;
        deliverLocalReply(id, false, QStringLiteral("INVALID_OPERATION"),
                          QStringLiteral("DispatcherClient no iniciado"), options.notifyOnError, std::move(callback));
        return id;
    }
    if (m_closing) {
        const quint64 id = m_nextId++;
        deliverLocalReply(id, true, QStringLiteral("CANCELLED"),
                          QStringLiteral("el cliente se esta cerrando"), false, std::move(callback));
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
    if (m_ready) {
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
    if (!m_ready) {
        m_unpostedDirs.append(trimmed);
        return;
    }
    if (!m_worker) return;
    auto* ev = new AllowDirEvent(allowDirEventType());
    ev->directory = trimmed;
    QCoreApplication::postEvent(m_worker, ev, 100);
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

void DispatcherClient::onInitialized(bool audioReady, const QString& deviceName, const QString& audioError) {
    if (m_closing || !m_started) return;
    m_audioReady = audioReady;
    m_deviceName = deviceName;
    m_audioError = audioError;
    emit audioStatusChanged();
    m_ready = true;
    emit readyChanged();
    if (m_worker) {
        for (const QString& dir : m_unpostedDirs) {
            auto* ev = new AllowDirEvent(allowDirEventType());
            ev->directory = dir;
            QCoreApplication::postEvent(m_worker, ev, 100);
        }
    }
    m_unpostedDirs.clear();
    const QList<quint64> order = m_unpostedOrder;
    m_unpostedOrder.clear();
    for (quint64 id : order) {
        auto it = m_pending.find(id);
        if (it != m_pending.end()) postPending(it.value());
    }
}

void DispatcherClient::onReply(const BridgeReply& reply) {
    auto it = m_pending.find(reply.id);
    if (it == m_pending.end()) return; // respuesta de una solicitud cancelada localmente
    PendingRequest req = it.value();
    m_pending.erase(it);
    m_unpostedOrder.removeAll(reply.id);
    if (!req.coalesceKey.isEmpty() && m_coalesce.value(req.coalesceKey) == reply.id) {
        m_coalesce.remove(req.coalesceKey);
    }
    if (reply.stateVersion != m_stateVersion) {
        m_stateVersion = reply.stateVersion;
        emit stateVersionChanged();
    }
    ++m_completedCount;
    emit countersChanged();
    emit pendingCountChanged();
    if (req.callback) req.callback(reply);
    emit replyFinished(reply);
}

} // namespace daw::ui
