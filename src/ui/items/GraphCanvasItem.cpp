#include "ui/items/GraphCanvasItem.hpp"

#include <QHoverEvent>
#include <QKeyEvent>
#include <QQuickItem>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>
#include <QSGVertexColorMaterial>
#include <QQuickWindow>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <vector>

namespace daw::ui {
namespace {

QColor mixColor(const QColor& a, const QColor& b, double t) {
    t = std::max(0.0, std::min(1.0, t));
    return QColor(static_cast<int>(a.red() + (b.red() - a.red()) * t),
                  static_cast<int>(a.green() + (b.green() - a.green()) * t),
                  static_cast<int>(a.blue() + (b.blue() - a.blue()) * t),
                  static_cast<int>(a.alpha() + (b.alpha() - a.alpha()) * t));
}

QColor dimColor(const QColor& c, const QColor& bg, double amount) {
    return mixColor(c, bg, amount);
}

QPointF bezierPoint(const QPointF& p0, const QPointF& p1, const QPointF& p2, const QPointF& p3, double t) {
    const double u = 1.0 - t;
    return p0 * (u * u * u) + p1 * (3.0 * u * u * t) + p2 * (3.0 * u * t * t) + p3 * (t * t * t);
}

QVector<QPointF> bezierPoints(const QPointF& p0, const QPointF& p3, int segments = 22) {
    const double dx = std::max(46.0, std::abs(p3.x() - p0.x()) * 0.45);
    QPointF p1(p0.x() + dx, p0.y());
    QPointF p2(p3.x() - dx, p3.y());
    QVector<QPointF> pts;
    pts.reserve(segments + 1);
    for (int i = 0; i <= segments; ++i) pts.append(bezierPoint(p0, p1, p2, p3, static_cast<double>(i) / segments));
    return pts;
}

double pointSegmentDist(const QPointF& p, const QPointF& a, const QPointF& b) {
    const QPointF ab = b - a;
    const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
    if (len2 <= 1e-9) return std::hypot(p.x() - a.x(), p.y() - a.y());
    double t = ((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / len2;
    t = std::max(0.0, std::min(1.0, t));
    const QPointF q = a + ab * t;
    return std::hypot(p.x() - q.x(), p.y() - q.y());
}

class TriBuilder {
public:
    std::vector<QSGGeometry::ColoredPoint2D> verts;

    void reserve(size_t n) { verts.reserve(n); }
    void vertex(const QPointF& p, const QColor& c) {
        QSGGeometry::ColoredPoint2D v;
        v.set(static_cast<float>(p.x()), static_cast<float>(p.y()),
              static_cast<uchar>(std::max(0, std::min(255, c.red()))),
              static_cast<uchar>(std::max(0, std::min(255, c.green()))),
              static_cast<uchar>(std::max(0, std::min(255, c.blue()))),
              static_cast<uchar>(std::max(0, std::min(255, c.alpha()))));
        verts.push_back(v);
    }
    void tri(const QPointF& a, const QPointF& b, const QPointF& c, const QColor& col) {
        vertex(a, col); vertex(b, col); vertex(c, col);
    }
    void quad(const QPointF& a, const QPointF& b, const QPointF& c, const QPointF& d, const QColor& col) {
        tri(a, b, c, col); tri(a, c, d, col);
    }
    void rect(const QRectF& r, const QColor& col) {
        if (r.width() <= 0 || r.height() <= 0) return;
        quad(r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft(), col);
    }
    void span(const QPointF& a, const QPointF& b, qreal width, const QColor& col) {
        QPointF d = b - a;
        const double len = std::hypot(d.x(), d.y());
        if (len < 1e-6) return;
        const QPointF n(-d.y() / len * width * 0.5, d.x() / len * width * 0.5);
        quad(a + n, b + n, b - n, a - n, col);
    }
    void circle(const QPointF& c, qreal radius, const QColor& col, int segments = 12) {
        for (int i = 0; i < segments; ++i) {
            const double a0 = 2.0 * 3.14159265358979323846 * i / segments;
            const double a1 = 2.0 * 3.14159265358979323846 * (i + 1) / segments;
            tri(c, c + QPointF(std::cos(a0) * radius, std::sin(a0) * radius),
                c + QPointF(std::cos(a1) * radius, std::sin(a1) * radius), col);
        }
    }
    void ring(const QPointF& c, qreal radius, qreal thickness, const QColor& col, int segments = 12) {
        const qreal r0 = std::max<qreal>(0.5, radius - thickness * 0.5);
        const qreal r1 = radius + thickness * 0.5;
        for (int i = 0; i < segments; ++i) {
            const double a0 = 2.0 * 3.14159265358979323846 * i / segments;
            const double a1 = 2.0 * 3.14159265358979323846 * (i + 1) / segments;
            const QPointF d0(std::cos(a0), std::sin(a0));
            const QPointF d1(std::cos(a1), std::sin(a1));
            quad(c + d0 * r0, c + d0 * r1, c + d1 * r1, c + d1 * r0, col);
        }
    }
    void diamond(const QPointF& c, qreal r, const QColor& col) {
        quad(c + QPointF(0, -r), c + QPointF(r, 0), c + QPointF(0, r), c + QPointF(-r, 0), col);
    }
    void roundedRect(const QRectF& in, qreal radius, const QColor& fill, const QColor& border = QColor(), qreal borderW = 0.0) {
        const QRectF r = in.normalized();
        const qreal rad = std::max<qreal>(0.0, std::min({radius, r.width() * 0.5, r.height() * 0.5}));
        auto fillBody = [&](const QRectF& rr, const QColor& c) {
            if (rad <= 0.2) { rect(rr, c); return; }
            rect(QRectF(rr.left() + rad, rr.top(), rr.width() - 2 * rad, rr.height()), c);
            rect(QRectF(rr.left(), rr.top() + rad, rad, rr.height() - 2 * rad), c);
            rect(QRectF(rr.right() - rad, rr.top() + rad, rad, rr.height() - 2 * rad), c);
            const int segs = 4;
            auto corner = [&](QPointF center, double a0, double a1) {
                for (int i = 0; i < segs; ++i) {
                    const double t0 = a0 + (a1 - a0) * i / segs;
                    const double t1 = a0 + (a1 - a0) * (i + 1) / segs;
                    tri(center, center + QPointF(std::cos(t0) * rad, std::sin(t0) * rad),
                        center + QPointF(std::cos(t1) * rad, std::sin(t1) * rad), c);
                }
            };
            corner(QPointF(rr.left() + rad, rr.top() + rad), 3.14159265358979323846, 4.71238898038468985769);
            corner(QPointF(rr.right() - rad, rr.top() + rad), 4.71238898038468985769, 6.28318530717958647692);
            corner(QPointF(rr.right() - rad, rr.bottom() - rad), 0.0, 1.57079632679489661923);
            corner(QPointF(rr.left() + rad, rr.bottom() - rad), 1.57079632679489661923, 3.14159265358979323846);
        };
        if (fill.alpha() > 0) fillBody(r, fill);
        if (border.alpha() > 0 && borderW > 0) {
            // Marco como 4 rects + 4 arcos simples (suficiente para A1, sin sombras).
            const qreal bw = borderW;
            rect(QRectF(r.left() + rad, r.top(), r.width() - 2 * rad, bw), border);
            rect(QRectF(r.left() + rad, r.bottom() - bw, r.width() - 2 * rad, bw), border);
            rect(QRectF(r.left(), r.top() + rad, bw, r.height() - 2 * rad), border);
            rect(QRectF(r.right() - bw, r.top() + rad, bw, r.height() - 2 * rad), border);
            if (rad > 0.5) {
                const QPointF centers[4] = {
                    QPointF(r.left() + rad, r.top() + rad), QPointF(r.right() - rad, r.top() + rad),
                    QPointF(r.right() - rad, r.bottom() - rad), QPointF(r.left() + rad, r.bottom() - rad)};
                const double startAngle[4] = {3.14159265358979323846, 4.71238898038468985769, 0.0,
                                              1.57079632679489661923};
                for (int k = 0; k < 4; ++k) {
                    const int segs = 4;
                    for (int i = 0; i < segs; ++i) {
                        const double a0 = startAngle[k] + 1.57079632679489661923 * i / segs;
                        const double a1 = startAngle[k] + 1.57079632679489661923 * (i + 1) / segs;
                        const QPointF p0 = centers[k] + QPointF(std::cos(a0), std::sin(a0)) * rad;
                        const QPointF p1 = centers[k] + QPointF(std::cos(a1), std::sin(a1)) * rad;
                        // aproximacion de arco como segmento grueso
                        span(p0, p1, bw + 0.25, border);
                    }
                }
            }
        }
    }
    void polyline(const QVector<QPointF>& pts, qreal width, const QColor& col) {
        for (int i = 0; i + 1 < pts.size(); ++i) span(pts[i], pts[i + 1], width, col);
    }
    void dashedPolyline(const QVector<QPointF>& pts, qreal width, const QColor& col, qreal dash, qreal gap,
                        qreal phase = 0.0) {
        if (pts.size() < 2) return;
        qreal acc = -phase;
        bool on = true;
        qreal remain = dash;
        for (int i = 0; i + 1 < pts.size(); ++i) {
            QPointF a = pts[i];
            const QPointF b = pts[i + 1];
            qreal segLen = std::hypot(b.x() - a.x(), b.y() - a.y());
            if (segLen < 1e-6) continue;
            const QPointF dir = (b - a) / segLen;
            while (segLen > 1e-6) {
                const qreal step = std::min(segLen, remain);
                const QPointF next = a + dir * step;
                if (on) span(a, next, width, col);
                a = next;
                segLen -= step;
                remain -= step;
                if (remain <= 1e-6) {
                    on = !on;
                    remain = on ? dash : gap;
                }
            }
        }
        (void)acc;
    }
    void arrowHead(const QPointF& tip, const QPointF& from, qreal size, const QColor& col) {
        QPointF d = tip - from;
        const double len = std::hypot(d.x(), d.y());
        if (len < 1e-6) return;
        d /= len;
        const QPointF n(-d.y(), d.x());
        tri(tip, tip - d * size + n * (size * 0.5), tip - d * size - n * (size * 0.5), col);
    }
    void cross(const QPointF& c, qreal r, qreal width, const QColor& col) {
        span(c + QPointF(-r, -r), c + QPointF(r, r), width, col);
        span(c + QPointF(-r, r), c + QPointF(r, -r), width, col);
    }
};

} // namespace

// Proxy generico sobre RoutingController o FxGridController (misma API
// Q_INVOKABLE/propiedades). Permite reutilizar el canvas Scene Graph sin
// duplicar logica de dominio.
class GraphControllerProxy {
public:
    explicit GraphControllerProxy(QObject* target) : m_target(target) {}

    bool isFx() const { return m_target && m_target->property("isFxGridController").toBool(); }
    QVariantList nodes() const { return m_target ? m_target->property("nodes").toList() : QVariantList{}; }
    QVariantList connections() const { return m_target ? m_target->property("connections").toList() : QVariantList{}; }
    QString selectedNodeId() const { return m_target ? m_target->property("selectedNodeId").toString() : QString(); }
    QString selectedConnectionId() const { return m_target ? m_target->property("selectedConnectionId").toString() : QString(); }
    QStringList selectedNodeIds() const { return m_target ? m_target->property("selectedNodeIds").toStringList() : QStringList{}; }

    QVariantMap nodeInfo(const QString& id) const { return callMap1("nodeInfo", id); }
    QVariantMap connectionInfo(const QString& id) const { return callMap1("connectionInfo", id); }
    QVariantMap levelForNode(const QString& id) const { return callMap1("levelForNode", id); }
    QVariantMap highlightForNode(const QString& id) const { return callMap1("highlightForNode", id); }
    QVariantMap highlightForConnection(const QString& id) const { return callMap1("highlightForConnection", id); }

    QString connectionSummary(const QString& id) const {
        QString out;
        if (m_target)
            QMetaObject::invokeMethod(m_target, "connectionSummary", Qt::DirectConnection,
                                      Q_RETURN_ARG(QString, out), Q_ARG(QString, id));
        return out;
    }
    QVariantMap compatibility(const QString& source, const QString& targetNode, const QString& kind) const {
        QVariantMap out;
        if (m_target)
            QMetaObject::invokeMethod(m_target, "compatibility", Qt::DirectConnection,
                                      Q_RETURN_ARG(QVariantMap, out), Q_ARG(QString, source),
                                      Q_ARG(QString, targetNode), Q_ARG(QString, kind));
        return out;
    }
    void selectNode(const QString& id, bool additive = false) {
        if (m_target)
            QMetaObject::invokeMethod(m_target, "selectNode", Qt::DirectConnection,
                                      Q_ARG(QString, id), Q_ARG(bool, additive));
    }
    void selectConnection(const QString& id) {
        if (m_target) QMetaObject::invokeMethod(m_target, "selectConnection", Qt::DirectConnection, Q_ARG(QString, id));
    }
    void clearSelection() {
        if (m_target) QMetaObject::invokeMethod(m_target, "clearSelection", Qt::DirectConnection);
    }
    void selectNodes(const QStringList& ids) {
        if (m_target) QMetaObject::invokeMethod(m_target, "selectNodes", Qt::DirectConnection, Q_ARG(QStringList, ids));
    }
    void notifyInteraction(const QString& kind) {
        if (m_target) QMetaObject::invokeMethod(m_target, "notifyInteraction", Qt::DirectConnection, Q_ARG(QString, kind));
    }
    void disconnectConnection(const QString& id) {
        if (m_target) QMetaObject::invokeMethod(m_target, "disconnectConnection", Qt::DirectConnection, Q_ARG(QString, id));
    }
    void removeSelected() {
        if (m_target) QMetaObject::invokeMethod(m_target, "removeSelected", Qt::DirectConnection);
    }
    void moveNode(const QString& id, double x, double y) {
        if (m_target)
            QMetaObject::invokeMethod(m_target, "moveNode", Qt::DirectConnection,
                                      Q_ARG(QString, id), Q_ARG(double, x), Q_ARG(double, y));
    }
    QString portFor(const QString& nodeId, bool output) const {
        const QVariantMap info = nodeInfo(nodeId);
        const QVariantList ports = info.value(output ? QStringLiteral("outputs") : QStringLiteral("inputs")).toList();
        const QString preferred = output ? QStringLiteral("out") : QStringLiteral("in");
        for (const auto& pv : ports)
            if (pv.toMap().value(QStringLiteral("portId")).toString() == preferred) return preferred;
        for (const auto& pv : ports) {
            const QVariantMap pm = pv.toMap();
            if (pm.value(QStringLiteral("signalType")).toString().startsWith(QStringLiteral("audio")))
                return pm.value(QStringLiteral("portId")).toString();
        }
        if (!ports.isEmpty()) return ports.first().toMap().value(QStringLiteral("portId")).toString();
        return preferred;
    }
    QString freeInputPort(const QString& nodeId, const QStringList& edges) const {
        const QVariantMap info = nodeInfo(nodeId);
        const QVariantList ports = info.value(QStringLiteral("inputs")).toList();
        QSet<QString> used;
        const QVariantList conns = connections();
        for (const auto& cv : conns) {
            const QVariantMap cm = cv.toMap();
            if (cm.value(QStringLiteral("target")).toString() == nodeId)
                used.insert(cm.value(QStringLiteral("toPort")).toString());
        }
        auto isAudio = [&](const QVariantMap& pm) {
            return pm.value(QStringLiteral("signalType")).toString().startsWith(QStringLiteral("audio"));
        };
        // Preferir "in" si esta libre.
        for (const auto& pv : ports) {
            const QVariantMap pm = pv.toMap();
            if (pm.value(QStringLiteral("portId")).toString() == QStringLiteral("in") &&
                isAudio(pm) && !used.contains(QStringLiteral("in")))
                return QStringLiteral("in");
        }
        for (const auto& pv : ports) {
            const QVariantMap pm = pv.toMap();
            const QString pid = pm.value(QStringLiteral("portId")).toString();
            if (isAudio(pm) && !used.contains(pid)) return pid;
        }
        for (const auto& pv : ports) {
            const QVariantMap pm = pv.toMap();
            if (!used.contains(pm.value(QStringLiteral("portId")).toString()))
                return pm.value(QStringLiteral("portId")).toString();
        }
        (void)edges;
        return ports.isEmpty() ? QStringLiteral("in") : ports.first().toMap().value(QStringLiteral("portId")).toString();
    }
    void connectNodes(const QString& sourceNodeId, const QString& targetNodeId, const QString& kind,
                      const QString& sendMode, double gainDb, qint64 targetEffectId, bool replaceDirect,
                      const QString& connectionId) {
        if (!m_target) return;
        if (isFx()) {
            const QString fromPort = portFor(sourceNodeId, true);
            const QString toPort = freeInputPort(targetNodeId, {});
            QMetaObject::invokeMethod(m_target, "connectPorts", Qt::DirectConnection,
                                      Q_ARG(QString, sourceNodeId), Q_ARG(QString, fromPort),
                                      Q_ARG(QString, targetNodeId), Q_ARG(QString, toPort),
                                      Q_ARG(QString, connectionId));
            return;
        }
        QMetaObject::invokeMethod(m_target, "connectNodes", Qt::DirectConnection,
                                  Q_ARG(QString, sourceNodeId), Q_ARG(QString, targetNodeId),
                                  Q_ARG(QString, kind), Q_ARG(QString, sendMode),
                                  Q_ARG(double, gainDb), Q_ARG(qint64, targetEffectId),
                                  Q_ARG(bool, replaceDirect), Q_ARG(QString, connectionId));
    }
private:
    QVariantMap callMap1(const char* method, const QString& arg) const {
        QVariantMap out;
        if (!m_target) return out;
        QMetaObject::invokeMethod(m_target, method, Qt::DirectConnection,
                                  Q_RETURN_ARG(QVariantMap, out), Q_ARG(QString, arg));
        return out;
    }
    QObject* m_target = nullptr;
};

GraphCanvasItem::GraphCanvasItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton | Qt::MiddleButton);
    setAcceptHoverEvents(true);
    setFlag(ItemIsFocusScope, true);
    setFlag(ItemAcceptsInputMethod, false);
    // Un item oculto puede recibir updatePaintNode durante la sincronizacion
    // inicial; al hacerse visible hay que solicitar repintado para que el
    // nodo entre en el arbol renderable.
    connect(this, &QQuickItem::visibleChanged, this, [this]() {
        update();
        if (window()) window()->update();
    });
}

GraphCanvasItem::~GraphCanvasItem() = default;

void GraphCanvasItem::setController(QObject* c) {
    if (m_controller == c) return;
    if (m_controller) disconnect(m_controller, nullptr, this, nullptr);
    m_controller = c;
    m_proxy = m_controller ? std::make_unique<GraphControllerProxy>(m_controller) : nullptr;
    if (m_controller) {
        connect(m_controller, SIGNAL(routingChanged()), this, SLOT(onRoutingChanged()));
        connect(m_controller, SIGNAL(selectionChanged()), this, SLOT(onSelectionChanged()));
        connect(m_controller, SIGNAL(levelsChanged()), this, SLOT(onLevelsChanged()));
        connect(m_controller, SIGNAL(highlightsChanged()), this, SLOT(onHighlightsChanged()));
        connect(m_controller, SIGNAL(latencyChanged()), this, SLOT(update()));
        connect(m_controller, SIGNAL(actionFinished(bool,QString,QString)), this,
                SLOT(onActionFinished(bool,QString,QString)));
    }
    syncFromController();
    emit controllerChanged();
    emit selectionChanged();
    fitAll();
}

void GraphCanvasItem::onActionFinished(bool ok, const QString& code, const QString& msg) {
    if (!ok) {
        clearOverrides();
        emitPreview(QStringLiteral("Error [%1]: %2").arg(code, msg));
        update();
    }
}

QString GraphCanvasItem::selectedNodeId() const { return m_proxy ? m_proxy->selectedNodeId() : QString(); }
QString GraphCanvasItem::selectedConnectionId() const { return m_proxy ? m_proxy->selectedConnectionId() : QString(); }

void GraphCanvasItem::syncFromController() {
    m_nodes.clear();
    m_edges.clear();
    m_nodeIndex.clear();
    m_edgeIndex.clear();
    if (m_proxy) {
        const QVariantList nodes = m_proxy->nodes();
        for (const auto& nv : nodes) {
            const QVariantMap m = nv.toMap();
            Node n;
            n.id = m.value(QStringLiteral("id")).toString();
            n.kind = m.value(QStringLiteral("kind")).toString();
            n.type = m.value(QStringLiteral("type")).toString();
            n.name = m.value(QStringLiteral("name")).toString();
            n.trackKind = m.value(QStringLiteral("trackKind")).toString();
            n.trackId = m.value(QStringLiteral("trackId")).toLongLong();
            n.color = QColor(m.value(QStringLiteral("color")).toString());
            n.x = m.value(QStringLiteral("x")).toDouble();
            n.y = m.value(QStringLiteral("y")).toDouble();
            n.w = m.value(QStringLiteral("width"), 190.0).toDouble();
            n.h = m.value(QStringLiteral("height"), 80.0).toDouble();
            // Puertos (RoutingController y FxGridController exponen inputs/outputs).
            const QVariantList inputs = m.value(QStringLiteral("inputs")).toList();
            const QVariantList outputs = m.value(QStringLiteral("outputs")).toList();
            if (m.contains(QStringLiteral("inputs")) || m.contains(QStringLiteral("outputs"))) {
                n.hasInput = !inputs.isEmpty();
                n.hasOutput = !outputs.isEmpty();
                auto pickPort = [](const QVariantList& ports, const QString& preferred) -> QString {
                    for (const auto& pv : ports)
                        if (pv.toMap().value(QStringLiteral("portId")).toString() == preferred) return preferred;
                    for (const auto& pv : ports) {
                        const QVariantMap pm = pv.toMap();
                        if (pm.value(QStringLiteral("signalType")).toString().startsWith(QStringLiteral("audio")))
                            return pm.value(QStringLiteral("portId")).toString();
                    }
                    return preferred;
                };
                n.inputPortId = pickPort(inputs, QStringLiteral("in"));
                n.outputPortId = pickPort(outputs, QStringLiteral("out"));
            } else {
                n.hasInput = m.value(QStringLiteral("kind")).toString() != QStringLiteral("track") &&
                             !n.type.endsWith(QStringLiteral("_track"));
                n.hasOutput = m.value(QStringLiteral("kind")).toString() != QStringLiteral("master");
            }
            if (n.kind == QStringLiteral("master")) { n.hasInput = true; n.hasOutput = false; }
            n.gainDb = m.value(QStringLiteral("gainDb")).toDouble();
            n.pan = m.value(QStringLiteral("pan")).toDouble();
            n.mute = m.value(QStringLiteral("mute")).toBool();
            n.solo = m.value(QStringLiteral("solo")).toBool();
            n.instrumentKind = m.value(QStringLiteral("instrumentKind")).toString();
            n.instrumentPreset = m.value(QStringLiteral("instrumentPreset")).toString();
            for (const auto& cv : m.value(QStringLiteral("compressorEffectIds")).toList())
                n.compressorEffectIds.append(cv.toLongLong());
            const QVariantMap md = m.value(QStringLiteral("metadata")).toMap();
            const QVariantMap ui = md.value(QStringLiteral("ui")).toMap();
            const QString uiColor = ui.value(QStringLiteral("color")).toString();
            if (!uiColor.isEmpty() && QColor::isValidColorName(uiColor)) n.color = QColor(uiColor);
            if (n.color.alpha() == 0) {
                if (n.kind == QStringLiteral("master")) n.color = m_accent;
                else if (n.kind == QStringLiteral("return")) n.color = QColor(0x3E, 0xC4, 0xC4);
                else if (n.kind == QStringLiteral("bus")) n.color = QColor(0xEE, 0xC6, 0x4E);
                else {
                    static const QColor palette[8] = {QColor(0xFF,0x8F,0x2B), QColor(0x3E,0xC4,0xC4),
                        QColor(0xA3,0x70,0xE0), QColor(0x60,0xCD,0x78), QColor(0x56,0x94,0xF5),
                        QColor(0xEB,0x78,0xA5), QColor(0xEE,0xC6,0x4E), QColor(0x6E,0xDC,0xCD)};
                    n.color = palette[static_cast<int>(std::max<qint64>(0, n.trackId)) % 8];
                }
            }
            if (!n.id.isEmpty()) {
                m_nodeIndex.insert(n.id, m_nodes.size());
                m_nodes.append(std::move(n));
            }
        }
        const QVariantList edges = m_proxy->connections();
        for (const auto& ev : edges) {
            const QVariantMap m = ev.toMap();
            Edge e;
            e.id = m.value(QStringLiteral("id")).toString();
            e.source = m.value(QStringLiteral("source")).toString();
            e.target = m.value(QStringLiteral("target")).toString();
            e.type = m.value(QStringLiteral("type")).toString();
            e.gainDb = m.value(QStringLiteral("gainDb")).toDouble();
            e.enabled = m.value(QStringLiteral("enabled"), true).toBool();
            e.sendMode = m.value(QStringLiteral("sendMode"), QStringLiteral("post_fader")).toString();
            e.targetEffectId = m.value(QStringLiteral("targetEffectId")).toLongLong();
            if (!e.id.isEmpty()) {
                m_edgeIndex.insert(e.id, m_edges.size());
                m_edges.append(std::move(e));
            }
        }
    }
    m_searchMatchCount = 0;
    for (const auto& n : m_nodes) if (isSearchMatch(n.id)) ++m_searchMatchCount;
    emit searchTextChanged();
}

void GraphCanvasItem::onRoutingChanged() {
    if (m_drag != DragMode::Node && m_drag != DragMode::PendingNode) clearOverrides();
    syncFromController();
    ++m_viewRevision;
    update();
    emit viewChanged();
}

void GraphCanvasItem::onSelectionChanged() { update(); emit selectionChanged(); }
void GraphCanvasItem::onLevelsChanged() { update(); }
void GraphCanvasItem::onHighlightsChanged() { update(); }
void GraphCanvasItem::clearOverrides() { m_dragOverrides.clear(); ++m_viewRevision; }

void GraphCanvasItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (!oldGeometry.isEmpty()) {
        m_viewRevision++;
        emit viewChanged();
    }
}

