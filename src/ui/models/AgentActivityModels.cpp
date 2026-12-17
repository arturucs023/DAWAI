#include "ui/models/AgentActivityModels.hpp"

#include "json/Json.hpp"

#include <QDateTime>
#include <QTime>
#include <algorithm>

namespace daw::ui {
namespace {

QString strOf(const daw::json::Value* v, const QString& def = QString()) {
    return (v && v->isString()) ? QString::fromStdString(v->asString()) : def;
}
qint64 intOf(const daw::json::Value* v, qint64 def = 0) {
    return (v && v->isNumber()) ? v->asInt() : def;
}
bool boolOf(const daw::json::Value* v, bool def = false) {
    return (v && v->isBool()) ? v->asBool() : def;
}

QString timeLabel(qint64 ms) {
    if (ms <= 0) return QStringLiteral("--:--:--");
    return QDateTime::fromMSecsSinceEpoch(ms).time().toString(QStringLiteral("HH:mm:ss"));
}

int highlightPriority(HighlightKind kind) {
    switch (kind) {
    case HighlightKind::Conflict: return 60;
    case HighlightKind::Pending: return 50;
    case HighlightKind::Created: return 40;
    case HighlightKind::Modified: return 30;
    case HighlightKind::Deleted: return 25;
    case HighlightKind::Selected: return 10;
    }
    return 0;
}

} // namespace

QString sanitizeClientLabel(const QString& raw) {
    // Las etiquetas son metadatos declarados por el cliente: se muestran
    // acotadas y saneadas; nunca se interpretan como HTML ni como identidad.
    QString out;
    out.reserve(std::min<int>(raw.size(), 64));
    bool lastSpace = false;
    for (QChar c : raw) {
        const ushort u = c.unicode();
        if (u < 0x20 || u == 0x7f) continue;
        if (u == '<' || u == '>' || u == '&' || u == '"') continue;
        if (u == 0x200e || u == 0x200f || u == 0x202a || u == 0x202b || u == 0x202c ||
            u == 0x202d || u == 0x202e || u == 0x2066 || u == 0x2067 || u == 0x2068 || u == 0x2069)
            continue;
        if (c.isSpace()) {
            if (lastSpace || out.isEmpty()) continue;
            lastSpace = true;
            out.append(QLatin1Char(' '));
            continue;
        }
        lastSpace = false;
        if (out.size() >= 64) break;
        out.append(c);
    }
    return out.trimmed();
}

QString shortClientId(const QString& clientId) {
    QString s = clientId;
    if (s.startsWith(QStringLiteral("client:"))) s = s.mid(7);
    if (s.startsWith(QStringLiteral("cli_"))) s = s.mid(4);
    if (s.size() > 6) s = s.right(6);
    return s;
}

// ---------------------------------------------------------------------------
// AgentClientModel
// ---------------------------------------------------------------------------

AgentClientModel::AgentClientModel(QObject* parent) : QAbstractListModel(parent) {}

int AgentClientModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

QVariant AgentClientModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) return {};
    const AgentClientRow& r = m_rows.at(index.row());
    const bool isSelected = !m_selectedActor.isEmpty() ? r.actor == m_selectedActor : false;
    switch (role) {
    case ClientIdRole: return r.clientId;
    case ActorRole: return r.actor;
    case LabelRole: return r.label;
    case ProfileRole: return r.profile;
    case IsLocalRole: return r.isLocal;
    case IsExternalRole: return !r.isLocal;
    case ConnectedKnownRole: return r.connectedKnown;
    case ConnectedRole: return r.connected;
    case SelectedRole: return isSelected;
    case ActiveConnectionsRole: return r.activeConnections;
    case OperationCountRole: return r.operationCount;
    case LastEventSeqRole: return r.lastEventSeq;
    case DisplayNameRole: {
        if (r.isLocal) return QStringLiteral("Este Studio (local)");
        if (!r.label.isEmpty()) return r.label;
        return QStringLiteral("Cliente externo ") + shortClientId(r.clientId.isEmpty() ? r.actor : r.clientId);
    }
    case StatusTextRole: {
        if (!r.connectedKnown) return QStringLiteral("Estado desconocido");
        if (!r.connected) return QStringLiteral("Desconectado");
        return r.activeConnections > 1 ? QStringLiteral("Conectado (%1 conexiones)").arg(r.activeConnections)
                                       : QStringLiteral("Conectado");
    }
    case MetadataTextRole: {
        QStringList parts;
        if (!r.profile.isEmpty()) parts << QStringLiteral("perfil ") + r.profile;
        if (!r.isLocal) parts << (r.label.isEmpty() ? QStringLiteral("sin etiqueta") : QStringLiteral("etiqueta declarada"));
        if (r.operationCount > 0) parts << QStringLiteral("%1 ops").arg(r.operationCount);
        return parts.join(QStringLiteral(" · "));
    }
    default: return {};
    }
}

