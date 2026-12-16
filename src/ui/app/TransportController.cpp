#include "ui/app/TransportController.hpp"

#include <QPointer>

#include "json/Json.hpp"
#include "ui/app/MeterBridge.hpp"

namespace daw::ui {
namespace {

double dOf(const daw::json::Value* v, double def = 0.0) {
    return (v && v->isNumber()) ? v->asDouble() : def;
}
qint64 iOf(const daw::json::Value* v, qint64 def = 0) {
    return (v && v->isNumber()) ? v->asInt() : def;
}
bool bOf(const daw::json::Value* v, bool def = false) {
    return (v && v->isBool()) ? v->asBool() : def;
}

} // namespace

TransportController::TransportController(DispatcherClient* client, MeterBridge* meter, QObject* parent)
    : QObject(parent)
    , m_client(client)
    , m_meter(meter) {
    Q_ASSERT(m_client);
    Q_ASSERT(m_meter);
    connect(m_client, &DispatcherClient::telemetryUpdated, this,
            [this](qint64 positionTicks, bool positionKnown, bool playing, double tempoBpm, double outputPeak,
                   bool /*audioReady*/, int /*sampleRate*/, int /*channels*/, QString /*deviceName*/,
                   QString /*audioError*/) {
                m_meter->setTelemetry(positionTicks, positionKnown, playing, tempoBpm, outputPeak, false, 0, 0,
                                      QString(), QString());
            });
    connect(m_meter, &MeterBridge::playingChanged, this, &TransportController::playingChanged);
    connect(m_meter, &MeterBridge::positionChanged, this, &TransportController::positionChanged);
    connect(m_meter, &MeterBridge::tempoChanged, this, &TransportController::tempoChanged);
    connect(m_meter, &MeterBridge::meterChanged, this, &TransportController::meterChanged);
    connect(m_client, &DispatcherClient::audioStatusChanged, this, &TransportController::audioStatusChanged);
    connect(m_client, &DispatcherClient::readyChanged, this, [this]() {
        if (m_client->ready()) refreshState();
    });
}

bool TransportController::playing() const { return m_meter ? m_meter->playing() : false; }
qint64 TransportController::positionTicks() const { return m_meter ? m_meter->positionTicks() : 0; }
double TransportController::tempoBpm() const { return m_meter ? m_meter->tempoBpm() : 120.0; }
double TransportController::outputPeak() const { return m_meter ? m_meter->outputPeak() : 0.0; }
double TransportController::outputPeakDb() const { return m_meter ? m_meter->outputPeakDb() : -100.0; }
double TransportController::peakHoldDb() const { return m_meter ? m_meter->peakHoldDb() : -100.0; }
bool TransportController::audioReady() const { return m_client && m_client->audioReady(); }
QString TransportController::audioError() const { return m_client ? m_client->audioError() : QString(); }
QString TransportController::deviceName() const { return m_client ? m_client->deviceName() : QString(); }
int TransportController::sampleRate() const { return m_sampleRate; }

daw::json::Value TransportController::obj() { return daw::json::Value::object(); }

void TransportController::play() {
    RequestOptions opts;
    opts.priority = RequestPriority::Interactive;
    QPointer<TransportController> self(this);
    m_client->request(QStringLiteral("transport.play"), obj(), opts, [this, self](const BridgeReply& reply) {
        if (!self) return;
        if (!reply.ok) emit actionFailed(reply.errorCode, reply.errorMessage);
        refreshState();
    });
}

void TransportController::stop() {
    RequestOptions opts;
    opts.priority = RequestPriority::Interactive;
    QPointer<TransportController> self(this);
    m_client->request(QStringLiteral("transport.stop"), obj(), opts, [this, self](const BridgeReply& reply) {
        if (!self) return;
        if (!reply.ok) emit actionFailed(reply.errorCode, reply.errorMessage);
        refreshState();
    });
}

void TransportController::togglePlay() {
    if (playing()) stop();
    else play();
}

void TransportController::seekTick(qint64 tick) {
    daw::json::Value params = obj();
    params.set("tick", daw::json::Value::integer(std::max<qint64>(0, tick)));
    RequestOptions opts;
    opts.priority = RequestPriority::Interactive;
    opts.coalesceKey = QStringLiteral("transport:seek");
    QPointer<TransportController> self(this);
    m_client->request(QStringLiteral("transport.set_position"), params, opts, [this, self](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        auto parsed = daw::json::parse(std::string(reply.resultJson.constData(), static_cast<size_t>(reply.resultJson.size())));
        if (parsed.value) {
            const qint64 pos = iOf(parsed.value->find("positionTick"));
            m_meter->setLogicalPosition(pos);
        }
    });
}

void TransportController::setTempo(double bpm) {
    bpm = std::max(20.0, std::min(300.0, bpm));
    daw::json::Value params = obj();
    params.set("bpm", daw::json::Value::number(bpm));
    RequestOptions opts;
    opts.priority = RequestPriority::Interactive;
    opts.coalesceKey = QStringLiteral("transport:tempo");
    QPointer<TransportController> self(this);
    m_client->request(QStringLiteral("transport.set_tempo"), params, opts, [this, self](const BridgeReply& reply) {
        if (!self) return;
        if (!reply.ok) emit actionFailed(reply.errorCode, reply.errorMessage);
        refreshState();
    });
}

void TransportController::refreshState() {
    RequestOptions opts;
    opts.priority = RequestPriority::Background;
    opts.coalesceKey = QStringLiteral("transport:get");
    opts.notifyOnError = false;
    QPointer<TransportController> self(this);
    m_client->requestObject(QStringLiteral("transport.get"), opts, [this, self](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        auto parsed = daw::json::parse(std::string(reply.resultJson.constData(), static_cast<size_t>(reply.resultJson.size())));
        if (!parsed.value) return;
        const auto& j = *parsed.value;
        m_meter->applyTransportSnapshot(bOf(j.find("playing")), iOf(j.find("positionTick")),
                                        dOf(j.find("tempoBpm"), 120.0),
                                        static_cast<int>(iOf(j.find("sampleRate"), 0)));
        const int sr = static_cast<int>(iOf(j.find("sampleRate"), 0));
        if (m_sampleRate != sr) {
            m_sampleRate = sr;
            emit audioStatusChanged();
        }
    });
}

} // namespace daw::ui
