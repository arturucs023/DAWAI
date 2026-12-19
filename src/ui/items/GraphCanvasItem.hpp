#pragma once
// GraphCanvasItem (Fase 2B.5): canvas generico de grafos sobre Qt Quick Scene
// Graph. Dibuja rejilla, cables (curvas), nodos, puertos, medidores y previews
// en C++ con un unico QSGGeometryNode (sin objetos QML por cable). Las
// etiquetas de texto se superponen en QML para tipografia Inter nitida.
// Independiente de Routing: consume nodos/edges genericos via RoutingController
// (adaptador actual) y puede reutilizarse en FX Grid / Sound Grid.
#include <QColor>
#include <QHash>
#include <QList>
#include <QPointF>
#include <QQuickItem>
#include <QRectF>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVector>
#include <memory>
#include <QtQml/qqmlregistration.h>

namespace daw::ui {

class GraphControllerProxy;

class GraphCanvasItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(GraphCanvasItem)
    Q_PROPERTY(QObject* controller READ controller WRITE setController NOTIFY controllerChanged)
    Q_PROPERTY(QString selectedNodeId READ selectedNodeId NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedConnectionId READ selectedConnectionId NOTIFY selectionChanged)
    Q_PROPERTY(QString hoveredNodeId READ hoveredNodeId NOTIFY hoverChanged)
    Q_PROPERTY(QString hoveredConnectionId READ hoveredConnectionId NOTIFY hoverChanged)
    Q_PROPERTY(QString previewMessage READ previewMessage NOTIFY previewChanged)
    Q_PROPERTY(QString hoverInfo READ hoverInfo NOTIFY hoverChanged)
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY searchTextChanged)
    Q_PROPERTY(int searchMatchCount READ searchMatchCount NOTIFY searchTextChanged)
    Q_PROPERTY(int viewRevision READ viewRevision NOTIFY viewChanged)
    Q_PROPERTY(qreal zoom READ zoom WRITE setZoom NOTIFY viewChanged)
    Q_PROPERTY(QPointF pan READ pan WRITE setPan NOTIFY viewChanged)
    Q_PROPERTY(bool panMode READ panMode WRITE setPanMode NOTIFY panModeChanged)
    Q_PROPERTY(int visibleNodeCount READ visibleNodeCount NOTIFY viewChanged)
    Q_PROPERTY(QColor bgColor READ bgColor WRITE setBgColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor panelColor READ panelColor WRITE setPanelColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor panel2Color READ panel2Color WRITE setPanel2Color NOTIFY colorsChanged)
    Q_PROPERTY(QColor lineColor READ lineColor WRITE setLineColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor gridColor READ gridColor WRITE setGridColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor textColor READ textColor WRITE setTextColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor textSecondaryColor READ textSecondaryColor WRITE setTextSecondaryColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor accentColor READ accentColor WRITE setAccentColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor greenColor READ greenColor WRITE setGreenColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor blueColor READ blueColor WRITE setBlueColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor redColor READ redColor WRITE setRedColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor yellowColor READ yellowColor WRITE setYellowColor NOTIFY colorsChanged)

