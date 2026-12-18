#include "ui/bridge/IpcTransport.hpp"
#include "core/Commands.hpp"
#include "ipc/NamedPipeTransport_Win32.hpp"
#include "ipc/Protocol.hpp"
#include "ipc/Security.hpp"
#include "json/Json.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QProcess>
#include <QTimer>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

namespace daw::ui {
namespace {

std::string trimStr(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

bool parseJson(const QByteArray& bytes, daw::json::Value& out) {
    auto parsed = daw::json::parse(std::string(bytes.constData(), static_cast<size_t>(bytes.size())));
    if (!parsed.value) return false;
    out = std::move(*parsed.value);
    return true;
}

qint64 iOf(const daw::json::Value* v, qint64 def = 0) {
    return (v && v->isNumber()) ? v->asInt() : def;
}
double dOf(const daw::json::Value* v, double def = 0.0) {
    return (v && v->isNumber()) ? v->asDouble() : def;
}
bool bOf(const daw::json::Value* v, bool def = false) {
    return (v && v->isBool()) ? v->asBool() : def;
}
QString sOf(const daw::json::Value* v, const QString& def = QString()) {
    return (v && v->isString()) ? QString::fromStdString(v->asString()) : def;
}

QByteArray jsonToBytes(const daw::json::Value& v) {
    const std::string s = daw::json::stringify(v);
    return QByteArray(s.data(), static_cast<int>(s.size()));
}

} // namespace

IpcWorker::IpcWorker(const DaemonConnectionOptions& options)
    : opts_(options) {}

IpcWorker::~IpcWorker() {
    shuttingDown_.store(true, std::memory_order_release);
    stopEventStream();
    client_.disconnect();
}

QString IpcWorker::defaultTokenFile() const {
    if (!opts_.daemonTokenFile.isEmpty()) return opts_.daemonTokenFile;
    QString base = qEnvironmentVariable("LOCALAPPDATA");
    if (base.isEmpty()) base = QDir::tempPath();
    return QDir(base).filePath(QStringLiteral("DAWAI/daemon.token"));
}

bool IpcWorker::readTokenFile(const QString& path, std::string& out, std::string& error) {
    std::ifstream in(path.toStdString(), std::ios::binary);
    if (!in) { error = "no se pudo leer token-file: " + path.toStdString(); return false; }
    std::stringstream ss;
    ss << in.rdbuf();
    out = trimStr(ss.str());
    if (out.empty()) { error = "token-file vacio"; return false; }
    return true;
}

bool IpcWorker::writeTokenFile(const QString& path, const std::string& value, std::string& error) {
    if (path.isEmpty()) return true;
    std::error_code ec;
    const std::filesystem::path p(path.toStdString());
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    if (!daw::ipc::writePrivateFileUtf8(path.toStdString(), value + "\n", error)) return false;
    return true;
}

bool IpcWorker::pipeReachable(int timeoutMs) const {
    std::string err;
    auto conn = daw::ipc::NamedPipeConnection::connect(opts_.pipeName.toStdString(), static_cast<uint32_t>(std::max(1, timeoutMs)), err);
    if (!conn) return false;
    conn->close();
    return true;
}

bool IpcWorker::startDaemonProcess(std::string& error) {
    QString exe;
    if (!opts_.daemonExePath.isEmpty()) exe = opts_.daemonExePath;
    else {
        const QString dir = QCoreApplication::applicationDirPath();
        for (const QString& rel : {QStringLiteral("dawai-core.exe"), QStringLiteral("../dawai-core.exe"),
                                   QStringLiteral("Release/dawai-core.exe")}) {
            const QString cand = QDir(dir).filePath(rel);
            if (QFileInfo::exists(cand)) { exe = cand; break; }
        }
    }
    if (exe.isEmpty() || !QFileInfo::exists(exe)) {
        error = "no se encontro dawai-core.exe para iniciar el daemon";
        return false;
    }
    if (pipeReachable(250)) {
        // Otro cliente/proceso ya tiene el pipe; no crear un segundo daemon.
        return true;
    }
    const QString tokenFile = defaultTokenFile();
    const QStringList args = {QStringLiteral("--pipe"), opts_.pipeName,
                              QStringLiteral("--token-file"), tokenFile};
    if (!QProcess::startDetached(exe, args)) {
        error = "no se pudo iniciar dawai-core.exe";
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(1000, opts_.connectTimeoutMs));
    while (std::chrono::steady_clock::now() < deadline) {
        if (QFileInfo::exists(tokenFile) && pipeReachable(200)) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    error = "timeout esperando el arranque de dawai-core";
    return false;
}

void IpcWorker::emitState(ConnectionState state, const QString& detail) {
    emit connectionStateChanged(static_cast<int>(state), detail);
}

void IpcWorker::emitTelemetryFromJson(const daw::json::Value& result) {
    if (!result.isObject()) return;
    const qint64 pos = iOf(result.find("positionTick"), 0);
    const double tempo = dOf(result.find("tempoBpm"), 120.0);
    const double peak = dOf(result.find("outputPeak"), 0.0);
    const bool audioReady = bOf(result.find("audioReady"), false);
    const bool playing = bOf(result.find("playing"), false);
    const int sr = static_cast<int>(iOf(result.find("engineSampleRate"), 0));
    const int ch = static_cast<int>(iOf(result.find("channels"), 0));
    const QString device = sOf(result.find("deviceName"));
    const QString aerr = sOf(result.find("audioError"));
    const bool positionKnown = sr > 0 || audioReady;
    audioReady_ = audioReady;
    deviceName_ = device;
    audioError_ = aerr;
    emit telemetryUpdated(pos, positionKnown, playing, tempo, peak, audioReady, sr, ch, device, aerr);
}

void IpcWorker::emitTelemetryNow() {
    if (!ready_ || shuttingDown_.load(std::memory_order_acquire)) return;
    daw::client::Reply r;
    if (!client_.telemetryGet(r)) {
        if (!client_.isConnected() && connected_) {
            connected_ = false;
            stopEventStream();
            emitState(ConnectionState::Reconnecting, QStringLiteral("conexion con daemon perdida"));
            scheduleReconnect(QStringLiteral("conexion perdida"));
        }
        return;
    }
    emitTelemetryFromJson(r.result);
    if (r.revision > lastRevision_) {
        lastRevision_ = r.revision;
        emit revisionChanged(lastRevision_);
    }
}

void IpcWorker::onTelemetryTick() {
    if (!ready_ || inFlight_ || shuttingDown_.load(std::memory_order_acquire)) return;
    emitTelemetryNow();
}

void IpcWorker::stopEventStream() {
    ++streamGeneration_;
    streamOpen_ = false;
    if (stream_) {
        stream_->stop();
        stream_.reset();
    }
}

bool IpcWorker::startEventStream(int64_t sinceSeq, std::string& errorCode, std::string& error) {
    stopEventStream();
    const quint64 gen = streamGeneration_;
    daw::client::EventStreamCallbacks cb;
    cb.onEvent = [this, gen](const daw::json::Value& ev) {
        QMetaObject::invokeMethod(this, [this, gen, ev]() { handleStreamEvent(gen, ev); }, Qt::QueuedConnection);
    };
    cb.onGap = [this, gen](const daw::json::Value& msg) {
        QMetaObject::invokeMethod(this, [this, gen, msg]() { handleStreamGap(gen, msg); }, Qt::QueuedConnection);
    };
    cb.onState = [this, gen](const std::string& state, const std::string& detail) {
        QMetaObject::invokeMethod(this, [this, gen, state, detail]() { handleStreamState(gen, state, detail); }, Qt::QueuedConnection);
    };
    std::vector<std::string> topics = {"*"}; // el cliente GUI necesita secuencia global continua
    auto stream = std::make_unique<daw::client::SessionEventStream>();
    std::string err, code;
    if (!stream->start(opts_.pipeName.toStdString(), daemonToken_, sessionId_, sessionToken_,
                       client_.resumeToken(), opts_.clientLabel.toStdString(),
                       sinceSeq, topics, std::move(cb), err, &code)) {
        errorCode = code.empty() ? "TRANSPORT_ERROR" : code;
        error = err;
        return false;
    }
    resumeToken_ = stream->resumeToken();
    stream_ = std::move(stream);
    streamOpen_ = true;
    return true;
}

void IpcWorker::handleStreamEvent(quint64 gen, const daw::json::Value& ev) {
    if (gen != streamGeneration_ || shuttingDown_.load(std::memory_order_acquire)) return;
    const int64_t seq = iOf(ev.find("seq"), 0);
    const int64_t rev = iOf(ev.find("revision"), 0);
    // lastEventSeq_ es el cursor exclusivo del stream de eventos: las
    // respuestas RPC pueden traer un eventSeq mas nuevo (p.ej. el ChangeSet
    // causado por la propia peticion) y no deben saltarse su entrega push.
    if (seq <= lastEventSeq_) return; // duplicado
    if (lastEventSeq_ > 0 && seq > lastEventSeq_ + 1) {
        emit resyncRequired(QStringLiteral("EVENT_SEQ_GAP"));
        doResync(QStringLiteral("EVENT_SEQ_GAP"));
        return;
    }
    lastEventSeq_ = seq;
    if (rev > lastRevision_) lastRevision_ = rev;
    emit eventSeqChanged(lastEventSeq_);
    emit revisionChanged(lastRevision_);
    const QString type = sOf(ev.find("type"));
    if (type == QStringLiteral("changeset")) {
        emit changeSetReceived(jsonToBytes(ev));
    }
    // Fase 2B.3: todos los eventos reales (command/session/permission/errors/...)
    // se reenvian a la capa de presentacion para AgentActivityController.
    emit eventReceived(jsonToBytes(ev));
}

void IpcWorker::handleStreamGap(quint64 gen, const daw::json::Value& msg) {
    if (gen != streamGeneration_ || shuttingDown_.load(std::memory_order_acquire)) return;
    const QString type = sOf(msg.find("type"));
    if (type == QStringLiteral("event.session_closed")) {
        stopEventStream();
        ready_ = false;
        connected_ = false;
        emitState(ConnectionState::SessionClosed, QStringLiteral("la sesion fue cerrada"));
        return;
    }
    const QString code = sOf(msg.find("code"), QStringLiteral("RESYNC_REQUIRED"));
    emit resyncRequired(code);
    doResync(code);
}

void IpcWorker::handleStreamState(quint64 gen, const std::string& state, const std::string& detail) {
    if (gen != streamGeneration_ || shuttingDown_.load(std::memory_order_acquire)) return;
    if (state == "disconnected") {
        if (streamOpen_) {
            emit resyncRequired(QStringLiteral("EVENT_STREAM_DISCONNECTED"));
            stopEventStream();
        }
        if (!suppressReconnect_ && connected_) {
            connected_ = false;
            ready_ = false;
            emitState(ConnectionState::Reconnecting, QStringLiteral("stream de eventos desconectado"));
            scheduleReconnect(QString::fromStdString(detail));
        }
    }
}

void IpcWorker::doResync(const QString& reason) {
    if (resyncing_ || shuttingDown_.load(std::memory_order_acquire) || !client_.isConnected()) return;
    resyncing_ = true;
    stopEventStream();
    daw::json::Value snap;
    std::string err;
    bool ok = client_.fetchSnapshot(snap, err, 3);
    if (!ok) {
        resyncing_ = false;
        connected_ = false;
        ready_ = false;
        emit resyncRequired(reason);
        emitState(ConnectionState::Reconnecting, QString::fromStdString(err));
        scheduleReconnect(QString::fromStdString(err));
        return;
    }
    lastRevision_ = iOf(snap.find("revision"), lastRevision_);
    lastEventSeq_ = iOf(snap.find("eventSeq"), lastEventSeq_);
    emit revisionChanged(lastRevision_);
    emit eventSeqChanged(lastEventSeq_);
    emit snapshotReceived(jsonToBytes(snap));
    std::string code, serr;
    if (!startEventStream(lastEventSeq_, code, serr)) {
        resyncing_ = false;
        connected_ = false;
        ready_ = false;
        emitState(ConnectionState::Reconnecting, QString::fromStdString(serr));
        scheduleReconnect(QString::fromStdString(serr));
        return;
    }
    resyncing_ = false;
    emitState(ConnectionState::Connected, QString());
}

void IpcWorker::scheduleReconnect(const QString& detail) {
    if (shuttingDown_.load(std::memory_order_acquire) || suppressReconnect_ || manualStop_ || !opts_.autoReconnect) return;
    if (reconnectScheduled_) return;
    reconnectScheduled_ = true;
    ++reconnectAttempt_;
    const int delay = std::min(2000, 250 * std::max(1, reconnectAttempt_));
    if (!reconnectTimer_) {
        reconnectTimer_ = new QTimer(this);
        reconnectTimer_->setSingleShot(true);
        connect(reconnectTimer_, &QTimer::timeout, this, &IpcWorker::onReconnectTimeout);
    }
    emitState(ConnectionState::Reconnecting, detail);
    reconnectTimer_->start(delay);
}

void IpcWorker::onReconnectTimeout() {
    reconnectScheduled_ = false;
    if (shuttingDown_.load(std::memory_order_acquire) || suppressReconnect_ || manualStop_) return;
    std::string code, err;
    if (connectAndSync(true, code, err)) {
        reconnectAttempt_ = 0;
    } else {
        const ConnectionState st = code == "AUTH_FAILED" ? ConnectionState::AuthError
            : (code == "SESSION_NOT_FOUND" || code == "SESSION_CLOSED") ? ConnectionState::SessionClosed
            : (code == "PROTOCOL_VERSION_UNSUPPORTED") ? ConnectionState::VersionIncompatible
            : ConnectionState::Reconnecting;
        if (st != ConnectionState::Reconnecting) {
            suppressReconnect_ = true;
            ready_ = false;
            emitState(st, QString::fromStdString(err));
        } else {
            scheduleReconnect(QString::fromStdString(err));
        }
    }
}

bool IpcWorker::connectAndSync(bool reconnectAttempt, std::string& errorCode, std::string& error) {
    errorCode.clear();
    error.clear();
    ready_ = false;
    if (!shuttingDown_.load(std::memory_order_acquire) && !reconnectAttempt)
        emitState(ConnectionState::Connecting, QString());
    else if (!shuttingDown_.load(std::memory_order_acquire))
        emitState(ConnectionState::Reconnecting, QString());

    if (!opts_.createSession) {
        if (resumeToken_.empty() && !opts_.resumeTokenFile.isEmpty()) {
            std::string rt, rerr;
            if (QFileInfo::exists(opts_.resumeTokenFile) && readTokenFile(opts_.resumeTokenFile, rt, rerr))
                resumeToken_ = rt;
        }
        if (opts_.sessionId.isEmpty() || sessionToken_.empty()) {
            if (sessionToken_.empty() && !opts_.sessionTokenFile.isEmpty()) {
                if (!readTokenFile(opts_.sessionTokenFile, sessionToken_, error)) {
                    errorCode = "AUTH_FAILED";
                    return false;
                }
            }
            if (sessionId_.empty()) sessionId_ = opts_.sessionId.toStdString();
            if (sessionId_.empty() || sessionToken_.empty()) {
                errorCode = "SESSION_NOT_FOUND";
                error = "faltan sessionId o sessionToken para adjuntar";
                return false;
            }
        }
    }

    const QString tokenFile = defaultTokenFile();
    if (daemonToken_.empty()) {
        if (!readTokenFile(tokenFile, daemonToken_, error)) {
            if (opts_.autoStartDaemon && !pipeReachable(250)) {
                std::string derr;
                if (!startDaemonProcess(derr)) { errorCode = "DAEMON_UNAVAILABLE"; error = derr; return false; }
                if (!readTokenFile(tokenFile, daemonToken_, error)) { errorCode = "AUTH_FAILED"; return false; }
            } else {
                errorCode = "AUTH_FAILED";
                return false;
            }
        }
    }

    const uint32_t timeoutMs = static_cast<uint32_t>(std::max(500, opts_.connectTimeoutMs));
    if (!client_.connect(opts_.pipeName.toStdString(), daemonToken_, opts_.clientLabel.toStdString(), error, timeoutMs)) {
        if (opts_.autoStartDaemon && !reconnectAttempt && !pipeReachable(250)) {
            std::string derr;
            if (!startDaemonProcess(derr)) { errorCode = "DAEMON_UNAVAILABLE"; error = derr; return false; }
            if (!readTokenFile(tokenFile, daemonToken_, error)) { errorCode = "AUTH_FAILED"; return false; }
            if (!client_.connect(opts_.pipeName.toStdString(), daemonToken_, opts_.clientLabel.toStdString(), error, timeoutMs)) {
                errorCode = error.find("AUTH_FAILED") != std::string::npos ? "AUTH_FAILED" : "DAEMON_UNAVAILABLE";
                return false;
            }
        } else {
            if (error.find("AUTH_FAILED") != std::string::npos) errorCode = "AUTH_FAILED";
            else if (error.find("PROTOCOL_VERSION_UNSUPPORTED") != std::string::npos) errorCode = "PROTOCOL_VERSION_UNSUPPORTED";
            else errorCode = "DAEMON_UNAVAILABLE";
            return false;
        }
    }

    // Negotiate 2B.2 capabilities; clients of older daemons get a clear error.
    const auto caps = client_.capabilities();
    const bool hasSnapshot = std::find(caps.begin(), caps.end(), "snapshot.v1") != caps.end();
    const bool hasSubs = std::find(caps.begin(), caps.end(), "subscriptions.v1") != caps.end();
    const bool hasChanges = std::find(caps.begin(), caps.end(), "changesets.v1") != caps.end();
    if (!hasSnapshot || !hasSubs || !hasChanges) {
        errorCode = "PROTOCOL_VERSION_UNSUPPORTED";
        error = "el daemon no soporta capacidades de sincronizacion 2B.2";
        client_.disconnect();
        return false;
    }

    daw::client::Reply ar;
    if (opts_.createSession && sessionId_.empty()) {
        if (!client_.createSession(opts_.sessionName.toStdString(), opts_.audio, ar)) {
            errorCode = ar.error.code.empty() ? "SESSION_ERROR" : ar.error.code;
            error = ar.error.message;
            return false;
        }
        sessionId_ = client_.sessionId();
        sessionToken_ = client_.sessionToken();
        resumeToken_ = client_.resumeToken();
        opts_.createSession = false; // futuras reconexiones adjuntan esta sesion
        std::string werr;
        if (!writeTokenFile(opts_.sessionTokenFile, sessionToken_, werr)) {
            errorCode = "IO_ERROR"; error = werr; return false;
        }
        if (!writeTokenFile(opts_.resumeTokenFile, resumeToken_, werr)) {
            errorCode = "IO_ERROR"; error = werr; return false;
        }
    } else {
        if (!client_.attachSession(sessionId_, sessionToken_, opts_.clientLabel.toStdString(), ar, resumeToken_)) {
            errorCode = ar.error.code.empty() ? "AUTH_FAILED" : ar.error.code;
            error = ar.error.message;
            client_.disconnect();
            return false;
        }
        if (!opts_.expectedProfile.isEmpty() && client_.profile() != opts_.expectedProfile.toStdString()) {
            errorCode = "AUTH_FAILED";
            error = "el perfil de la sesion no coincide con el esperado";
            client_.disconnect();
            return false;
        }
        resumeToken_ = client_.resumeToken();
        if (!opts_.resumeTokenFile.isEmpty()) {
            std::string werr;
            writeTokenFile(opts_.resumeTokenFile, resumeToken_, werr);
        }
    }
    if (ar.revision > lastRevision_) lastRevision_ = ar.revision;

    // Coherent snapshot + event subscription cursor.
    daw::json::Value snap;
    if (!client_.fetchSnapshot(snap, error, 3)) {
        errorCode = error.find("RESYNC_RETRY") != std::string::npos ? "RESYNC_RETRY" : "TRANSPORT_ERROR";
        client_.disconnect();
        return false;
    }
    lastRevision_ = iOf(snap.find("revision"), lastRevision_);
    lastEventSeq_ = iOf(snap.find("eventSeq"), lastEventSeq_);
    emit revisionChanged(lastRevision_);
    emit eventSeqChanged(lastEventSeq_);
    emit snapshotReceived(jsonToBytes(snap));

    // Telemetry/audio status snapshot.
    daw::client::Reply tel;
    if (client_.telemetryGet(tel) && tel.ok) emitTelemetryFromJson(tel.result);

    for (int attempt = 0; attempt < 3; ++attempt) {
        std::string scode, serr;
        if (startEventStream(lastEventSeq_, scode, serr)) break;
        if (scode == "RESYNC_REQUIRED") {
            daw::json::Value snap2;
            std::string ferr;
            if (!client_.fetchSnapshot(snap2, ferr, 3)) {
                errorCode = "TRANSPORT_ERROR"; error = ferr; client_.disconnect(); return false;
            }
            lastRevision_ = iOf(snap2.find("revision"), lastRevision_);
            lastEventSeq_ = iOf(snap2.find("eventSeq"), lastEventSeq_);
            emit revisionChanged(lastRevision_);
            emit eventSeqChanged(lastEventSeq_);
            emit snapshotReceived(jsonToBytes(snap2));
            continue;
        }
        errorCode = scode.empty() ? "TRANSPORT_ERROR" : scode;
        error = serr;
        client_.disconnect();
        return false;
    }
    if (!streamOpen_) {
        errorCode = "TRANSPORT_ERROR";
        error = "no se pudo abrir el stream de eventos";
        client_.disconnect();
        return false;
    }
    ready_ = true;
    connected_ = true;
    initializedEmitted_ = true;
    refreshClients();
    emit initialized(audioReady_, deviceName_, audioError_);
    emit sessionInfoChanged(QString::fromStdString(sessionId_), QString::fromStdString(client_.profile()),
                            QString::fromStdString(client_.actor()));
    emitState(ConnectionState::Connected, QString());
    return true;
}

void IpcWorker::initialize() {
    shuttingDown_.store(false, std::memory_order_release);
    if (!telemetryTimer_) {
        telemetryTimer_ = new QTimer(this);
        telemetryTimer_->setTimerType(Qt::CoarseTimer);
        connect(telemetryTimer_, &QTimer::timeout, this, &IpcWorker::onTelemetryTick);
    }
    telemetryTimer_->start(std::max(10, opts_.telemetryIntervalMs));
    if (!clientsTimer_) {
        clientsTimer_ = new QTimer(this);
        clientsTimer_->setTimerType(Qt::CoarseTimer);
        connect(clientsTimer_, &QTimer::timeout, this, &IpcWorker::refreshClients);
    }
    clientsTimer_->start(1000);
    std::string code, err;
    if (!connectAndSync(false, code, err)) {
        const ConnectionState st = code == "AUTH_FAILED" ? ConnectionState::AuthError
            : (code == "SESSION_NOT_FOUND" || code == "SESSION_CLOSED") ? ConnectionState::SessionClosed
            : (code == "PROTOCOL_VERSION_UNSUPPORTED") ? ConnectionState::VersionIncompatible
            : (code == "DAEMON_UNAVAILABLE") ? ConnectionState::DaemonUnavailable
            : ConnectionState::Error;
        ready_ = false;
        emitState(st, QString::fromStdString(err));
    }
}

void IpcWorker::shutdown() {
    shuttingDown_.store(true, std::memory_order_release);
    manualStop_ = true;
    if (telemetryTimer_) telemetryTimer_->stop();
    if (reconnectTimer_) reconnectTimer_->stop();
    if (clientsTimer_) clientsTimer_->stop();
    stopEventStream();
    client_.disconnect();
    emitState(ConnectionState::Disconnected, QStringLiteral("cliente desconectado (sesion del daemon conservada)"));
    if (QThread* th = QThread::currentThread()) th->quit();
}

void IpcWorker::sendRequest(const TransportRequest& request) {
    daw::ui::BridgeReply reply;
    reply.id = request.id;
    reply.notifyOnError = request.notifyOnError;
    auto fail = [&](const std::string& code, const std::string& msg, const std::string& field = "") {
        reply.ok = false;
        reply.errorCode = QString::fromStdString(code);
        reply.errorMessage = QString::fromStdString(msg);
        reply.errorField = QString::fromStdString(field);
        reply.revision = lastRevision_;
        reply.stateVersion = lastRevision_;
        reply.eventSeq = lastEventSeq_;
        emit replyReady(reply);
    };
    if (shuttingDown_.load(std::memory_order_acquire)) {
        fail("TRANSPORT_ERROR", "transporte IPC cerrado");
        return;
    }
    if (request.token && request.token->cancelled.load(std::memory_order_acquire)) {
        reply.cancelled = true;
        fail("CANCELLED", "solicitud cancelada por el cliente");
        return;
    }
    if (!ready_ || !connected_ || !client_.isConnected()) {
        fail("TRANSPORT_ERROR", "sin conexion activa con el daemon");
        return;
    }
    daw::json::Value params = daw::json::Value::object();
    std::string perr;
    if (!daw::ipc::parseJsonUtf8(std::string(request.paramsJson.constData(), static_cast<size_t>(request.paramsJson.size())), params, perr)) {
        fail("PARSE_ERROR", "params JSON invalido: " + perr);
        return;
    }
    if (!request.grantDirectory.trimmed().isEmpty()) {
        daw::client::Reply gr;
        if (!client_.grantPath(request.grantDirectory.toStdString(), 0, gr)) {
            fail(gr.error.code.empty() ? "PERMISSION_DENIED" : gr.error.code,
                 gr.error.message.empty() ? "no se pudo conceder el directorio" : gr.error.message,
                 gr.error.field);
            return;
        }
    }
    daw::client::RequestOptions co;
    if (request.expectedRevision.has_value()) co.expectedRevision = static_cast<int64_t>(*request.expectedRevision);
    co.opId = request.opId.toStdString();
    co.simulate = request.simulate;
    std::string command = request.command.toStdString();
    const bool mutating = daw::core::commandIsMutating(daw::core::allCommandSpecs(), command, params);
    inFlight_ = true;
    abortForTimeout_.store(false, std::memory_order_release);
    emit requestStarted(request.id);
    daw::client::Reply r;
    bool ok = client_.request(command, params, co, r);
    inFlight_ = false;
    emit requestFinished(request.id);
    if (r.revision > lastRevision_) lastRevision_ = r.revision;
    emit revisionChanged(lastRevision_);
    // eventSeq del reply se propaga a la UI via BridgeReply; el cursor del
    // stream solo avanza con eventos recibidos por el stream.

    reply.ok = r.ok;
    reply.revision = r.revision;
    reply.stateVersion = r.stateVersion;
    reply.eventSeq = r.eventSeq;
    reply.idempotentReplay = r.idempotentReplay;
    if (r.ok) {
        reply.resultJson = jsonToBytes(r.result);
    } else {
        reply.errorCode = QString::fromStdString(r.error.code);
        reply.errorMessage = QString::fromStdString(r.error.message);
        reply.errorField = QString::fromStdString(r.error.field);
        daw::json::Value det = r.error.details;
        if (r.failedIndex >= 0) {
            if (!det.isObject()) det = daw::json::Value::object();
            det.set("failedIndex", daw::json::Value::integer(r.failedIndex));
        }
        if (!det.isNull()) reply.errorDetailsJson = QString::fromStdString(daw::json::stringify(det));
    }
    const bool wasTimeout = abortForTimeout_.exchange(false, std::memory_order_acq_rel);
    const bool transportFailure = !r.ok && (r.error.code == "TRANSPORT_ERROR" || r.error.code == "PROTOCOL_ERROR");
    if (!ok && transportFailure) {
        if (mutating && !request.simulate) {
            reply.errorCode = QStringLiteral("OUTCOME_UNKNOWN");
            reply.errorMessage = wasTimeout
                ? QStringLiteral("timeout IPC: el resultado de la mutacion es desconocido; verifique el estado antes de reintentar")
                : QStringLiteral("conexion perdida durante la mutacion: resultado desconocido; verifique el estado antes de reintentar");
        } else if (wasTimeout) {
            reply.errorCode = QStringLiteral("TIMEOUT");
            reply.errorMessage = QStringLiteral("timeout esperando respuesta del daemon");
        }
        connected_ = false;
        ready_ = false;
        stopEventStream();
        if (!suppressReconnect_) {
            emitState(ConnectionState::Reconnecting, QStringLiteral("conexion con daemon perdida"));
            scheduleReconnect(QString::fromStdString(r.error.message));
        }
    }
    emit replyReady(reply);
}

void IpcWorker::grantDirectory(const QString& directory) {
    if (!ready_ || directory.trimmed().isEmpty()) return;
    daw::client::Reply r;
    if (!client_.grantPath(directory.trimmed().toStdString(), 0, r)) {
        emit actionFinished(QStringLiteral("grant_path"), false, QString::fromStdString(r.error.code),
                            QString::fromStdString(r.error.message));
    } else {
        emit actionFinished(QStringLiteral("grant_path"), true, QString(), QString());
    }
}

void IpcWorker::reconnect() {
    if (shuttingDown_.load(std::memory_order_acquire)) return;
    suppressReconnect_ = false;
    manualStop_ = false;
    reconnectScheduled_ = false;
    reconnectAttempt_ = 0;
    stopEventStream();
    client_.disconnect();
    connected_ = false;
    ready_ = false;
    if (reconnectTimer_) reconnectTimer_->stop();
    std::string code, err;
    if (connectAndSync(false, code, err)) return;
    const ConnectionState st = code == "AUTH_FAILED" ? ConnectionState::AuthError
        : (code == "SESSION_NOT_FOUND" || code == "SESSION_CLOSED") ? ConnectionState::SessionClosed
        : (code == "PROTOCOL_VERSION_UNSUPPORTED") ? ConnectionState::VersionIncompatible
        : (code == "DAEMON_UNAVAILABLE") ? ConnectionState::DaemonUnavailable
        : ConnectionState::Error;
    emitState(st, QString::fromStdString(err));
}

void IpcWorker::closeSession() {
    if (shuttingDown_.load(std::memory_order_acquire)) return;
    if (!client_.isConnected()) {
        emit actionFinished(QStringLiteral("close_session"), false, QStringLiteral("TRANSPORT_ERROR"),
                            QStringLiteral("sin conexion al daemon"));
        return;
    }
    stopEventStream();
    daw::client::Reply r;
    const bool ok = client_.closeSession(r);
    emit actionFinished(QStringLiteral("close_session"), ok, QString::fromStdString(r.error.code),
                        QString::fromStdString(r.error.message));
    if (ok) {
        ready_ = false;
        connected_ = false;
        suppressReconnect_ = true;
        emitState(ConnectionState::SessionClosed, QStringLiteral("sesion cerrada por el usuario"));
    } else {
        emitState(ConnectionState::Error, QString::fromStdString(r.error.message));
    }
}

void IpcWorker::shutdownDaemon() {
    if (shuttingDown_.load(std::memory_order_acquire)) return;
    if (!client_.isConnected()) {
        emit actionFinished(QStringLiteral("shutdown_daemon"), false, QStringLiteral("TRANSPORT_ERROR"),
                            QStringLiteral("sin conexion al daemon"));
        return;
    }
    stopEventStream();
    daw::client::Reply r;
    const bool ok = client_.shutdownDaemon(r);
    emit actionFinished(QStringLiteral("shutdown_daemon"), ok, QString::fromStdString(r.error.code),
                        QString::fromStdString(r.error.message));
    if (ok) {
        ready_ = false;
        connected_ = false;
        suppressReconnect_ = true;
        client_.disconnect();
        emitState(ConnectionState::Disconnected, QStringLiteral("daemon apagado"));
    } else {
        emitState(connected_ ? ConnectionState::Connected : ConnectionState::Error,
                  QString::fromStdString(r.error.message));
    }
}

void IpcWorker::requestResync() {
    if (!ready_ || !client_.isConnected()) return;
    doResync(QStringLiteral("CLIENT_REQUESTED_RESYNC"));
}

void IpcWorker::querySessions(const QString& sessionTokenFile) {
    if (!client_.isConnected()) {
        daw::json::Value err = daw::json::Value::object();
        err.set("error", daw::json::Value::str("sin conexion al daemon"));
        emit authorizedSessionsReceived(jsonToBytes(err));
        return;
    }
    std::vector<std::string> tokens;
    if (!sessionTokenFile.isEmpty()) {
        std::string tok, err;
        if (readTokenFile(sessionTokenFile, tok, err)) tokens.push_back(tok);
    }
    if (!sessionToken_.empty()) tokens.push_back(sessionToken_);
    daw::client::Reply r;
    if (client_.listSessions(tokens, r) && r.ok) {
        emit authorizedSessionsReceived(jsonToBytes(r.result));
    } else {
        daw::json::Value err = daw::json::Value::object();
        err.set("error", daw::json::Value::str(r.error.code + ": " + r.error.message));
        emit authorizedSessionsReceived(jsonToBytes(err));
    }
}

void IpcWorker::abortTransportThreadSafe() {
    abortForTimeout_.store(true, std::memory_order_release);
    client_.abortTransport();
}

void IpcWorker::refreshClients() {
    if (shuttingDown_.load(std::memory_order_acquire) || !client_.isConnected()) return;
    if (sessionId_.empty()) return;
    daw::client::Reply r;
    if (!client_.sessionClients(r) || !r.ok) return;
    const std::string s = daw::json::stringify(r.result);
    if (s == lastClientsJson_) return;
    lastClientsJson_ = s;
    QByteArray bytes(s.data(), static_cast<int>(s.size()));
    emit sessionClientsReceived(bytes);
}

void IpcWorker::requestHistory(int limit) {
    if (shuttingDown_.load(std::memory_order_acquire) || !client_.isConnected()) return;
    if (sessionId_.empty()) return;
    const int lim = std::max(1, std::min(200, limit));
    daw::client::Reply first;
    if (!client_.pollEvents(0, 1, first) || !first.ok) return;
    auto iOfLocal = [](const daw::json::Value* v, int64_t def) -> int64_t {
        return (v && v->isNumber()) ? v->asInt() : def;
    };
    const int64_t lastSeq = iOfLocal(first.result.find("lastSeq"), 0);
    const int64_t firstAvail = iOfLocal(first.result.find("firstAvailableSeq"), 1);
    int64_t since = std::max<int64_t>(0, lastSeq - lim);
    if (firstAvail > 1) since = std::max<int64_t>(since, firstAvail - 1);
    daw::client::Reply r;
    if (!client_.pollEvents(since, static_cast<size_t>(lim), r) || !r.ok) return;
    emit eventHistoryReceived(jsonToBytes(r.result));
}

// ------------------------- IpcTransport (hilo GUI) -------------------------

IpcTransport::IpcTransport(QObject* parent)
    : CommandTransport(parent) {
    qRegisterMetaType<BridgeReply>("daw::ui::BridgeReply");
}

IpcTransport::~IpcTransport() { stop(); }

void IpcTransport::startConnected(const DaemonConnectionOptions& options) {
    if (m_started) return;
    m_started = true;
    m_closing = false;
    m_ready = false;
    m_audioReady = false;
    m_audioError.clear();
    m_deviceName.clear();
    m_revision = 0;
    m_eventSeq = 0;
    m_timeoutMs = std::max(500, options.requestTimeoutMs);
    m_currentRequestId = 0;
    m_requestTimer = new QTimer(this);
    m_requestTimer->setSingleShot(true);
    connect(m_requestTimer, &QTimer::timeout, this, &IpcTransport::onRequestTimeout);

    m_worker = new IpcWorker(options);
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::started, m_worker, [w = m_worker]() { w->initialize(); });
    connect(m_worker, &IpcWorker::initialized, this, &IpcTransport::onWorkerInitialized, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::replyReady, this, &CommandTransport::replyReady, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::telemetryUpdated, this, &IpcTransport::onWorkerTelemetry, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::changeSetReceived, this, &CommandTransport::changeSetReceived, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::snapshotReceived, this, &CommandTransport::snapshotReceived, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::revisionChanged, this, &IpcTransport::onWorkerRevision, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::eventSeqChanged, this, &IpcTransport::onWorkerEventSeq, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::connectionStateChanged, this, &IpcTransport::onWorkerState, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::resyncRequired, this, &CommandTransport::resyncRequired, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::sessionInfoChanged, this, &CommandTransport::sessionInfoChanged, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::authorizedSessionsReceived, this, &CommandTransport::authorizedSessionsReceived, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::actionFinished, this, &CommandTransport::actionFinished, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::eventReceived, this, &CommandTransport::eventReceived, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::sessionClientsReceived, this, &CommandTransport::sessionClientsReceived, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::eventHistoryReceived, this, &CommandTransport::eventHistoryReceived, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::requestStarted, this, &IpcTransport::onRequestStarted, Qt::QueuedConnection);
    connect(m_worker, &IpcWorker::requestFinished, this, &IpcTransport::onRequestFinished, Qt::QueuedConnection);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread.start();
}

void IpcTransport::stop() {
    if (!m_started) return;
    if (m_closing && !m_thread.isRunning()) return;
    m_closing = true;
    if (m_requestTimer) m_requestTimer->stop();
    if (m_thread.isRunning()) {
        if (m_worker) {
            IpcWorker* w = m_worker;
            w->abortTransportThreadSafe();
            QMetaObject::invokeMethod(w, [w]() { w->shutdown(); }, Qt::QueuedConnection);
        }
        m_thread.wait(8000);
        if (m_thread.isRunning()) {
            m_thread.quit();
            m_thread.wait(2000);
        }
    }
    m_worker = nullptr;
    m_started = false;
    m_ready = false;
}

void IpcTransport::send(const TransportRequest& request) {
    if (!m_worker || !m_started) return;
    IpcWorker* w = m_worker;
    QMetaObject::invokeMethod(w, [w, request]() { w->sendRequest(request); }, Qt::QueuedConnection);
}

void IpcTransport::grantDirectory(const QString& directory) {
    if (!m_worker || !m_started) return;
    IpcWorker* w = m_worker;
    QMetaObject::invokeMethod(w, [w, directory]() { w->grantDirectory(directory); }, Qt::QueuedConnection);
}

void IpcTransport::reconnect() {
    if (!m_worker || !m_started) return;
    IpcWorker* w = m_worker;
    QMetaObject::invokeMethod(w, [w]() { w->reconnect(); }, Qt::QueuedConnection);
}

void IpcTransport::closeSession() {
    if (!m_worker || !m_started) return;
    IpcWorker* w = m_worker;
    QMetaObject::invokeMethod(w, [w]() { w->closeSession(); }, Qt::QueuedConnection);
}

void IpcTransport::shutdownDaemon() {
    if (!m_worker || !m_started) return;
    IpcWorker* w = m_worker;
    QMetaObject::invokeMethod(w, [w]() { w->shutdownDaemon(); }, Qt::QueuedConnection);
}

void IpcTransport::requestResync() {
    if (!m_worker || !m_started) return;
    IpcWorker* w = m_worker;
    QMetaObject::invokeMethod(w, [w]() { w->requestResync(); }, Qt::QueuedConnection);
}

void IpcTransport::querySessions(const QString& sessionTokenFile) {
    if (!m_worker || !m_started) return;
    IpcWorker* w = m_worker;
    QMetaObject::invokeMethod(w, [w, sessionTokenFile]() { w->querySessions(sessionTokenFile); }, Qt::QueuedConnection);
}

void IpcTransport::requestSessionClients() {
    if (!m_worker || !m_started) return;
    IpcWorker* w = m_worker;
    QMetaObject::invokeMethod(w, [w]() { w->refreshClients(); }, Qt::QueuedConnection);
}

void IpcTransport::requestEventHistory(int limit) {
    if (!m_worker || !m_started) return;
    IpcWorker* w = m_worker;
    QMetaObject::invokeMethod(w, [w, limit]() { w->requestHistory(limit); }, Qt::QueuedConnection);
}

void IpcTransport::onWorkerInitialized(bool audioReady, const QString& deviceName, const QString& audioError) {
    if (m_closing) return;
    m_audioReady = audioReady;
    m_deviceName = deviceName;
    m_audioError = audioError;
    m_ready = true;
    emit initialized(audioReady, deviceName, audioError);
}

void IpcTransport::onWorkerTelemetry(qint64 positionTicks, bool positionKnown, bool playing, double tempoBpm,
                                     double outputPeak, bool audioReady, int sampleRate, int channels,
                                     const QString& deviceName, const QString& audioError) {
    m_audioReady = audioReady;
    m_deviceName = deviceName;
    m_audioError = audioError;
    emit telemetryUpdated(positionTicks, positionKnown, playing, tempoBpm, outputPeak, audioReady,
                          sampleRate, channels, deviceName, audioError);
}

void IpcTransport::onWorkerState(int state, const QString& detail) {
    m_connectionState = state;
    m_ready = (state == static_cast<int>(ConnectionState::Connected));
    emit connectionStateChanged(state, detail);
}

void IpcTransport::onWorkerRevision(qint64 revision) {
    if (revision == m_revision) return;
    m_revision = revision;
    emit revisionChanged(m_revision);
}

void IpcTransport::onWorkerEventSeq(qint64 eventSeq) {
    if (eventSeq == m_eventSeq) return;
    m_eventSeq = eventSeq;
    emit eventSeqChanged(m_eventSeq);
}

void IpcTransport::onRequestStarted(quint64 id) {
    m_currentRequestId = id;
    if (m_requestTimer) m_requestTimer->start(m_timeoutMs);
}

void IpcTransport::onRequestFinished(quint64 id) {
    if (m_currentRequestId == id) {
        m_currentRequestId = 0;
        if (m_requestTimer) m_requestTimer->stop();
    }
}

void IpcTransport::onRequestTimeout() {
    if (!m_currentRequestId || !m_worker) return;
    // Unblock the worker thread's synchronous IPC call; the worker will emit
    // a structured TIMEOUT/OUTCOME_UNKNOWN reply and schedule reconnection.
    m_worker->abortTransportThreadSafe();
}

} // namespace daw::ui