QPointF GraphCanvasItem::worldToScreen(const QPointF& w) const { return w * m_zoom + m_pan; }
QPointF GraphCanvasItem::portWorld(int nodeIndex, PortHit::Kind kind) const {
    if (nodeIndex < 0 || nodeIndex >= m_nodes.size()) return {};
    const Node& n = m_nodes.at(nodeIndex);
    double x = 0, y = 0;
    auto ovIt = m_dragOverrides.constFind(n.id);
    const double nx = ovIt != m_dragOverrides.constEnd() ? ovIt->x : n.x;
    const double ny = ovIt != m_dragOverrides.constEnd() ? ovIt->y : n.y;
    switch (kind) {
        case PortHit::Output: x = nx + n.w; y = ny + n.h * 0.5; break;
        case PortHit::Input: x = nx; y = ny + n.h * 0.5; break;
        case PortHit::Sidechain: x = nx + n.w * 0.5; y = ny + n.h; break;
        default: x = nx + n.w * 0.5; y = ny + n.h * 0.5; break;
    }
    return QPointF(x, y);
}
QPointF GraphCanvasItem::portScreen(int nodeIndex, PortHit::Kind kind) const { return worldToScreen(portWorld(nodeIndex, kind)); }
QRectF GraphCanvasItem::nodeWorldRect(int idx) const {
    if (idx < 0 || idx >= m_nodes.size()) return {};
    const Node& n = m_nodes.at(idx);
    auto it = m_dragOverrides.constFind(n.id);
    const double nx = it != m_dragOverrides.constEnd() ? it->x : n.x;
    const double ny = it != m_dragOverrides.constEnd() ? it->y : n.y;
    return QRectF(nx, ny, n.w, n.h);
}
QRectF GraphCanvasItem::nodeScreenRect(int idx) const {
    const QRectF w = nodeWorldRect(idx);
    return QRectF(worldToScreen(w.topLeft()), worldToScreen(w.bottomRight()));
}

