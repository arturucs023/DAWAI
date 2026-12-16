#pragma once
// DispatcherClient (hilo GUI): fachada asincrona y tipada sobre ControlWorker.
// - serializa las peticiones en el hilo de control mediante eventos priorizados;
// - entrega respuestas y callbacks siempre en el hilo GUI;
// - aplica coalescencia por clave y cancelacion cooperativa de solicitudes pendientes;
// - expone propiedades Q_PROPERTY para QML (ready, closing, pendingCount, stateVersion, audio...);
// - nunca bloquea al hilo GUI esperando al worker (salvo stop(), que espera el join del hilo).
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThread>
#include <atomic>
#include <functional>
#include <memory>

#include "json/Json.hpp"
#include "ui/bridge/BridgeTypes.hpp"
#include "ui/bridge/ControlWorker.hpp"

namespace daw::ui {

class DispatcherClient : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    Q_PROPERTY(bool closing READ closing NOTIFY closingChanged)
    Q_PROPERTY(int pendingCount READ pendingCount NOTIFY pendingCountChanged)
    Q_PROPERTY(qint64 stateVersion READ stateVersion NOTIFY stateVersionChanged)
    Q_PROPERTY(bool audioReady READ audioReady NOTIFY audioStatusChanged)
    Q_PROPERTY(QString audioError READ audioError NOTIFY audioStatusChanged)
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY audioStatusChanged)
    Q_PROPERTY(quint64 coalescedCount READ coalescedCount NOTIFY countersChanged)
    Q_PROPERTY(quint64 completedCount READ completedCount NOTIFY countersChanged)

public:
    using ReplyCallback = std::function<void(const BridgeReply&)>;

    struct StartOptions {
        bool audio = true;
        bool previewAudio = true;
        QStringList initialAllowedDirs;
        int telemetryIntervalMs = 33;
        int editorTimeoutMs = 5000;
    };

    explicit DispatcherClient(QObject* parent = nullptr);
    ~DispatcherClient() override;

    // Debe llamarse antes de start(). `host` es el PluginEditorBridge del hilo GUI.
    void setEditorBridge(QObject* host, std::shared_ptr<EditorGate> gate);

    void start(const StartOptions& options = {});
    void stop();

    bool ready() const { return m_ready; }
    bool closing() const { return m_closing; }
    int pendingCount() const { return static_cast<int>(m_pending.size()); }
    qint64 stateVersion() const { return m_stateVersion; }
    bool audioReady() const { return m_audioReady; }
    QString audioError() const { return m_audioError; }
    QString deviceName() const { return m_deviceName; }
    quint64 coalescedCount() const { return m_coalescedCount; }
    quint64 completedCount() const { return m_completedCount; }
    // Solo para pruebas/diagnostico: hilo de control asociado.
    QThread* workerThread() { return &m_thread; }

    // Encola un comando. Serializa `params` a JSON en el hilo GUI (objetos pequenos)
    // y lo ejecuta ControlWorker en el hilo de control. El callback se invoca en
    // el hilo GUI con la respuesta (exito, error o cancelacion local).
    quint64 request(const QString& command, const daw::json::Value& params,
                    const RequestOptions& options = {}, ReplyCallback callback = {});
    quint64 requestObject(const QString& command, const RequestOptions& options = {},
                          ReplyCallback callback = {});

    // Concede un directorio permitido (solo tras accion explicita del usuario).
    void grantDirectory(const QString& directory);

    // Cancela todas las solicitudes aun no iniciadas (cooperativo; una solicitud
    // ya en ejecucion en el worker termina normalmente).
    void cancelPending();

signals:
    void replyFinished(const daw::ui::BridgeReply& reply);
    void readyChanged();
    void closingChanged();
    void pendingCountChanged();
    void stateVersionChanged();
    void audioStatusChanged();
    void countersChanged();
    void telemetryUpdated(qint64 positionTicks, bool positionKnown, bool playing, double tempoBpm,
                          double outputPeak, bool audioReady, int sampleRate, int channels,
                          QString deviceName, QString audioError);

private slots:
    void onInitialized(bool audioReady, const QString& deviceName, const QString& audioError);
    void onReply(const BridgeReply& reply);

private:
    struct PendingRequest {
        quint64 id = 0;
        QString command;
        QByteArray paramsJson;
        bool confirmedDestructive = false;
        bool userConfirmed = false;
        bool simulate = false;
        bool notifyOnError = true;
        QString grantDirectory;
        QString coalesceKey;
        RequestPriority priority = RequestPriority::Normal;
        ReplyCallback callback;
        std::shared_ptr<CancelToken> token;
    };

    void postPending(const PendingRequest& req);
    void deliverLocalReply(quint64 id, bool cancelled, const QString& code, const QString& message,
                           bool notifyOnError, ReplyCallback callback);
    void resolveCanceledPending(quint64 id, const QString& message);

    QThread m_thread;
    ControlWorker* m_worker = nullptr;
    QObject* m_editorHost = nullptr;
    std::shared_ptr<EditorGate> m_editorGate;
    std::shared_ptr<std::atomic<bool>> m_abortFlag;
    bool m_started = false;
    bool m_ready = false;
    bool m_closing = false;
    bool m_audioReady = false;
    QString m_audioError;
    QString m_deviceName;
    qint64 m_stateVersion = 0;
    quint64 m_nextId = 1;
    quint64 m_coalescedCount = 0;
    quint64 m_completedCount = 0;
    QHash<quint64, PendingRequest> m_pending;
    QList<quint64> m_unpostedOrder;
    QHash<QString, quint64> m_coalesce;
    QStringList m_unpostedDirs;
};

} // namespace daw::ui
