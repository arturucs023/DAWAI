#pragma once
// Transporte IPC asincrono hacia dawai-core (Fase 2B.2).
// El hilo GUI nunca hace I/O: IpcWorker vive en un QThread dedicado, usa
// CoreClient (peticiones/respuestas + snapshot) y SessionEventStream (segundo
// named pipe dedicado a eventos push). Las respuestas/eventos cruzan de vuelta
// por senales Qt encoladas.
#include "ui/bridge/CommandTransport.hpp"
#include "client/CoreClient.hpp"
#include "client/SessionEventStream.hpp"
#include <QThread>
#include <QTimer>
#include <QString>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>

namespace daw::ui {

class IpcWorker : public QObject {
    Q_OBJECT
public:
    explicit IpcWorker(const DaemonConnectionOptions& options);
    ~IpcWorker() override;

    void initialize();
    void shutdown();
    void sendRequest(const TransportRequest& request);
    void grantDirectory(const QString& directory);
    void reconnect();
    void closeSession();
    void shutdownDaemon();
    void requestResync();
    void querySessions(const QString& sessionTokenFile);
    void abortTransportThreadSafe();
    void refreshClients();
    void requestHistory(int limit);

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
    void requestStarted(quint64 id);
    void requestFinished(quint64 id);

private slots:
    void onTelemetryTick();
    void onReconnectTimeout();

private:
    bool readTokenFile(const QString& path, std::string& out, std::string& error);
    bool writeTokenFile(const QString& path, const std::string& value, std::string& error);
    QString defaultTokenFile() const;
    bool pipeReachable(int timeoutMs) const;
    bool startDaemonProcess(std::string& error);
    bool connectAndSync(bool reconnectAttempt, std::string& errorCode, std::string& error);
    bool startEventStream(int64_t sinceSeq, std::string& errorCode, std::string& error);
    void stopEventStream();
    void handleStreamEvent(quint64 gen, const daw::json::Value& ev);
    void handleStreamGap(quint64 gen, const daw::json::Value& msg);
    void handleStreamState(quint64 gen, const std::string& state, const std::string& detail);
    void doResync(const QString& reason);
    void scheduleReconnect(const QString& detail);
    void emitState(ConnectionState state, const QString& detail);
    void emitTelemetryFromJson(const daw::json::Value& result);
    void emitTelemetryNow();

    DaemonConnectionOptions opts_;
    daw::client::CoreClient client_;
    std::unique_ptr<daw::client::SessionEventStream> stream_;
    QTimer* telemetryTimer_ = nullptr;
    QTimer* reconnectTimer_ = nullptr;
    QTimer* clientsTimer_ = nullptr;
    std::string lastClientsJson_;
    std::atomic<bool> shuttingDown_{false};
    std::atomic<bool> abortForTimeout_{false};
    bool initializedEmitted_ = false;
    bool ready_ = false;
    bool connected_ = false;
    bool streamOpen_ = false;
    bool resyncing_ = false;
    bool suppressReconnect_ = false;
    bool reconnectScheduled_ = false;
    bool manualStop_ = false;
    bool inFlight_ = false;
    quint64 streamGeneration_ = 0;
    int reconnectAttempt_ = 0;
    std::string daemonToken_;
    std::string sessionToken_;
    std::string resumeToken_;
    std::string sessionId_;
    qint64 lastRevision_ = 0;
    qint64 lastEventSeq_ = 0;
    bool audioReady_ = false;
    QString deviceName_;
    QString audioError_;
};

class IpcTransport : public CommandTransport {
    Q_OBJECT
public:
    explicit IpcTransport(QObject* parent = nullptr);
    ~IpcTransport() override;

    bool isIpc() const override { return true; }
    bool ready() const override { return m_ready; }
    bool closing() const override { return m_closing; }
    bool audioReady() const override { return m_audioReady; }
    QString audioError() const override { return m_audioError; }
    QString deviceName() const override { return m_deviceName; }
    qint64 revision() const override { return m_revision; }
    qint64 eventSeq() const override { return m_eventSeq; }
    QString modeName() const override { return QStringLiteral("ipc"); }

    void startStandalone(const StandaloneTransportOptions&) override {}
    void startConnected(const DaemonConnectionOptions& options) override;
    void stop() override;
    void send(const TransportRequest& request) override;
    void grantDirectory(const QString& directory) override;
    void cancelPending() override {}
    void reconnect() override;
    void closeSession() override;
    void shutdownDaemon() override;
    void requestResync() override;
    void querySessions(const QString& sessionTokenFile);
    void requestSessionClients() override;
    void requestEventHistory(int limit) override;

    QThread* workerThread() { return &m_thread; }

private slots:
    void onWorkerInitialized(bool audioReady, const QString& deviceName, const QString& audioError);
    void onWorkerTelemetry(qint64 positionTicks, bool positionKnown, bool playing, double tempoBpm,
                           double outputPeak, bool audioReady, int sampleRate, int channels,
                           const QString& deviceName, const QString& audioError);
    void onWorkerState(int state, const QString& detail);
    void onWorkerRevision(qint64 revision);
    void onWorkerEventSeq(qint64 eventSeq);
    void onRequestStarted(quint64 id);
    void onRequestFinished(quint64 id);
    void onRequestTimeout();

private:
    QThread m_thread;
    IpcWorker* m_worker = nullptr;
    QTimer* m_requestTimer = nullptr;
    quint64 m_currentRequestId = 0;
    int m_timeoutMs = 15000;
    bool m_started = false;
    bool m_ready = false;
    bool m_closing = false;
    bool m_audioReady = false;
    QString m_audioError;
    QString m_deviceName;
    qint64 m_revision = 0;
    qint64 m_eventSeq = 0;
    int m_connectionState = static_cast<int>(ConnectionState::Disconnected);
};

} // namespace daw::ui
