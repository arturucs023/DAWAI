#include "PreviewController.hpp"

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <algorithm>
#include <cmath>

#include "json/Json.hpp"

namespace {

constexpr qint64 kBarTicks = 3840; // 4/4 * 960 PPQ (igual que el modelo real)

QString sOf(const daw::json::Value* v, const QString& def = QString()) {
    return (v && v->isString()) ? QString::fromStdString(v->asString()) : def;
}
double dOf(const daw::json::Value* v, double def = 0.0) {
    return (v && v->isNumber()) ? v->asDouble() : def;
}
qint64 iOf(const daw::json::Value* v, qint64 def = 0) {
    return (v && v->isNumber()) ? v->asInt() : def;
}

} // namespace

PreviewController::PreviewController(const QString& fixturePath, QObject* parent)
    : QObject(parent)
    , m_settings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("DAWAI"),
                 QStringLiteral("DAWAI Design Preview")) {
#ifdef DAWAI_PHASE2_FIXTURE_PATH
    m_fixturePath = fixturePath.isEmpty() ? QStringLiteral(DAWAI_PHASE2_FIXTURE_PATH) : fixturePath;
#else
    m_fixturePath = fixturePath;
#endif
    loadFixture();
    if (m_sources.isEmpty()) makeFallbackSources();
    buildArrangement();
    buildPianoRoll();
    buildRack();
    buildMixer();

    m_stats["fixtureLoaded"] = m_fixtureLoaded;
    m_stats["fixturePath"] = m_fixturePath;
    m_stats["fixtureFile"] = QFileInfo(m_fixturePath).fileName();
    m_stats["fixtureTracks"] = m_fixtureTrackCount;
    m_stats["fixtureClips"] = m_fixtureClipCount;
    m_stats["fixtureNotes"] = m_fixtureNoteCount;
    m_stats["projectName"] = m_fixtureProjectName;
    m_stats["tempo"] = m_fixtureTempo;
    m_stats["timeSignature"] = QStringLiteral("%1/%2").arg(m_fixtureTimeSigNum).arg(m_fixtureTimeSigDen);
    m_stats["sampleRate"] = m_fixtureSampleRate;
    m_stats["ppq"] = m_fixturePpq;
    m_stats["timelineBars"] = 16;
    m_stats["arrangementTracks"] = m_tracks.size();
    m_stats["demoAudioTracks"] = 2;
}

QVariant PreviewController::loadValue(const QString& key, const QVariant& defaultValue) {
    return m_settings.value(QStringLiteral("DesignPreview/") + key, defaultValue);
}

void PreviewController::saveValue(const QString& key, const QVariant& value) {
    m_settings.setValue(QStringLiteral("DesignPreview/") + key, value);
    m_settings.sync();
}

