#pragma once
// MeterBridge (hilo GUI): recibe la telemetria (30 Hz aprox.) que ControlWorker
// publica desde atomicos del WasapiEngine y aplica caida 12 dB/s + peak-hold
// 800 ms. QML no toca el motor ni crea bindings por segmento de medidor.
#include <QElapsedTimer>
#include <QObject>
#include <QString>

namespace daw::ui {

class MeterBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(double outputPeak READ outputPeak NOTIFY meterChanged)
    Q_PROPERTY(double outputPeakDb READ outputPeakDb NOTIFY meterChanged)
    Q_PROPERTY(double peakHoldDb READ peakHoldDb NOTIFY meterChanged)
    Q_PROPERTY(qint64 positionTicks READ positionTicks NOTIFY positionChanged)
    Q_PROPERTY(bool positionKnown READ positionKnown NOTIFY positionChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(double tempoBpm READ tempoBpm NOTIFY tempoChanged)

public:
    explicit MeterBridge(QObject* parent = nullptr);

    double outputPeak() const { return m_outputPeak; }
    double outputPeakDb() const { return m_displayDb; }
    double peakHoldDb() const { return m_holdDb; }
    qint64 positionTicks() const { return m_positionTicks; }
    bool positionKnown() const { return m_positionKnown; }
    bool playing() const { return m_playing; }
    double tempoBpm() const { return m_tempoBpm; }

public slots:
    void setTelemetry(qint64 positionTicks, bool positionKnown, bool playing, double tempoBpm,
                      double outputPeak, bool audioReady, int sampleRate, int channels,
                      const QString& deviceName, const QString& audioError);
    // Estado coherente obtenido de una respuesta de comando (p. ej. transport.get).
    void applyTransportSnapshot(bool playing, qint64 positionTick, double tempoBpm, int sampleRate);
    void setLogicalPosition(qint64 tick);

signals:
    void meterChanged();
    void positionChanged();
    void playingChanged();
    void tempoChanged();

private:
    void applyPeak(double linearPeak);

    QElapsedTimer m_clock;
    qint64 m_lastMs = 0;
    bool m_hasSample = false;
    double m_displayDb = -100.0;
    double m_holdDb = -100.0;
    double m_holdElapsedMs = 0.0;
    double m_outputPeak = 0.0;
    qint64 m_positionTicks = 0;
    bool m_positionKnown = false;
    bool m_playing = false;
    double m_tempoBpm = 120.0;
};

} // namespace daw::ui