QHash<int, QByteArray> AgentClientModel::roleNames() const {
    return {
        {ClientIdRole, "clientId"}, {ActorRole, "actor"}, {LabelRole, "label"}, {ProfileRole, "profile"},
        {IsLocalRole, "isLocal"}, {IsExternalRole, "isExternal"}, {ConnectedKnownRole, "connectedKnown"},
        {ConnectedRole, "connected"}, {SelectedRole, "selected"}, {ActiveConnectionsRole, "activeConnections"},
        {OperationCountRole, "operationCount"}, {LastEventSeqRole, "lastEventSeq"},
        {DisplayNameRole, "displayName"}, {StatusTextRole, "statusText"}, {MetadataTextRole, "metadataText"},
    };
}

void AgentClientModel::rebuild(const QList<AgentClientRow>& rows) {
    beginResetModel();
    m_rows = rows;
    endResetModel();
    emit countChanged();
    emit changed();
}

void AgentClientModel::clear() {
    if (m_rows.isEmpty() && m_selectedActor.isEmpty()) return;
    m_selectedActor.clear();
    rebuild(QList<AgentClientRow>());
}

void AgentClientModel::setLocalActor(const QString& actor, const QString& clientId, const QString& profile) {
    if (m_localActor == actor && actor.isEmpty()) return;
    m_localActor = actor;
    if (actor.isEmpty()) return;
    bool found = false;
    for (auto& r : m_rows) {
        if (r.actor == actor) {
            r.isLocal = true;
            if (!clientId.isEmpty()) r.clientId = clientId;
            if (!profile.isEmpty()) r.profile = profile;
            found = true;
        } else {
            r.isLocal = false;
        }
    }
    if (!found) {
        AgentClientRow row;
        row.actor = actor;
        row.clientId = clientId;
        row.profile = profile;
        row.isLocal = true;
        row.connectedKnown = true;
        row.connected = true;
        m_rows.prepend(row);
    }
    if (!m_rows.isEmpty()) emit dataChanged(index(0, 0), index(static_cast<int>(m_rows.size()) - 1, 0));
    emit countChanged();
    emit changed();
}

