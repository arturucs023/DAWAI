#include "ui/app/MeterBridge.hpp"

#include <algorithm>
#include <cmath>

namespace daw::ui {
namespace {

double linearToDb(double linear) {
    return 20.0 * std::log10(std::max(1e-5, linear));
}

double dbToLinear(double db) {
    return std::pow(10.0, db / 20.0);
}

} // namespace

MeterBridge::MeterBridge(QObject* parent)
    : QObject(parent) {
    m_clock.start();
}

void MeterBridge::applyPeak(double linearPeak) {
    const double newDb = linearToDb(std::max(0.0, linearPeak));
    const qint64 nowMs = m_clock.elapsed();
    double dt = 0.0;
    if (m_hasSample) dt = std::max<qint64>(0, nowMs - m_lastMs);
    m_lastMs = nowMs;
    m_hasSample = true;
    const double dtSec = dt / 1000.0;

    const double oldPeak = m_outputPeak;
    const double oldDb = m_displayDb;
    const double oldHold = m_holdDb;

    if (newDb >= m_displayDb) {
        m_displayDb = newDb;
        m_holdDb = newDb;
        m_holdElapsedMs = 0.0;
    } else {
        m_displayDb = std::max(newDb, m_displayDb - 12.0 * dtSec);
        m_holdElapsedMs += dt;
        if (m_holdElapsedMs > 800.0) {
            m_holdDb = std::max(m_displayDb, m_holdDb - 12.0 * dtSec);
        }
        m_holdDb = std::max({m_holdDb, m_displayDb, newDb});
    }
    m_outputPeak = dbToLinear(m_displayDb);
    if (std::abs(m_outputPeak - oldPeak) > 1e-9 || std::abs(m_displayDb - oldDb) > 1e-6 ||
        std::abs(m_holdDb - oldHold) > 1e-6) {
        emit meterChanged();
    }
}

void MeterBridge::setTelemetry(qint64 positionTicks, bool positionKnown, bool playing, double tempoBpm,
                               double outputPeak, bool /*audioReady*/, int /*sampleRate*/, int /*channels*/,
                               const QString& /*deviceName*/, const QString& /*audioError*/) {
    applyPeak(outputPeak);
    bool posChanged = false;
    if (positionKnown && (m_positionTicks != positionTicks || m_positionKnown != positionKnown)) {
        m_positionTicks = positionTicks;
        m_positionKnown = true;
        posChanged = true;
    } else if (m_positionKnown != positionKnown) {
        m_positionKnown = positionKnown;
        posChanged = true;
    }
    if (posChanged) emit positionChanged();
    if (m_playing != playing) {
        m_playing = playing;
        emit playingChanged();
    }
    if (!qFuzzyCompare(m_tempoBpm, std::max(20.0, tempoBpm))) {
        m_tempoBpm = std::max(20.0, tempoBpm);
        emit tempoChanged();
    }
}

void MeterBridge::applyTransportSnapshot(bool playing, qint64 positionTick, double tempoBpm, int /*sampleRate*/) {
    if (!m_positionKnown && m_positionTicks != positionTick) {
        m_positionTicks = positionTick;
        emit positionChanged();
    }
    if (m_playing != playing) {
        m_playing = playing;
        emit playingChanged();
    }
    const double tempo = std::max(20.0, tempoBpm);
    if (!qFuzzyCompare(m_tempoBpm, tempo)) {
        m_tempoBpm = tempo;
        emit tempoChanged();
    }
}

void MeterBridge::setLogicalPosition(qint64 tick) {
    if (m_positionKnown) return;
    tick = std::max<qint64>(0, tick);
    if (m_positionTicks == tick) return;
    m_positionTicks = tick;
    emit positionChanged();
}

} // namespace daw::ui