void PreviewController::loadFixture() {
    if (m_fixturePath.isEmpty()) return;
    QFile file(m_fixturePath);
    if (!file.open(QIODevice::ReadOnly)) return;
    const QByteArray bytes = file.readAll();
    auto parsed = daw::json::parse(std::string(bytes.constData(), static_cast<size_t>(bytes.size())));
    if (!parsed.value || !parsed.value->isObject()) return;
    const daw::json::Value& proj = *parsed.value;
    // El documento de proyecto guarda {formatVersion, project} o el proyecto directo.
    const daw::json::Value* project = &proj;
    if (proj.find("project") && proj.find("project")->isObject()) project = proj.find("project");
    const daw::json::Value* tracks = project->find("tracks");
    if (!tracks || !tracks->isArray()) return;

    m_fixtureLoaded = true;
    m_fixtureProjectName = sOf(project->find("name"), QStringLiteral("Demo Fase 2"));
    m_fixtureTempo = dOf(project->find("tempoBpm"), 128.0);
    if (const auto* ts = project->find("timeSignature"); ts && ts->isObject()) {
        m_fixtureTimeSigNum = static_cast<int>(iOf(ts->find("numerator"), 4));
        m_fixtureTimeSigDen = static_cast<int>(iOf(ts->find("denominator"), 4));
    }
    m_fixtureSampleRate = static_cast<int>(iOf(project->find("sampleRate"), 48000));
    m_fixturePpq = static_cast<int>(iOf(project->find("ppq"), 960));
    m_fixtureTrackCount = static_cast<int>(tracks->asArray().size());
    m_fixtureClipCount = 0;
    m_fixtureNoteCount = 0;
    for (const auto& t : tracks->asArray()) {
        const QString trackName = sOf(t.find("name"), QStringLiteral("Pista"));
        const daw::json::Value* midiClips = t.find("midiClips");
        if (!midiClips || !midiClips->isArray()) continue;
        for (const auto& c : midiClips->asArray()) {
            ++m_fixtureClipCount;
            SourceClip sc;
            sc.name = sOf(c.find("name"), QStringLiteral("Clip"));
            sc.lengthTicks = iOf(c.find("lengthTicks"), kBarTicks);
            const daw::json::Value* notes = c.find("notes");
            if (notes && notes->isArray()) {
                for (const auto& n : notes->asArray()) {
                    Note note;
                    note.pitch = static_cast<int>(iOf(n.find("pitch"), 60));
                    note.startTick = iOf(n.find("startTick"), 0);
                    note.lengthTicks = iOf(n.find("lengthTicks"), 240);
                    note.velocity = static_cast<int>(iOf(n.find("velocity"), 100));
                    sc.notes.push_back(note);
                    ++m_fixtureNoteCount;
                }
            }
            // Clave principal: nombre de pista (lo usan los prototipos para
            // construir el arrangement con las notas reales del fixture).
            if (!m_sources.contains(trackName) || m_sources.value(trackName).notes.isEmpty()) {
                m_sources.insert(trackName, sc);
            }
            // Clave secundaria: nombre del clip (para busquedas por clip).
            if (!m_sources.contains(sc.name)) m_sources.insert(sc.name, sc);
        }
    }
}

void PreviewController::makeFallbackSources() {
    // Datos de respaldo si el fixture real no esta disponible (prototipo siempre operativo).
    auto add = [this](const QString& key, const QString& clipName, qint64 len, const QList<Note>& notes) {
        SourceClip sc;
        sc.name = clipName;
        sc.lengthTicks = len;
        sc.notes = notes;
        m_sources.insert(key, sc);
    };
    QList<Note> kick, snare, hat, perc, bass, chords, lead, voz;
    for (int bar = 0; bar < 2; ++bar) {
        const qint64 b = bar * kBarTicks;
        for (int i = 0; i < 4; ++i) {
            kick.push_back({36, b + i * 960, 240, i == 0 ? 112 : 104});
            snare.push_back({38, b + i * 960 + 480, 240, 100});
        }
        for (int i = 0; i < 16; ++i) hat.push_back({42, b + i * 240, 120, i % 2 == 0 ? 72 : 64});
        for (int i = 0; i < 8; ++i) bass.push_back({33 + (i % 4 == 2 ? 3 : 0), b + i * 480, 360, 100});
        for (int c = 0; c < 4; ++c) {
            for (int p : {57, 60, 64}) chords.push_back({p + (c == 1 ? 3 : 0), b + c * 960, 840, 86});
        }
        for (int i = 0; i < 8; ++i) lead.push_back({72 + (i % 4) * 2, b + i * 480, 360, 92});
    }
    for (int i = 0; i < 6; ++i) perc.push_back({66 + (i % 2), 240 + i * 600, 180, 92});
    voz = {{69, 480, 1200, 84}, {71, 1920, 720, 86}, {72, 2880, 840, 88}};
    add("Bateria", "Beat principal", 7680, kick + snare + hat);
    add("Percusion", "Clave", kBarTicks, perc);
    add("Bajo", "Bajo 01", 7680, bass);
    add("Armonia", "Acordes", 7680, chords);
    add("Melodia", "Lead", 7680, lead);
    add("Voz guia", "Voz", kBarTicks, voz);
}