qreal GraphCanvasItem::nodeScreenX(const QString& nodeId) const {
    const int idx = nodeIndexById(nodeId);
    return idx >= 0 ? nodeScreenRect(idx).left() : -9999.0;
}
qreal GraphCanvasItem::nodeScreenY(const QString& nodeId) const {
    const int idx = nodeIndexById(nodeId);
    return idx >= 0 ? nodeScreenRect(idx).top() : -9999.0;
}
qreal GraphCanvasItem::nodeScreenWidth(const QString& nodeId) const {
    const int idx = nodeIndexById(nodeId);
    return idx >= 0 ? nodeScreenRect(idx).width() : 0.0;
}
qreal GraphCanvasItem::nodeScreenHeight(const QString& nodeId) const {
    const int idx = nodeIndexById(nodeId);
    return idx >= 0 ? nodeScreenRect(idx).height() : 0.0;
}
bool GraphCanvasItem::isNodeVisible(const QString& nodeId) const {
    const int idx = nodeIndexById(nodeId);
    if (idx < 0) return false;
    const QRectF r = nodeScreenRect(idx).adjusted(-30, -30, 30, 30);
    return r.intersects(QRectF(0, 0, width(), height()));
}

QStringList GraphCanvasItem::visibleNodeIds() const {
    QStringList out;
    const QRectF view(0, 0, width(), height());
    if (view.width() <= 1 || view.height() <= 1) return out;
    // Culling en espacio de pantalla: las etiquetas QML solo existen para
    // nodos visibles; el Scene Graph ademas hace su propio culling.
    for (int i = 0; i < m_nodes.size(); ++i) {
        if (isDimmedBySearch(m_nodes.at(i))) continue;
        const QRectF r = nodeScreenRect(i);
        const QRectF clip = QRectF(r.topLeft(), r.bottomRight()).normalized().intersected(view);
        if (!clip.isEmpty() || r.intersects(view)) out << m_nodes.at(i).id;
    }
    return out;
}

