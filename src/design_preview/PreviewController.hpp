#pragma once
// PreviewController (Fase 2A): datos DEMO para los prototipos visuales y
// persistencia de preferencias de workspace del entorno de prototipado.
// Cuando existe, parte del proyecto se construye leyendo el fixture real de
// Fase 2 (tests/fixtures/phase2_demo.daw.json) sin modificarlo. NO es un
// controlador de produccion: no toca el Dispatcher, ni el motor, ni proyectos
// del usuario. Todos los datos se presentan en la UI marcados como DEMO.
#include <QHash>
#include <QObject>
#include <QSettings>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

class PreviewController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList tracks READ tracks CONSTANT)
    Q_PROPERTY(QVariantList markers READ markers CONSTANT)
    Q_PROPERTY(QVariantList regions READ regions CONSTANT)
    Q_PROPERTY(QVariantList automationPoints READ automationPoints CONSTANT)
    Q_PROPERTY(QVariantMap pianoRoll READ pianoRoll CONSTANT)
    Q_PROPERTY(QVariantList rackRows READ rackRows CONSTANT)
    Q_PROPERTY(QVariantList mixerChannels READ mixerChannels CONSTANT)
    Q_PROPERTY(QVariantMap stats READ stats CONSTANT)
    Q_PROPERTY(QString fixturePath READ fixturePath CONSTANT)
    Q_PROPERTY(bool fixtureLoaded READ fixtureLoaded CONSTANT)

public:
    explicit PreviewController(const QString& fixturePath = QString(), QObject* parent = nullptr);

    QVariantList tracks() const { return m_tracks; }
    QVariantList markers() const { return m_markers; }
    QVariantList regions() const { return m_regions; }
    QVariantList automationPoints() const { return m_automationPoints; }
    QVariantMap pianoRoll() const { return m_pianoRoll; }
    QVariantList rackRows() const { return m_rackRows; }
    QVariantList mixerChannels() const { return m_mixerChannels; }
    QVariantMap stats() const { return m_stats; }
    QString fixturePath() const { return m_fixturePath; }
    bool fixtureLoaded() const { return m_fixtureLoaded; }

    Q_INVOKABLE QVariant loadValue(const QString& key, const QVariant& defaultValue = QVariant());
    Q_INVOKABLE void saveValue(const QString& key, const QVariant& value);

private:
    struct Note {
        int pitch = 60;
        qint64 startTick = 0;
        qint64 lengthTicks = 240;
        int velocity = 100;
    };
    struct SourceClip {
        QString name;
        qint64 lengthTicks = 3840;
        QList<Note> notes;
    };

    void loadFixture();
    void makeFallbackSources();
    void buildArrangement();
    void buildPianoRoll();
    void buildRack();
    void buildMixer();
    SourceClip sourceFor(const QString& key) const;
    static QVariantList notesToVariant(const QList<Note>& notes);

    QString m_fixturePath;
    bool m_fixtureLoaded = false;
    int m_fixtureTrackCount = 0;
    int m_fixtureClipCount = 0;
    int m_fixtureNoteCount = 0;
    QString m_fixtureProjectName = QStringLiteral("Demo Fase 2");
    double m_fixtureTempo = 128.0;
    int m_fixtureTimeSigNum = 4;
    int m_fixtureTimeSigDen = 4;
    int m_fixtureSampleRate = 48000;
    int m_fixturePpq = 960;
    QHash<QString, SourceClip> m_sources;

    QVariantList m_tracks;
    QVariantList m_markers;
    QVariantList m_regions;
    QVariantList m_automationPoints;
    QVariantMap m_pianoRoll;
    QVariantList m_rackRows;
    QVariantList m_mixerChannels;
    QVariantMap m_stats;
    QSettings m_settings;
};