PreviewController::SourceClip PreviewController::sourceFor(const QString& key) const {
    return m_sources.value(key);
}

QVariantList PreviewController::notesToVariant(const QList<Note>& notes) {
    QVariantList out;
    out.reserve(notes.size());
    for (const Note& n : notes) {
        QVariantMap m;
        m["pitch"] = n.pitch;
        m["startTick"] = static_cast<qlonglong>(n.startTick);
        m["lengthTicks"] = static_cast<qlonglong>(n.lengthTicks);
        m["velocity"] = n.velocity;
        out.push_back(m);
    }
    return out;
}

void PreviewController::buildArrangement() {
    struct Inst { int bar; int lengthBars; };
    struct TrackDef {
        QString key;
        QString name;
        QString instrument;
        QString role;
        int colorSlot;
        bool audio;
        QString audioName;
        double volumeDb;
        double pan;
        QList<Inst> instances;
    };
    // 6 pistas derivadas del fixture real (notas reales) + 2 pistas de audio
    // DEMO para prototipar clips de waveform (marcadas isDemoSupplement=true).
    const QList<TrackDef> defs = {
        {"Bateria", "Batería", "Drum Machine", "Batería", 0, false, QString(), -3.5, 0.0,
         {{1, 2}, {3, 2}, {5, 2}, {7, 2}, {9, 2}, {11, 2}, {13, 2}, {15, 2}}},
        {"Percusion", "Percusión", "Sampler · One-shots", "Percusión", 6, false, QString(), -6.0, -0.20,
         {{5, 1}, {7, 1}, {9, 1}, {11, 1}, {13, 1}, {15, 1}}},
        {"Bajo", "Bajo", "Bass Synth", "Bajo", 4, false, QString(), -2.8, 0.0,
         {{3, 2}, {5, 2}, {7, 2}, {9, 2}, {11, 2}, {13, 2}, {15, 2}}},
        {"Armonia", "Armonía", "Poly Synth", "Armonía", 2, false, QString(), -6.5, 0.15,
         {{1, 2}, {3, 2}, {5, 2}, {7, 2}, {9, 2}, {11, 2}, {13, 2}, {15, 2}}},
        {"Melodia", "Melodía", "Poly Synth", "Lead", 5, false, QString(), -4.8, 0.22,
         {{9, 2}, {11, 2}, {13, 2}, {15, 2}}},
        {"Voz guia", "Voz guía", "Sampler · Voz", "Voz", 3, false, QString(), -4.2, 0.05,
         {{9, 1}, {11, 1}, {13, 1}, {15, 1}}},
        {QString(), "Textura aérea", "Audio (DEMO)", "Audio", 1, true, "Textura aérea", -8.0, 0.0,
         {{1, 4}, {5, 4}, {9, 4}, {13, 4}}},
        {QString(), "Impactos FX", "Audio (DEMO)", "FX", 7, true, "Impactos FX", -9.5, 0.0,
         {{1, 1}, {5, 1}, {9, 1}, {13, 1}}},
    };
    m_tracks.clear();
    for (int ti = 0; ti < defs.size(); ++ti) {
        const TrackDef& d = defs.at(ti);
        QVariantMap tr;
        const QString trackId = d.key.isEmpty() ? QStringLiteral("audio-%1").arg(ti) : d.key;
        tr["id"] = trackId;
        tr["name"] = d.name;
        tr["instrument"] = d.instrument;
        tr["role"] = d.role;
        tr["colorSlot"] = d.colorSlot;
        tr["kind"] = d.audio ? "audio" : "midi";
        tr["volumeDb"] = d.volumeDb;
        tr["pan"] = d.pan;
        tr["mute"] = false;
        tr["solo"] = false;
        tr["isDemoSupplement"] = d.audio;

        QVariantList clips;
        const SourceClip src = d.audio ? SourceClip{} : sourceFor(d.key);
        int idx = 0;
        for (const Inst& inst : d.instances) {
            QVariantMap c;
            const qint64 startTick = static_cast<qint64>(inst.bar - 1) * kBarTicks;
            const qint64 lenTicks = static_cast<qint64>(inst.lengthBars) * kBarTicks;
            c["id"] = QStringLiteral("%1:%2").arg(trackId).arg(idx);
            c["trackId"] = trackId;
            c["trackName"] = d.name;
            c["colorSlot"] = d.colorSlot;
            c["kind"] = d.audio ? "audio" : "midi";
            c["name"] = d.audio ? d.audioName : (src.name.isEmpty() ? d.name : src.name);
            c["startBar"] = inst.bar;
            c["lengthBars"] = inst.lengthBars;
            c["startTick"] = static_cast<qlonglong>(startTick);
            c["lengthTicks"] = static_cast<qlonglong>(lenTicks);
            c["sourceLengthTicks"] = static_cast<qlonglong>(src.lengthTicks > 0 ? src.lengthTicks : lenTicks);
            if (d.audio) {
                c["seed"] = 1.0 + ti * 0.37 + idx * 0.19;
                c["demo"] = true;
                c["isDemoSupplement"] = true;
                c["notes"] = QVariantList{};
            } else {
                c["notes"] = notesToVariant(src.notes);
                c["demo"] = false;
                c["isDemoSupplement"] = false;
            }
            clips.push_back(c);
            ++idx;
        }
        tr["clips"] = clips;
        m_tracks.push_back(tr);
    }

    m_markers = {
        QVariantMap{{"name", "Intro"}, {"bar", 1}},
        QVariantMap{{"name", "Desarrollo"}, {"bar", 5}},
        QVariantMap{{"name", "Clímax"}, {"bar", 9}},
        QVariantMap{{"name", "Outro"}, {"bar", 13}},
    };
    m_regions = {
        QVariantMap{{"name", "Intro"}, {"startBar", 1}, {"bars", 4}},
        QVariantMap{{"name", "Desarrollo"}, {"startBar", 5}, {"bars", 4}},
        QVariantMap{{"name", "Clímax"}, {"startBar", 9}, {"bars", 4}},
        QVariantMap{{"name", "Outro"}, {"startBar", 13}, {"bars", 4}},
    };
    // Curva de automatizacion DEMO (Master Gain) para prototipar el editor.
    m_automationPoints = {
        QVariantMap{{"bar", 1.0}, {"db", -9.0}},
        QVariantMap{{"bar", 3.0}, {"db", -4.0}},
        QVariantMap{{"bar", 5.0}, {"db", -2.5}},
        QVariantMap{{"bar", 8.8}, {"db", -0.5}},
        QVariantMap{{"bar", 9.0}, {"db", 0.0}},
        QVariantMap{{"bar", 12.0}, {"db", -0.5}},
        QVariantMap{{"bar", 13.0}, {"db", -3.0}},
        QVariantMap{{"bar", 16.0}, {"db", -6.0}},
    };
}

