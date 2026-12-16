#include "ui/app/AppController.hpp"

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
    connect(m_client, &DispatcherClient::replyFinished, this, &AppController::onReplyFinished);
}

AppController::~AppController() {
    // Detiene el hilo de control (join) antes de que se destruyan los hijos.
    if (m_client) m_client->stop();
}

void AppController::start(const DispatcherClient::StartOptions& options) {
    m_client->start(options);
}

void AppController::stop() {
    if (m_client) m_client->stop();
}

void AppController::onReplyFinished(const BridgeReply& reply) {
    if (reply.ok || reply.cancelled || !reply.notifyOnError) return;
    const QString code = reply.errorCode.isEmpty() ? QStringLiteral("ERROR") : reply.errorCode;
    QString message = reply.errorMessage;
    if (message.isEmpty()) message = QStringLiteral("Comando rechazado por el dispatcher");
    message += QStringLiteral("  [") + code + QStringLiteral("]");
    if (m_toasts) m_toasts->add(message, QStringLiteral("error"), code, 4000);
}

} // namespace daw::ui
