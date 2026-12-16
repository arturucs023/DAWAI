#pragma once
// ToastModel: notificaciones efimeras de la UI (errores reales del dispatcher,
// confirmaciones). No contiene estado del proyecto.
#include <QAbstractListModel>
#include <QList>
#include <QString>
#include <Qt>

namespace daw::ui {

class ToastModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Roles {
        ToastIdRole = Qt::UserRole + 1,
        MessageRole,
        SeverityRole, // "info" | "success" | "warning" | "error"
        CodeRole,
    };
    Q_ENUM(Roles)

    struct Row {
        quint64 id = 0;
        QString message;
        QString severity;
        QString code;
    };

    explicit ToastModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return static_cast<int>(m_rows.size()); }

    // ttlMs <= 0: no se auto-descarta (util en tests o notificaciones fijas).
    quint64 add(const QString& message, const QString& severity = QStringLiteral("info"),
                const QString& code = QString(), int ttlMs = 2500);
    Q_INVOKABLE bool dismiss(quint64 id);
    Q_INVOKABLE void dismissAll();

    // Acota el numero de toasts visibles (los mas antiguos salen primero).
    void setMaxVisible(int maxVisible) { m_maxVisible = maxVisible; pruneOverflow(); }

signals:
    void countChanged();

private:
    void pruneOverflow();
    QList<Row> m_rows;
    quint64 m_nextId = 1;
    int m_maxVisible = 4;
};

} // namespace daw::ui
