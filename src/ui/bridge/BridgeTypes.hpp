#pragma once
// Tipos compartidos del puente Qt <-> CommandTransport (Fase 2/2B.2).
#include <QByteArray>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>

namespace daw::ui {

enum class RequestPriority : int {
    Background = -5,
    Normal = 0,
    Interactive = 10,
};

enum class ConnectionState : int {
    Standalone = 0,
    Connecting,
    Connected,
    Reconnecting,
    Disconnected,
    SessionClosed,
    DaemonUnavailable,
    AuthError,
    VersionIncompatible,
    Error,
};

QString connectionStateKey(ConnectionState state);
QString connectionStateLabel(ConnectionState state);

struct CancelToken {
    std::atomic<bool> cancelled{false};
};

struct RequestOptions {
    QString coalesceKey;
    RequestPriority priority = RequestPriority::Normal;
    bool confirmedDestructive = false;   // standalone: concede delete+confirm; IPC: informativo (servidor decide)
    bool userConfirmed = false;          // standalone: confirm para load; IPC: informativo (servidor decide)
    bool simulate = false;
    bool notifyOnError = true;
    QString grantDirectory;
    std::optional<qint64> expectedRevision; // conflict policy in connected mode
    QString opId;                           // idempotency key in connected mode
};

struct BridgeReply {
    quint64 id = 0;
    bool ok = false;
    bool cancelled = false;
    bool notifyOnError = true;
    QByteArray resultJson;
    QString errorCode;
    QString errorMessage;
    QString errorField;
    QString errorDetailsJson;
    qint64 stateVersion = 0;
    qint64 revision = 0;
    qint64 eventSeq = 0;
    bool idempotentReplay = false;
    double durationMs = 0.0;
};

struct DaemonConnectionOptions {
    QString pipeName = QStringLiteral("dawai-core");
    QString daemonTokenFile;
    QString sessionId;
    QString sessionTokenFile;
    QString resumeTokenFile;
    QString clientLabel = QStringLiteral("dawai-studio");
    QString expectedProfile;      // optional sanity check after attach
    bool createSession = false;
    QString sessionName = QStringLiteral("Untitled Session");
    bool audio = true;
    bool autoStartDaemon = false;
    bool autoReconnect = true;
    QString daemonExePath;
    int telemetryIntervalMs = 33;
    int requestTimeoutMs = 15000;
    int connectTimeoutMs = 8000;
};

} // namespace daw::ui

Q_DECLARE_METATYPE(daw::ui::BridgeReply)
Q_DECLARE_METATYPE(daw::ui::ConnectionState)