void GraphCanvasItem::setSearchText(const QString& text) {
    const QString t = text.trimmed();
    if (m_searchText == t) return;
    m_searchText = t;
    m_searchMatchCount = 0;
    for (const auto& n : m_nodes) if (isSearchMatch(n.id)) ++m_searchMatchCount;
    emit searchTextChanged();
    update();
}

bool GraphCanvasItem::isDimmedBySearch(const Node& n) const {
    if (m_searchText.isEmpty()) return false;
    return !isSearchMatch(n.id);
}

bool GraphCanvasItem::isSearchMatch(const QString& nodeId) const {
    if (m_searchText.isEmpty()) return true;
    const int idx = nodeIndexById(nodeId);
    if (idx < 0) return false;
    const Node& n = m_nodes.at(idx);
    const QString needle = m_searchText.toLower();
    return n.id.toLower().contains(needle) || n.name.toLower().contains(needle) ||
           n.type.toLower().contains(needle) || n.kind.toLower().contains(needle) ||
           n.instrumentKind.toLower().contains(needle) || n.instrumentPreset.toLower().contains(needle);
}

bool GraphCanvasItem::focusSearch(const QString& text) {
    setSearchText(text);
    if (m_searchText.isEmpty() || m_searchMatchCount == 0) {
        emitPreview(m_searchText.isEmpty() ? QStringLiteral("Busqueda limpiada")
                                           : QStringLiteral("Sin coincidencias para '%1'").arg(m_searchText));
        return false;
    }
    for (const auto& n : m_nodes) {
        if (isSearchMatch(n.id)) {
            centerOnNode(n.id);
            if (m_controller) m_proxy->selectNode(n.id);
            emitPreview(QStringLiteral("%1 coincidencia(s) · centrado en %2").arg(m_searchMatchCount).arg(n.name));
            return true;
        }
    }
    return false;
}

void GraphCanvasItem::setZoom(qreal z) {
    z = std::max<qreal>(0.15, std::min<qreal>(2.6, z));
    if (std::fabs(m_zoom - z) < 1e-6) return;
    m_zoom = z;
    ++m_viewRevision;
    emit viewChanged();
    update();
}
void GraphCanvasItem::setPan(const QPointF& p) {
    if (m_pan == p) return;
    m_pan = p;
    ++m_viewRevision;
    emit viewChanged();
    update();
}
void GraphCanvasItem::setPanMode(bool v) {
    if (m_panMode == v) return;
    m_panMode = v;
    emit panModeChanged();
    update();
}

void GraphCanvasItem::zoomBy(qreal factor) {
    const QPointF center(width() * 0.5, height() * 0.5);
    const QPointF world = screenToWorld(center);
    const qreal next = std::max<qreal>(0.15, std::min<qreal>(2.6, m_zoom * factor));
    if (std::fabs(next - m_zoom) < 1e-6) return;
    m_zoom = next;
    m_pan = center - world * m_zoom;
    ++m_viewRevision;
    emit viewChanged();
    update();
}

void GraphCanvasItem::fitAll() {
    if (m_nodes.isEmpty() || width() <= 10 || height() <= 10) {
        m_zoom = 1.0;
        m_pan = QPointF(24, 24);
        ++m_viewRevision;
        emit viewChanged();
        update();
        return;
    }
    QRectF bb;
    for (int i = 0; i < m_nodes.size(); ++i) {
        const QRectF r = nodeWorldRect(i);
        bb = bb.isNull() ? r : bb.united(r);
    }
    bb.adjust(-40, -40, 40, 40);
    const qreal z = std::max<qreal>(0.15, std::min<qreal>(1.35, std::min(width() / std::max<qreal>(1, bb.width()),
                                                                      height() / std::max<qreal>(1, bb.height()))));
    m_zoom = z;
    const QPointF centerW = bb.center();
    m_pan = QPointF(width() * 0.5, height() * 0.5) - centerW * m_zoom;
    ++m_viewRevision;
    emit viewChanged();
    update();
}

void GraphCanvasItem::fitSelection() {
    if (!m_controller) { fitAll(); return; }
    QRectF bb;
    auto addNode = [&](const QString& id) {
        const int idx = nodeIndexById(id);
        if (idx < 0) return;
        const QRectF r = nodeWorldRect(idx);
        bb = bb.isNull() ? r : bb.united(r);
    };
    if (!m_proxy->selectedNodeId().isEmpty()) addNode(m_proxy->selectedNodeId());
    for (const auto& id : m_proxy->selectedNodeIds()) addNode(id);
    if (!m_proxy->selectedConnectionId().isEmpty()) {
        const auto c = m_proxy->connectionInfo(m_proxy->selectedConnectionId());
        addNode(c.value(QStringLiteral("source")).toString());
        addNode(c.value(QStringLiteral("target")).toString());
    }
    if (bb.isNull()) { fitAll(); return; }
    bb.adjust(-60, -60, 60, 60);
    m_zoom = std::max<qreal>(0.2, std::min<qreal>(1.8, std::min(width() / std::max<qreal>(1, bb.width()),
                                                                   height() / std::max<qreal>(1, bb.height()))));
    m_pan = QPointF(width() * 0.5, height() * 0.5) - bb.center() * m_zoom;
    ++m_viewRevision;
    emit viewChanged();
    update();
}

void GraphCanvasItem::resetView() { fitAll(); }

void GraphCanvasItem::centerOnNode(const QString& nodeId) {
    const int idx = nodeIndexById(nodeId);
    if (idx < 0) return;
    const QPointF c = nodeWorldRect(idx).center();
    m_pan = QPointF(width() * 0.5, height() * 0.5) - c * m_zoom;
    ++m_viewRevision;
    emit viewChanged();
    update();
}

void GraphCanvasItem::focusRoutingEntity(const QString& entityType, const QString& id) {
    if (entityType == QStringLiteral("routing_connection")) {
        const auto c = m_controller ? m_proxy->connectionInfo(id) : QVariantMap();
        if (c.isEmpty()) return;
        const int s = nodeIndexById(c.value(QStringLiteral("source")).toString());
        const int t = nodeIndexById(c.value(QStringLiteral("target")).toString());
        QRectF bb;
        if (s >= 0) bb = nodeWorldRect(s);
        if (t >= 0) bb = bb.isNull() ? nodeWorldRect(t) : bb.united(nodeWorldRect(t));
        if (bb.isNull()) return;
        if (m_zoom < 0.7) m_zoom = 0.8;
        m_pan = QPointF(width() * 0.5, height() * 0.5) - bb.center() * m_zoom;
        ++m_viewRevision;
        emit viewChanged();
        update();
    } else {
        const int idx = nodeIndexById(id);
        if (idx < 0) return;
        if (m_zoom < 0.75) m_zoom = 0.85;
        centerOnNode(id);
    }
}

void GraphCanvasItem::emitPreview(const QString& text) {
    if (m_previewMessage == text) return;
    m_previewMessage = text;
    emit previewChanged();
}
void GraphCanvasItem::setHoverInfo(const QString& text) {
    if (m_hoverInfo == text) return;
    m_hoverInfo = text;
    emit hoverChanged();
}

