#pragma once
// TrackListModel: modelo reactivo de pistas (QAbstractListModel) alimentado en
// el hilo GUI desde respuestas JSON del Dispatcher. Solo datos de presentacion.
#include <QAbstractListModel>
#include <QList>
#include <QString>
#include <Qt>

namespace daw::json {
class Value;
}

namespace daw::ui {

class TrackListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Roles {
        TrackIdRole = Qt::UserRole + 1,
        NameRole,
        KindRole,
        ColorRole,
        GainDbRole,
        PanRole,
        MuteRole,
        SoloRole,
        InstrumentLabelRole,
        MidiClipCountRole,
        AudioClipCountRole,
        TrackIndexRole,
        InstrumentKindRole,
        InstrumentPresetRole,
        InstrumentParamsRole,
        EffectsSummaryRole,
    };
    Q_ENUM(Roles)

    struct Row {
        qint64 id = 0;
        QString name;
        QString kind;
        QString color;
        double gainDb = 0.0;
        double pan = 0.0;
        bool mute = false;
        bool solo = false;
        QString instrumentLabel;
        int midiClipCount = 0;
        int audioClipCount = 0;
        QString instrumentKind;
        QString instrumentPreset;
        QString instrumentParams;
        QString effectsSummary;
    };

    explicit TrackListModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return static_cast<int>(m_rows.size()); }
    const QList<Row>& rows() const { return m_rows; }
    int rowForId(qint64 trackId) const;

    // Reemplaza el contenido desde el JSON de `project.get` (campo tracks).
    void resetFromProjectJson(const daw::json::Value& project);
    // Actualiza una fila existente (o la inserta si no existe) desde el resumen de `track.create/update`.
    bool upsertFromSummaryJson(const daw::json::Value& trackSummary);
    bool removeById(qint64 trackId);
    void clear();

signals:
    void countChanged();

private:
    QList<Row> m_rows;
};

} // namespace daw::ui