void AgentClientModel::mergeClientsJson(const QByteArray& jsonBytes) {
    auto parsed = daw::json::parse(std::string(jsonBytes.constData(), static_cast<size_t>(jsonBytes.size())));
    if (!parsed.value || !parsed.value->isObject()) return;
    const daw::json::Value* clients = parsed.value->find("clients");
    if (!clients || !clients->isArray()) return;
    QList<AgentClientRow> next = m_rows;
    auto findRow = [&](const QString& actor, const QString& clientId) -> int {
        for (int i = 0; i < next.size(); ++i) {
            if ((!actor.isEmpty() && next[i].actor == actor) ||
                (!clientId.isEmpty() && next[i].clientId == clientId)) return i;
        }
        return -1;
    };
    for (const auto& cv : clients->asArray()) {
        if (!cv.isObject()) continue;
        const QString actor = strOf(cv.find("actor"));
        const QString clientId = strOf(cv.find("clientId"));
        if (actor.isEmpty() && clientId.isEmpty()) continue;
        int idx = findRow(actor, clientId);
        if (idx < 0) {
            if (next.size() >= 32) continue;
            AgentClientRow row;
            row.actor = actor;
            row.clientId = clientId;
            next.append(row);
            idx = next.size() - 1;
        }
        AgentClientRow& r = next[idx];
        if (!clientId.isEmpty()) r.clientId = clientId;
        if (!actor.isEmpty()) r.actor = actor;
        r.profile = strOf(cv.find("profile"), r.profile);
        const QString label = sanitizeClientLabel(strOf(cv.find("label")));
        r.label = label;
        r.connectedKnown = true;
        r.connected = boolOf(cv.find("connected"), false);
        r.activeConnections = static_cast<int>(intOf(cv.find("activeConnections"), 0));
        r.isLocal = !m_localActor.isEmpty() && r.actor == m_localActor;
    }
    if (!m_localActor.isEmpty()) {
        int localIdx = findRow(m_localActor, QString());
        if (localIdx < 0) {
            if (next.size() < 32) {
                AgentClientRow row;
                row.actor = m_localActor;
                row.isLocal = true;
                row.connectedKnown = true;
                row.connected = true;
                next.append(row);
            }
        } else {
            next[localIdx].isLocal = true;
        }
    }
    // Orden estable: externos primero, luego locales; conectados antes que desconocidos.
    std::stable_sort(next.begin(), next.end(), [](const AgentClientRow& a, const AgentClientRow& b) {
        if (a.isLocal != b.isLocal) return !a.isLocal;
        if (a.connectedKnown && b.connectedKnown && a.connected != b.connected) return a.connected;
        return false;
    });
    if (next.size() == m_rows.size()) {
        bool same = true;
        for (int i = 0; i < next.size(); ++i) {
            const AgentClientRow& a = next[i];
            const AgentClientRow& b = m_rows[i];
            if (a.actor != b.actor || a.clientId != b.clientId || a.label != b.label || a.profile != b.profile ||
                a.connected != b.connected || a.connectedKnown != b.connectedKnown ||
                a.activeConnections != b.activeConnections || a.isLocal != b.isLocal) {
                same = false;
                break;
            }
        }
        if (same) return;
    }
    rebuild(next);
}

void AgentClientModel::recordEvent(const QString& actor, const QString& clientId, qint64 eventSeq, qint64 revision) {
    if (actor.isEmpty() && clientId.isEmpty()) return;
    int idx = -1;
    for (int i = 0; i < m_rows.size(); ++i) {
        if ((!actor.isEmpty() && m_rows[i].actor == actor) ||
            (!clientId.isEmpty() && m_rows[i].clientId == clientId)) { idx = i; break; }
    }
    if (idx < 0) {
        if (m_rows.size() >= 32) return;
        AgentClientRow row;
        row.actor = actor;
        row.clientId = clientId;
        row.isLocal = !m_localActor.isEmpty() && actor == m_localActor;
        beginInsertRows(QModelIndex(), static_cast<int>(m_rows.size()), static_cast<int>(m_rows.size()));
        m_rows.append(row);
        endInsertRows();
        emit countChanged();
        idx = m_rows.size() - 1;
    }
    AgentClientRow& r = m_rows[idx];
    ++r.operationCount;
    if (eventSeq > r.lastEventSeq) r.lastEventSeq = eventSeq;
    if (revision > r.lastRevision) r.lastRevision = revision;
    emit dataChanged(index(idx, 0), index(idx, 0));
    emit changed();
}

void AgentClientModel::setSelectedActor(const QString& actor) {
    if (m_selectedActor == actor) return;
    m_selectedActor = actor;
    if (!m_rows.isEmpty()) emit dataChanged(index(0, 0), index(static_cast<int>(m_rows.size()) - 1, 0));
    emit changed();
}

void AgentClientModel::resetSelection() { setSelectedActor(QString()); }

bool AgentClientModel::rowForActor(const QString& actor, AgentClientRow& out) const {
    if (actor.isEmpty()) return false;
    for (const auto& r : m_rows) {
        if (r.actor == actor) { out = r; return true; }
    }
    return false;
}

QString AgentClientModel::displayNameForActor(const QString& actor) const {
    AgentClientRow r;
    if (!rowForActor(actor, r)) {
        return actor.isEmpty() ? QStringLiteral("Cliente externo") : QStringLiteral("Cliente ") + shortClientId(actor);
    }
    if (r.isLocal) return QStringLiteral("Este Studio (local)");
    if (!r.label.isEmpty()) return r.label;
    return QStringLiteral("Cliente externo ") + shortClientId(r.clientId.isEmpty() ? r.actor : r.clientId);
}

