#include "ui/bridge/InProcessTransport.hpp"
#include <QCoreApplication>
#include <QMetaObject>

namespace daw::ui {

InProcessTransport::InProcessTransport(QObject* parent)
    : CommandTransport(parent) {
    qRegisterMetaType<BridgeReply>("daw::ui::BridgeReply");
}

InProcessTransport::~InProcessTransport() { stop(); }

void InProcessTransport::startStandalone(const StandaloneTransportOptions& options) {
    if (m_started) return;
    m_started = true;
    m_closing = false;
    m_ready = false;
    m_audioReady = false;
    m_audioError.clear();
    m_deviceName.clear();
    m_stateVersion = 0;
    m_abortFlag = std::make_shared<std::atomic<bool>>(false);
    m_editorHost = options.editorHost;
    m_editorGate = options.editorGate;
    emit connectionStateChanged(static_cast<int>(ConnectionState::Standalone), QString());

    ControlWorker::Options workerOptions;
    workerOptions.audio = options.audio;
    workerOptions.previewAudio = options.previewAudio;
    workerOptions.telemetryIntervalMs = options.telemetryIntervalMs;
    workerOptions.editorTimeoutMs = options.editorTimeoutMs;
    workerOptions.initialAllowedDirs = options.initialAllowedDirs;
    workerOptions.editorGate = options.editorGate;
    workerOptions.editorHost = options.editorHost;
    workerOptions.abortFlag = m_abortFlag;

    m_worker = new ControlWorker(workerOptions);
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::started, m_worker, &ControlWorker::initialize);
    connect(m_worker, &ControlWorker::initialized, this, &InProcessTransport::onWorkerInitialized, Qt::QueuedConnection);
    connect(m_worker, &ControlWorker::replyReady, this, &InProcessTransport::onWorkerReply, Qt::QueuedConnection);
    connect(m_worker, &ControlWorker::telemetryUpdated, this, &CommandTransport::telemetryUpdated, Qt::QueuedConnection);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread.start();
}

void InProcessTransport::stop() {
    if (!m_started) return;
    if (m_closing && !m_thread.isRunning()) return;
    if (!m_closing) {
        m_closing = true;
    }
    if (m_abortFlag) m_abortFlag->store(true, std::memory_order_release);
    if (m_thread.isRunning()) {
        if (m_worker) QMetaObject::invokeMethod(m_worker, &ControlWorker::shutdown, Qt::QueuedConnection);
        m_thread.wait();
    }
    m_worker = nullptr;
    if (m_ready) m_ready = false;
}

void InProcessTransport::send(const TransportRequest& request) {
    if (!m_worker) return;
    auto* ev = new CommandEvent(commandEventType());
    ev->id = request.id;
    ev->commandUtf8 = request.command.toUtf8();
    ev->paramsJson = request.paramsJson;
    ev->confirmedDestructive = request.confirmedDestructive;
    ev->userConfirmed = request.userConfirmed;
    ev->simulate = request.simulate;
    ev->notifyOnError = request.notifyOnError;
    ev->grantDirectory = request.grantDirectory;
    ev->token = request.token;
    if (!request.grantDirectory.trimmed().isEmpty()) {
        auto* allow = new AllowDirEvent(allowDirEventType());
        allow->directory = request.grantDirectory;
        QCoreApplication::postEvent(m_worker, allow, 100);
    }
    QCoreApplication::postEvent(m_worker, ev, static_cast<int>(request.priority));
}

void InProcessTransport::grantDirectory(const QString& directory) {
    const QString trimmed = directory.trimmed();
    if (trimmed.isEmpty() || !m_started || m_closing) return;
    if (!m_ready) {
        m_pendingDirs.append(trimmed);
        return;
    }
    if (!m_worker) return;
    auto* ev = new AllowDirEvent(allowDirEventType());
    ev->directory = trimmed;
    QCoreApplication::postEvent(m_worker, ev, 100);
}

void InProcessTransport::onWorkerInitialized(bool audioReady, const QString& deviceName, const QString& audioError) {
    if (m_closing || !m_started) return;
    m_audioReady = audioReady;
    m_deviceName = deviceName;
    m_audioError = audioError;
    m_ready = true;
    emit initialized(audioReady, deviceName, audioError);
    if (m_worker) {
        for (const QString& dir : m_pendingDirs) {
            auto* ev = new AllowDirEvent(allowDirEventType());
            ev->directory = dir;
            QCoreApplication::postEvent(m_worker, ev, 100);
        }
    }
    m_pendingDirs.clear();
}

void InProcessTransport::onWorkerReply(const daw::ui::BridgeReply& reply) {
    if (reply.stateVersion != m_stateVersion) {
        m_stateVersion = reply.stateVersion;
        emit revisionChanged(m_stateVersion);
    }
    emit replyReady(reply);
}

} // namespace daw::ui