public:
    explicit GraphCanvasItem(QQuickItem* parent = nullptr);
    ~GraphCanvasItem() override;

    QObject* controller() const { return m_controller; }
    void setController(QObject* c);
    QString selectedNodeId() const;
    QString selectedConnectionId() const;
    QString hoveredNodeId() const { return m_hoverNode; }
    QString hoveredConnectionId() const { return m_hoverEdge; }
    QString previewMessage() const { return m_previewMessage; }
    QString hoverInfo() const { return m_hoverInfo; }
    QString searchText() const { return m_searchText; }
    void setSearchText(const QString& text);
    int searchMatchCount() const { return m_searchMatchCount; }
    int viewRevision() const { return m_viewRevision; }
    qreal zoom() const { return m_zoom; }
    void setZoom(qreal z);
    QPointF pan() const { return m_pan; }
    void setPan(const QPointF& p);
    bool panMode() const { return m_panMode; }
    void setPanMode(bool v);
    int visibleNodeCount() const { return m_visibleNodeCount; }

    QColor bgColor() const { return m_bg; }
    void setBgColor(const QColor& c) { if (m_bg != c) { m_bg = c; emit colorsChanged(); update(); } }
    QColor panelColor() const { return m_panel; }
    void setPanelColor(const QColor& c) { if (m_panel != c) { m_panel = c; emit colorsChanged(); update(); } }
    QColor panel2Color() const { return m_panel2; }
    void setPanel2Color(const QColor& c) { if (m_panel2 != c) { m_panel2 = c; emit colorsChanged(); update(); } }
    QColor lineColor() const { return m_line; }
    void setLineColor(const QColor& c) { if (m_line != c) { m_line = c; emit colorsChanged(); update(); } }
    QColor gridColor() const { return m_grid; }
    void setGridColor(const QColor& c) { if (m_grid != c) { m_grid = c; emit colorsChanged(); update(); } }
    QColor textColor() const { return m_text; }
    void setTextColor(const QColor& c) { if (m_text != c) { m_text = c; emit colorsChanged(); update(); } }
    QColor textSecondaryColor() const { return m_text2; }
    void setTextSecondaryColor(const QColor& c) { if (m_text2 != c) { m_text2 = c; emit colorsChanged(); update(); } }
    QColor accentColor() const { return m_accent; }
    void setAccentColor(const QColor& c) { if (m_accent != c) { m_accent = c; emit colorsChanged(); update(); } }
    QColor greenColor() const { return m_green; }
    void setGreenColor(const QColor& c) { if (m_green != c) { m_green = c; emit colorsChanged(); update(); } }
    QColor blueColor() const { return m_blue; }
    void setBlueColor(const QColor& c) { if (m_blue != c) { m_blue = c; emit colorsChanged(); update(); } }
    QColor redColor() const { return m_red; }
    void setRedColor(const QColor& c) { if (m_red != c) { m_red = c; emit colorsChanged(); update(); } }
    QColor yellowColor() const { return m_yellow; }
    void setYellowColor(const QColor& c) { if (m_yellow != c) { m_yellow = c; emit colorsChanged(); update(); } }

    Q_INVOKABLE void fitAll();
    Q_INVOKABLE void fitSelection();
    Q_INVOKABLE void zoomBy(qreal factor);
    Q_INVOKABLE void resetView();
    Q_INVOKABLE void centerOnNode(const QString& nodeId);
    Q_INVOKABLE void focusRoutingEntity(const QString& entityType, const QString& id);
    Q_INVOKABLE bool focusSearch(const QString& text);
    Q_INVOKABLE qreal nodeScreenX(const QString& nodeId) const;
    Q_INVOKABLE qreal nodeScreenY(const QString& nodeId) const;
    Q_INVOKABLE qreal nodeScreenWidth(const QString& nodeId) const;
    Q_INVOKABLE qreal nodeScreenHeight(const QString& nodeId) const;
    Q_INVOKABLE bool isNodeVisible(const QString& nodeId) const;
    Q_INVOKABLE QStringList visibleNodeIds() const;
    Q_INVOKABLE QRectF selectionRect() const { return m_marquee; }
    Q_INVOKABLE bool isSearchMatch(const QString& nodeId) const;

signals:
    void controllerChanged();
    void selectionChanged();
    void hoverChanged();
    void previewChanged();
    void searchTextChanged();
    void viewChanged();
    void panModeChanged();
    void colorsChanged();
    void contextRequested(qreal x, qreal y, const QString& kind, const QString& id);

protected:
    QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData* data) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private slots:
    void onRoutingChanged();
    void onSelectionChanged();
    void onLevelsChanged();
    void onHighlightsChanged();
    void onActionFinished(bool ok, const QString& code, const QString& msg);