// ---------------------------------------------------------------------------
// ActivityTimelineModel
// ---------------------------------------------------------------------------

ActivityTimelineModel::ActivityTimelineModel(QObject* parent) : QAbstractListModel(parent) {}

int ActivityTimelineModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

QVariant ActivityTimelineModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) return {};
    const ActivityGroup& g = m_rows.at(index.row());
    switch (role) {
    case GroupIdRole: return QVariant::fromValue<qulonglong>(g.groupId);
    case ActorRole: return g.actor;
    case ClientIdRole: return g.clientId;
    case ClientLabelRole: return g.clientLabel;
    case IsLocalRole: return g.isLocal;
    case KindRole: return activityKindKey(g.kind);
    case KindLabelRole: return activityKindLabel(g.kind);
    case OperationRole: return g.operation;
    case DescriptionRole: return g.description;
    case DetailRole: return g.detail;
    case ResultRole: return activityResultKey(g.result);
    case ResultLabelRole: return activityResultLabel(g.result);
    case ResultSymbolRole: return activityResultSymbol(g.result);
    case RevisionRole: return QVariant::fromValue<qlonglong>(g.revision);
    case EventSeqRole: return QVariant::fromValue<qlonglong>(g.eventSeq);
    case TimestampMsRole: return QVariant::fromValue<qlonglong>(g.lastTimestampMs > 0 ? g.lastTimestampMs : g.timestampMs);
    case TimeLabelRole: return timeLabel(g.lastTimestampMs > 0 ? g.lastTimestampMs : g.timestampMs);
    case BatchRole: return g.batch;
    case BatchItemsRole: return g.batchItems;
    case CreatedRole: return g.created;
    case UpdatedRole: return g.updated;
    case DeletedRole: return g.deleted;
    case TotalChangesRole: return g.totalChanges;
    case MergedEventsRole: return g.mergedEvents;
    case TrackIdRole: return QVariant::fromValue<qlonglong>(g.trackId);
    case ClipIdRole: return QVariant::fromValue<qlonglong>(g.clipId);
    case HistoricalRole: return g.historical;
    case SeverityRole: return g.severity;
    case ErrorCodeRole: return g.errorCode;
    case OpIdRole: return g.opId;
    case BatchIdRole: return g.batchId;
    case DetailsRole: return g.detailsBounded;
    default: return {};
    }
}

QHash<int, QByteArray> ActivityTimelineModel::roleNames() const {
    return {
        {GroupIdRole, "groupId"}, {ActorRole, "actor"}, {ClientIdRole, "clientId"},
        {ClientLabelRole, "clientLabel"}, {IsLocalRole, "isLocal"}, {KindRole, "kind"},
        {KindLabelRole, "kindLabel"}, {OperationRole, "operation"}, {DescriptionRole, "description"},
        {DetailRole, "detail"}, {ResultRole, "result"}, {ResultLabelRole, "resultLabel"},
        {ResultSymbolRole, "resultSymbol"}, {RevisionRole, "revision"}, {EventSeqRole, "eventSeq"},
        {TimestampMsRole, "timestampMs"}, {TimeLabelRole, "timeLabel"}, {BatchRole, "batch"},
        {BatchItemsRole, "batchItems"}, {CreatedRole, "created"}, {UpdatedRole, "updated"},
        {DeletedRole, "deleted"}, {TotalChangesRole, "totalChanges"}, {MergedEventsRole, "mergedEvents"},
        {TrackIdRole, "trackId"}, {ClipIdRole, "clipId"}, {HistoricalRole, "historical"},
        {SeverityRole, "severity"}, {ErrorCodeRole, "errorCode"}, {OpIdRole, "opId"},
        {BatchIdRole, "batchId"}, {DetailsRole, "detailsList"},
    };
}

void ActivityTimelineModel::setMaxEntries(int value) {
    value = std::max(10, std::min(1000, value));
    if (m_maxEntries == value) return;
    m_maxEntries = value;
    emit maxEntriesChanged();
    if (m_rows.size() > m_maxEntries) {
        const int removeCount = m_rows.size() - m_maxEntries;
        beginRemoveRows(QModelIndex(), 0, removeCount - 1);
        while (m_rows.size() > m_maxEntries) m_rows.removeFirst();
        endRemoveRows();
        emit countChanged();
    }
}

