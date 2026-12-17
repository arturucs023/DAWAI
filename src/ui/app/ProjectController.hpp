#pragma once
// ProjectController (hilo GUI): fachada reactiva del proyecto sobre
// DispatcherClient. Aplica snapshots completos (carga/resync) y ChangeSets
// incrementales (mutaciones externas o locales) preservando seleccion.
#include <QByteArray>
#include <QObject>
#include <QString>
#include <Qt>

#include "json/Json.hpp"
#include "ui/bridge/DispatcherClient.hpp"
#include "ui/models/ClipListModel.hpp"
#include "ui/models/MidiNoteModel.hpp"
#include "ui/models/TrackListModel.hpp"

namespace daw::ui {

class ProjectController : public QObject {
    Q_OBJECT
    Q_PROPERTY(daw::ui::TrackListModel* tracks READ tracks CONSTANT)
    Q_PROPERTY(daw::ui::ClipListModel* clips READ clips CONSTANT)
    Q_PROPERTY(daw::ui::ClipFilterModel* trackClips READ trackClips CONSTANT)
    Q_PROPERTY(daw::ui::MidiNoteModel* notes READ notes CONSTANT)
    Q_PROPERTY(QString projectName READ projectName NOTIFY projectNameChanged)
    Q_PROPERTY(qint64 selectedTrackId READ selectedTrackId NOTIFY selectedTrackIdChanged)
    Q_PROPERTY(qint64 selectedClipId READ selectedClipId NOTIFY selectedClipIdChanged)
    Q_PROPERTY(QString selectedClipKind READ selectedClipKind NOTIFY selectedClipChanged)
    Q_PROPERTY(QString selectedClipName READ selectedClipName NOTIFY selectedClipChanged)
    Q_PROPERTY(int trackCount READ trackCount NOTIFY trackCountChanged)
    Q_PROPERTY(int clipCount READ clipCount NOTIFY clipCountChanged)
    Q_PROPERTY(int noteCount READ noteCount NOTIFY noteCountChanged)
    Q_PROPERTY(quint64 refreshCount READ refreshCount NOTIFY refreshCountChanged)
    Q_PROPERTY(qint64 lastChangeSetEventSeq READ lastChangeSetEventSeq NOTIFY changeSetApplied)
    Q_PROPERTY(quint64 changeSetCount READ changeSetCount NOTIFY changeSetApplied)
    Q_PROPERTY(double masterGainDb READ masterGainDb NOTIFY projectMetaChanged)

public:
    explicit ProjectController(DispatcherClient* client, QObject* parent = nullptr);

    TrackListModel* tracks() const { return m_tracks; }
    ClipListModel* clips() const { return m_clips; }
    ClipFilterModel* trackClips() const { return m_trackClips; }
    MidiNoteModel* notes() const { return m_notes; }
    QString projectName() const { return m_projectName; }
    qint64 selectedTrackId() const { return m_selectedTrackId; }
    qint64 selectedClipId() const { return m_selectedClipId; }
    QString selectedClipKind() const { return m_selectedClipKind; }
    QString selectedClipName() const { return m_selectedClipName; }
    int trackCount() const;
    int clipCount() const;
    int noteCount() const;
    quint64 refreshCount() const { return m_refreshCount; }
    qint64 lastChangeSetEventSeq() const { return m_lastChangeSetEventSeq; }
    quint64 changeSetCount() const { return m_changeSetCount; }
    double masterGainDb() const { return m_masterGainDb; }

public slots:
    Q_INVOKABLE void refreshAll();
    Q_INVOKABLE void loadProject(const QString& path);
    Q_INVOKABLE QVariantMap trackInfo(qint64 trackId) const;
    Q_INVOKABLE QVariantMap clipInfo(qint64 clipId) const;
    Q_INVOKABLE qint64 maxClipEndTick() const;
    Q_INVOKABLE void createTrack(const QString& kind, const QString& name);
    Q_INVOKABLE void renameTrack(qint64 trackId, const QString& name);
    Q_INVOKABLE void selectTrack(qint64 trackId);
    Q_INVOKABLE void selectClip(qint64 clipId);
    Q_INVOKABLE void selectFirstTrackAndClip();
    Q_INVOKABLE void applySnapshotBytes(const QByteArray& snapshotJson);
    Q_INVOKABLE void applyChangeSetBytes(const QByteArray& eventJson);

    void addNoteToSelectedClip(int pitch, qint64 startTick, qint64 lengthTicks, int velocity = 100);
    void deleteNoteFromSelectedClip(qint64 noteId);
    void refreshSelectedNotes();

signals:
    void projectNameChanged();
    void selectedTrackIdChanged();
    void selectedClipIdChanged();
    void selectedClipChanged();
    void trackCountChanged();
    void clipCountChanged();
    void noteCountChanged();
    void refreshCountChanged();
    void changeSetApplied();
    void changeSetAppliedEvent(const QByteArray& eventJson);
    void snapshotAppliedEvent(const QByteArray& snapshotJson);
    void projectMetaChanged();
    void modelError(const QString& message);
    void conflictDetected(const QString& message);
    void resyncRequested(const QString& reason);

private:
    void applyProjectJson(const daw::json::Value& project);
    void clearSelection();
    void clearAllModels();
    void revalidateSelection(bool reloadNotes);
    void onSnapshotReceived(const QByteArray& snapshotJson);
    void onChangeSetReceived(const QByteArray& eventJson);
    void onSessionStateChanged();

    DispatcherClient* m_client = nullptr;
    TrackListModel* m_tracks = nullptr;
    ClipListModel* m_clips = nullptr;
    ClipFilterModel* m_trackClips = nullptr;
    MidiNoteModel* m_notes = nullptr;
    QString m_projectName = QStringLiteral("Untitled");
    qint64 m_selectedTrackId = 0;
    qint64 m_selectedClipId = 0;
    QString m_selectedClipKind;
    QString m_selectedClipName;
    quint64 m_refreshGeneration = 0;
    quint64 m_refreshCount = 0;
    qint64 m_lastChangeSetEventSeq = 0;
    qint64 m_lastSnapshotEventSeq = 0;
    quint64 m_changeSetCount = 0;
    double m_masterGainDb = 0.0;
};

} // namespace daw::ui
