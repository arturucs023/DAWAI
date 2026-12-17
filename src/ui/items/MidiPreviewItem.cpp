#include "ui/items/MidiPreviewItem.hpp"

#include <QPainter>
#include <QPainterPath>
#include <algorithm>

namespace daw::ui {

MidiPreviewItem::MidiPreviewItem(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    setOpaquePainting(false);
}

void MidiPreviewItem::setNotesModel(MidiNoteModel* model) {
    if (m_notes == model) return;
    if (m_notes) disconnect(m_notes, nullptr, this, nullptr);
    m_notes = model;
    if (m_notes) {
        connect(m_notes, &QAbstractItemModel::dataChanged, this, [this]() { update(); });
        connect(m_notes, &QAbstractItemModel::modelReset, this, [this]() { update(); });
        connect(m_notes, &QAbstractItemModel::rowsInserted, this, [this]() { update(); });
        connect(m_notes, &QAbstractItemModel::rowsRemoved, this, [this]() { update(); });
        connect(m_notes, &MidiNoteModel::revisionChanged, this, [this]() { update(); });
        connect(m_notes, &MidiNoteModel::clipIdChanged, this, [this]() { update(); });
    }
    emit notesModelChanged();
    update();
}

void MidiPreviewItem::setClipLengthTicks(qint64 value) {
    value = std::max<qint64>(0, value);
    if (m_clipLengthTicks == value) return;
    m_clipLengthTicks = value;
    emit clipLengthTicksChanged();
    update();
}

void MidiPreviewItem::setHighlightKind(const QString& value) {
    if (m_highlightKind == value) return;
    m_highlightKind = value;
    emit highlightKindChanged();
    update();
}

void MidiPreviewItem::setNoteColor(const QColor& value) {
    if (m_noteColor == value) return;
    m_noteColor = value;
    emit noteColorChanged();
    update();
}

void MidiPreviewItem::paint(QPainter* painter) {
    if (!painter) return;
    const QRectF bounds(0, 0, width(), height());
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->fillRect(bounds, QColor(0x1E, 0x20, 0x26));

    const int w = static_cast<int>(width());
    const int h = static_cast<int>(height());
    if (w <= 4 || h <= 4) { painter->restore(); return; }

    if (!m_notes || m_notes->rowCount() == 0) {
        painter->restore();
        return;
    }

    const auto& rows = m_notes->rows();
    int minPitch = 127, maxPitch = 0;
    qint64 maxEnd = m_clipLengthTicks;
    for (const auto& n : rows) {
        minPitch = std::min(minPitch, n.pitch);
        maxPitch = std::max(maxPitch, n.pitch);
        maxEnd = std::max(maxEnd, n.startTick + n.lengthTicks);
    }
    if (maxEnd <= 0) maxEnd = 1;
    if (maxPitch < minPitch) { minPitch = 60; maxPitch = 60; }
    // Asegura un rango minimo legible y margen de semitonos.
    const int rangeMin = std::max(0, minPitch - 2);
    const int rangeMax = std::min(127, std::max(maxPitch + 2, minPitch + 11));
    const int pitchCount = std::max(1, rangeMax - rangeMin + 1);

    // Rejilla horizontal (semitonos; lineas de octava mas marcadas).
    painter->setPen(Qt::NoPen);
    for (int p = rangeMin; p <= rangeMax; ++p) {
        const double t = static_cast<double>(rangeMax - p) / pitchCount;
        const int y = static_cast<int>(t * (h - 8)) + 4;
        const bool black = (p % 12 == 1 || p % 12 == 3 || p % 12 == 6 || p % 12 == 8 || p % 12 == 10);
        if (p % 12 == 0) painter->fillRect(QRectF(0, y, w, 1), QColor(0x3A, 0x3D, 0x4A));
        else if (!black) painter->fillRect(QRectF(0, y, w, 1), QColor(0x2E, 0x31, 0x40, 110));
    }
    // Rejilla vertical por negras (480 ticks) y compases (1920).
    const qint64 beatTicks = 480;
    const qint64 total = std::max(maxEnd, beatTicks);
    for (qint64 t = 0; t <= total; t += beatTicks) {
        const int x = static_cast<int>((static_cast<double>(t) / total) * w);
        const bool bar = (t % (beatTicks * 4) == 0);
        painter->fillRect(QRectF(x, 0, 1, h), bar ? QColor(0x3A, 0x3D, 0x4A) : QColor(0x2E, 0x31, 0x40, 140));
    }

    const qint64 span = std::max(m_clipLengthTicks > 0 ? m_clipLengthTicks : total, maxEnd);
    const double noteAreaH = static_cast<double>(h - 8);
    const double rowH = std::max(1.5, noteAreaH / pitchCount - 0.6);
    for (const auto& n : rows) {
        const double x = (static_cast<double>(n.startTick) / std::max<qint64>(1, span)) * w;
        const double nw = std::max(2.0, (static_cast<double>(n.lengthTicks) / std::max<qint64>(1, span)) * w);
        const double y = 4.0 + (static_cast<double>(rangeMax - n.pitch) / pitchCount) * noteAreaH;
        QColor c = m_noteColor;
        // Intensidad por velocity sin depender solo del color: el borde inferior
        // y la altura relativa aportan la misma informacion.
        const double vel = std::clamp(n.velocity / 127.0, 0.0, 1.0);
        c.setAlphaF(0.45 + 0.55 * vel);
        painter->setPen(Qt::NoPen);
        painter->setBrush(c);
        const QRectF r(x, y, std::min(nw, w - x + 1), rowH);
        painter->drawRoundedRect(r, 2.0, 2.0);
        if (vel > 0.8) {
            painter->setPen(QPen(QColor(0xE9, 0xEB, 0xF1, 110), 1.0));
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 2.0, 2.0);
        }
    }

    // Tinte temporal sutil ante highlight real (created/modified/deleted/replay
    // nunca llega aqui). El borde y la etiqueta textual los aporta QML.
    if (!m_highlightKind.isEmpty()) {
        QColor tint(0xFF, 0x8F, 0x2B, 26);
        if (m_highlightKind == QStringLiteral("created")) tint = QColor(0x58, 0xCD, 0x82, 28);
        else if (m_highlightKind == QStringLiteral("deleted")) tint = QColor(0xFF, 0x6B, 0x6B, 24);
        painter->fillRect(bounds.adjusted(1, 1, -1, -1), tint);
    }
    painter->restore();
}

} // namespace daw::ui
