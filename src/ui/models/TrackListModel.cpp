#include "ui/models/TrackListModel.hpp"

#include <algorithm>

#include "json/Json.hpp"

namespace daw::ui {
namespace {

QString sOf(const daw::json::Value* v, const QString& def = QString()) {
    return (v && v->isString()) ? QString::fromStdString(v->asString()) : def;
}
double dOf(const daw::json::Value* v, double def = 0.0) {
    return (v && v->isNumber()) ? v->asDouble() : def;
}
qint64 iOf(const daw::json::Value* v, qint64 def = 0) {
    return (v && v->isNumber()) ? v->asInt() : def;
}
bool bOf(const daw::json::Value* v, bool def = false) {
    return (v && v->isBool()) ? v->asBool() : def;
}

QString instrumentLabel(const daw::json::Value* ins) {
    if (!ins || ins->isNull() || !ins->isObject()) return QString();
    const QString kind = sOf(ins->find("kind"));
    const QString preset = sOf(ins->find("preset"));
    if (kind.startsWith(QStringLiteral("dawai.sampler:"))) {
        const QString path = kind.mid(14);
        const int slash = std::max(path.lastIndexOf('/'), path.lastIndexOf('\\'));
        return slash >= 0 ? path.mid(slash + 1) : path;
    }
    if (!preset.isEmpty()) return preset;
    const int colon = kind.indexOf(':');
    return colon >= 0 ? kind.mid(colon + 1) : kind;
}

QString instrumentParamsSummary(const daw::json::Value* ins, const daw::json::Value* extra) {
    // Resumen acotado y real de parametros autoritativos del instrumento.
    // El ChangeSet trae `data` (instrumento) y a veces `params` dentro de el.
    const daw::json::Value* params = nullptr;
    if (ins && ins->isObject()) params = ins->find("params");
    if ((!params || !params->isArray()) && extra && extra->isObject()) {
        if (const auto* inner = extra->find("params"); inner && inner->isArray()) params = inner;
    }
    if (!params || !params->isArray()) return QString();
    QStringList parts;
    for (const auto& p : params->asArray()) {
        if (parts.size() >= 8) { parts << QStringLiteral("..."); break; }
        if (!p.isObject()) continue;
        const qint64 id = iOf(p.find("id"));
        const QString key = sOf(p.find("name"));
        const daw::json::Value* val = p.find("value");
        QString vs;
        if (val && val->isNumber()) {
            const double d = val->asDouble();
            vs = QString::number(d, 'g', 4);
        } else if (val && val->isString()) {
            vs = QString::fromStdString(val->asString());
        }
        if (!vs.isEmpty()) parts << QStringLiteral("%1=%2").arg(key.isEmpty() ? QString::number(id) : key, vs);
    }
    return parts.join(QStringLiteral(" · "));
}

QString effectsSummary(const daw::json::Value* t) {
    if (!t || !t->isObject()) return QString();
    const auto* effs = t->find("effects");
    if (!effs || !effs->isArray()) return QString();
    QStringList parts;
    int count = 0;
    for (const auto& e : effs->asArray()) {
        ++count;
        if (parts.size() >= 4) { parts << QStringLiteral("..."); break; }
        if (!e.isObject()) continue;
        QString kind = sOf(e.find("kind"));
        if (kind.isEmpty()) kind = sOf(e.find("pluginClassId"));
        if (kind.isEmpty()) kind = QStringLiteral("efecto");
        const bool enabled = bOf(e.find("enabled"), true);
        parts << (enabled ? kind : (kind + QStringLiteral(" (off)")));
    }
    if (count == 0) return QStringLiteral("Sin efectos");
    return parts.join(QStringLiteral(", "));
}

void fillInstrumentAndEffects(TrackListModel::Row& r, const daw::json::Value& t) {
    const daw::json::Value* ins = t.find("instrument");
    r.instrumentKind = (ins && ins->isObject()) ? sOf(ins->find("kind")) : QString();
    r.instrumentPreset = (ins && ins->isObject()) ? sOf(ins->find("preset")) : QString();
    r.instrumentParams = instrumentParamsSummary(ins, ins);
    r.effectsSummary = effectsSummary(&t);
}

} // namespace

TrackListModel::TrackListModel(QObject* parent)
    : QAbstractListModel(parent) {}

int TrackListModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

QVariant TrackListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) return QVariant();
    const Row& r = m_rows.at(index.row());
    switch (role) {
    case TrackIdRole: return r.id;
    case NameRole: return r.name;
    case KindRole: return r.kind;
    case ColorRole: return r.color;
    case GainDbRole: return r.gainDb;
    case PanRole: return r.pan;
    case MuteRole: return r.mute;
    case SoloRole: return r.solo;
    case InstrumentLabelRole: return r.instrumentLabel;
    case MidiClipCountRole: return r.midiClipCount;
    case AudioClipCountRole: return r.audioClipCount;
    case TrackIndexRole: return index.row();
    case InstrumentKindRole: return r.instrumentKind;
    case InstrumentPresetRole: return r.instrumentPreset;
    case InstrumentParamsRole: return r.instrumentParams;
    case EffectsSummaryRole: return r.effectsSummary;
    default: return QVariant();
    }
}

