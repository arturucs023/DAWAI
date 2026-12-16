#include "ui/app/ProjectController.hpp"

#include <QFileInfo>
#include <QPointer>

namespace daw::ui {
namespace {

QString sOf(const daw::json::Value* v, const QString& def = QString()) {
    return (v && v->isString()) ? QString::fromStdString(v->asString()) : def;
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
}

int ProjectController::trackCount() const { return m_tracks ? m_tracks->count() : 0; }
int ProjectController::clipCount() const { return m_clips ? m_clips->count() : 0; }
int ProjectController::noteCount() const { return m_notes ? m_notes->count() : 0; }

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
    QPointer<ProjectController> self(this);
    m_client->request(QStringLiteral("project.load"), params, opts, [this, self](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        ++m_refreshGeneration; // invalida refrescos en vuelo de la sesion anterior
        clearSelection();
        m_tracks->clear();
        m_clips->clear();
        m_notes->clear();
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
    QPointer<ProjectController> self(this);
    m_client->request(QStringLiteral("track.create"), params, opts, [this, self](const BridgeReply& reply) {
        if (!self) return;
        if (!reply.ok) return;
        daw::json::Value summary;
        if (!parseJson(reply.resultJson, summary) || !summary.isObject()) {
            refreshAll();
            return;
        }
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
    if (row.kind == QStringLiteral("midi")) {
        refreshSelectedNotes();
    } else {
        m_notes->clear();
    }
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
                          if (m_selectedClipId != clipId) return; // seleccion cambio mientras tanto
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
    QPointer<ProjectController> self(this);
    m_client->request(QStringLiteral("midi.add_note"), params, opts, [this, self](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        refreshSelectedNotes(); // incremental: solo notas del clip seleccionado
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
    opts.confirmedDestructive = true; // accion explicita del usuario sobre una nota concreta
    opts.notifyOnError = true;
    QPointer<ProjectController> self(this);
    m_client->request(QStringLiteral("midi.delete_note"), params, opts, [this, self](const BridgeReply& reply) {
        if (!self || !reply.ok) return;
        refreshSelectedNotes();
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

    // Revalida seleccion tras un reset completo.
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
            if (m_selectedClipKind != row.kind || m_selectedClipName != row.name) {
                m_selectedClipKind = row.kind;
                m_selectedClipName = row.name;
                emit selectedClipChanged();
            }
            if (row.kind == QStringLiteral("midi")) refreshSelectedNotes();
            else m_notes->clear();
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
}

} // namespace daw::ui
