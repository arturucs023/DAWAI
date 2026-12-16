#pragma once
// PluginEditorBridge (hilo GUI): objeto de contexto para ejecutar en el hilo GUI
// las llamadas openEditorFor/closeEditorFor que el ControlWorker solicita.
// No usa BlockingQueuedConnection: el worker encola un functor con
// QMetaObject::invokeMethod(host, ..., Qt::QueuedConnection) y espera con
// timeout + condicion (ver PluginEditorTypes / waitForEditorCall).
#include <QObject>
#include <memory>
#include "ui/bridge/PluginEditorTypes.hpp"

namespace daw::ui {

class PluginEditorBridge : public QObject {
    Q_OBJECT
public:
    explicit PluginEditorBridge(QObject* parent = nullptr);
    ~PluginEditorBridge() override;

    std::shared_ptr<EditorGate> gate() const { return m_gate; }

private:
    std::shared_ptr<EditorGate> m_gate;
};

} // namespace daw::ui
