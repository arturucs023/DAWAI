#pragma once
// AppController: raiz de composicion de la capa de presentacion (hilo GUI).
// Posee DispatcherClient, PluginEditorBridge, MeterBridge, ToastModel,
// WorkspaceState, ProjectController y TransportController. Gestiona el ciclo
// de vida (start/stop ordenado) y las notificaciones de error reales del
// dispatcher como toasts.
#include <QObject>
#include <QString>

#include "ui/app/MeterBridge.hpp"
#include "ui/app/PluginEditorBridge.hpp"
#include "ui/app/ProjectController.hpp"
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

public:
    explicit AppController(QObject* parent = nullptr);
    ~AppController() override;

    DispatcherClient* client() const { return m_client; }
    ProjectController* project() const { return m_project; }
    TransportController* transport() const { return m_transport; }
    ToastModel* toasts() const { return m_toasts; }
    WorkspaceState* workspace() const { return m_workspace; }
    MeterBridge* meter() const { return m_meter; }
    PluginEditorBridge* editorBridge() const { return m_editorBridge; }

    void start(const DispatcherClient::StartOptions& options = {});
    void stop();

private slots:
    void onReplyFinished(const BridgeReply& reply);

private:
    DispatcherClient* m_client = nullptr;
    PluginEditorBridge* m_editorBridge = nullptr;
    MeterBridge* m_meter = nullptr;
    ToastModel* m_toasts = nullptr;
    WorkspaceState* m_workspace = nullptr;
    ProjectController* m_project = nullptr;
    TransportController* m_transport = nullptr;
};

} // namespace daw::ui
