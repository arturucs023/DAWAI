#pragma once
// TransportController (hilo GUI): propiedades reactivas de transporte y
// acciones reales sobre el Dispatcher (transport.play/stop/set_position/
// transport.set_tempo). No llama directamente a WasapiEngine.
#include <QObject>
#include <QString>

#include "ui/bridge/DispatcherClient.hpp"

namespace daw::ui {

class MeterBridge;

class TransportController : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(qint64 positionTicks READ positionTicks NOTIFY positionChanged)
    Q_PROPERTY(double tempoBpm READ tempoBpm NOTIFY tempoChanged)
    Q_PROPERTY(double outputPeak READ outputPeak NOTIFY meterChanged)
    Q_PROPERTY(double outputPeakDb READ outputPeakDb NOTIFY meterChanged)
    Q_PROPERTY(double peakHoldDb READ peakHoldDb NOTIFY meterChanged)
    Q_PROPERTY(bool audioReady READ audioReady NOTIFY audioStatusChanged)
    Q_PROPERTY(QString audioError READ audioError NOTIFY audioStatusChanged)
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY audioStatusChanged)
    Q_PROPERTY(int sampleRate READ sampleRate NOTIFY audioStatusChanged)
    Q_PROPERTY(MeterBridge* meter READ meter CONSTANT)

public:
    TransportController(DispatcherClient* client, MeterBridge* meter, QObject* parent = nullptr);

    MeterBridge* meter() const { return m_meter; }
    bool playing() const;
    qint64 positionTicks() const;
    double tempoBpm() const;
    double outputPeak() const;
    double outputPeakDb() const;
    double peakHoldDb() const;
    bool audioReady() const;
    QString audioError() const;
    QString deviceName() const;
    int sampleRate() const;

public slots:
    void play();
    void stop();
    void togglePlay();
    void seekTick(qint64 tick);
    void setTempo(double bpm);
    void refreshState();

signals:
    void playingChanged();
    void positionChanged();
    void tempoChanged();
    void meterChanged();
    void audioStatusChanged();
    void actionFailed(const QString& code, const QString& message);

private:
    static daw::json::Value obj();

    DispatcherClient* m_client = nullptr;
    MeterBridge* m_meter = nullptr;
    int m_sampleRate = 0;
};

} // namespace daw::ui