GraphCanvasItem::PortHit GraphCanvasItem::hitTestPort(const QPointF& screenPos) const {
    const qreal tol = 13.0;
    for (int i = m_nodes.size() - 1; i >= 0; --i) {
        const Node& n = m_nodes.at(i);
        if (isDimmedBySearch(n)) continue;
        if (n.hasOutput) {
            const QPointF p = portScreen(i, PortHit::Output);
            if (std::hypot(p.x() - screenPos.x(), p.y() - screenPos.y()) <= tol) return {PortHit::Output, i};
        }
        if (n.hasInput) {
            const QPointF p = portScreen(i, PortHit::Input);
            if (std::hypot(p.x() - screenPos.x(), p.y() - screenPos.y()) <= tol) return {PortHit::Input, i};
        }
        if (n.kind != QStringLiteral("master") && !n.compressorEffectIds.isEmpty()) {
            const QPointF p = portScreen(i, PortHit::Sidechain);
            if (std::hypot(p.x() - screenPos.x(), p.y() - screenPos.y()) <= tol) return {PortHit::Sidechain, i};
        }
    }
    return {PortHit::None, -1};
}

int GraphCanvasItem::hitTestNode(const QPointF& screenPos) const {
    for (int i = m_nodes.size() - 1; i >= 0; --i) {
        if (isDimmedBySearch(m_nodes.at(i))) continue;
        if (nodeScreenRect(i).contains(screenPos)) return i;
    }
    return -1;
}

int GraphCanvasItem::hitTestEdge(const QPointF& screenPos) const {
    int best = -1;
    double bestDist = 9.0;
    for (int i = 0; i < m_edges.size(); ++i) {
        const Edge& e = m_edges.at(i);
        const int si = nodeIndexById(e.source);
        const int ti = nodeIndexById(e.target);
        if (si < 0 || ti < 0) continue;
        const QPointF p0 = portScreen(si, PortHit::Output);
        const QPointF p3 = portScreen(ti, e.type == QStringLiteral("sidechain") ? PortHit::Sidechain : PortHit::Input);
        const auto pts = bezierPoints(p0, p3, 18);
        for (int k = 0; k + 1 < pts.size(); ++k) {
            const double d = pointSegmentDist(screenPos, pts[k], pts[k + 1]);
            if (d < bestDist) { bestDist = d; best = i; }
        }
    }
    return best;
}

void GraphCanvasItem::updateHover(const QPointF& pos) {
    QString newEdge;
    QString newHoverNode;
    QString info;
    const int ni = hitTestNode(pos);
    if (ni >= 0) {
        const Node& n = m_nodes.at(ni);
        newHoverNode = n.id;
        info = QStringLiteral("%1 · %2").arg(n.name, n.kind);
        if (n.kind != QStringLiteral("master")) {
            info += QStringLiteral(" · %1 dB").arg(n.gainDb, 0, 'f', 1);
            if (n.mute) info += QStringLiteral(" · MUTE");
            if (n.solo) info += QStringLiteral(" · SOLO");
        }
        if (!n.compressorEffectIds.isEmpty()) info += QStringLiteral(" · sidechain disponible");
    } else {
        const int ei = hitTestEdge(pos);
        if (ei >= 0) {
            const Edge& e = m_edges.at(ei);
            newEdge = e.id;
            const QString src = nodeIndexById(e.source) >= 0 ? m_nodes.at(nodeIndexById(e.source)).name : e.source;
            const QString dst = nodeIndexById(e.target) >= 0 ? m_nodes.at(nodeIndexById(e.target)).name : e.target;
            info = QStringLiteral("%1 → %2 · %3 · %4 dB · %5%6")
                       .arg(src, dst, e.type).arg(e.gainDb, 0, 'f', 1)
                       .arg(e.enabled ? QStringLiteral("activa") : QStringLiteral("desactivada"))
                       .arg(e.type == QStringLiteral("send")
                                ? (e.sendMode == QStringLiteral("pre_fader") ? QStringLiteral(" · pre-fader") : QStringLiteral(" · post-fader"))
                                : QString());
        }
    }
    const bool changed = newHoverNode != m_hoverNode || newEdge != m_hoverEdge || info != m_hoverInfo;
    m_hoverNode = newHoverNode;
    m_hoverEdge = newEdge;
    m_hoverInfo = info;
    if (changed) emit hoverChanged();
    updateCursor();
}

void GraphCanvasItem::updateCursor() {
    if (!window()) return;
    if (m_drag == DragMode::Pan) { window()->setCursor(Qt::ClosedHandCursor); return; }
    if (m_drag == DragMode::Node) { window()->setCursor(Qt::ClosedHandCursor); return; }
    if (m_drag == DragMode::Connection) { window()->setCursor(Qt::CrossCursor); return; }
    if (m_drag == DragMode::Marquee) { window()->setCursor(Qt::CrossCursor); return; }
    if (m_panMode || m_spaceHeld) { window()->setCursor(Qt::OpenHandCursor); return; }
    const PortHit ph = hitTestPort(m_lastScreen);
    if (ph.kind != PortHit::None) { window()->setCursor(Qt::CrossCursor); return; }
    if (!m_hoverEdge.isEmpty()) { window()->setCursor(Qt::PointingHandCursor); return; }
    if (!m_hoverNode.isEmpty()) { window()->setCursor(Qt::PointingHandCursor); return; }
    window()->setCursor(Qt::ArrowCursor);
}

void GraphCanvasItem::updateConnectionPreview(const QPointF& pos, Qt::KeyboardModifiers mods) {
    m_connScreen = pos;
    m_connTarget.clear();
    m_connKind.clear();
    m_connTargetPort.clear();
    m_connTargetEffectId = 0;
    m_connCompatible = false;
    QString msg;
    const int si = nodeIndexById(m_connSource);
    if (si < 0) { m_drag = DragMode::None; return; }
    const int ti = hitTestNode(pos);
    if (ti >= 0 && m_nodes.at(ti).id != m_connSource) {
        const Node& dst = m_nodes.at(ti);
        const QString sid = m_nodes.at(si).id;
        QString kind;
        QString port = QStringLiteral("in");
        qint64 effectId = 0;
        const QPointF scPort = portScreen(ti, PortHit::Sidechain);
        const bool nearSidechain = !dst.compressorEffectIds.isEmpty() &&
                                   (std::hypot(scPort.x() - pos.x(), scPort.y() - pos.y()) < 28.0 ||
                                    pos.y() > nodeScreenRect(ti).bottom() - 10.0);
        if (m_proxy && m_proxy->isFx()) {
            // FX Grid: conexion directa entre puertos (la compatibilidad real la valida el core).
            port = m_proxy->freeInputPort(dst.id, {});
            if (!dst.hasInput) {
                msg = QStringLiteral("El nodo no tiene puertos de entrada");
            } else {
                kind = QStringLiteral("audio_stereo");
                const QVariantMap compat = m_proxy->compatibility(sid, dst.id, kind);
                m_connCompatible = compat.value(QStringLiteral("ok")).toBool();
                m_connTarget = dst.id;
                m_connKind = kind;
                m_connTargetPort = port;
                m_connTargetEffectId = 0;
                if (!m_connCompatible) msg = compat.value(QStringLiteral("reason")).toString();
                else {
                    const QString srcName = nodeIndexById(sid) >= 0 ? m_nodes.at(si).name : sid;
                    msg = QStringLiteral("Conexion FX: %1 -> %2 (%3)").arg(srcName, dst.name, port);
                }
            }
        } else if (nearSidechain) {
            port = QStringLiteral("sidechain");
            kind = QStringLiteral("sidechain");
            effectId = dst.compressorEffectIds.first();
        } else if (dst.kind == QStringLiteral("track") || dst.type.endsWith(QStringLiteral("_track"))) {
            msg = QStringLiteral("Las pistas no admiten entrada de audio directa; usa un Bus/Return o el puerto sidechain");
        } else if (dst.kind == QStringLiteral("master")) {
            kind = QStringLiteral("direct");
        } else if (dst.kind == QStringLiteral("return")) {
            kind = QStringLiteral("send");
        } else {
            // Bus: Shift fuerza envio; por defecto ruta directa (reemplaza salida directa).
            kind = (mods & Qt::ShiftModifier) ? QStringLiteral("send") : QStringLiteral("direct");
        }
        if (!kind.isEmpty() && m_controller) {
            const QVariantMap compat = m_proxy->compatibility(sid, dst.id, kind);
            m_connCompatible = compat.value(QStringLiteral("ok")).toBool();
            m_connTarget = dst.id;
            m_connKind = kind;
            m_connTargetPort = port;
            m_connTargetEffectId = effectId;
            if (!m_connCompatible) msg = compat.value(QStringLiteral("reason")).toString();
            else {
                const QString mode = kind == QStringLiteral("send") ? QStringLiteral("post-fader") : QString();
                msg = QStringLiteral("%1 %2 → %3%4")
                          .arg(kind == QStringLiteral("direct") ? QStringLiteral("Ruta directa") :
                               (kind == QStringLiteral("send") ? QStringLiteral("Envio") : QStringLiteral("Sidechain")),
                               nodeIndexById(sid) >= 0 ? m_nodes.at(si).name : sid, dst.name,
                               mode.isEmpty() ? QString() : QStringLiteral(" · ") + mode);
                if (kind == QStringLiteral("direct") && dst.kind == QStringLiteral("bus"))
                    msg += QStringLiteral(" (reemplaza salida directa)");
            }
        }
    } else {
        msg = m_connSource.isEmpty() ? QString() : QStringLiteral("Arrastra a un puerto/entrada valido · Shift = envio a Bus · puerto inferior = sidechain");
    }
    emitPreview(msg);
    update();
}

