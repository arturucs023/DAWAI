#pragma once
// Modo standalone existente (Fase 2): ControlWorker + QThread + Dispatcher.
#include "ui/bridge/CommandTransport.hpp"
#include "ui/bridge/ControlWorker.hpp"
#include <QThread>
#include <atomic>
#include <memory>

namespace daw::ui {

class InProcessTransport : public CommandTransport {
    Q_OBJECT
public:
    explicit InProcessTransport(QObject* parent = nullptr);
    ~InProcessTransport() override;

    bool isIpc() const override { return false; }
    bool ready() const override { return m_ready; }
    bool closing() const override { return m_closing; }
    bool audioReady() const override { return m_audioReady; }
    QString audioError() const override { return m_audioError; }
    QString deviceName() const override { return m_deviceName; }
    qint64 revision() const override { return m_stateVersion; }
    qint64 eventSeq() const override { return 0; }
    QString modeName() const override { return QStringLiteral("standalone"); }

    void startStandalone(const StandaloneTransportOptions& options) override;
    void startConnected(const DaemonConnectionOptions&) override {}
    void stop() override;
    void send(const TransportRequest& request) override;
    void grantDirectory(const QString& directory) override;
    void cancelPending() override {}
    void reconnect() override {}
    void closeSession() override {}
    void shutdownDaemon() override {}
    void requestResync() override {}

    QThread* workerThread() { return &m_thread; }

private slots:
    void onWorkerInitialized(bool audioReady, const QString& deviceName, const QString& audioError);
    void onWorkerReply(const daw::ui::BridgeReply& reply);

private:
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
    QStringList m_pendingDirs;
};

} // namespace daw::ui