void ActivityTimelineModel::appendGroup(const ActivityGroup& group) {
    if (m_rows.size() >= m_maxEntries) {
        beginRemoveRows(QModelIndex(), 0, 0);
        m_rows.removeFirst();
        endRemoveRows();
        emit countChanged();
    }
    const int row = static_cast<int>(m_rows.size());
    beginInsertRows(QModelIndex(), row, row);
    m_rows.append(group);
    endInsertRows();
    emit countChanged();
}

void ActivityTimelineModel::updateGroup(int row, const ActivityGroup& group) {
    if (row < 0 || row >= m_rows.size()) return;
    m_rows[row] = group;
    const QModelIndex idx = index(row, 0);
    emit dataChanged(idx, idx);
}

void ActivityTimelineModel::clear() {
    if (m_rows.isEmpty()) return;
    beginResetModel();
    m_rows.clear();
    endResetModel();
    emit countChanged();
}

void ActivityTimelineModel::setHistoricalGroups(const QList<ActivityGroup>& groups) {
    prependHistoricalGroups(groups);
}

void ActivityTimelineModel::prependHistoricalGroups(const QList<ActivityGroup>& groups) {
    if (groups.isEmpty()) return;
    QList<ActivityGroup> incoming = groups;
    QList<ActivityGroup> merged;
    auto sameEvent = [](const ActivityGroup& a, const ActivityGroup& b) {
        return a.eventSeq != 0 && a.eventSeq == b.eventSeq && a.operation == b.operation && a.actor == b.actor;
    };
    for (const auto& g : incoming) {
        bool seen = false;
        for (const auto& e : m_rows) if (sameEvent(g, e)) { seen = true; break; }
        if (seen) continue;
        bool dupIn = false;
        for (const auto& e : merged) if (sameEvent(g, e)) { dupIn = true; break; }
        if (!dupIn) merged.append(g);
    }
    for (const auto& g : m_rows) {
        bool seen = false;
        for (const auto& e : merged) if (sameEvent(g, e)) { seen = true; break; }
        if (!seen) merged.append(g);
    }
    while (merged.size() > m_maxEntries) merged.removeFirst();
    beginResetModel();
    m_rows = merged;
    endResetModel();
    emit countChanged();
}

// ---------------------------------------------------------------------------
// ActivityFilterModel
// ---------------------------------------------------------------------------

ActivityFilterModel::ActivityFilterModel(QObject* parent) : QSortFilterProxyModel(parent) {
    setDynamicSortFilter(true);
}

void ActivityFilterModel::setSourceModel(QAbstractItemModel* sourceModel) {
    QSortFilterProxyModel::setSourceModel(sourceModel);
    if (sourceModel) {
        connect(sourceModel, &QAbstractItemModel::rowsInserted, this, [this]() { emit countChanged(); });
        connect(sourceModel, &QAbstractItemModel::rowsRemoved, this, [this]() { emit countChanged(); });
        connect(sourceModel, &QAbstractItemModel::modelReset, this, [this]() { emit countChanged(); });
        connect(sourceModel, &QAbstractItemModel::dataChanged, this, [this]() { emit countChanged(); });
    }
    emit countChanged();
}

void ActivityFilterModel::setClientFilter(const QString& value) {
    if (m_clientFilter == value) return;
    m_clientFilter = value;
    invalidateFilter();
    emit filtersChanged();
    emit countChanged();
}

void ActivityFilterModel::setOperationFilter(const QString& value) {
    if (m_operationFilter == value) return;
    m_operationFilter = value;
    invalidateFilter();
    emit filtersChanged();
    emit countChanged();
}

void ActivityFilterModel::setResultFilter(const QString& value) {
    if (m_resultFilter == value) return;
    m_resultFilter = value;
    invalidateFilter();
    emit filtersChanged();
    emit countChanged();
}

QHash<int, QByteArray> ActivityFilterModel::roleNames() const {
    if (sourceModel()) return sourceModel()->roleNames();
    return {};
}

void ActivityFilterModel::refreshCount() { emit countChanged(); }