void PreviewController::buildPianoRoll() {
    const SourceClip src = sourceFor(QStringLiteral("Melodia"));
    m_pianoRoll.clear();
    m_pianoRoll["trackName"] = QStringLiteral("Melodía");
    m_pianoRoll["clipName"] = src.name.isEmpty() ? QStringLiteral("Lead") : src.name;
    m_pianoRoll["lengthTicks"] = static_cast<qlonglong>(src.lengthTicks > 0 ? src.lengthTicks : 7680);
    m_pianoRoll["notes"] = notesToVariant(src.notes);
    m_pianoRoll["fromFixture"] = m_fixtureLoaded;
}

void PreviewController::buildRack() {
    // 32 pasos (2 compases de semicorcheas a 240 ticks/paso). Los patrones de
    // 1 compas se repiten en la segunda mitad para que la rejilla sea legible.
    auto stepsFromNotes = [](const QList<Note>& notes, int pitchFilter, qint64 sourceLen) {
        QVector<int> steps(32, 0);
        const int repeatSteps = sourceLen <= kBarTicks ? 16 : 32;
        for (const Note& n : notes) {
            if (pitchFilter >= 0 && n.pitch != pitchFilter) continue;
            int step = static_cast<int>(std::llround(static_cast<double>(n.startTick) / 240.0));
            step = ((step % repeatSteps) + repeatSteps) % repeatSteps;
            if (repeatSteps == 16) {
                steps[step] = std::max(steps[step], n.velocity);
                steps[step + 16] = std::max(steps[step + 16], n.velocity);
            } else {
                steps[step] = std::max(steps[step], n.velocity);
            }
        }
        QVariantList out;
        out.reserve(steps.size());
        for (int v : steps) out.push_back(v);
        return out;
    };
    const auto bat = sourceFor(QStringLiteral("Bateria"));
    const auto per = sourceFor(QStringLiteral("Percusion"));
    const auto baj = sourceFor(QStringLiteral("Bajo"));
    const auto arm = sourceFor(QStringLiteral("Armonia"));
    const auto mel = sourceFor(QStringLiteral("Melodia"));
    const auto voz = sourceFor(QStringLiteral("Voz guia"));

    struct Row { QString name; QString instrument; QString trackId; int colorSlot; double vol; double pan; QVariantList steps; };
    const QList<Row> rows = {
        {QStringLiteral("Kick"), QStringLiteral("Drum Machine"), QStringLiteral("Bateria"), 0, -2.0, 0.0, stepsFromNotes(bat.notes, 36, bat.lengthTicks)},
        {QStringLiteral("Snare"), QStringLiteral("Drum Machine"), QStringLiteral("Bateria"), 5, -4.5, 0.0, stepsFromNotes(bat.notes, 38, bat.lengthTicks)},
        {QStringLiteral("Hi-Hat"), QStringLiteral("Drum Machine"), QStringLiteral("Bateria"), 6, -8.0, 0.18, stepsFromNotes(bat.notes, 42, bat.lengthTicks)},
        {QStringLiteral("Percusión"), QStringLiteral("Sampler · One-shots"), QStringLiteral("Percusion"), 1, -5.0, -0.28, stepsFromNotes(per.notes, -1, per.lengthTicks)},
        {QStringLiteral("Bajo"), QStringLiteral("Bass Synth"), QStringLiteral("Bajo"), 4, -2.8, 0.0, stepsFromNotes(baj.notes, -1, baj.lengthTicks)},
        {QStringLiteral("Armonía"), QStringLiteral("Poly Synth"), QStringLiteral("Armonia"), 2, -6.5, -0.18, stepsFromNotes(arm.notes, -1, arm.lengthTicks)},
        {QStringLiteral("Lead"), QStringLiteral("Poly Synth"), QStringLiteral("Melodia"), 5, -4.8, 0.22, stepsFromNotes(mel.notes, -1, mel.lengthTicks)},
        {QStringLiteral("Voz guía"), QStringLiteral("Sampler · Voz"), QStringLiteral("Voz guia"), 3, -4.2, 0.05, stepsFromNotes(voz.notes, -1, voz.lengthTicks)},
    };
    m_rackRows.clear();
    for (const Row& r : rows) {
        QVariantMap row;
        row["name"] = r.name;
        row["instrument"] = r.instrument;
        row["trackId"] = r.trackId;
        row["colorSlot"] = r.colorSlot;
        row["volumeDb"] = r.vol;
        row["pan"] = r.pan;
        row["mute"] = false;
        row["solo"] = false;
        row["steps"] = r.steps;
        int active = 0;
        for (const QVariant& v : r.steps) if (v.toInt() > 0) ++active;
        row["activeSteps"] = active;
        m_rackRows.push_back(row);
    }
}

