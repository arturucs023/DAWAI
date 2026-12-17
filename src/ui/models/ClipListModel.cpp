#include "ui/models/ClipListModel.hpp"

#include "json/Json.hpp"

namespace daw::ui {
namespace {

QString sOf(const daw::json::Value* v, const QString& def = QString()) {
    return (v && v->isString()) ? QString::fromStdString(v->asString()) : def;
}
qint64 iOf(const daw::json::Value* v, qint64 def = 0) {
    return (v && v->isNumber()) ? v->asInt() : def;
}

} // namespace

ClipListModel::ClipListModel(QObject* parent)
    : QAbstractListModel(parent) {}

int ClipListModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

QVariant ClipListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) return QVariant();
    const Row& r = m_rows.at(index.row());
    switch (role) {
    case ClipIdRole: return r.id;
    case TrackIdRole: return r.trackId;
    case KindRole: return r.kind;
    case NameRole: return r.name;
    case StartTickRole: return r.startTick;
    case LengthTicksRole: return r.lengthTicks;
    case NoteCountRole: return r.noteCount;
    case SourcePathRole: return r.sourcePath;
    case ClipIndexRole: return index.row();
    default: return QVariant();
    }
}

QHash<int, QByteArray> ClipListModel::roleNames() const {
    return {
        {ClipIdRole, "clipId"},
        {TrackIdRole, "trackId"},
        {KindRole, "kind"},
        {NameRole, "name"},
        {StartTickRole, "startTick"},
        {LengthTicksRole, "lengthTicks"},
        {NoteCountRole, "noteCount"},
        {SourcePathRole, "sourcePath"},
        {ClipIndexRole, "clipIndex"},
    };
}

int ClipListModel::rowForId(qint64 clipId) const {
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).id == clipId) return i;
    }
    return -1;
}

bool ClipListModel::findClip(qint64 clipId, Row& out) const {
    const int row = rowForId(clipId);
    if (row < 0) return false;
    out = m_rows.at(row);
    return true;
}

void ClipListModel::clear() {
    if (m_rows.isEmpty()) return;
    beginResetModel();
    m_rows.clear();
    endResetModel();
    emit countChanged();
}

void ClipListModel::resetFromProjectJson(const daw::json::Value& project) {
    QList<Row> rows;
    if (const daw::json::Value* tracks = project.find("tracks"); tracks && tracks->isArray()) {
        for (const auto& t : tracks->asArray()) {
            const qint64 tid = iOf(t.find("id"));
            if (const auto* midi = t.find("midiClips"); midi && midi->isArray()) {
                for (const auto& c : midi->asArray()) {
                    Row r;
                    r.id = iOf(c.find("id"));
                    r.trackId = tid;
                    r.kind = QStringLiteral("midi");
                    r.name = sOf(c.find("name"), QStringLiteral("Clip"));
                    r.startTick = iOf(c.find("startTick"));
                    r.lengthTicks = iOf(c.find("lengthTicks"));
                    if (const auto* notes = c.find("notes"); notes && notes->isArray())
                        r.noteCount = static_cast<int>(notes->asArray().size());
                    rows.push_back(std::move(r));
                }
            }
            if (const auto* audio = t.find("audioClips"); audio && audio->isArray()) {
                for (const auto& c : audio->asArray()) {
                    Row r;
                    r.id = iOf(c.find("id"));
                    r.trackId = tid;
                    r.kind = QStringLiteral("audio");
                    r.name = sOf(c.find("name"), QStringLiteral("Audio"));
                    r.startTick = iOf(c.find("startTick"));
                    r.lengthTicks = iOf(c.find("lengthTicks"));
                    r.sourcePath = sOf(c.find("sourcePath"));
                    rows.push_back(std::move(r));
                }
            }
        }
    }
    beginResetModel();
    m_rows = std::move(rows);
    endResetModel();
    emit countChanged();
}

bool ClipListModel::upsertFromClipChangeJson(const daw::json::Value& data) {
    if (!data.isObject()) return false;
    Row r;
    r.id = iOf(data.find("id"));
    if (r.id == 0) return false;
    r.trackId = iOf(data.find("trackId"));
    r.kind = sOf(data.find("kind"), QStringLiteral("midi"));
    r.name = sOf(data.find("name"), QStringLiteral("Clip"));
    r.startTick = iOf(data.find("startTick"));
    r.lengthTicks = iOf(data.find("lengthTicks"), 1);
    if (const auto* nc = data.find("noteCount"); nc && nc->isNumber()) {
        r.noteCount = static_cast<int>(nc->asInt());
    } else if (const auto* notes = data.find("notes"); notes && notes->isArray()) {
        r.noteCount = static_cast<int>(notes->asArray().size());
    }
    r.sourcePath = sOf(data.find("sourcePath"));
    const int existing = rowForId(r.id);
    if (existing >= 0) {
        if (!data.find("noteCount") && !data.find("notes")) r.noteCount = m_rows.at(existing).noteCount;
        m_rows[existing] = r;
        const QModelIndex idx = index(existing, 0);
        emit dataChanged(idx, idx);
        return false;
    }
    const int pos = static_cast<int>(m_rows.size());
    beginInsertRows(QModelIndex(), pos, pos);
    m_rows.push_back(std::move(r));
    endInsertRows();
    emit countChanged();
    return true;
}

bool ClipListModel::removeById(qint64 clipId) {
    const int row = rowForId(clipId);
    if (row < 0) return false;
    beginRemoveRows(QModelIndex(), row, row);
    m_rows.removeAt(row);
    endRemoveRows();
    emit countChanged();
    return true;
}

bool ClipListModel::updateNoteCount(qint64 clipId, int noteCount) {
    const int row = rowForId(clipId);
    if (row < 0) return false;
    if (m_rows[row].noteCount == noteCount) return false;
    m_rows[row].noteCount = noteCount;
    const QModelIndex idx = index(row, 0);
    emit dataChanged(idx, idx, {NoteCountRole});
    return true;
}

ClipFilterModel::ClipFilterModel(QObject* parent)
    : QSortFilterProxyModel(parent) {
    setDynamicSortFilter(true);
}

void ClipFilterModel::setSourceClipModel(ClipListModel* source) {
    setSourceModel(source);
    if (source) {
        connect(source, &QAbstractItemModel::modelReset, this, &ClipFilterModel::countChanged);
        connect(source, &QAbstractItemModel::rowsInserted, this, &ClipFilterModel::countChanged);
        connect(source, &QAbstractItemModel::rowsRemoved, this, &ClipFilterModel::countChanged);
        connect(source, &QAbstractItemModel::dataChanged, this, [this]() {
            invalidateFilter();
            emit countChanged();
        });
    }
    invalidateFilter();
    emit countChanged();
}

void ClipFilterModel::setTrackId(qint64 trackId) {
    if (m_trackId == trackId) return;
    m_trackId = trackId;
    invalidateFilter();
    emit trackIdChanged();
    emit countChanged();
}

void ClipFilterModel::refreshFilter() {
    invalidateFilter();
    emit countChanged();
}

QHash<int, QByteArray> ClipFilterModel::roleNames() const {
    if (sourceModel()) return sourceModel()->roleNames();
    return {};
}

bool ClipFilterModel::filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const {
    if (!sourceModel()) return false;
    const QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
    return idx.data(ClipListModel::TrackIdRole).toLongLong() == m_trackId;
}

} // namespace daw::ui
