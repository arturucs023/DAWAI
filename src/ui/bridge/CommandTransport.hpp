#pragma once
// Contrato comun de transporte para DispatcherClient (Fase 2B.2).
// InProcessTransport mantiene el modo standalone; IpcTransport conecta al
// daemon local. El contrato es asincrono: send() nunca bloquea al hilo GUI y
// las respuestas/eventos llegan por senales Qt encoladas.
#include "ui/bridge/BridgeTypes.hpp"
#include "ui/bridge/PluginEditorTypes.hpp"
#include <QObject>
#include <QString>
#include <QStringList>
#include <optional>

namespace daw::ui {

struct StandaloneTransportOptions {
    bool audio = true;
    bool previewAudio = true;
    QStringList initialAllowedDirs;
    int telemetryIntervalMs = 33;
    int editorTimeoutMs = 5000;
    QObject* editorHost = nullptr;
    std::shared_ptr<EditorGate> editorGate;
};

struct TransportRequest {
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
    std::shared_ptr<CancelToken> token;
};

class CommandTransport : public QObject {
    Q_OBJECT
public:
    explicit CommandTransport(QObject* parent = nullptr) : QObject(parent) {}
    ~CommandTransport() override = default;

    virtual bool isIpc() const = 0;
    virtual bool ready() const = 0;
    virtual bool closing() const = 0;
    virtual bool audioReady() const = 0;
    virtual QString audioError() const = 0;
    virtual QString deviceName() const = 0;
    virtual qint64 revision() const = 0;
    virtual qint64 eventSeq() const = 0;
    virtual QString modeName() const = 0;

    virtual void startStandalone(const StandaloneTransportOptions& options) = 0;
    virtual void startConnected(const DaemonConnectionOptions& options) = 0;
    virtual void stop() = 0;
    virtual void send(const TransportRequest& request) = 0;
    virtual void grantDirectory(const QString& directory) = 0;
    virtual void cancelPending() = 0;
    virtual void reconnect() = 0;
    virtual void closeSession() = 0;
    virtual void shutdownDaemon() = 0;
    virtual void requestResync() = 0;
    // Fase 2B.3: presencia de clientes y eventos completos para Live Follow.
    virtual void requestSessionClients() {}
    virtual void requestEventHistory(int limit) { Q_UNUSED(limit); }

signals:
    void initialized(bool audioReady, const QString& deviceName, const QString& audioError);
    void replyReady(const daw::ui::BridgeReply& reply);
    void telemetryUpdated(qint64 positionTicks, bool positionKnown, bool playing, double tempoBpm,
                          double outputPeak, bool audioReady, int sampleRate, int channels,
                          const QString& deviceName, const QString& audioError);
    void changeSetReceived(const QByteArray& eventJson);
    void snapshotReceived(const QByteArray& snapshotJson);
    void revisionChanged(qint64 revision);
    void eventSeqChanged(qint64 eventSeq);
    void connectionStateChanged(int state, const QString& detail);
    void resyncRequired(const QString& reason);
    void sessionInfoChanged(const QString& sessionId, const QString& profile, const QString& actor);
    void authorizedSessionsReceived(const QByteArray& sessionsJson);
    void actionFinished(const QString& action, bool ok, const QString& errorCode, const QString& errorMessage);
    void eventReceived(const QByteArray& eventJson);
    void sessionClientsReceived(const QByteArray& clientsJson);
    void eventHistoryReceived(const QByteArray& historyResultJson);
};

} // namespace daw::ui