void GraphCanvasItem::cancelDrag() {
    m_drag = DragMode::None;
    m_connSource.clear();
    m_connTarget.clear();
    m_connKind.clear();
    m_connTargetPort.clear();
    m_connCompatible = false;
    m_marquee = QRectF();
    m_dragMovedIds.clear();
    clearOverrides();
    emitPreview(QString());
    updateCursor();
    update();
}

void GraphCanvasItem::commitConnection() {
    if (m_controller && !m_connSource.isEmpty() && !m_connTarget.isEmpty() && m_connCompatible && !m_connKind.isEmpty()) {
        const bool replaceDirect = m_connKind == QStringLiteral("direct");
        const double gain = 0.0;
        m_proxy->connectNodes(m_connSource, m_connTarget, m_connKind,
                                   m_connKind == QStringLiteral("send") ? QStringLiteral("post_fader")
                                                                         : QStringLiteral("post_fader"),
                                   gain, m_connTargetEffectId, replaceDirect, QString());
        emitPreview(QStringLiteral("Conexion solicitada: %1 → %2 (%3)").arg(m_connSource, m_connTarget, m_connKind));
    } else if (!m_previewMessage.isEmpty() && !m_connSource.isEmpty()) {
        emitPreview(m_previewMessage);
    }
    m_drag = DragMode::None;
    m_connSource.clear();
    m_connTarget.clear();
    m_connKind.clear();
    m_connTargetPort.clear();
    m_connCompatible = false;
    updateCursor();
    update();
}

void GraphCanvasItem::endDrag() {
    m_drag = DragMode::None;
    m_marquee = QRectF();
    m_dragMovedIds.clear();
    m_connSource.clear();
    m_connTarget.clear();
    m_connKind.clear();
    m_connTargetPort.clear();
    m_connCompatible = false;
    updateCursor();
    update();
}

void GraphCanvasItem::mousePressEvent(QMouseEvent* event) {
    forceActiveFocus();
    m_pressScreen = event->position();
    m_lastScreen = event->position();
    m_dragMoved = false;
    const Qt::KeyboardModifiers mods = event->modifiers();
    if (m_controller) m_proxy->notifyInteraction(QStringLiteral("routing grid"));

    if (event->button() == Qt::RightButton) {
        const int ei = hitTestEdge(event->position());
        const int ni = hitTestNode(event->position());
        if (ei >= 0 && m_controller) {
            m_proxy->selectConnection(m_edges.at(ei).id);
            emit contextRequested(event->position().x(), event->position().y(), QStringLiteral("edge"), m_edges.at(ei).id);
        } else if (ni >= 0 && m_controller) {
            if (!m_proxy->selectedNodeIds().contains(m_nodes.at(ni).id)) m_proxy->selectNode(m_nodes.at(ni).id);
            emit contextRequested(event->position().x(), event->position().y(), QStringLiteral("node"), m_nodes.at(ni).id);
        } else {
            emit contextRequested(event->position().x(), event->position().y(), QStringLiteral("canvas"), QString());
        }
        event->accept();
        return;
    }
    const bool panRequested = event->button() == Qt::MiddleButton || (event->button() == Qt::LeftButton && (m_panMode || m_spaceHeld || (mods & Qt::AltModifier)));
    if (panRequested) {
        m_drag = DragMode::Pan;
        m_panStart = m_pan;
        m_lastScreen = event->position();
        updateCursor();
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton) { event->ignore(); return; }

    const PortHit ph = hitTestPort(event->position());
    if (ph.kind == PortHit::Output && m_controller) {
        m_drag = DragMode::Connection;
        m_connSource = m_nodes.at(ph.nodeIndex).id;
        m_connScreen = event->position();
        m_connTarget.clear();
        m_connCompatible = false;
        m_proxy->selectNode(m_connSource);
        emitPreview(QStringLiteral("Arrastra desde %1 a un destino valido").arg(m_nodes.at(ph.nodeIndex).name));
        updateCursor();
        update();
        event->accept();
        return;
    }

    const int ni = hitTestNode(event->position());
    if (ni >= 0 && m_controller) {
        const QString id = m_nodes.at(ni).id;
        const bool additive = (mods & (Qt::ControlModifier | Qt::ShiftModifier));
        if (additive) m_proxy->selectNode(id, true);
        else if (!m_proxy->selectedNodeIds().contains(id)) m_proxy->selectNode(id, false);
        if (m_proxy->selectedNodeIds().contains(id)) {
            m_drag = DragMode::PendingNode;
            m_dragNodeId = id;
            m_dragAdditive = additive;
            m_dragMovedIds = m_proxy->selectedNodeIds();
            if (m_dragMovedIds.isEmpty()) m_dragMovedIds = {id};
            for (const auto& nid : m_dragMovedIds) {
                const int idx = nodeIndexById(nid);
                if (idx >= 0) m_dragOverrides.insert(nid, {m_nodes.at(idx).x, m_nodes.at(idx).y});
            }
        }
        event->accept();
        return;
    }
    const int ei = hitTestEdge(event->position());
    if (ei >= 0 && m_controller) {
        m_proxy->selectConnection(m_edges.at(ei).id);
        emitPreview(m_proxy->connectionSummary(m_edges.at(ei).id));
        event->accept();
        return;
    }
    // Fondo: marquee de seleccion.
    if (m_controller && !(mods & Qt::ControlModifier)) m_proxy->clearSelection();
    m_drag = DragMode::Marquee;
    m_marquee = QRectF(event->position(), QSizeF(0, 0));
    m_dragAdditive = (mods & Qt::ControlModifier);
    updateCursor();
    event->accept();
}

void GraphCanvasItem::mouseMoveEvent(QMouseEvent* event) {
    const QPointF pos = event->position();
    m_lastScreen = pos;
    if (m_drag == DragMode::Pan) {
        m_pan = m_panStart + (pos - m_pressScreen);
        ++m_viewRevision;
        emit viewChanged();
        update();
    } else if ((m_drag == DragMode::PendingNode || m_drag == DragMode::Node) && !m_dragNodeId.isEmpty()) {
        const QPointF delta = pos - m_pressScreen;
        if (m_drag == DragMode::PendingNode && std::hypot(delta.x(), delta.y()) < 3.0) return;
        m_drag = DragMode::Node;
        m_dragMoved = true;
        for (const auto& nid : m_dragMovedIds) {
            const int idx = nodeIndexById(nid);
            if (idx < 0) continue;
            m_dragOverrides[nid] = {m_nodes.at(idx).x + delta.x() / m_zoom, m_nodes.at(idx).y + delta.y() / m_zoom};
        }
        ++m_viewRevision;
        emit viewChanged();
        update();
    } else if (m_drag == DragMode::Marquee) {
        m_marquee = QRectF(m_pressScreen, pos).normalized();
        update();
    } else if (m_drag == DragMode::Connection) {
        updateConnectionPreview(pos, event->modifiers());
    } else {
        updateHover(pos);
    }
    event->accept();
}

void GraphCanvasItem::mouseReleaseEvent(QMouseEvent* event) {
    const QPointF pos = event->position();
    if (m_drag == DragMode::Pan) {
        endDrag();
        event->accept();
        return;
    }
    if (m_drag == DragMode::Node && !m_dragNodeId.isEmpty()) {
        const bool moved = m_dragMoved;
        QStringList movedIds;
        QHash<QString, QPointF> finalPos;
        for (auto it = m_dragOverrides.constBegin(); it != m_dragOverrides.constEnd(); ++it) {
            movedIds << it.key();
            finalPos.insert(it.key(), QPointF(it->x, it->y));
        }
        m_drag = DragMode::None;
        m_dragMovedIds.clear();
        if (moved && m_controller) {
            for (const auto& id : movedIds) {
                const QPointF p = finalPos.value(id);
                m_proxy->moveNode(id, p.x(), p.y());
            }
            emitPreview(QStringLiteral("Posicion visual actualizada (sin recompilar DSP)"));
            // Los overrides se conservan hasta que llegue el ChangeSet/refresh.
        } else {
            clearOverrides();
        }
        updateCursor();
        update();
        event->accept();
        return;
    }
    if (m_drag == DragMode::PendingNode) {
        endDrag();
        clearOverrides();
        event->accept();
        return;
    }
    if (m_drag == DragMode::Marquee) {
        const QRectF r = m_marquee;
        QStringList selected;
        if (m_controller) {
            if (m_dragAdditive) selected = m_proxy->selectedNodeIds();
            for (int i = 0; i < m_nodes.size(); ++i) {
                if (!nodeScreenRect(i).intersects(r)) continue;
                const QString id = m_nodes.at(i).id;
                if (!selected.contains(id)) selected << id;
            }
            if (!selected.isEmpty()) m_proxy->selectNodes(selected);
        }
        m_drag = DragMode::None;
        m_marquee = QRectF();
        updateCursor();
        emit selectionChanged();
        update();
        event->accept();
        return;
    }
    if (m_drag == DragMode::Connection) {
        updateConnectionPreview(pos, event->modifiers());
        commitConnection();
        event->accept();
        return;
    }
    endDrag();
    event->accept();
}

