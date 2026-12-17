#pragma once
// DispatcherClient (hilo GUI): fachada asincrona y tipada sobre CommandTransport.
// - InProcessTransport (standalone, ControlWorker) o IpcTransport (dawai-core).
// - serializa peticiones, entrega respuestas/callbacks en el hilo GUI, aplica
//   coalescencia/cancelacion, timeouts en IPC, cambios incrementales y reconexion.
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
#include "ui/bridge/CommandTransport.hpp"

namespace daw::ui {

class InProcessTransport;
class IpcTransport;

class DispatcherClient : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    Q_PROPERTY(bool closing READ closing NOTIFY closingChanged)
    Q_PROPERTY(int pendingCount READ pendingCount NOTIFY pendingCountChanged)
    Q_PROPERTY(qint64 stateVersion READ stateVersion NOTIFY stateVersionChanged)
    Q_PROPERTY(qint64 revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(qint64 eventSeq READ eventSeq NOTIFY eventSeqChanged)
    Q_PROPERTY(QString transportMode READ transportMode NOTIFY transportModeChanged)
    Q_PROPERTY(QString connectionState READ connectionState NOTIFY connectionStateChanged)
    Q_PROPERTY(QString connectionStateLabel READ connectionStateLabel NOTIFY connectionStateChanged)
    Q_PROPERTY(QString connectionDetail READ connectionDetail NOTIFY connectionStateChanged)
    Q_PROPERTY(bool connectedMode READ isConnectedMode NOTIFY transportModeChanged)
    Q_PROPERTY(QString sessionId READ sessionId NOTIFY sessionInfoChanged)
    Q_PROPERTY(QString profile READ profile NOTIFY sessionInfoChanged)
    Q_PROPERTY(QString actor READ actor NOTIFY sessionInfoChanged)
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

    void setEditorBridge(QObject* host, std::shared_ptr<EditorGate> gate);

    // Standalone explicito (modo existente, in-process).
    void start(const StartOptions& options = {});
    // Conectado al daemon (nunca crea un Dispatcher local).
    void startConnected(const DaemonConnectionOptions& options);
    void stop();
    void reconnect();
    void closeRemoteSession();
    void shutdownRemoteDaemon();
    void requestResync();
    void queryAuthorizedSessions(const QString& sessionTokenFile = QString());
    Q_INVOKABLE void refreshSessionClients();
    Q_INVOKABLE void requestEventHistory(int limit = 80);

    bool ready() const { return m_ready; }
    bool closing() const { return m_closing; }
    int pendingCount() const { return static_cast<int>(m_pending.size()); }
    qint64 stateVersion() const { return m_stateVersion; }
    qint64 revision() const { return m_revision; }
    qint64 eventSeq() const { return m_eventSeq; }
    QString transportMode() const { return m_transportMode; }
    bool isConnectedMode() const { return m_transportMode == QStringLiteral("ipc"); }
    QString connectionState() const { return connectionStateKey(m_connectionState); }
    QString connectionStateLabel() const { return daw::ui::connectionStateLabel(m_connectionState); }
    QString connectionDetail() const { return m_connectionDetail; }
    QString sessionId() const { return m_sessionId; }
    QString profile() const { return m_profile; }
    QString actor() const { return m_actor; }
    bool audioReady() const { return m_audioReady; }
    QString audioError() const { return m_audioError; }
    QString deviceName() const { return m_deviceName; }
    quint64 coalescedCount() const { return m_coalescedCount; }
    quint64 completedCount() const { return m_completedCount; }
    QThread* workerThread();

    quint64 request(const QString& command, const daw::json::Value& params,
                    const RequestOptions& options = {}, ReplyCallback callback = {});
    quint64 requestObject(const QString& command, const RequestOptions& options = {},
                          ReplyCallback callback = {});
    void grantDirectory(const QString& directory);
    void cancelPending();

signals:
    void replyFinished(const daw::ui::BridgeReply& reply);
    void readyChanged();
    void closingChanged();
    void pendingCountChanged();
    void stateVersionChanged();
    void revisionChanged();
    void eventSeqChanged();
    void transportModeChanged();
    void connectionStateChanged();
    void sessionInfoChanged();
    void audioStatusChanged();
    void countersChanged();
    void telemetryUpdated(qint64 positionTicks, bool positionKnown, bool playing, double tempoBpm,
                          double outputPeak, bool audioReady, int sampleRate, int channels,
                          QString deviceName, QString audioError);
    void changeSetReceived(const QByteArray& eventJson);
    void snapshotReceived(const QByteArray& snapshotJson);
    void resyncRequired(const QString& reason);
    void authorizedSessionsReceived(const QByteArray& sessionsJson);
    void actionFinished(const QString& action, bool ok, const QString& errorCode, const QString& errorMessage);
    void eventReceived(const QByteArray& eventJson);
    void sessionClientsReceived(const QByteArray& clientsJson);
    void eventHistoryReceived(const QByteArray& historyResultJson);

private slots:
    void onTransportInitialized(bool audioReady, const QString& deviceName, const QString& audioError);
    void onTransportReply(const BridgeReply& reply);
    void onTransportTelemetry(qint64 positionTicks, bool positionKnown, bool playing, double tempoBpm,
                              double outputPeak, bool audioReady, int sampleRate, int channels,
                              const QString& deviceName, const QString& audioError);
    void onTransportState(int state, const QString& detail);
    void onTransportRevision(qint64 revision);
    void onTransportEventSeq(qint64 eventSeq);
    void onTransportSessionInfo(const QString& sessionId, const QString& profile, const QString& actor);
    void onTransportChangeSet(const QByteArray& eventJson);
    void onTransportSnapshot(const QByteArray& snapshotJson);
    void onTransportResyncRequired(const QString& reason);
    void onTransportAuthorizedSessions(const QByteArray& sessionsJson);
    void onTransportActionFinished(const QString& action, bool ok, const QString& errorCode, const QString& errorMessage);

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
        std::optional<qint64> expectedRevision;
        QString opId;
        ReplyCallback callback;
        std::shared_ptr<CancelToken> token;
    };

    void attachTransport(CommandTransport* transport);
    void postPending(const PendingRequest& req);
    void deliverLocalReply(quint64 id, bool cancelled, const QString& code, const QString& message,
                           bool notifyOnError, ReplyCallback callback);
    void failAllPending(const QString& code, const QString& message);
    void setReady(bool ready);
    void setConnectionState(ConnectionState state, const QString& detail);

    CommandTransport* m_transport = nullptr;
    QObject* m_editorHost = nullptr;
    std::shared_ptr<EditorGate> m_editorGate;
    QString m_transportMode = QStringLiteral("inprocess");
    ConnectionState m_connectionState = ConnectionState::Standalone;
    QString m_connectionDetail;
    bool m_started = false;
    bool m_ready = false;
    bool m_closing = false;
    bool m_audioReady = false;
    QString m_audioError;
    QString m_deviceName;
    qint64 m_stateVersion = 0;
    qint64 m_revision = 0;
    qint64 m_eventSeq = 0;
    QString m_sessionId;
    QString m_profile;
    QString m_actor;
    quint64 m_nextId = 1;
    quint64 m_coalescedCount = 0;
    quint64 m_completedCount = 0;
    QHash<quint64, PendingRequest> m_pending;
    QList<quint64> m_unpostedOrder;
    QHash<QString, quint64> m_coalesce;
    QStringList m_unpostedDirs;
};

} // namespace daw::ui
