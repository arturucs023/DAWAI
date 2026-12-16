#include "ui/models/MidiNoteModel.hpp"

#include "json/Json.hpp"

namespace daw::ui {
namespace {

qint64 iOf(const daw::json::Value* v, qint64 def = 0) {
    return (v && v->isNumber()) ? v->asInt() : def;
}

QList<MidiNoteModel::Row> parseNotes(const daw::json::Value* notes) {
    QList<MidiNoteModel::Row> rows;
    if (!notes || !notes->isArray()) return rows;
    for (const auto& n : notes->asArray()) {
        MidiNoteModel::Row r;
        r.id = iOf(n.find("id"));
        r.pitch = static_cast<int>(iOf(n.find("pitch"), 60));
        r.startTick = iOf(n.find("startTick"));
        r.lengthTicks = iOf(n.find("lengthTicks"), 1);
        r.velocity = static_cast<int>(iOf(n.find("velocity"), 100));
        r.channel = static_cast<int>(iOf(n.find("channel"), 0));
        r.probability = static_cast<int>(iOf(n.find("probability"), 100));
        rows.push_back(r);
    }
    return rows;
}

} // namespace

MidiNoteModel::MidiNoteModel(QObject* parent)
    : QAbstractListModel(parent) {}

int MidiNoteModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

QVariant MidiNoteModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) return QVariant();
    const Row& r = m_rows.at(index.row());
    switch (role) {
    case NoteIdRole: return r.id;
    case PitchRole: return r.pitch;
    case StartTickRole: return r.startTick;
    case LengthTicksRole: return r.lengthTicks;
    case VelocityRole: return r.velocity;
    case ChannelRole: return r.channel;
    case ProbabilityRole: return r.probability;
    case NoteIndexRole: return index.row();
    default: return QVariant();
    }
}

QHash<int, QByteArray> MidiNoteModel::roleNames() const {
    return {
        {NoteIdRole, "noteId"},
        {PitchRole, "pitch"},
        {StartTickRole, "startTick"},
        {LengthTicksRole, "lengthTicks"},
        {VelocityRole, "velocity"},
        {ChannelRole, "channel"},
        {ProbabilityRole, "probability"},
        {NoteIndexRole, "noteIndex"},
    };
}

void MidiNoteModel::clear() {
    if (m_rows.isEmpty() && m_clipId == 0) return;
    beginResetModel();
    m_rows.clear();
    const bool clipChanged = m_clipId != 0;
    m_clipId = 0;
    endResetModel();
    emit countChanged();
    if (clipChanged) emit clipIdChanged();
}

void MidiNoteModel::resetFromClipJson(qint64 requestedClipId, const daw::json::Value& clipJson) {
    const auto rows = parseNotes(clipJson.find("notes"));
    beginResetModel();
    m_rows = rows;
    const bool clipChanged = m_clipId != requestedClipId;
    m_clipId = requestedClipId;
    endResetModel();
    emit countChanged();
    if (clipChanged) emit clipIdChanged();
}

void MidiNoteModel::resetFromNotesArray(qint64 requestedClipId, const daw::json::Value& notes) {
    const auto rows = parseNotes(&notes);
    beginResetModel();
    m_rows = rows;
    const bool clipChanged = m_clipId != requestedClipId;
    m_clipId = requestedClipId;
    endResetModel();
    emit countChanged();
    if (clipChanged) emit clipIdChanged();
}

} // namespace daw::ui
