#pragma once
// Vista MIDI basica (Fase 2B.3) para la superficie de validacion: dibuja las
// notas reales del clip seleccionado desde MidiNoteModel, sin datos demo.
#include <QColor>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

#include "ui/models/MidiNoteModel.hpp"

namespace daw::ui {

class MidiPreviewItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(daw::ui::MidiNoteModel* notesModel READ notesModel WRITE setNotesModel NOTIFY notesModelChanged)
    Q_PROPERTY(qint64 clipLengthTicks READ clipLengthTicks WRITE setClipLengthTicks NOTIFY clipLengthTicksChanged)
    Q_PROPERTY(QString highlightKind READ highlightKind WRITE setHighlightKind NOTIFY highlightKindChanged)
    Q_PROPERTY(QColor noteColor READ noteColor WRITE setNoteColor NOTIFY noteColorChanged)
public:
    explicit MidiPreviewItem(QQuickItem* parent = nullptr);
    ~MidiPreviewItem() override = default;

    MidiNoteModel* notesModel() const { return m_notes; }
    void setNotesModel(MidiNoteModel* model);
    qint64 clipLengthTicks() const { return m_clipLengthTicks; }
    void setClipLengthTicks(qint64 value);
    QString highlightKind() const { return m_highlightKind; }
    void setHighlightKind(const QString& value);
    QColor noteColor() const { return m_noteColor; }
    void setNoteColor(const QColor& value);

    void paint(QPainter* painter) override;

signals:
    void notesModelChanged();
    void clipLengthTicksChanged();
    void highlightKindChanged();
    void noteColorChanged();

private:
    QPointer<MidiNoteModel> m_notes;
    qint64 m_clipLengthTicks = 0;
    QString m_highlightKind;
    QColor m_noteColor = QColor(0x52, 0xA2, 0xF0);
};

} // namespace daw::ui