void GraphCanvasItem::mouseDoubleClickEvent(QMouseEvent* event) {
    const int ni = hitTestNode(event->position());
    if (ni >= 0) {
        centerOnNode(m_nodes.at(ni).id);
        if (m_controller) m_proxy->notifyInteraction(QStringLiteral("routing grid"));
    } else {
        fitAll();
    }
    event->accept();
}

void GraphCanvasItem::wheelEvent(QWheelEvent* event) {
    const QPointF cursor = event->position();
    const QPointF world = screenToWorld(cursor);
    const qreal factor = event->angleDelta().y() > 0 ? 1.12 : (1.0 / 1.12);
    const qreal next = std::max<qreal>(0.15, std::min<qreal>(2.6, m_zoom * factor));
    if (std::fabs(next - m_zoom) > 1e-6) {
        m_zoom = next;
        m_pan = cursor - world * m_zoom;
        ++m_viewRevision;
        if (m_controller) m_proxy->notifyInteraction(QStringLiteral("zoom routing grid"));
        emit viewChanged();
        update();
    }
    event->accept();
}

void GraphCanvasItem::keyPressEvent(QKeyEvent* event) {
    const int key = event->key();
    if (key == Qt::Key_Space) { m_spaceHeld = true; updateCursor(); event->accept(); return; }
    if (key == Qt::Key_Escape) {
        if (m_drag != DragMode::None) cancelDrag();
        else if (m_controller) m_proxy->clearSelection();
        event->accept();
        return;
    }
    if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
        if (m_controller) {
            m_proxy->notifyInteraction(QStringLiteral("eliminar conexion routing"));
            if (!m_proxy->selectedConnectionId().isEmpty()) {
                m_proxy->disconnectConnection(m_proxy->selectedConnectionId());
            } else if (!m_proxy->selectedNodeIds().isEmpty()) {
                if (m_proxy->isFx()) m_proxy->removeSelected();
                else emitPreview(QStringLiteral("El nodo representa una pista/recurso musical: no se elimina desde Routing Grid"));
            }
        }
        event->accept();
        return;
    }
    if (key == Qt::Key_F || key == Qt::Key_Home) { fitAll(); event->accept(); return; }
    if (key == Qt::Key_Plus || key == Qt::Key_Equal) { zoomBy(1.15); event->accept(); return; }
    if (key == Qt::Key_Minus) { zoomBy(1.0 / 1.15); event->accept(); return; }
    if (key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down) {
        const qreal step = 48.0;
        QPointF d;
        if (key == Qt::Key_Left) d = QPointF(step, 0);
        else if (key == Qt::Key_Right) d = QPointF(-step, 0);
        else if (key == Qt::Key_Up) d = QPointF(0, step);
        else d = QPointF(0, -step);
        m_pan += d;
        ++m_viewRevision;
        emit viewChanged();
        update();
        event->accept();
        return;
    }
    if (key == Qt::Key_A && (event->modifiers() & Qt::ControlModifier) && m_controller) {
        QStringList ids;
        for (const auto& n : m_nodes) ids << n.id;
        m_proxy->selectNodes(ids);
        event->accept();
        return;
    }
    if (key == Qt::Key_Tab && m_controller && !m_nodes.isEmpty()) {
        int cur = nodeIndexById(m_proxy->selectedNodeId());
        int next = (cur + ((event->modifiers() & Qt::ShiftModifier) ? -1 : 1) + m_nodes.size()) % m_nodes.size();
        m_proxy->selectNode(m_nodes.at(next).id);
        centerOnNode(m_nodes.at(next).id);
        event->accept();
        return;
    }
    QQuickItem::keyPressEvent(event);
}

void GraphCanvasItem::keyReleaseEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Space) {
        m_spaceHeld = false;
        updateCursor();
        event->accept();
        return;
    }
    QQuickItem::keyReleaseEvent(event);
}

void GraphCanvasItem::hoverMoveEvent(QHoverEvent* event) {
    const QPointF pos = event->position();
    m_lastScreen = pos;
    if (m_drag == DragMode::None) updateHover(pos);
    event->accept();
}

void GraphCanvasItem::hoverLeaveEvent(QHoverEvent* event) {
    Q_UNUSED(event);
    if (m_hoverNode.isEmpty() && m_hoverEdge.isEmpty() && m_hoverInfo.isEmpty()) return;
    m_hoverNode.clear();
    m_hoverEdge.clear();
    m_hoverInfo.clear();
    emit hoverChanged();
    update();
}

QColor GraphCanvasItem::highlightColor(const QVariantMap& hl) const {
    if (!hl.value(QStringLiteral("found")).toBool()) return QColor(0, 0, 0, 0);
    const QString kind = hl.value(QStringLiteral("kind")).toString();
    if (kind == QStringLiteral("created")) return m_green;
    if (kind == QStringLiteral("deleted") || kind == QStringLiteral("conflict")) return m_red;
    if (kind == QStringLiteral("selected")) return m_blue;
    return m_accent;
}

