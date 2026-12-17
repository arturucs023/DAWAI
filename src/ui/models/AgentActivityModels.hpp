#pragma once
// Modelos Qt de Live Agent Follow (Fase 2B.3): clientes de sesion, timeline de
// actividad agrupada, filtro de actividad y highlights temporales. Solo estado
// de presentacion derivado de eventos reales; nunca mutan el proyecto.
#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QSortFilterProxyModel>
#include <QString>
#include <QStringList>
#include <Qt>

#include "ui/app/SemanticNavigation.hpp"

namespace daw::ui {

struct AgentClientRow {
    QString clientId;
    QString actor;
    QString label;   // metadato declarado y saneado (nunca prueba de identidad)
    QString profile;
    bool isLocal = false;
    bool connectedKnown = false;
    bool connected = false;
    int activeConnections = 0;
    int operationCount = 0;
    qint64 lastEventSeq = 0;
    qint64 lastRevision = 0;
};

QString sanitizeClientLabel(const QString& raw);
QString shortClientId(const QString& clientId);

class AgentClientModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    enum Roles {
        ClientIdRole = Qt::UserRole + 1,
        ActorRole,
        LabelRole,
        ProfileRole,
        IsLocalRole,
        IsExternalRole,
        ConnectedKnownRole,
        ConnectedRole,
        SelectedRole,
        ActiveConnectionsRole,
        OperationCountRole,
        LastEventSeqRole,
        DisplayNameRole,
        StatusTextRole,
        MetadataTextRole,
    };
    Q_ENUM(Roles)

    explicit AgentClientModel(QObject* parent = nullptr);
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return static_cast<int>(m_rows.size()); }
    const QList<AgentClientRow>& rows() const { return m_rows; }

    void setLocalActor(const QString& actor, const QString& clientId = QString(), const QString& profile = QString());
    void mergeClientsJson(const QByteArray& json);
    void recordEvent(const QString& actor, const QString& clientId, qint64 eventSeq, qint64 revision);
    void setSelectedActor(const QString& actor);
    void resetSelection();
    void clear();
    bool rowForActor(const QString& actor, AgentClientRow& out) const;
    QString displayNameForActor(const QString& actor) const;

signals:
    void countChanged();
    void changed();

private:
    void rebuild(const QList<AgentClientRow>& rows);
    QList<AgentClientRow> m_rows;
    QString m_localActor;
    QString m_selectedActor;
};

struct ActivityGroup {
    quint64 groupId = 0;
    QString actor;
    QString clientId;
    QString clientLabel;
    bool isLocal = false;
    ActivityKind kind = ActivityKind::Unknown;
    ActivityResult result = ActivityResult::Confirmed;
    QString operation;        // comando real (o "resync"/"error")
    QString description;      // texto legible agregado
    QString detail;           // detalle acotado (opIds, entidades, error...)
    QString errorCode;        // error estructurado si existe
    QString opId;
    QString batchId;
    qint64 revision = 0;
    qint64 eventSeq = 0;
    qint64 firstSeq = 0;
    qint64 lastSeq = 0;
    qint64 timestampMs = 0;
    qint64 lastTimestampMs = 0;
    bool batch = false;
    bool historical = false;
    int batchItems = 0;
    int created = 0;
    int updated = 0;
    int deleted = 0;
    int totalChanges = 0;
    int mergedEvents = 1;
    int primaryCreated = 0;
    int primaryUpdated = 0;
    int primaryDeleted = 0;
    QString contextName;
    qint64 primaryTrackId = 0;
    qint64 primaryClipId = 0;
    qint64 trackId = 0;
    qint64 clipId = 0;
    QString severity; // "ok" | "info" | "warning" | "error" | "muted"
    QStringList detailsBounded;
};

class ActivityTimelineModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int maxEntries READ maxEntries WRITE setMaxEntries NOTIFY maxEntriesChanged)
public:
    enum Roles {
        GroupIdRole = Qt::UserRole + 1,
        ActorRole,
        ClientIdRole,
        ClientLabelRole,
        IsLocalRole,
        KindRole,
        KindLabelRole,
        OperationRole,
        DescriptionRole,
        DetailRole,
        ResultRole,
        ResultLabelRole,
        ResultSymbolRole,
        RevisionRole,
        EventSeqRole,
        TimestampMsRole,
        TimeLabelRole,
        BatchRole,
        BatchItemsRole,
        CreatedRole,
        UpdatedRole,
        DeletedRole,
        TotalChangesRole,
        MergedEventsRole,
        TrackIdRole,
        ClipIdRole,
        HistoricalRole,
        SeverityRole,
        ErrorCodeRole,
        OpIdRole,
        BatchIdRole,
        DetailsRole,
    };
    Q_ENUM(Roles)

    explicit ActivityTimelineModel(QObject* parent = nullptr);
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return static_cast<int>(m_rows.size()); }
    int maxEntries() const { return m_maxEntries; }
    void setMaxEntries(int value);
    const QList<ActivityGroup>& groups() const { return m_rows; }

    void appendGroup(const ActivityGroup& group);
    void updateGroup(int row, const ActivityGroup& group);
    void clear();
    void setHistoricalGroups(const QList<ActivityGroup>& groups);
    void prependHistoricalGroups(const QList<ActivityGroup>& groups);

signals:
    void countChanged();
    void maxEntriesChanged();

private:
    QList<ActivityGroup> m_rows;
    int m_maxEntries = 200;
};

class ActivityFilterModel : public QSortFilterProxyModel {
    Q_OBJECT
    Q_PROPERTY(QString clientFilter READ clientFilter WRITE setClientFilter NOTIFY filtersChanged)
    Q_PROPERTY(QString operationFilter READ operationFilter WRITE setOperationFilter NOTIFY filtersChanged)
    Q_PROPERTY(QString resultFilter READ resultFilter WRITE setResultFilter NOTIFY filtersChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    explicit ActivityFilterModel(QObject* parent = nullptr);
    QString clientFilter() const { return m_clientFilter; }
    QString operationFilter() const { return m_operationFilter; }
    QString resultFilter() const { return m_resultFilter; }
    void setClientFilter(const QString& value);
    void setOperationFilter(const QString& value);
    void setResultFilter(const QString& value);
    int count() const { return rowCount(); }
    QHash<int, QByteArray> roleNames() const override;
    void setSourceModel(QAbstractItemModel* sourceModel) override;

signals:
    void filtersChanged();
    void countChanged();

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;

private:
    void refreshCount();

    QString m_clientFilter;
    QString m_operationFilter;
    QString m_resultFilter;
};

struct HighlightEntry {
    quint64 serial = 0;
    QString entityType; // "track" | "clip" | "note" | "notes" | "instrument" | "effect" | "mixer" | "automation" | "project"
    qint64 entityId = 0;
    qint64 trackId = 0;
    qint64 clipId = 0;
    HighlightKind kind = HighlightKind::Modified;
    QString actor;
    qint64 revision = 0;
    qint64 eventSeq = 0;
    qint64 expiresAtMs = 0;
    QString description;
};

class HighlightListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int maxEntries READ maxEntries WRITE setMaxEntries NOTIFY maxEntriesChanged)
public:
    enum Roles {
        EntityTypeRole = Qt::UserRole + 1,
        EntityIdRole,
        TrackIdRole,
        ClipIdRole,
        KindRole,
        KindLabelRole,
        SymbolRole,
        ActorRole,
        RevisionRole,
        EventSeqRole,
        ExpiresAtRole,
        DescriptionRole,
        SerialRole,
    };
    Q_ENUM(Roles)

    explicit HighlightListModel(QObject* parent = nullptr);
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return static_cast<int>(m_rows.size()); }
    int maxEntries() const { return m_maxEntries; }
    void setMaxEntries(int value);
    const QList<HighlightEntry>& entries() const { return m_rows; }

    void upsert(const HighlightEntry& entry);
    void removeEntity(const QString& entityType, qint64 entityId);
    void removeEntityPrefix(const QString& entityType, qint64 parentTrackId = 0, qint64 parentClipId = 0);
    void removeForTrack(qint64 trackId);
    void removeForClip(qint64 clipId);
    int removeExpired(qint64 nowMs);
    void clear();
    bool find(const QString& entityType, qint64 entityId, HighlightEntry& out) const;
    bool hasKind(const QString& entityType, qint64 entityId, HighlightKind kind) const;

signals:
    void countChanged();
    void maxEntriesChanged();
    void highlightChanged();

private:
    int rowFor(const QString& entityType, qint64 entityId, HighlightKind kind) const;
    QList<HighlightEntry> m_rows;
    int m_maxEntries = 256;
    quint64 m_nextSerial = 1;
};

} // namespace daw::ui