QHash<int, QByteArray> TrackListModel::roleNames() const {
    return {
        {TrackIdRole, "trackId"},
        {NameRole, "name"},
        {KindRole, "kind"},
        {ColorRole, "color"},
        {GainDbRole, "gainDb"},
        {PanRole, "pan"},
        {MuteRole, "mute"},
        {SoloRole, "solo"},
        {InstrumentLabelRole, "instrumentLabel"},
        {MidiClipCountRole, "midiClipCount"},
        {AudioClipCountRole, "audioClipCount"},
        {TrackIndexRole, "trackIndex"},
        {InstrumentKindRole, "instrumentKind"},
        {InstrumentPresetRole, "instrumentPreset"},
        {InstrumentParamsRole, "instrumentParams"},
        {EffectsSummaryRole, "effectsSummary"},
    };
}

int TrackListModel::rowForId(qint64 trackId) const {
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).id == trackId) return i;
    }
    return -1;
}

void TrackListModel::clear() {
    if (m_rows.isEmpty()) return;
    beginResetModel();
    m_rows.clear();
    endResetModel();
    emit countChanged();
}

void TrackListModel::resetFromProjectJson(const daw::json::Value& project) {
    QList<Row> rows;
    if (const daw::json::Value* tracks = project.find("tracks"); tracks && tracks->isArray()) {
        for (const auto& t : tracks->asArray()) {
            Row r;
            r.id = iOf(t.find("id"));
            r.name = sOf(t.find("name"), QStringLiteral("Pista"));
            r.kind = sOf(t.find("kind"), QStringLiteral("midi"));
            r.color = sOf(t.find("color"));
            r.gainDb = dOf(t.find("gainDb"));
            r.pan = dOf(t.find("pan"));
            r.mute = bOf(t.find("mute"));
            r.solo = bOf(t.find("solo"));
            r.instrumentLabel = instrumentLabel(t.find("instrument"));
            fillInstrumentAndEffects(r, t);
            if (const auto* clips = t.find("midiClips"); clips && clips->isArray())
                r.midiClipCount = static_cast<int>(clips->asArray().size());
            if (const auto* clips = t.find("audioClips"); clips && clips->isArray())
                r.audioClipCount = static_cast<int>(clips->asArray().size());
            rows.push_back(std::move(r));
        }
    }
    beginResetModel();
    m_rows = std::move(rows);
    endResetModel();
    emit countChanged();
}

bool TrackListModel::upsertFromSummaryJson(const daw::json::Value& t) {
    Row r;
    r.id = iOf(t.find("id"));
    if (r.id == 0) return false;
    r.name = sOf(t.find("name"), QStringLiteral("Pista"));
    r.kind = sOf(t.find("kind"), QStringLiteral("midi"));
    r.color = sOf(t.find("color"));
    r.gainDb = dOf(t.find("gainDb"));
    r.pan = dOf(t.find("pan"));
    r.mute = bOf(t.find("mute"));
    r.solo = bOf(t.find("solo"));
    r.instrumentLabel = instrumentLabel(t.find("instrument"));
    fillInstrumentAndEffects(r, t);
    r.midiClipCount = static_cast<int>(iOf(t.find("midiClipCount")));
    r.audioClipCount = static_cast<int>(iOf(t.find("audioClipCount")));
    const int existing = rowForId(r.id);
    if (existing >= 0) {
        // Conserva contadores que el resumen no incluye si ya los teniamos.
        if (!t.find("midiClipCount")) r.midiClipCount = m_rows.at(existing).midiClipCount;
        if (!t.find("audioClipCount")) r.audioClipCount = m_rows.at(existing).audioClipCount;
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

bool TrackListModel::removeById(qint64 trackId) {
    const int row = rowForId(trackId);
    if (row < 0) return false;
    beginRemoveRows(QModelIndex(), row, row);
    m_rows.removeAt(row);
    endRemoveRows();
    emit countChanged();
    return true;
}

} // namespace daw::ui