bool ActivityFilterModel::filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const {
    if (!sourceModel()) return false;
    const QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
    if (!m_clientFilter.isEmpty() && m_clientFilter != QStringLiteral("all") &&
        idx.data(ActivityTimelineModel::ActorRole).toString() != m_clientFilter)
        return false;
    if (!m_operationFilter.isEmpty() && m_operationFilter != QStringLiteral("all") &&
        idx.data(ActivityTimelineModel::KindRole).toString() != m_operationFilter)
        return false;
    if (!m_resultFilter.isEmpty() && m_resultFilter != QStringLiteral("all") &&
        idx.data(ActivityTimelineModel::ResultRole).toString() != m_resultFilter)
        return false;
    return true;
}

// ---------------------------------------------------------------------------
// HighlightListModel
// ---------------------------------------------------------------------------

HighlightListModel::HighlightListModel(QObject* parent) : QAbstractListModel(parent) {}

int HighlightListModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

QVariant HighlightListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) return {};
    const HighlightEntry& h = m_rows.at(index.row());
    switch (role) {
    case EntityTypeRole: return h.entityType;
    case EntityIdRole: return QVariant::fromValue<qlonglong>(h.entityId);
    case TrackIdRole: return QVariant::fromValue<qlonglong>(h.trackId);
    case ClipIdRole: return QVariant::fromValue<qlonglong>(h.clipId);
    case KindRole: return highlightKindKey(h.kind);
    case KindLabelRole: return highlightKindLabel(h.kind);
    case SymbolRole: return highlightKindSymbol(h.kind);
    case ActorRole: return h.actor;
    case RevisionRole: return QVariant::fromValue<qlonglong>(h.revision);
    case EventSeqRole: return QVariant::fromValue<qlonglong>(h.eventSeq);
    case ExpiresAtRole: return QVariant::fromValue<qlonglong>(h.expiresAtMs);
    case DescriptionRole: return h.description;
    case SerialRole: return QVariant::fromValue<qulonglong>(h.serial);
    default: return {};
    }
}

QHash<int, QByteArray> HighlightListModel::roleNames() const {
    return {
        {EntityTypeRole, "entityType"}, {EntityIdRole, "entityId"}, {TrackIdRole, "trackId"},
        {ClipIdRole, "clipId"}, {KindRole, "kind"}, {KindLabelRole, "kindLabel"},
        {SymbolRole, "symbol"}, {ActorRole, "actor"}, {RevisionRole, "revision"},
        {EventSeqRole, "eventSeq"}, {ExpiresAtRole, "expiresAt"}, {DescriptionRole, "description"},
        {SerialRole, "serial"},
    };
}

void HighlightListModel::setMaxEntries(int value) {
    value = std::max(16, std::min(1000, value));
    if (m_maxEntries == value) return;
    m_maxEntries = value;
    emit maxEntriesChanged();
    if (m_rows.size() > m_maxEntries) {
        const int removeCount = m_rows.size() - m_maxEntries;
        beginRemoveRows(QModelIndex(), 0, removeCount - 1);
        while (m_rows.size() > m_maxEntries) m_rows.removeFirst();
        endRemoveRows();
        emit countChanged();
        emit highlightChanged();
    }
}

int HighlightListModel::rowFor(const QString& entityType, qint64 entityId, HighlightKind kind) const {
    for (int i = 0; i < m_rows.size(); ++i) {
        const HighlightEntry& e = m_rows.at(i);
        if (e.entityType == entityType && e.entityId == entityId && e.kind == kind) return i;
    }
    return -1;
}

void HighlightListModel::upsert(const HighlightEntry& in) {
    HighlightEntry e = in;
    if (e.entityType.isEmpty()) return;
    const int row = rowFor(e.entityType, e.entityId, e.kind);
    if (row >= 0) {
        e.serial = m_rows.at(row).serial;
        m_rows[row] = e;
        const QModelIndex idx = index(row, 0);
        emit dataChanged(idx, idx);
        emit highlightChanged();
        return;
    }
    while (m_rows.size() >= m_maxEntries) {
        beginRemoveRows(QModelIndex(), 0, 0);
        m_rows.removeFirst();
        endRemoveRows();
    }
    e.serial = m_nextSerial++;
    const int pos = static_cast<int>(m_rows.size());
    beginInsertRows(QModelIndex(), pos, pos);
    m_rows.append(e);
    endInsertRows();
    emit countChanged();
    emit highlightChanged();
}