private:
    struct Node {
        QString id, kind, type, name, trackKind, instrumentKind, instrumentPreset;
        QString inputPortId = QStringLiteral("in");
        QString outputPortId = QStringLiteral("out");
        qint64 trackId = 0;
        QColor color;
        double x = 0, y = 0, w = 190, h = 80;
        double gainDb = 0, pan = 0;
        bool mute = false, solo = false;
        bool hasInput = true, hasOutput = true;
        QList<qint64> compressorEffectIds;
    };
    struct Edge {
        QString id, source, target, type, sendMode;
        double gainDb = 0;
        bool enabled = true;
        qint64 targetEffectId = 0;
    };
    struct PortHit {
        enum Kind { None, Output, Input, Sidechain };
        Kind kind = None;
        int nodeIndex = -1;
    };
    enum class DragMode { None, PendingNode, Node, Pan, Marquee, Connection };
    struct DragNodeOverride { double x = 0, y = 0; };

    void syncFromController();
    void clearOverrides();
    QPointF worldToScreen(const QPointF& w) const;
    QPointF screenToWorld(const QPointF& s) const { return QPointF((s.x() - m_pan.x()) / m_zoom, (s.y() - m_pan.y()) / m_zoom); }
    QRectF nodeWorldRect(int idx) const;
    QRectF nodeScreenRect(int idx) const;
    int nodeIndexById(const QString& id) const { return m_nodeIndex.value(id, -1); }
    int edgeIndexById(const QString& id) const { return m_edgeIndex.value(id, -1); }
    QPointF portWorld(int nodeIndex, PortHit::Kind kind) const;
    QPointF portScreen(int nodeIndex, PortHit::Kind kind) const;
    PortHit hitTestPort(const QPointF& screenPos) const;
    int hitTestNode(const QPointF& screenPos) const;
    int hitTestEdge(const QPointF& screenPos) const;
    void updateHover(const QPointF& pos);
    void updateConnectionPreview(const QPointF& pos, Qt::KeyboardModifiers mods);
    void commitConnection();
    void cancelDrag();
    void endDrag();
    void updateCursor();
    void emitPreview(const QString& text);
    void setHoverInfo(const QString& text);
    bool isDimmedBySearch(const Node& n) const;
    QColor highlightColor(const QVariantMap& hl) const;

    QObject* m_controller = nullptr;
    std::unique_ptr<GraphControllerProxy> m_proxy;
    QList<Node> m_nodes;
    QList<Edge> m_edges;
    QHash<QString, int> m_nodeIndex;
    QHash<QString, int> m_edgeIndex;
    QHash<QString, DragNodeOverride> m_dragOverrides;
    QSet<QString> m_pressedSelected;

    qreal m_zoom = 1.0;
    QPointF m_pan{24.0, 24.0};
    int m_viewRevision = 0;
    int m_visibleNodeCount = 0;
    bool m_panMode = false;
    QString m_searchText;
    int m_searchMatchCount = 0;

    DragMode m_drag = DragMode::None;
    QPointF m_pressScreen;
    QPointF m_lastScreen;
    QPointF m_panStart;
    bool m_dragMoved = false;
    QString m_dragNodeId;
    QStringList m_dragMovedIds;
    bool m_dragAdditive = false;
    QRectF m_marquee;
    bool m_spaceHeld = false;

    // conexion en curso
    QString m_connSource;
    QString m_connTarget;
    QString m_connKind;
    QString m_connSendMode;
    QString m_connTargetPort;
    qint64 m_connTargetEffectId = 0;
    bool m_connCompatible = false;
    QPointF m_connScreen;

    QString m_hoverNode;
    QString m_hoverEdge;
    QString m_hoverInfo;
    QString m_previewMessage;

    QColor m_bg{0x18, 0x19, 0x1E};
    QColor m_panel{0x23, 0x24, 0x2C};
    QColor m_panel2{0x2B, 0x2D, 0x37};
    QColor m_line{0x3A, 0x3D, 0x4A};
    QColor m_grid{0x2E, 0x31, 0x40};
    QColor m_text{0xE9, 0xEB, 0xF1};
    QColor m_text2{0x9A, 0xA0, 0xB2};
    QColor m_accent{0xFF, 0x8F, 0x2B};
    QColor m_green{0x58, 0xCD, 0x82};
    QColor m_blue{0x52, 0xA2, 0xF0};
    QColor m_red{0xFF, 0x6B, 0x6B};
    QColor m_yellow{0xEE, 0xC6, 0x4E};
};

} // namespace daw::ui
