// Pruebas Fase 2A: PreviewController (datos DEMO + lectura del fixture real de
// Fase 2 + persistencia de preferencias aislada en un directorio temporal).
#include <QtTest>
#include <QDir>
#include <QSettings>
#include <QTemporaryDir>
#include <algorithm>

#include "design_preview/PreviewController.hpp"

class TestPreviewController : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_settingsDir;

    static QVariantMap clipById(const QVariantList& tracks, const QString& id) {
        for (const QVariant& tv : tracks) {
            const QVariantMap t = tv.toMap();
            const QVariantList clips = t.value("clips").toList();
            for (const QVariant& cv : clips) {
                const QVariantMap c = cv.toMap();
                if (c.value("id").toString() == id) return c;
            }
        }
        return {};
    }

private slots:
    void initTestCase() {
        QVERIFY(m_settingsDir.isValid());
        // Aisla QSettings (IniFormat/UserScope) para no tocar preferencias reales.
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
    }

    void loadsRealPhase2Fixture() {
        PreviewController c;
        QVERIFY2(c.fixtureLoaded(), "El fixture real phase2_demo.daw.json no se cargo");
        QVERIFY(c.fixturePath().endsWith(QStringLiteral("phase2_demo.daw.json")));
        const QVariantMap stats = c.stats();
        QCOMPARE(stats.value("projectName").toString(), QStringLiteral("Demo Fase 2"));
        QCOMPARE(stats.value("fixtureTracks").toInt(), 6);
        QCOMPARE(stats.value("fixtureClips").toInt(), 6);
        QCOMPARE(stats.value("fixtureNotes").toInt(), 109);
        QCOMPARE(stats.value("tempo").toDouble(), 128.0);
        QCOMPARE(stats.value("timeSignature").toString(), QStringLiteral("4/4"));
        QCOMPARE(stats.value("sampleRate").toInt(), 48000);

        const QVariantList tracks = c.tracks();
        QCOMPARE(tracks.size(), 8);
        int midiTracks = 0;
        int demoAudioTracks = 0;
        int clips = 0;
        for (const QVariant& tv : tracks) {
            const QVariantMap t = tv.toMap();
            if (t.value("kind").toString() == "midi") ++midiTracks;
            if (t.value("isDemoSupplement").toBool()) ++demoAudioTracks;
            const QVariantList tc = t.value("clips").toList();
            QVERIFY(!tc.isEmpty());
            for (const QVariant& cv : tc) {
                const QVariantMap cMap = cv.toMap();
                ++clips;
                QVERIFY(cMap.value("startBar").toInt() >= 1);
                QVERIFY(cMap.value("lengthBars").toInt() >= 1);
                if (cMap.value("kind").toString() == "midi") {
                    QVERIFY(!cMap.value("notes").toList().isEmpty());
                } else {
                    QVERIFY(cMap.value("isDemoSupplement").toBool());
                }
            }
        }
        QCOMPARE(midiTracks, 6);
        QCOMPARE(demoAudioTracks, 2);
        QCOMPARE(clips, 45);

        const QVariantMap lead = clipById(tracks, QStringLiteral("Melodia:0"));
        QVERIFY(!lead.isEmpty());
        QCOMPARE(lead.value("kind").toString(), QStringLiteral("midi"));
        QCOMPARE(lead.value("startBar").toInt(), 9);
        QCOMPARE(lead.value("lengthBars").toInt(), 2);
        QCOMPARE(lead.value("notes").toList().size(), 16);
        QCOMPARE(lead.value("trackName").toString(), QStringLiteral("Melodía"));

        const QVariantMap texture = clipById(tracks, QStringLiteral("audio-6:0"));
        QVERIFY(!texture.isEmpty());
        QCOMPARE(texture.value("kind").toString(), QStringLiteral("audio"));
        QVERIFY(texture.value("isDemoSupplement").toBool());
        QVERIFY(texture.value("seed").toDouble() > 0.0);
    }

    void buildsPianoRollFromFixture() {
        PreviewController c;
        const QVariantMap pr = c.pianoRoll();
        QCOMPARE(pr.value("trackName").toString(), QStringLiteral("Melodía"));
        QCOMPARE(pr.value("clipName").toString(), QStringLiteral("Lead"));
        QVERIFY(pr.value("fromFixture").toBool());
        const QVariantList notes = pr.value("notes").toList();
        QCOMPARE(notes.size(), 16);
        int minPitch = 127, maxPitch = 0;
        for (const QVariant& nv : notes) {
            const QVariantMap n = nv.toMap();
            minPitch = std::min(minPitch, n.value("pitch").toInt());
            maxPitch = std::max(maxPitch, n.value("pitch").toInt());
            QVERIFY(n.value("startTick").toLongLong() >= 0);
            QVERIFY(n.value("startTick").toLongLong() < pr.value("lengthTicks").toLongLong());
            QVERIFY(n.value("lengthTicks").toLongLong() > 0);
            QVERIFY(n.value("velocity").toInt() > 0);
        }
        QCOMPARE(minPitch, 72);
        QCOMPARE(maxPitch, 81);
    }

    void buildsRackFromFixtureNotes() {
        PreviewController c;
        const QVariantList rack = c.rackRows();
        QCOMPARE(rack.size(), 8);
        for (const QVariant& rv : rack) {
            const QVariantMap r = rv.toMap();
            const QVariantList steps = r.value("steps").toList();
            QCOMPARE(steps.size(), 32);
            int active = 0;
            for (const QVariant& sv : steps) if (sv.toInt() > 0) ++active;
            QVERIFY(active > 0);
            QCOMPARE(r.value("activeSteps").toInt(), active);
        }
        const QVariantMap kick = rack.first().toMap();
        QCOMPARE(kick.value("name").toString(), QStringLiteral("Kick"));
        QVERIFY(kick.value("steps").toList().at(0).toInt() > 0);
        const QVariantMap hiHat = rack.at(2).toMap();
        QVERIFY(hiHat.value("activeSteps").toInt() > kick.value("activeSteps").toInt());
    }

    void buildsMixerAndTimelineDemo() {
        PreviewController c;
        const QVariantList chs = c.mixerChannels();
        QCOMPARE(chs.size(), 11);
        QCOMPARE(chs.first().toMap().value("id").toString(), QStringLiteral("Bateria"));
        const QVariantMap master = chs.last().toMap();
        QCOMPARE(master.value("id").toString(), QStringLiteral("master"));
        QCOMPARE(master.value("kind").toString(), QStringLiteral("master"));
        QCOMPARE(master.value("inserts").toList().size(), 3);
        QVERIFY(master.value("meterDb").toDouble() < 0.0);
        QCOMPARE(c.markers().size(), 4);
        QCOMPARE(c.regions().size(), 4);
        QCOMPARE(c.automationPoints().size(), 8);
        QCOMPARE(c.automationPoints().first().toMap().value("bar").toDouble(), 1.0);
        QCOMPARE(c.automationPoints().first().toMap().value("db").toDouble(), -9.0);
    }

    void fallbackWhenFixtureMissing() {
        PreviewController c(QStringLiteral("Z:/ruta/inexistente/phase2_demo.daw.json"));
        QVERIFY(!c.fixtureLoaded());
        QCOMPARE(c.tracks().size(), 8);
        QCOMPARE(c.pianoRoll().value("notes").toList().size(), 16);
        QVERIFY(!c.pianoRoll().value("fromFixture").toBool());
        const QVariantMap lead = clipById(c.tracks(), QStringLiteral("Melodia:0"));
        QVERIFY(!lead.isEmpty());
        QCOMPARE(lead.value("notes").toList().size(), 16);
        QCOMPARE(c.rackRows().size(), 8);
        QCOMPARE(c.mixerChannels().size(), 11);
    }

    void settingsRoundTrip() {
        PreviewController a;
        a.saveValue(QStringLiteral("unitKey"), QStringLiteral("valor"));
        PreviewController b;
        QCOMPARE(b.loadValue(QStringLiteral("unitKey"), QStringLiteral("def")).toString(), QStringLiteral("valor"));
        QCOMPARE(b.loadValue(QStringLiteral("missingKey"), QStringLiteral("def")).toString(), QStringLiteral("def"));
    }
};

QTEST_GUILESS_MAIN(TestPreviewController)
#include "tst_design_preview_controller.moc"
