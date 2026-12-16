#include "ui/items/SvgIconItem.hpp"

#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <QSvgRenderer>
#include <algorithm>
#include <cmath>

namespace daw::ui {
namespace {

QString resolveIconPath(const QString& name) {
    if (name.isEmpty()) return QString();
    const QString clean = QFileInfo(name).fileName(); // evita rutas arbitrarias
    const QStringList candidates = {
        QStringLiteral(":/qt/qml/Dawai/Studio/assets/icons/lucide/%1.svg").arg(clean),
        QStringLiteral(":/assets/icons/lucide/%1.svg").arg(clean),
    };
    for (const QString& c : candidates) {
        if (QFile::exists(c)) return c;
    }
    return QString();
}

} // namespace

SvgIconItem::SvgIconItem(QQuickItem* parent)
    : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
    setAntialiasing(true);
}

void SvgIconItem::setName(const QString& name) {
    if (m_name == name) return;
    m_name = name;
    m_dirty = true;
    update();
    emit nameChanged();
}

void SvgIconItem::setColor(const QColor& color) {
    if (m_color == color) return;
    m_color = color;
    m_dirty = true;
    update();
    emit colorChanged();
}

QString SvgIconItem::iconPath(const QString& name) {
    return resolveIconPath(name);
}

QImage SvgIconItem::renderIcon(const QString& name, const QColor& color, const QSizeF& logicalSize, qreal dpr) {
    const int w = std::max(1, static_cast<int>(std::ceil(logicalSize.width() * dpr)));
    const int h = std::max(1, static_cast<int>(std::ceil(logicalSize.height() * dpr)));
    QImage image(w, h, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::transparent);
    const QString path = resolveIconPath(name);
    if (path.isEmpty()) return image;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return image;
    QByteArray svg = f.readAll();
    svg.replace("currentColor", color.name(QColor::HexRgb).toUtf8());
    QSvgRenderer renderer(svg);
    if (!renderer.isValid()) return image;
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    renderer.render(&painter, QRectF(0, 0, logicalSize.width(), logicalSize.height()));
    return image;
}

QSGNode* SvgIconItem::updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*) {
    auto* node = static_cast<QSGSimpleTextureNode*>(oldNode);
    if (!window() || width() <= 0 || height() <= 0) {
        delete node;
        return nullptr;
    }
    const qreal dpr = window()->effectiveDevicePixelRatio();
    const QString key = QStringLiteral("%1|%2|%3x%4|%5").arg(m_name, m_color.name(QColor::HexArgb))
                            .arg(QString::number(width()), QString::number(height()), QString::number(dpr, 'f', 3));
    if (!node) {
        node = new QSGSimpleTextureNode();
        node->setOwnsTexture(true);
        node->setFiltering(QSGTexture::Linear);
        m_dirty = true;
    }
    if (m_dirty || key != m_imageKey) {
        m_image = renderIcon(m_name, m_color, QSizeF(width(), height()), dpr);
        m_imageKey = key;
        m_dirty = false;
        node->setTexture(window()->createTextureFromImage(m_image));
    }
    node->setRect(QRectF(0, 0, width(), height()));
    return node;
}

} // namespace daw::ui
