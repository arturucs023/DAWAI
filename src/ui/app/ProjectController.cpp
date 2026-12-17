#include "ui/app/ProjectController.hpp"

#include <QFileInfo>
#include <QPointer>
#include <QVariantMap>
#include <algorithm>

namespace daw::ui {
namespace {

QString sOf(const daw::json::Value* v, const QString& def = QString()) {
    return (v && v->isString()) ? QString::fromStdString(v->asString()) : def;
}
qint64 iOf(const daw::json::Value* v, qint64 def = 0) {
    return (v && v->isNumber()) ? v->asInt() : def;
}

bool parseJson(const QByteArray& bytes, daw::json::Value& out) {
    auto parsed = daw::json::parse(std::string(bytes.constData(), static_cast<size_t>(bytes.size())));
    if (!parsed.value) return false;
    out = std::move(*parsed.value);
    return true;
}

daw::json::Value obj() { return daw::json::Value::object(); }

} // namespace

ProjectController::ProjectController(DispatcherClient* client, QObject* parent)
    : QObject(parent)
    , m_client(client) {
    Q_ASSERT(m_client);
    m_tracks = new TrackListModel(this);
    m_clips = new ClipListModel(this);
    m_trackClips = new ClipFilterModel(this);
    m_trackClips->setSourceClipModel(m_clips);
    m_notes = new MidiNoteModel(this);

    connect(m_tracks, &TrackListModel::countChanged, this, &ProjectController::trackCountChanged);
    connect(m_clips, &ClipListModel::countChanged, this, &ProjectController::clipCountChanged);
    connect(m_notes, &MidiNoteModel::countChanged, this, &ProjectController::noteCountChanged);
    connect(m_client, &DispatcherClient::snapshotReceived, this, &ProjectController::onSnapshotReceived);
    connect(m_client, &DispatcherClient::changeSetReceived, this, &ProjectController::onChangeSetReceived);
    connect(m_client, &DispatcherClient::connectionStateChanged, this, &ProjectController::onSessionStateChanged);
}

int ProjectController::trackCount() const { return m_tracks ? m_tracks->count() : 0; }
int ProjectController::clipCount() const { return m_clips ? m_clips->count() : 0; }
int ProjectController::noteCount() const { return m_notes ? m_notes->count() : 0; }

QVariantMap ProjectController::trackInfo(qint64 trackId) const {
    QVariantMap m;
    if (!m_tracks) return m;
    const int row = m_tracks->rowForId(trackId);
    if (row < 0) return m;
    const TrackListModel::Row& r = m_tracks->rows().at(row);
    m.insert(QStringLiteral("found"), true);
    m.insert(QStringLiteral("trackId"), QVariant::fromValue<qlonglong>(r.id));
    m.insert(QStringLiteral("name"), r.name);
    m.insert(QStringLiteral("kind"), r.kind);
    m.insert(QStringLiteral("color"), r.color);
    m.insert(QStringLiteral("gainDb"), r.gainDb);
    m.insert(QStringLiteral("pan"), r.pan);
    m.insert(QStringLiteral("mute"), r.mute);
    m.insert(QStringLiteral("solo"), r.solo);
    m.insert(QStringLiteral("instrumentLabel"), r.instrumentLabel);
    m.insert(QStringLiteral("instrumentKind"), r.instrumentKind);
    m.insert(QStringLiteral("instrumentPreset"), r.instrumentPreset);
    m.insert(QStringLiteral("instrumentParams"), r.instrumentParams);
    m.insert(QStringLiteral("effectsSummary"), r.effectsSummary);
    m.insert(QStringLiteral("midiClipCount"), r.midiClipCount);
    m.insert(QStringLiteral("audioClipCount"), r.audioClipCount);
    m.insert(QStringLiteral("trackIndex"), row);
    return m;
}

qint64 ProjectController::maxClipEndTick() const {
    qint64 end = 0;
    if (!m_clips) return end;
    for (const auto& r : m_clips->rows()) end = std::max(end, r.startTick + r.lengthTicks);
    return end;
}

QVariantMap ProjectController::clipInfo(qint64 clipId) const {
    QVariantMap m;
    if (!m_clips) return m;
    ClipListModel::Row r;
    if (!m_clips->findClip(clipId, r)) return m;
    m.insert(QStringLiteral("found"), true);
    m.insert(QStringLiteral("clipId"), QVariant::fromValue<qlonglong>(r.id));
    m.insert(QStringLiteral("trackId"), QVariant::fromValue<qlonglong>(r.trackId));
    m.insert(QStringLiteral("kind"), r.kind);
    m.insert(QStringLiteral("name"), r.name);
    m.insert(QStringLiteral("startTick"), QVariant::fromValue<qlonglong>(r.startTick));
    m.insert(QStringLiteral("lengthTicks"), QVariant::fromValue<qlonglong>(r.lengthTicks));
    m.insert(QStringLiteral("noteCount"), r.noteCount);
    m.insert(QStringLiteral("sourcePath"), r.sourcePath);
    return m;
}

void ProjectController::refreshAll() {
    const quint64 gen = ++m_refreshGeneration;
    RequestOptions opts;
    opts.priority = RequestPriority::Background;
    opts.coalesceKey = QStringLiteral("project:refreshAll");
    opts.notifyOnError = true;
    QPointer<ProjectController> self(this);
    m_client->requestObject(QStringLiteral("project.get"), opts,
                            [this, self, gen](const BridgeReply& reply) {
                                if (!self || gen != m_refreshGeneration || !reply.ok) return;
                                daw::json::Value project;
                                if (!parseJson(reply.resultJson, project)) {
                                    emit modelError(QStringLiteral("respuesta project.get invalida"));
                                    return;
                                }
                                applyProjectJson(project);
                                ++m_refreshCount;
                                emit refreshCountChanged();
                            });
}

void ProjectController::loadProject(const QString& path) {
    daw::json::Value params = obj();
    params.set("path", daw::json::Value::str(path.toStdString()));
    RequestOptions opts;
    opts.priority = RequestPriority::Normal;
    opts.coalesceKey = QStringLiteral("project:load");
    opts.userConfirmed = true;
    opts.notifyOnError = true;
    const QString dir = QFileInfo(path).absolutePath();
    if (!dir.isEmpty()) opts.grantDirectory = dir;
    if (m_client->isConnectedMode() && m_client->revision() > 0)
        opts.expectedRevision = m_client->revision();
    QPointer<ProjectController> self(this);
    m_client->request(QStringLiteral("project.load"), params, opts, [this, self](const BridgeReply& reply) {
        if (!self || !reply.ok) {
            if (self && reply.errorCode == QStringLiteral("STALE_REVISION"))
                emit conflictDetected(QStringLiteral("conflicto de revision al cargar proyecto"));
            return;
        }
        ++m_refreshGeneration;
        clearSelection();
        clearAllModels();
        m_projectName = QStringLiteral("Untitled");
        emit projectNameChanged();
        refreshAll();
    });
}

void ProjectController::createTrack(const QString& kind, const QString& name) {
    daw::json::Value params = obj();
    params.set("kind", daw::json::Value::str(kind.toStdString()));
    if (!name.isEmpty()) params.set("name", daw::json::Value::str(name.toStdString()));
    RequestOptions opts;
    opts.priority = RequestPriority::Interactive;
    opts.notifyOnError = true;
    if (m_client->isConnectedMode() && m_client->revision() > 0)
        opts.expectedRevision = m_client->revision();
    QPointer<ProjectController> self(this);
    m_client->request(QStringLiteral("track.create"), params, opts, [this, self](const BridgeReply& reply) {
        if (!self) return;
        if (!reply.ok) {
            if (reply.errorCode == QStringLiteral("STALE_REVISION"))
                emit conflictDetected(QStringLiteral("conflicto de revision: refresque el estado antes de reintentar"));
            return;
        }
        if (m_client->isConnectedMode()) return; // el ChangeSet aplica el alta incrementalmente
        daw::json::Value summary;
        if (!parseJson(reply.resultJson, summary) || !summary.isObject()) {
            refreshAll();
            return;
        }
        m_tracks->upsertFromSummaryJson(summary);
    });
}

void ProjectController::renameTrack(qint64 trackId, const QString& name) {
    if (trackId == 0 || name.isEmpty()) return;
    daw::json::Value params = obj();
    params.set("trackId", daw::json::Value::integer(trackId));
    params.set("name", daw::json::Value::str(name.toStdString()));
    RequestOptions opts;
    opts.priority = RequestPriority::Interactive;
    opts.notifyOnError = true;
    if (m_client->isConnectedMode() && m_client->revision() > 0)
        opts.expectedRevision = m_client->revision();
    QPointer<ProjectController> self(this);
    m_client->request(QStringLiteral("track.update"), params, opts, [this, self, trackId](const BridgeReply& reply) {
        if (!self) return;
        if (!reply.ok) {
            if (reply.errorCode == QStringLiteral("STALE_REVISION"))
                emit conflictDetected(QStringLiteral("conflicto de revision al renombrar; refresque el estado antes de reintentar"));
            return;
        }
        if (m_client->isConnectedMode()) return; // ChangeSet incremental
        daw::json::Value summary;
        if (!parseJson(reply.resultJson, summary) || !summary.isObject()) {
            refreshAll();
            return;
        }
        if (!summary.find("id")) summary.set("id", daw::json::Value::integer(trackId));
        m_tracks->upsertFromSummaryJson(summary);
    });
}

void ProjectController::selectTrack(qint64 trackId) {
    if (trackId != 0 && m_tracks->rowForId(trackId) < 0) return;
    if (m_selectedTrackId == trackId) return;
    m_selectedTrackId = trackId;
    emit selectedTrackIdChanged();
    m_trackClips->setTrackId(trackId);
    if (m_selectedClipId != 0) {
        ClipListModel::Row row;
        if (!m_clips->findClip(m_selectedClipId, row) || row.trackId != trackId) {
            m_selectedClipId = 0;
            m_selectedClipKind.clear();
            m_selectedClipName.clear();
            emit selectedClipIdChanged();
            emit selectedClipChanged();
            m_notes->clear();
        }
    }
}

void ProjectController::selectFirstTrackAndClip() {
    if (m_tracks->count() == 0) return;
    const qint64 firstTrackId = m_tracks->rows().first().id;
    if (m_selectedTrackId != firstTrackId) selectTrack(firstTrackId);
    for (const auto& c : m_clips->rows()) {
        if (c.trackId == firstTrackId) {
            selectClip(c.id);
            return;
        }
    }
}

void ProjectController::selectClip(qint64 clipId) {
    ClipListModel::Row row;
    if (!m_clips->findClip(clipId, row)) return;
    if (m_selectedClipId == clipId) return;
    m_selectedClipId = clipId;
    m_selectedClipKind = row.kind;
    m_selectedClipName = row.name;
    if (m_selectedTrackId != row.trackId) {
        m_selectedTrackId = row.trackId;
        emit selectedTrackIdChanged();
        m_trackClips->setTrackId(row.trackId);
    }
    emit selectedClipIdChanged();
    emit selectedClipChanged();
    if (row.kind == QStringLiteral("midi")) refreshSelectedNotes();
    else m_notes->clear();
}

void ProjectController::refreshSelectedNotes() {
    if (m_selectedClipId == 0) {
        m_notes->clear();
        return;
    }
    ClipListModel::Row row;
    if (!m_clips->findClip(m_selectedClipId, row) || row.kind != QStringLiteral("midi")) {
        m_notes->clear();
        return;
    }
    const qint64 trackId = row.trackId;
    const qint64 clipId = m_selectedClipId;
    daw::json::Value params = obj();
    params.set("trackId", daw::json::Value::integer(trackId));
    params.set("clipId", daw::json::Value::integer(clipId));
    RequestOptions opts;
    opts.priority = RequestPriority::Normal;
    opts.coalesceKey = QStringLiteral("midi:get_clip:selected");
    opts.notifyOnError = true;
    QPointer<ProjectController> self(this);
    m_client->request(QStringLiteral("midi.get_clip"), params, opts,
                      [this, self, clipId](const BridgeReply& reply) {
                          if (!self || !reply.ok) return;
                          if (m_selectedClipId != clipId) return;
                          daw::json::Value clipJson;
                          if (!parseJson(reply.resultJson, clipJson) || !clipJson.isObject()) {
                              emit modelError(QStringLiteral("respuesta midi.get_clip invalida"));
                              return;
                          }
                          m_notes->resetFromClipJson(clipId, clipJson);
                      });
}

void ProjectController::addNoteToSelectedClip(int pitch, qint64 startTick, qint64 lengthTicks, int velocity) {
    ClipListModel::Row row;
    if (m_selectedClipId == 0 || !m_clips->findClip(m_selectedClipId, row) ||
        row.kind != QStringLiteral("midi")) {
        return;
    }
    daw::json::Value params = obj();
    params.set("trackId", daw::json::Value::integer(row.trackId));
    params.set("clipId", daw::json::Value::integer(row.id));
    params.set("pitch", daw::json::Value::integer(pitch));
    params.set("startTick", daw::json::Value::integer(startTick));
    params.set("lengthTicks", daw::json::Value::integer(lengthTicks));
    params.set("velocity", daw::json::Value::integer(velocity));
    RequestOptions opts;
    opts.priority = RequestPriority::Normal;
    opts.notifyOnError = true;
    if (m_client->isConnectedMode() && m_client->revision() > 0)
        opts.expectedRevision = m_client->revision();
    QPointer<ProjectController> self(this);
    m_client->request(QStringLiteral("midi.add_note"), params, opts, [this, self](const BridgeReply& reply) {
        if (!self) return;
        if (!reply.ok) {
            if (reply.errorCode == QStringLiteral("STALE_REVISION"))
                emit conflictDetected(QStringLiteral("conflicto de revision al anadir nota; no se reintento automaticamente"));
            return;
        }
        if (!m_client->isConnectedMode()) refreshSelectedNotes(); // standalone: refresco dirigido
    });
}

void ProjectController::deleteNoteFromSelectedClip(qint64 noteId) {
    ClipListModel::Row row;
    if (m_selectedClipId == 0 || !m_clips->findClip(m_selectedClipId, row) ||
        row.kind != QStringLiteral("midi")) {
        return;
    }
    daw::json::Value params = obj();
    params.set("trackId", daw::json::Value::integer(row.trackId));
    params.set("clipId", daw::json::Value::integer(row.id));
    params.set("noteId", daw::json::Value::integer(noteId));
    RequestOptions opts;
    opts.priority = RequestPriority::Normal;
    opts.confirmedDestructive = true;
    opts.notifyOnError = true;
    if (m_client->isConnectedMode() && m_client->revision() > 0)
        opts.expectedRevision = m_client->revision();
    QPointer<ProjectController> self(this);
    m_client->request(QStringLiteral("midi.delete_note"), params, opts, [this, self](const BridgeReply& reply) {
        if (!self || !reply.ok) {
            if (self && reply.errorCode == QStringLiteral("STALE_REVISION"))
                emit conflictDetected(QStringLiteral("conflicto de revision al borrar nota"));
            return;
        }
        if (!m_client->isConnectedMode()) refreshSelectedNotes();
    });
}

void ProjectController::applyProjectJson(const daw::json::Value& project) {
    m_tracks->resetFromProjectJson(project);
    m_clips->resetFromProjectJson(project);
    m_trackClips->refreshFilter();

    const QString name = sOf(project.find("name"), QStringLiteral("Untitled"));
    if (m_projectName != name) {
        m_projectName = name;
        emit projectNameChanged();
    }
    if (const daw::json::Value* mg = project.find("masterGainDb"); mg && mg->isNumber()) {
        const double v = mg->asDouble();
        if (m_masterGainDb != v) {
            m_masterGainDb = v;
            emit projectMetaChanged();
        }
    }
    revalidateSelection(true);
}

void ProjectController::applySnapshotBytes(const QByteArray& snapshotJson) {
    daw::json::Value snap;
    if (!parseJson(snapshotJson, snap) || !snap.isObject()) {
        emit modelError(QStringLiteral("snapshot de sesion invalido"));
        return;
    }
    const daw::json::Value* project = snap.find("project");
    if (!project || !project->isObject()) {
        emit modelError(QStringLiteral("snapshot sin proyecto"));
        return;
    }
    m_lastSnapshotEventSeq = iOf(snap.find("eventSeq"), 0);
    m_lastChangeSetEventSeq = std::max(m_lastChangeSetEventSeq, m_lastSnapshotEventSeq);
    ++m_refreshGeneration;
    applyProjectJson(*project);
    ++m_refreshCount;
    emit refreshCountChanged();
    emit changeSetApplied();
    emit snapshotAppliedEvent(snapshotJson);
}

void ProjectController::applyChangeSetBytes(const QByteArray& eventJson) {
    daw::json::Value ev;
    if (!parseJson(eventJson, ev) || !ev.isObject()) {
        emit modelError(QStringLiteral("evento ChangeSet invalido"));
        return;
    }
    const qint64 seq = iOf(ev.find("seq"), 0);
    if (seq != 0 && seq <= m_lastChangeSetEventSeq) return; // duplicado
    const QString type = sOf(ev.find("type"));
    if (type != QStringLiteral("changeset")) return;
    const daw::json::Value* cs = ev.find("changeSet");
    if (!cs || !cs->isObject()) return;
    if (const daw::json::Value* rr = cs->find("requiresRefresh"); rr && rr->isBool() && rr->asBool()) {
        emit resyncRequested(QStringLiteral("CHANGESET_REQUIRES_REFRESH"));
        emit modelError(QStringLiteral("cambio demasiado grande: resincronizando snapshot completo"));
        emit changeSetAppliedEvent(eventJson);
        return;
    }
    const daw::json::Value* changes = cs->find("changes");
    if (!changes || !changes->isArray()) return;

    // Detectar reset de proyecto (load/create) antes de aplicar cambios parciales.
    for (const auto& ch : changes->asArray()) {
        if (!ch.isObject()) continue;
        const QString topic = sOf(ch.find("topic"));
        const QString kind = sOf(ch.find("kind"));
        if (topic == QStringLiteral("project") && kind == QStringLiteral("reset")) {
            ++m_refreshGeneration;
            clearSelection();
            clearAllModels();
            const daw::json::Value* data = ch.find("data");
            const QString name = sOf(data ? data->find("name") : nullptr, QStringLiteral("Untitled"));
            if (m_projectName != name) { m_projectName = name; emit projectNameChanged(); }
            if (seq != 0) m_lastChangeSetEventSeq = seq;
            ++m_changeSetCount;
            emit changeSetApplied();
            emit changeSetAppliedEvent(eventJson);
            emit resyncRequested(QStringLiteral("PROJECT_RESET"));
            return;
        }
    }

    bool notesTouchedSelected = false;
    for (const auto& ch : changes->asArray()) {
        if (!ch.isObject()) continue;
        const QString topic = sOf(ch.find("topic"));
        const QString kind = sOf(ch.find("kind"));
        const qint64 id = iOf(ch.find("id"), 0);
        if (topic == QStringLiteral("project")) {
            const daw::json::Value* data = ch.find("data");
            if (data && data->isObject()) {
                const daw::json::Value* name = data->find("name");
                if (name && name->isString()) {
                    const QString nn = QString::fromStdString(name->asString());
                    if (m_projectName != nn) { m_projectName = nn; emit projectNameChanged(); }
                }
                if (const daw::json::Value* mg = data->find("masterGainDb"); mg && mg->isNumber()) {
                    const double v = mg->asDouble();
                    if (m_masterGainDb != v) { m_masterGainDb = v; emit projectMetaChanged(); }
                }
            }
        } else if (topic == QStringLiteral("track")) {
            if (kind == QStringLiteral("deleted")) {
                m_tracks->removeById(id);
            } else {
                const daw::json::Value* data = ch.find("data");
                if (data && data->isObject()) m_tracks->upsertFromSummaryJson(*data);
            }
        } else if (topic == QStringLiteral("clip")) {
            if (kind == QStringLiteral("deleted")) {
                m_clips->removeById(id);
            } else {
                const daw::json::Value* data = ch.find("data");
                if (data && data->isObject()) m_clips->upsertFromClipChangeJson(*data);
            }
        } else if (topic == QStringLiteral("notes")) {
            const qint64 clipId = iOf(ch.find("clipId"), 0);
            if (clipId == m_selectedClipId) {
                if (m_notes->applyNoteChange(ch)) notesTouchedSelected = true;
            }
        }
    }
    // Revalidar seleccion sin cambiarla si sigue existiendo.
    if (m_selectedTrackId != 0 && m_tracks->rowForId(m_selectedTrackId) < 0) {
        clearSelection();
    } else {
        m_trackClips->setTrackId(m_selectedTrackId);
        if (m_selectedClipId != 0) {
            ClipListModel::Row row;
            if (!m_clips->findClip(m_selectedClipId, row)) {
                const qint64 oldTrack = m_selectedTrackId;
                m_selectedClipId = 0;
                m_selectedClipKind.clear();
                m_selectedClipName.clear();
                emit selectedClipIdChanged();
                emit selectedClipChanged();
                m_notes->clear();
                m_selectedTrackId = oldTrack;
            } else {
                if (m_selectedTrackId != row.trackId) {
                    m_selectedTrackId = row.trackId;
                    emit selectedTrackIdChanged();
                }
                if (m_selectedClipKind != row.kind || m_selectedClipName != row.name) {
                    m_selectedClipKind = row.kind;
                    m_selectedClipName = row.name;
                    emit selectedClipChanged();
                }
            }
        }
    }
    (void)notesTouchedSelected;
    if (seq > 0) m_lastChangeSetEventSeq = seq;
    ++m_changeSetCount;
    emit changeSetApplied();
    emit changeSetAppliedEvent(eventJson);
}

void ProjectController::onSnapshotReceived(const QByteArray& snapshotJson) {
    applySnapshotBytes(snapshotJson);
}

void ProjectController::onChangeSetReceived(const QByteArray& eventJson) {
    applyChangeSetBytes(eventJson);
}

void ProjectController::onSessionStateChanged() {
    if (!m_client) return;
    if (m_client->connectionState() == QStringLiteral("session_closed")) {
        m_lastChangeSetEventSeq = 0;
        m_lastSnapshotEventSeq = 0;
    }
}

void ProjectController::revalidateSelection(bool reloadNotes) {
    if (m_selectedTrackId != 0 && m_tracks->rowForId(m_selectedTrackId) < 0) {
        m_selectedTrackId = 0;
        emit selectedTrackIdChanged();
        m_trackClips->setTrackId(0);
    } else if (m_selectedTrackId != 0) {
        m_trackClips->setTrackId(m_selectedTrackId);
    }
    if (m_selectedClipId != 0) {
        ClipListModel::Row row;
        if (!m_clips->findClip(m_selectedClipId, row)) {
            m_selectedClipId = 0;
            m_selectedClipKind.clear();
            m_selectedClipName.clear();
            emit selectedClipIdChanged();
            emit selectedClipChanged();
            m_notes->clear();
        } else {
            if (m_selectedTrackId != row.trackId) {
                m_selectedTrackId = row.trackId;
                emit selectedTrackIdChanged();
                m_trackClips->setTrackId(row.trackId);
            }
            if (m_selectedClipKind != row.kind || m_selectedClipName != row.name) {
                m_selectedClipKind = row.kind;
                m_selectedClipName = row.name;
                emit selectedClipChanged();
            }
            if (reloadNotes) {
                if (row.kind == QStringLiteral("midi")) refreshSelectedNotes();
                else m_notes->clear();
            }
        }
    }
}

void ProjectController::clearSelection() {
    bool trackChanged = false;
    bool clipChanged = false;
    if (m_selectedTrackId != 0) {
        m_selectedTrackId = 0;
        trackChanged = true;
    }
    if (m_selectedClipId != 0 || !m_selectedClipKind.isEmpty() || !m_selectedClipName.isEmpty()) {
        m_selectedClipId = 0;
        m_selectedClipKind.clear();
        m_selectedClipName.clear();
        clipChanged = true;
    }
    if (m_trackClips) m_trackClips->setTrackId(0);
    if (trackChanged) emit selectedTrackIdChanged();
    if (clipChanged) {
        emit selectedClipIdChanged();
        emit selectedClipChanged();
    }
    if (m_notes) m_notes->clear();
}

void ProjectController::clearAllModels() {
    if (m_tracks) m_tracks->clear();
    if (m_clips) m_clips->clear();
    if (m_notes) m_notes->clear();
    if (m_trackClips) m_trackClips->refreshFilter();
}

} // namespace daw::ui