QSGNode* GraphCanvasItem::updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*) {
    auto* node = static_cast<QSGGeometryNode*>(oldNode);
    if (!node) {
        node = new QSGGeometryNode();
        auto* mat = new QSGVertexColorMaterial();
        node->setMaterial(mat);
        node->setFlag(QSGNode::OwnsMaterial, true);
        auto* geom = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0);
        geom->setDrawingMode(QSGGeometry::DrawTriangles);
        node->setGeometry(geom);
        node->setFlag(QSGNode::OwnsGeometry, true);
    }
    const qreal w = width();
    const qreal h = height();
    if (w <= 1 || h <= 1) return node;

    TriBuilder tb;
    tb.reserve(static_cast<size_t>(std::max(256, static_cast<int>(m_nodes.size() * 120 + m_edges.size() * 90))));
    // Fondo del canvas
    tb.rect(QRectF(0, 0, w, h), m_bg);

    auto worldRect = [&]() {
        const QPointF tl = screenToWorld(QPointF(0, 0));
        const QPointF br = screenToWorld(QPointF(w, h));
        return QRectF(tl, br);
    };
    const QRectF view = worldRect();
    // Rejilla
    const double step = 40.0;
    const double gx0 = std::floor(view.left() / step) * step;
    const double gy0 = std::floor(view.top() / step) * step;
    QColor gridLine = dimColor(m_grid, m_bg, 0.35);
    QColor gridMajor = dimColor(m_grid, m_bg, 0.05);
    const int gridCount = 0;
    (void)gridCount;
    for (double wx = gx0; wx <= view.right(); wx += step) {
        const qreal sx = worldToScreen(QPointF(wx, 0)).x();
        const QColor c = (static_cast<int>(std::llround(wx / step)) % 4 == 0) ? gridMajor : gridLine;
        QRectF r(sx, 0, 1.0, h);
        if (r.right() >= -1 && r.left() <= w + 1) tb.rect(r, c);
    }
    for (double wy = gy0; wy <= view.bottom(); wy += step) {
        const qreal sy = worldToScreen(QPointF(0, wy)).y();
        const QColor c = (static_cast<int>(std::llround(wy / step)) % 4 == 0) ? gridMajor : gridLine;
        QRectF r(0, sy, w, 1.0);
        if (r.bottom() >= -1 && r.top() <= h + 1) tb.rect(r, c);
    }

    const QRectF cull(-60, -60, w + 120, h + 120);

    // Cables (detras de los nodos)
    for (int i = 0; i < m_edges.size(); ++i) {
        const Edge& e = m_edges.at(i);
        const int si = nodeIndexById(e.source);
        const int ti = nodeIndexById(e.target);
        if (si < 0 || ti < 0) continue;
        if (isDimmedBySearch(m_nodes.at(si)) || isDimmedBySearch(m_nodes.at(ti))) {
            // atenuar en busqueda
        }
        const PortHit::Kind tk = e.type == QStringLiteral("sidechain") ? PortHit::Sidechain : PortHit::Input;
        const QPointF p0 = portScreen(si, PortHit::Output);
        const QPointF p3 = portScreen(ti, tk);
        const QRectF bb = QRectF(p0, p3).normalized().adjusted(-50, -50, 50, 50);
        if (!bb.intersects(cull)) continue;
        const auto pts = bezierPoints(p0, p3);
        const bool selected = m_controller && m_proxy->selectedConnectionId() == e.id;
        const bool hovered = m_hoverEdge == e.id;
        const QVariantMap hl = m_controller ? m_proxy->highlightForConnection(e.id) : QVariantMap();
        const QColor hlCol = highlightColor(hl);
        const QVariantMap srcLevel = m_controller ? m_proxy->levelForNode(e.source) : QVariantMap();
        const double rms = srcLevel.value(QStringLiteral("available")).toBool()
                               ? srcLevel.value(QStringLiteral("rms")).toDouble() : 0.0;
        const double activity = std::max(0.0, std::min(1.0, rms * 3.5));
        QColor base;
        if (e.type == QStringLiteral("sidechain")) base = m_yellow;
        else if (e.type == QStringLiteral("send")) base = m_blue;
        else base = QColor(0x7A, 0x8C, 0xA8);
        if (!e.enabled) base = dimColor(base, m_bg, 0.55);
        if (isDimmedBySearch(m_nodes.at(si)) || isDimmedBySearch(m_nodes.at(ti))) base = dimColor(base, m_bg, 0.55);
        if (base.lightness() < 200 && rms > 0.0005) base = mixColor(base, QColor(255, 255, 255), 0.12 + 0.35 * activity);
        qreal widthPx = 2.0 + (selected ? 1.6 : 0.0) + (hovered ? 0.7 : 0.0) + activity * 0.8;
        const bool hasHl = hlCol.isValid() && hlCol.alpha() > 0;
        if (hasHl) {
            QColor glow = dimColor(hlCol, m_bg, 0.35);
            tb.polyline(pts, widthPx + 6.0, glow);
        }
        if (selected) tb.polyline(pts, widthPx + 4.0, dimColor(m_accent, m_bg, 0.25));
        const QColor drawCol = selected ? m_accent : (hasHl ? hlCol : base);
        if (!e.enabled) {
            tb.dashedPolyline(pts, widthPx, drawCol, 7.0, 6.0);
            const QPointF mid = pts.at(pts.size() / 2);
            tb.cross(mid, 5.0, 2.0, m_red);
        } else if (e.type == QStringLiteral("send")) {
            tb.dashedPolyline(pts, widthPx, drawCol, 10.0, 5.0);
            tb.arrowHead(pts.last(), pts.at(pts.size() - 4), 8.0, drawCol);
            const QPointF mid = pts.at(pts.size() / 2);
            if (e.sendMode == QStringLiteral("pre_fader")) {
                // doble marca para pre-fader (no depende solo del color)
                tb.span(mid + QPointF(-4, -7), mid + QPointF(-4, 7), 2.0, drawCol);
                tb.span(mid + QPointF(1, -7), mid + QPointF(1, 7), 2.0, drawCol);
            }
        } else if (e.type == QStringLiteral("sidechain")) {
            tb.dashedPolyline(pts, widthPx, drawCol, 3.0, 4.0);
            tb.arrowHead(pts.last(), pts.at(pts.size() - 4), 8.0, drawCol);
            const QPointF mid = pts.at(pts.size() / 2);
            tb.diamond(mid, 5.5, drawCol);
        } else {
            tb.polyline(pts, widthPx, drawCol);
            tb.arrowHead(pts.last(), pts.at(pts.size() - 4), 8.0, drawCol);
        }
    }

    // Nodos
    m_visibleNodeCount = 0;
    for (int i = 0; i < m_nodes.size(); ++i) {
        const Node& n = m_nodes.at(i);
        const QRectF sr = nodeScreenRect(i);
        if (!sr.intersects(cull)) continue;
        ++m_visibleNodeCount;
        const bool dimmed = isDimmedBySearch(n);
        const bool selected = m_controller && m_proxy->selectedNodeIds().contains(n.id);
        const bool hovered = m_hoverNode == n.id;
        const QVariantMap hl = m_controller ? m_proxy->highlightForNode(n.id) : QVariantMap();
        const QColor hlCol = highlightColor(hl);
        QColor card = m_panel;
        QColor border = selected ? m_accent : (hovered ? QColor(0x73, 0x7A, 0x90) : m_line);
        QColor accent = n.color;
        if (dimmed) {
            card = dimColor(m_panel, m_bg, 0.55);
            border = dimColor(border, m_bg, 0.6);
            accent = dimColor(accent, m_bg, 0.6);
        }
        if (hlCol.isValid() && hlCol.alpha() > 0) {
            tb.roundedRect(sr.adjusted(-4, -4, 4, 4), 8.0, dimColor(hlCol, m_bg, 0.70));
            border = hlCol;
        }
        tb.roundedRect(sr, 5.0, card, border, selected ? 2.0 : 1.0);
        // barra de identidad y cabecera
        const QRectF leftBar(sr.left() + 1.0, sr.top() + 1.0, 4.0, sr.height() - 2.0);
        tb.rect(leftBar, accent);
        const QRectF head(sr.left() + 5.0, sr.top() + 1.0, sr.width() - 6.0, 3.0);
        tb.rect(head, dimColor(accent, card, 0.35));
        if (n.solo) tb.rect(QRectF(sr.right() - 24, sr.top() + 8, 16, 3), m_accent);
        if (n.mute) tb.rect(QRectF(sr.right() - 44, sr.top() + 8, 16, 3), m_red);

        // Puertos
        const QPointF outP = portScreen(i, PortHit::Output);
        const QPointF inP = portScreen(i, PortHit::Input);
        const QPointF scP = portScreen(i, PortHit::Sidechain);
        const bool hasOut = n.hasOutput;
        const bool hasIn = n.hasInput;
        const bool hasSc = n.kind != QStringLiteral("master") && !n.compressorEffectIds.isEmpty();
        const qreal pr = std::max<qreal>(3.5, 5.0 * std::min<qreal>(1.2, m_zoom));
        if (hasIn) {
            tb.circle(inP, pr + 1.5, dimColor(m_bg, m_bg, 0.0));
            tb.ring(inP, pr, 2.0, dimmed ? dimColor(m_text2, m_bg, 0.6) : m_text2);
        }
        if (hasOut) {
            tb.circle(outP, pr + 1.5, m_bg);
            tb.circle(outP, pr, dimmed ? dimColor(accent, m_bg, 0.6) : accent);
        }
        if (hasSc) {
            tb.diamond(scP, std::max<qreal>(4.0, pr * 0.9), m_bg);
            tb.ring(scP, pr + 0.5, 2.0, dimmed ? dimColor(m_yellow, m_bg, 0.6) : m_yellow, 4);
        }
        // Medidores reales L/R (si hay telemetria; si no, pozos vacios).
        const QVariantMap lvl = m_controller ? m_proxy->levelForNode(n.id) : QVariantMap();
        const bool lvlAvail = lvl.value(QStringLiteral("available")).toBool();
        const double peakL = lvlAvail ? lvl.value(QStringLiteral("peakL")).toDouble() : 0.0;
        const double peakR = lvlAvail ? lvl.value(QStringLiteral("peakR")).toDouble() : 0.0;
        const double mx = sr.left() + 12.0;
        const double my = sr.bottom() - 11.0;
        const double mw = std::max<qreal>(20.0, sr.width() - 30.0);
        const qreal barH = 3.0;
        auto meterColor = [&](double v, bool clipped) {
            if (!lvlAvail) return dimColor(m_line, card, 0.45);
            if (clipped || v > 0.98) return m_red;
            if (v > 0.7) return m_yellow;
            return m_green;
        };
        tb.rect(QRectF(mx, my, mw, barH), dimColor(m_line, card, 0.55));
        tb.rect(QRectF(mx, my, mw * std::max(0.0, std::min(1.0, peakL)), barH),
                meterColor(peakL, lvl.value(QStringLiteral("clipped")).toBool()));
        tb.rect(QRectF(mx, my + barH + 2.0, mw, barH), dimColor(m_line, card, 0.55));
        tb.rect(QRectF(mx, my + barH + 2.0, mw * std::max(0.0, std::min(1.0, peakR)), barH),
                meterColor(peakR, lvl.value(QStringLiteral("clipped")).toBool()));
    }

    // Preview de conexion / marquee / estado invalido
    if (m_drag == DragMode::Connection && !m_connSource.isEmpty()) {
        const int si = nodeIndexById(m_connSource);
        if (si >= 0) {
            const QPointF p0 = portScreen(si, PortHit::Output);
            QPointF p3 = (m_drag == DragMode::Connection && !m_connTarget.isEmpty()) ? QPointF(m_connScreen) : QPointF(m_connScreen);
            if (!m_connTarget.isEmpty()) {
                const int ti = nodeIndexById(m_connTarget);
                if (ti >= 0) p3 = portScreen(ti, m_connTargetPort == QStringLiteral("sidechain") ? PortHit::Sidechain : PortHit::Input);
            }
            const auto pts = bezierPoints(p0, p3);
            QColor c = m_connCompatible ? m_green : m_red;
            tb.polyline(pts, 2.4, c);
            tb.circle(p3, 5.0, c);
            if (!m_connTarget.isEmpty() && !m_connCompatible) {
                const int ti = nodeIndexById(m_connTarget);
                if (ti >= 0) {
                    const QRectF tr = nodeScreenRect(ti);
                    tb.cross(tr.center(), std::min(tr.width(), tr.height()) * 0.28, 3.0, m_red);
                }
                tb.cross(m_connScreen, 6.0, 2.5, m_red);
            } else if (m_connCompatible) {
                const int ti = nodeIndexById(m_connTarget);
                if (ti >= 0) {
                    const QRectF tr = nodeScreenRect(ti);
                    tb.rect(QRectF(tr.left() - 2, tr.top() - 2, tr.width() + 4, 2), m_green);
                    tb.rect(QRectF(tr.left() - 1, tr.bottom(), tr.width() + 2, 2), m_green);
                }
            }
        }
    }
    if (m_drag == DragMode::Marquee && !m_marquee.isNull()) {
        const QRectF r = m_marquee.normalized();
        tb.rect(QRectF(r.left(), r.top(), r.width(), 1.5), m_accent);
        tb.rect(QRectF(r.left(), r.bottom() - 1.5, r.width(), 1.5), m_accent);
        tb.rect(QRectF(r.left(), r.top(), 1.5, r.height()), m_accent);
        tb.rect(QRectF(r.right() - 1.5, r.top(), 1.5, r.height()), m_accent);
        tb.rect(r, QColor(m_accent.red(), m_accent.green(), m_accent.blue(), 28));
    }

    QSGGeometry* geom = node->geometry();
    geom->allocate(static_cast<int>(tb.verts.size()), 0);
    if (!tb.verts.empty()) {
        std::copy(tb.verts.begin(), tb.verts.end(), geom->vertexDataAsColoredPoint2D());
    }
    geom->markVertexDataDirty();
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}

} // namespace daw::ui
