#pragma once
// ControlWorker: unico dueno de Dispatcher, WasapiEngine (principal y preview)
// y de los hooks de transporte. Vive en un QThread dedicado (hilo de control).
// Toda operacion sobre el proyecto o el motor entra por eventos encolados;
// QML y los controladores del hilo GUI nunca tocan el nucleo directamente.
#include <QEvent>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QTimer>
#include <atomic>
#include <memory>
#include <optional>

#include "ui/bridge/BridgeTypes.hpp"
#include "ui/bridge/PluginEditorTypes.hpp"

namespace daw::core {
class Dispatcher;
}
namespace daw::audio {
class WasapiEngine;
}

namespace daw::ui {

// Evento de comando encolado al worker con prioridad (QCoreApplication::postEvent).
struct CommandEvent : QEvent {
    quint64 id = 0;
    QByteArray commandUtf8;
    QByteArray paramsJson;
    bool confirmedDestructive = false;
    bool userConfirmed = false;
    bool simulate = false;
    bool notifyOnError = true;
    QString grantDirectory;
    std::shared_ptr<CancelToken> token;
    explicit CommandEvent(QEvent::Type t) : QEvent(t) {}
};

// Evento para conceder un directorio permitido tras una accion explicita del
// usuario (dialogo nativo / argumento CLI). Se procesa en el hilo de control.
struct AllowDirEvent : QEvent {
    QString directory;
    explicit AllowDirEvent(QEvent::Type t) : QEvent(t) {}
};

QEvent::Type commandEventType();
QEvent::Type allowDirEventType();

class ControlWorker : public QObject {
    Q_OBJECT
public:
    struct Options {
        bool audio = true;
        bool previewAudio = true;
        int telemetryIntervalMs = 33;
        int editorTimeoutMs = 5000;
        QStringList initialAllowedDirs;
        std::shared_ptr<EditorGate> editorGate;
        QObject* editorHost = nullptr; // PluginEditorBridge en el hilo GUI (solo invokeMethod encolado)
        std::shared_ptr<std::atomic<bool>> abortFlag;
    };

    explicit ControlWorker(Options options = {});
    ~ControlWorker() override;

    // Debe llamarse antes de arrancar el QThread para poder cancelar esperas.
    const std::shared_ptr<std::atomic<bool>>& abortFlag() const { return m_abortFlag; }

public slots:
    void initialize();
    void shutdown();

signals:
    void initialized(bool audioReady, const QString& deviceName, const QString& audioError);
    void replyReady(const daw::ui::BridgeReply& reply);
    void telemetryUpdated(qint64 positionTicks, bool positionKnown, bool playing, double tempoBpm,
                          double outputPeak, bool audioReady, int sampleRate, int channels,
                          const QString& deviceName, const QString& audioError);

protected:
    bool event(QEvent* e) override;

private slots:
    void emitTelemetry();

private:
    void installHooks();
    void handleCommand(CommandEvent* ce);
    void applyAllowDir(const QString& directory);
    std::optional<std::string> runEditorCall(bool open, int64_t trackId, int64_t effectId,
                                            uint64_t parentHwnd);

    Options m_options;
    std::shared_ptr<std::atomic<bool>> m_abortFlag;
    std::unique_ptr<daw::core::Dispatcher> m_dispatcher;
    std::unique_ptr<daw::audio::WasapiEngine> m_engine;
    std::unique_ptr<daw::audio::WasapiEngine> m_previewEngine;
    QTimer* m_telemetryTimer = nullptr;
    QString m_deviceName;
    QString m_audioError;
    bool m_initialized = false;
    bool m_shuttingDown = false;
};

} // namespace daw::ui
