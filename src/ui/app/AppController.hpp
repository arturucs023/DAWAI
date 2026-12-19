#pragma once
// AppController: raiz de composicion de la capa de presentacion (hilo GUI).
// Posee DispatcherClient, PluginEditorBridge, MeterBridge, ToastModel,
// WorkspaceState, ProjectController y TransportController. Gestiona el ciclo
// de vida (standalone o sesion compartida en dawai-core), la reconexion, el
// resync y las notificaciones de error reales como toasts.
#include <QByteArray>
#include <QObject>
#include <QString>

#include "ui/app/AgentActivityController.hpp"
#include "ui/app/FxGridController.hpp"
#include "ui/app/MeterBridge.hpp"
#include "ui/app/PluginEditorBridge.hpp"
#include "ui/app/ProjectController.hpp"
#include "ui/app/RoutingController.hpp"
#include "ui/app/TransportController.hpp"
#include "ui/app/WorkspaceState.hpp"
#include "ui/bridge/DispatcherClient.hpp"
#include "ui/models/ToastModel.hpp"

namespace daw::ui {

class AppController : public QObject {
    Q_OBJECT
    Q_PROPERTY(daw::ui::DispatcherClient* client READ client CONSTANT)
    Q_PROPERTY(daw::ui::ProjectController* project READ project CONSTANT)
    Q_PROPERTY(daw::ui::TransportController* transport READ transport CONSTANT)
    Q_PROPERTY(daw::ui::ToastModel* toasts READ toasts CONSTANT)
    Q_PROPERTY(daw::ui::WorkspaceState* workspace READ workspace CONSTANT)
    Q_PROPERTY(daw::ui::AgentActivityController* agentActivity READ agentActivity CONSTANT)
    Q_PROPERTY(daw::ui::RoutingController* routing READ routing CONSTANT)
    Q_PROPERTY(daw::ui::FxGridController* fxGrid READ fxGrid CONSTANT)
    Q_PROPERTY(bool connectedMode READ connectedMode NOTIFY connectedModeChanged)
    Q_PROPERTY(QString authorizedSessionsJson READ authorizedSessionsJson NOTIFY authorizedSessionsChanged)

public:
    explicit AppController(QObject* parent = nullptr);
    ~AppController() override;

    DispatcherClient* client() const { return m_client; }
    ProjectController* project() const { return m_project; }
    TransportController* transport() const { return m_transport; }
    ToastModel* toasts() const { return m_toasts; }
    WorkspaceState* workspace() const { return m_workspace; }
    AgentActivityController* agentActivity() const { return m_agent; }
    RoutingController* routing() const { return m_routing; }
    FxGridController* fxGrid() const { return m_fxGrid; }
    MeterBridge* meter() const { return m_meter; }
    PluginEditorBridge* editorBridge() const { return m_editorBridge; }
    bool connectedMode() const { return m_connectedMode; }
    QString authorizedSessionsJson() const { return m_authorizedSessionsJson; }

    // Standalone explicito (in-process, comportamiento Fase 2).
    void start(const DispatcherClient::StartOptions& options = {});
    // Sesion compartida en dawai-core (sin Dispatcher/Project local en la GUI).
    void startConnected(const DaemonConnectionOptions& options);
    void stop();

public slots:
    Q_INVOKABLE void connectToDaemon(const QString& pipeName, const QString& daemonTokenFile,
                                     const QString& sessionId, const QString& sessionTokenFile,
                                     const QString& resumeTokenFile, bool createSession,
                                     const QString& sessionName, bool audio, bool autoStartDaemon,
                                     const QString& label, const QString& profile);
    Q_INVOKABLE void reconnectDaemon();
    Q_INVOKABLE void closeRemoteSession();
    Q_INVOKABLE void shutdownRemoteDaemon();
    Q_INVOKABLE void requestResync();
    Q_INVOKABLE void queryAuthorizedSessions(const QString& sessionTokenFile = QString());
    Q_INVOKABLE void authorizeDirectory(const QString& directory);

signals:
    void connectedModeChanged();
    void authorizedSessionsChanged();

private slots:
    void onReplyFinished(const daw::ui::BridgeReply& reply);
    void onConnectionStateChanged();
    void onResyncRequired(const QString& reason);
    void onProjectResyncRequested(const QString& reason);
    void onActionFinished(const QString& action, bool ok, const QString& errorCode,
                          const QString& errorMessage);
    void onConflictDetected(const QString& message);
    void onAuthorizedSessions(const QByteArray& sessionsJson);

private:
    DispatcherClient* m_client = nullptr;
    PluginEditorBridge* m_editorBridge = nullptr;
    MeterBridge* m_meter = nullptr;
    ToastModel* m_toasts = nullptr;
    WorkspaceState* m_workspace = nullptr;
    ProjectController* m_project = nullptr;
    TransportController* m_transport = nullptr;
    AgentActivityController* m_agent = nullptr;
    RoutingController* m_routing = nullptr;
    FxGridController* m_fxGrid = nullptr;
    bool m_connectedMode = false;
    QString m_authorizedSessionsJson;
    QString m_lastConnectionState;
    bool m_everConnected = false;
    bool m_wasReconnecting = false;
    qint64 m_lastResyncToastMs = 0;
    qint64 m_lastConflictToastMs = 0;
};

} // namespace daw::ui
