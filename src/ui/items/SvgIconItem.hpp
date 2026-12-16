#pragma once
// SvgIcon: item Scene Graph que rasteriza iconos SVG Lucide (recoloreados con
// currentColor) a textura por DPI. Evita Image/Canvas por icono y mantiene
// nitidez en cualquier escala. Registrado como tipo QML `SvgIcon`.
#include <QColor>
#include <QImage>
#include <QQuickItem>
#include <QString>
#include <QtQml/qqmlregistration.h>

namespace daw::ui {

class SvgIconItem : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QString name READ name WRITE setName NOTIFY nameChanged)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY colorChanged)
    QML_NAMED_ELEMENT(SvgIcon)

public:
    explicit SvgIconItem(QQuickItem* parent = nullptr);

    QString name() const { return m_name; }
    void setName(const QString& name);
    QColor color() const { return m_color; }
    void setColor(const QColor& color);

    static QString iconPath(const QString& name);
    static QImage renderIcon(const QString& name, const QColor& color, const QSizeF& logicalSize, qreal dpr);

    QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData* data) override;

signals:
    void nameChanged();
    void colorChanged();

private:
    QString m_name;
    QColor m_color = QColor(0xE9, 0xEB, 0xF1);
    QImage m_image;
    QString m_imageKey;
    bool m_dirty = true;
};

} // namespace daw::ui
