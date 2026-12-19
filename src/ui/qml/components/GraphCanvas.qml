// GraphCanvas (Fase 2B.5/2B.6): base reutilizable de canvas de grafos para
// Routing Grid y FX Grid. El dibujo (rejilla, cables, nodos, puertos,
// medidores, preview, marquee) vive en el Scene Graph C++ (GraphCanvasItem)
// con un unico QSGGeometryNode; aqui solo se superponen etiquetas de texto
// para nodos visibles (culling) y se expone la API de vista.
import QtQuick
import QtQuick.Controls

Item {
    id: root
    objectName: "graphCanvas"

    property var controller: null
    property string searchText: ""
    property string canvasObjectName: "routingGraphCanvas"
    property string accessibleGraphName: "Grafo de enrutamiento de audio"
    property string accessibleGraphDescription: "Nodos de pistas, buses, returns y master con conexiones de audio"
    property alias graph: canvas
    readonly property real zoomLevel: canvas.zoom
    readonly property bool isFxGrid: root.controller !== null && root.controller !== undefined &&
                                     root.controller.isFxGridController === true
    property int labelRefresh: 0

    signal contextRequested(real x, real y, string kind, string id)

    function typeLine(info) {
        if (!info || !info.id) return ""
        if (root.isFxGrid) {
            var parts = []
            if (info.category && String(info.category).length > 0) parts.push(String(info.category).toUpperCase())
            else if (info.typeId) parts.push(String(info.typeId).toUpperCase())
            if (info.bypass === true) parts.push("BYPASS")
            if (Number(info.latencySamples || 0) > 0) parts.push("PDC " + Number(info.latencySamples))
            return parts.join("  ")
        }
        var kind = String(info.kind ? info.kind : "")
        var type = String(info.type ? info.type : "")
        var label = ""
        if (kind === "master") label = "MASTER"
        else if (kind === "bus") label = "BUS"
        else if (kind === "return") label = "RETURN"
        else if (info.trackKind === "audio") label = "AUDIO"
        else if (info.trackKind === "midi") label = "MIDI"
        else if (info.instrumentKind) label = "MIDI"
        else label = (type.length > 0 ? type : kind).toUpperCase()
        if (kind !== "master") label += "  " + Number(info.gainDb ? info.gainDb : 0).toFixed(1) + " dB"
        if (info.mute) label += "  M"
        if (info.solo) label += "  S"
        if (info.instrumentKind) label += "  " + info.instrumentKind
        return label
    }

    function controlsLine(info) {
        if (!root.isFxGrid || !info || !info.controls) return ""
        var out = []
        var cs = info.controls
        for (var i = 0; i < cs.length && i < 3; ++i) {
            var c = cs[i]
            if (c && c.label !== undefined) out.push(String(c.label) + " " + String(c.text))
        }
        return out.join("  ·  ")
    }

    Connections {
        target: root.controller
        ignoreUnknownSignals: true
        function onRoutingChanged() { root.labelRefresh++ }
        function onSelectionChanged() { root.labelRefresh++ }
        function onHighlightsChanged() { root.labelRefresh++ }
    }

    GraphCanvasItem {
        id: canvas
        objectName: root.canvasObjectName
        anchors.fill: parent
        controller: root.controller
        searchText: root.searchText
        bgColor: Theme.bg0
        panelColor: Theme.panel
        panel2Color: Theme.panel2
        lineColor: Theme.line
        gridColor: Theme.grid
        textColor: Theme.text
        textSecondaryColor: Theme.textSecondary
        accentColor: Theme.accent
        greenColor: Theme.green
        blueColor: Theme.blue
        redColor: Theme.red
        yellowColor: Theme.yellow
        Accessible.role: Accessible.Pane
        Accessible.name: root.accessibleGraphName
        Accessible.description: root.accessibleGraphDescription
        onContextRequested: function(x, y, kind, id) {
            root.contextRequested(x, y, kind, id)
        }
    }

    // Etiquetas nitidas Inter sobre los nodos visibles. No interceptan raton.
    Repeater {
        model: {
            canvas.viewRevision
            root.labelRefresh
            if (!root.controller || !canvas.width) return []
            return canvas.visibleNodeIds()
        }
        delegate: Item {
            id: labelRoot
            property string nodeId: modelData
            property var nodeInfo: {
                root.labelRefresh
                canvas.viewRevision
                return root.controller ? root.controller.nodeInfo(nodeId) : ({})
            }
            readonly property bool hasInfo: nodeInfo && nodeInfo.id !== undefined && nodeInfo.id === nodeId
            readonly property real zf: Math.max(0.55, Math.min(1.5, canvas.zoom))
            visible: hasInfo
            clip: true
            x: {
                canvas.viewRevision
                return canvas.nodeScreenX(nodeId)
            }
            y: {
                canvas.viewRevision
                return canvas.nodeScreenY(nodeId)
            }
            width: {
                canvas.viewRevision
                return Math.max(1, canvas.nodeScreenWidth(nodeId))
            }
            height: {
                canvas.viewRevision
                return Math.max(1, canvas.nodeScreenHeight(nodeId))
            }
            z: 5

            Column {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: Math.max(3, 11 * labelRoot.zf)
                anchors.rightMargin: Math.max(3, 9 * labelRoot.zf)
                anchors.topMargin: Math.max(3, 9 * labelRoot.zf)
                spacing: Math.max(0, 2 * labelRoot.zf)

                Text {
                    width: parent.width
                    text: labelRoot.nodeInfo.name ? labelRoot.nodeInfo.name : labelRoot.nodeId
                    color: Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: Math.max(8, Math.round(12 * labelRoot.zf))
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Text {
                    width: parent.width
                    visible: labelRoot.height > 36
                    text: root.typeLine(labelRoot.nodeInfo)
                    color: Theme.textSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Math.max(7, Math.round(9 * labelRoot.zf))
                    font.features: ({ "tnum": 1 })
                    elide: Text.ElideRight
                }
                Text {
                    width: parent.width
                    visible: root.isFxGrid && labelRoot.height > 62 && root.controlsLine(labelRoot.nodeInfo).length > 0
                    text: root.controlsLine(labelRoot.nodeInfo)
                    color: Theme.textSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Math.max(7, Math.round(8 * labelRoot.zf))
                    font.features: ({ "tnum": 1 })
                    elide: Text.ElideRight
                }
            }
        }
    }
}
