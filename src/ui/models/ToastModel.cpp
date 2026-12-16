#include "ui/models/ToastModel.hpp"

#include <QTimer>

namespace daw::ui {

ToastModel::ToastModel(QObject* parent)
    : QAbstractListModel(parent) {}

int ToastModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

QVariant ToastModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) return QVariant();
    const Row& r = m_rows.at(index.row());
    switch (role) {
    case ToastIdRole: return r.id;
    case MessageRole: return r.message;
    case SeverityRole: return r.severity;
    case CodeRole: return r.code;
    default: return QVariant();
    }
}

QHash<int, QByteArray> ToastModel::roleNames() const {
    return {
        {ToastIdRole, "toastId"},
        {MessageRole, "message"},
        {SeverityRole, "severity"},
        {CodeRole, "code"},
    };
}

quint64 ToastModel::add(const QString& message, const QString& severity, const QString& code, int ttlMs) {
    Row r;
    r.id = m_nextId++;
    r.message = message;
    r.severity = severity;
    r.code = code;
    const int pos = static_cast<int>(m_rows.size());
    beginInsertRows(QModelIndex(), pos, pos);
    m_rows.push_back(r);
    endInsertRows();
    emit countChanged();
    if (ttlMs > 0) {
        const quint64 id = r.id;
        QTimer::singleShot(ttlMs, this, [this, id]() { dismiss(id); });
    }
    if (m_rows.size() > m_maxVisible) {
        beginRemoveRows(QModelIndex(), 0, 0);
        m_rows.removeFirst();
        endRemoveRows();
        emit countChanged();
    }
    return r.id;
}

bool ToastModel::dismiss(quint64 id) {
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).id == id) {
            beginRemoveRows(QModelIndex(), i, i);
            m_rows.removeAt(i);
            endRemoveRows();
            emit countChanged();
            return true;
        }
    }
    return false;
}

void ToastModel::dismissAll() {
    if (m_rows.isEmpty()) return;
    beginResetModel();
    m_rows.clear();
    endResetModel();
    emit countChanged();
}

void ToastModel::pruneOverflow() {
    while (m_rows.size() > m_maxVisible) {
        beginRemoveRows(QModelIndex(), 0, 0);
        m_rows.removeFirst();
        endRemoveRows();
        emit countChanged();
    }
}

} // namespace daw::ui