void HighlightListModel::removeEntity(const QString& entityType, qint64 entityId) {
    for (int i = m_rows.size() - 1; i >= 0; --i) {
        if (m_rows.at(i).entityType == entityType && m_rows.at(i).entityId == entityId) {
            beginRemoveRows(QModelIndex(), i, i);
            m_rows.removeAt(i);
            endRemoveRows();
        }
    }
    emit countChanged();
    emit highlightChanged();
}

void HighlightListModel::removeEntityPrefix(const QString& entityType, qint64 parentTrackId, qint64 parentClipId) {
    bool any = false;
    for (int i = m_rows.size() - 1; i >= 0; --i) {
        const HighlightEntry& h = m_rows.at(i);
        bool match = h.entityType == entityType;
        if (match && parentTrackId != 0 && h.trackId != 0) match = h.trackId == parentTrackId;
        if (match && parentClipId != 0 && h.clipId != 0) match = h.clipId == parentClipId;
        if (!match) continue;
        beginRemoveRows(QModelIndex(), i, i);
        m_rows.removeAt(i);
        endRemoveRows();
        any = true;
    }
    if (any) {
        emit countChanged();
        emit highlightChanged();
    }
}

void HighlightListModel::removeForTrack(qint64 trackId) {
    if (trackId == 0) return;
    bool any = false;
    for (int i = m_rows.size() - 1; i >= 0; --i) {
        const HighlightEntry& h = m_rows.at(i);
        const bool match = h.trackId == trackId ||
                           (h.entityType == QStringLiteral("track") && h.entityId == trackId) ||
                           ((h.entityType == QStringLiteral("instrument") || h.entityType == QStringLiteral("mixer")) &&
                            h.entityId == trackId);
        if (!match) continue;
        beginRemoveRows(QModelIndex(), i, i);
        m_rows.removeAt(i);
        endRemoveRows();
        any = true;
    }
    if (any) {
        emit countChanged();
        emit highlightChanged();
    }
}

void HighlightListModel::removeForClip(qint64 clipId) {
    if (clipId == 0) return;
    bool any = false;
    for (int i = m_rows.size() - 1; i >= 0; --i) {
        const HighlightEntry& h = m_rows.at(i);
        const bool match = h.clipId == clipId ||
                           ((h.entityType == QStringLiteral("clip") || h.entityType == QStringLiteral("notes")) &&
                            h.entityId == clipId);
        if (!match) continue;
        beginRemoveRows(QModelIndex(), i, i);
        m_rows.removeAt(i);
        endRemoveRows();
        any = true;
    }
    if (any) {
        emit countChanged();
        emit highlightChanged();
    }
}

int HighlightListModel::removeExpired(qint64 nowMs) {
    int removed = 0;
    for (int i = m_rows.size() - 1; i >= 0; --i) {
        if (m_rows.at(i).expiresAtMs > 0 && m_rows.at(i).expiresAtMs <= nowMs) {
            beginRemoveRows(QModelIndex(), i, i);
            m_rows.removeAt(i);
            endRemoveRows();
            ++removed;
        }
    }
    if (removed > 0) {
        emit countChanged();
        emit highlightChanged();
    }
    return removed;
}

void HighlightListModel::clear() {
    if (m_rows.isEmpty()) return;
    beginResetModel();
    m_rows.clear();
    endResetModel();
    emit countChanged();
    emit highlightChanged();
}

bool HighlightListModel::find(const QString& entityType, qint64 entityId, HighlightEntry& out) const {
    int best = -1;
    int bestPriority = -1;
    quint64 bestSerial = 0;
    for (int i = 0; i < m_rows.size(); ++i) {
        const HighlightEntry& h = m_rows.at(i);
        if (h.entityType != entityType || h.entityId != entityId) continue;
        const int p = highlightPriority(h.kind);
        if (p > bestPriority || (p == bestPriority && h.serial > bestSerial)) {
            best = i;
            bestPriority = p;
            bestSerial = h.serial;
        }
    }
    if (best < 0) return false;
    out = m_rows.at(best);
    return true;
}

bool HighlightListModel::hasKind(const QString& entityType, qint64 entityId, HighlightKind kind) const {
    return rowFor(entityType, entityId, kind) >= 0;
}

} // namespace daw::ui
