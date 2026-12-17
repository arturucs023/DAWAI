#pragma once
// MidiNoteModel: notas del clip MIDI seleccionado, actualizadas de forma
// incremental al editar notas (sin refrescar el proyecto completo).
#include <QAbstractListModel>
#include <QList>
#include <Qt>

namespace daw::json {
class Value;
}

namespace daw::ui {

class MidiNoteModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(qint64 clipId READ clipId NOTIFY clipIdChanged)
    Q_PROPERTY(quint64 revision READ revision NOTIFY revisionChanged)

public:
    enum Roles {
        NoteIdRole = Qt::UserRole + 1,
        PitchRole,
        StartTickRole,
        LengthTicksRole,
        VelocityRole,
        ChannelRole,
        ProbabilityRole,
        NoteIndexRole,
    };
    Q_ENUM(Roles)

    struct Row {
        qint64 id = 0;
        int pitch = 60;
        qint64 startTick = 0;
        qint64 lengthTicks = 1;
        int velocity = 100;
        int channel = 0;
        int probability = 100;
    };

    explicit MidiNoteModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return static_cast<int>(m_rows.size()); }
    qint64 clipId() const { return m_clipId; }
    quint64 revision() const { return m_revision; }
    const QList<Row>& rows() const { return m_rows; }

    // `midi.get_clip` devuelve { id, name, startTick, lengthTicks, notes:[...] }.
    void resetFromClipJson(qint64 requestedClipId, const daw::json::Value& clipJson);
    void resetFromNotesArray(qint64 requestedClipId, const daw::json::Value& notes);
    // Cambios incrementales de ChangeSet para el clip actualmente seleccionado.
    bool applyNoteChange(const daw::json::Value& change);
    void clear();

signals:
    void countChanged();
    void clipIdChanged();
    void revisionChanged();

private:
    QList<Row> m_rows;
    qint64 m_clipId = 0;
    quint64 m_revision = 0;
};

} // namespace daw::ui
