#pragma once
// ClipListModel + ClipFilterModel: clips del proyecto (MIDI y audio) para
// listas virtualizadas; el proxy filtra por pista seleccionada.
#include <QAbstractListModel>
#include <QList>
#include <QSortFilterProxyModel>
#include <QString>
#include <Qt>

namespace daw::json {
class Value;
}

namespace daw::ui {

class ClipListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Roles {
        ClipIdRole = Qt::UserRole + 1,
        TrackIdRole,
        KindRole,
        NameRole,
        StartTickRole,
        LengthTicksRole,
        NoteCountRole,
        SourcePathRole,
        ClipIndexRole,
    };
    Q_ENUM(Roles)

    struct Row {
        qint64 id = 0;
        qint64 trackId = 0;
        QString kind; // "midi" | "audio"
        QString name;
        qint64 startTick = 0;
        qint64 lengthTicks = 0;
        int noteCount = 0;
        QString sourcePath;
    };

    explicit ClipListModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return static_cast<int>(m_rows.size()); }
    const QList<Row>& rows() const { return m_rows; }
    int rowForId(qint64 clipId) const;
    bool findClip(qint64 clipId, Row& out) const;

    void resetFromProjectJson(const daw::json::Value& project);
    // Aplica cambios incrementales de ChangeSet (created/updated/deleted).
    bool upsertFromClipChangeJson(const daw::json::Value& clipData);
    bool removeById(qint64 clipId);
    bool updateNoteCount(qint64 clipId, int noteCount);
    void clear();

signals:
    void countChanged();

private:
    QList<Row> m_rows;
};

class ClipFilterModel : public QSortFilterProxyModel {
    Q_OBJECT
    Q_PROPERTY(qint64 trackId READ trackId WRITE setTrackId NOTIFY trackIdChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    explicit ClipFilterModel(QObject* parent = nullptr);
    void setSourceClipModel(ClipListModel* source);
    qint64 trackId() const { return m_trackId; }
    void setTrackId(qint64 trackId);
    void refreshFilter();
    int count() const { return rowCount(); }
    QHash<int, QByteArray> roleNames() const override;

signals:
    void trackIdChanged();
    void countChanged();

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;

private:
    qint64 m_trackId = 0;
};

} // namespace daw::ui