void PreviewController::buildMixer() {
    const QList<QStringList> trackInserts = {
        {"EQ", "Compresor"}, {"EQ"}, {"Compresor"}, {"EQ", "Reverb"},
        {"Delay", "Reverb"}, {"EQ", "Compresor"}, {"Reverb"}, {"Delay"},
    };
    const QList<QString> sendTargets = {
        QStringLiteral("Reverb"), QStringLiteral("Reverb"), QString(), QStringLiteral("Reverb"),
        QStringLiteral("Delay"), QStringLiteral("Reverb"), QStringLiteral("Reverb"), QString(),
    };
    const QList<double> meterDb = {-6.2, -14.0, -4.8, -10.5, -7.2, -11.4, -18.0, -8.6};
    const QList<double> holdDb = {-3.4, -9.6, -2.1, -6.8, -4.2, -7.9, -12.5, -5.1};
    m_mixerChannels.clear();
    for (int i = 0; i < m_tracks.size(); ++i) {
        const QVariantMap& tr = m_tracks.at(i).toMap();
        QVariantMap ch;
        ch["id"] = tr["id"];
        ch["kind"] = "track";
        ch["name"] = tr["name"];
        ch["sub"] = tr["instrument"];
        ch["colorSlot"] = tr["colorSlot"];
        ch["volumeDb"] = tr["volumeDb"];
        ch["pan"] = tr["pan"];
        ch["mute"] = false;
        ch["solo"] = false;
        ch["isDemoSupplement"] = tr["isDemoSupplement"];
        QVariantList ins;
        for (const QString& s : trackInserts.at(i)) ins.push_back(s);
        ch["inserts"] = ins;
        QVariantList sends;
        if (!sendTargets.at(i).isEmpty()) {
            sends.push_back(QVariantMap{{"target", sendTargets.at(i)}, {"db", i % 2 == 0 ? -12.0 : -15.0}});
        }
        ch["sends"] = sends;
        ch["meterDb"] = meterDb.at(i);
        ch["holdDb"] = holdDb.at(i);
        ch["clip"] = false;
        m_mixerChannels.push_back(ch);
    }
    // Buses (DEMO)
    m_mixerChannels.push_back(QVariantMap{
        {"id", "bus-rhythm"}, {"kind", "bus"}, {"name", "Bus Rítmico"}, {"sub", "Bus · Batería / Percusión"},
        {"colorSlot", 6}, {"volumeDb", -1.5}, {"pan", 0.0}, {"mute", false}, {"solo", false},
        {"isDemoSupplement", true},
        {"inserts", QVariantList{"Compresor"}}, {"sends", QVariantList{}},
        {"meterDb", -4.6}, {"holdDb", -2.6}, {"clip", false},
    });
    m_mixerChannels.push_back(QVariantMap{
        {"id", "bus-reverb"}, {"kind", "bus"}, {"name", "Bus Reverb"}, {"sub", "Retorno FX"},
        {"colorSlot", 1}, {"volumeDb", -6.0}, {"pan", 0.0}, {"mute", false}, {"solo", false},
        {"isDemoSupplement", true},
        {"inserts", QVariantList{"Reverb", "EQ"}}, {"sends", QVariantList{}},
        {"meterDb", -15.2}, {"holdDb", -10.4}, {"clip", false},
    });
    // Master (DEMO)
    m_mixerChannels.push_back(QVariantMap{
        {"id", "master"}, {"kind", "master"}, {"name", "Master"}, {"sub", "Salida estéreo"},
        {"colorSlot", 0}, {"volumeDb", -1.0}, {"pan", 0.0}, {"mute", false}, {"solo", false},
        {"isDemoSupplement", true},
        {"inserts", QVariantList{"EQ", "Compresor", "Limiter"}}, {"sends", QVariantList{}},
        {"meterDb", -4.8}, {"holdDb", -1.8}, {"clip", false},
    });
}
