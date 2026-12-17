import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Prototipo Fase 2A: editor de automatizacion (DEMO). La curva de Master parte
// de los puntos DEMO del PreviewController; el resto de lineas son ejemplos
// visuales. Editar puntos aqui solo modifica el estado local del prototipo.
Item {
    id: root
    property real playhead: 1.0
    property string tool: "select"
    property int selectedLane: 0
    property int selectedPoint: -1
    readonly property int toolbarH: 28
    readonly property int headerW: 168
    readonly property int rulerH: 22
    readonly property real laneH: lanesArea.height / Math.max(1, lanes.length)

    readonly property var masterPoints: {
        var out = []
        var pts = preview.automationPoints
        for (var i = 0; i < pts.length; ++i) out.push({ bar: pts[i].bar, value: pts[i].db })
        return out
    }
    property var lanes: [
        { name: "Master", param: "Volumen", unit: "dB", min: -12, max: 3, colorSlot: 0, points: masterPoints, current: 0.0 },
        { name: "Melodía", param: "Volumen", unit: "dB", min: -12, max: 3, colorSlot: 5, points: [
            { bar: 1, value: -8.0 }, { bar: 5, value: -5.0 }, { bar: 9, value: 0.0 }, { bar: 12, value: -1.5 }, { bar: 16, value: -4.0 }
        ], current: -4.0 },
        { name: "Bajo", param: "Corte de filtro", unit: "Hz", min: 120, max: 3000, colorSlot: 4, points: [
            { bar: 1, value: 240 }, { bar: 5, value: 620 }, { bar: 9, value: 2200 }, { bar: 12, value: 1500 }, { bar: 16, value: 900 }
        ], current: 500 }
    ]

    signal seekRequested(real bar)
    signal toolSelected(string tool)
    signal notify(string message)

    function valueAt(lane, bar) {
        var pts = lane.points
        if (!pts || pts.length === 0) return lane.current || 0
        if (bar <= pts[0].bar) return pts[0].value
        for (var i = 1; i < pts.length; ++i) {
            if (bar <= pts[i].bar) {
                var t = (bar - pts[i - 1].bar) / Math.max(0.0001, pts[i].bar - pts[i - 1].bar)
                return pts[i - 1].value + (pts[i].value - pts[i - 1].value) * t
            }
        }
        return pts[pts.length - 1].value
    }
    function formatValue(lane, v) {
        if (lane.unit === "Hz") return Math.round(v) + " Hz"
        return (v >= 0 ? "+" : "") + v.toFixed(1) + " dB"
    }
    function formatRange(lane) { return formatValue(lane, lane.min) + " … " + formatValue(lane, lane.max) }
    function cloneLanes() {
        var out = []
        for (var i = 0; i < lanes.length; ++i) {
            var l = lanes[i]
            var pts = []
            for (var p = 0; p < l.points.length; ++p) pts.push({ bar: l.points[p].bar, value: l.points[p].value })
            out.push({ name: l.name, param: l.param, unit: l.unit, min: l.min, max: l.max, colorSlot: l.colorSlot, points: pts, current: l.current })
        }
        return out
    }
    function addPoint(laneIndex, bar, value) {
        var next = cloneLanes()
        var lane = next[laneIndex]
        lane.points.push({ bar: Math.round(bar * 4) / 4, value: Math.max(lane.min, Math.min(lane.max, value)) })
        lane.points.sort(function(a, b) { return a.bar - b.bar })
        lanes = next
        selectedLane = laneIndex
        selectedPoint = -1
        notify("Punto añadido en " + lane.name + " " + lane.param + " — estado local DEMO")
    }
    function removeSelectedPoint() {
        if (selectedPoint < 0) return
        var next = cloneLanes()
        var lane = next[selectedLane]
        if (selectedPoint >= lane.points.length) return
        lane.points.splice(selectedPoint, 1)
        lanes = next
        notify("Punto eliminado — estado local DEMO")
        selectedPoint = -1
    }

    Rectangle {
        id: toolbar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: root.toolbarH
        color: PTheme.bg1
        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }
        Row {
            anchors.left: parent.left
            anchors.leftMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            PIconButton {
                iconName: "move-horizontal"; buttonSize: 24; iconSize: 13; variant: "ghost"; selected: root.tool === "select"
                tooltip: "Seleccionar / mover puntos (DEMO)"; accessibleName: "Seleccionar puntos"
                onClicked: root.toolSelected("select")
            }
            PIconButton {
                iconName: "plus"; buttonSize: 24; iconSize: 13; variant: "ghost"; selected: root.tool === "draw"
                tooltip: "Añadir punto (doble clic en la línea)"; accessibleName: "Añadir punto"
                onClicked: root.toolSelected("draw")
            }
            PIconButton {
                iconName: "trash"; buttonSize: 24; iconSize: 13; variant: "ghost"; enabled: root.selectedPoint >= 0
                tooltip: "Eliminar punto seleccionado (DEMO)"; accessibleName: "Eliminar punto"
                onClicked: root.removeSelectedPoint()
            }
            Item { width: 5; height: 1 }
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 1; height: 16; color: PTheme.line }
            Item { width: 4; height: 1 }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.lanes.length > root.selectedLane
                      ? root.lanes[root.selectedLane].name + " · " + root.lanes[root.selectedLane].param
                      : ""
                color: PTheme.text
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontCaption
                font.weight: Font.Medium
            }
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            text: root.lanes.length + " líneas · doble clic para añadir punto · clic derecho para opciones"
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: PTheme.fontMicro
        }
    }

    // Cabeceras de linea
    Rectangle {
        id: headerCol
        anchors.left: parent.left
        anchors.top: toolbar.bottom
        anchors.bottom: parent.bottom
        width: root.headerW
        color: PTheme.bg1
        Rectangle { anchors.right: parent.right; anchors.top: parent.top; anchors.bottom: parent.bottom; width: 1; color: PTheme.line }
        Rectangle {
            anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; height: root.rulerH
            color: PTheme.bg1
            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.line }
            Text {
                anchors.left: parent.left; anchors.leftMargin: 9; anchors.bottom: parent.bottom; anchors.bottomMargin: 4
                text: "PARÁMETRO"
                color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold
                font.letterSpacing: PTheme.sectionUppercase ? 0.7 : 0.4
            }
        }
        Item {
            anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; anchors.topMargin: root.rulerH; anchors.bottom: parent.bottom
            clip: true
            Repeater {
                model: root.lanes
                delegate: Item {
                    id: laneHeader
                    property int laneIndex: index
                    readonly property color tc: PTheme.trackColor(modelData.colorSlot)
                    readonly property bool selected: index === root.selectedLane
                    y: index * root.laneH
                    width: parent.width
                    height: root.laneH
                    Rectangle { anchors.fill: parent; color: selected ? PTheme.bg2 : "transparent" }
                    Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }
                    Rectangle {
                        anchors.left: parent.left; anchors.top: parent.top; anchors.bottom: parent.bottom
                        width: PTheme.rowAccent ? 3 : 0; color: laneHeader.tc
                    }
                    Rectangle {
                        visible: !PTheme.rowAccent; x: 4; y: 7; width: 3; height: Math.max(8, parent.height - 14); radius: 1.5; color: laneHeader.tc
                    }
                    SvgIcon {
                        anchors.left: parent.left; anchors.leftMargin: PTheme.rowAccent ? 9 : 12; anchors.top: parent.top; anchors.topMargin: 7
                        name: "chevron-down"; color: selected ? PTheme.text : PTheme.text2; width: 11; height: 11
                    }
                    Text {
                        anchors.left: parent.left; anchors.leftMargin: PTheme.rowAccent ? 24 : 26; anchors.top: parent.top; anchors.topMargin: 5
                        anchors.right: valueText.left; anchors.rightMargin: 4
                        text: modelData.name + " · " + modelData.param
                        color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: PTheme.fontCaption; font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Text {
                        id: valueText
                        anchors.right: parent.right; anchors.rightMargin: 8; anchors.top: parent.top; anchors.topMargin: 5
                        text: root.formatValue(modelData, root.valueAt(modelData, root.playhead))
                        color: laneHeader.tc; font.family: PTheme.fontFamily; font.pixelSize: PTheme.fontCaption; font.weight: Font.DemiBold
                        font.features: ({ "tnum": 1 })
                    }
                    Text {
                        anchors.left: parent.left; anchors.leftMargin: PTheme.rowAccent ? 24 : 26; anchors.top: parent.top; anchors.topMargin: 21
                        anchors.right: parent.right; anchors.rightMargin: 8
                        text: root.formatRange(modelData) + "  ·  " + modelData.points.length + " puntos"
                        color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9
                        elide: Text.ElideRight
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: { root.selectedLane = laneHeader.laneIndex; root.selectedPoint = -1 }
                    }
                }
            }
        }
    }

    // Timeline + lineas
    Item {
        id: timeline
        anchors.left: headerCol.right
        anchors.right: parent.right
        anchors.top: toolbar.bottom
        anchors.bottom: parent.bottom
        clip: true

        Item {
            id: ruler
            anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
            height: root.rulerH
            Rectangle { anchors.fill: parent; color: PTheme.bg1 }
            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.line }
            Repeater {
                model: 16
                delegate: Text {
                    x: index * (ruler.width / 16) + 5
                    anchors.verticalCenter: parent.verticalCenter
                    text: index + 1
                    color: index % 4 === 0 ? PTheme.text : PTheme.text2
                    font.family: PTheme.fontFamily; font.pixelSize: 9
                    font.weight: index % 4 === 0 ? Font.DemiBold : Font.Medium
                    font.features: ({ "tnum": 1 })
                }
            }
            MouseArea {
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                function seekTo(x) { root.seekRequested(Math.max(1, Math.min(16.99, 1 + (x / Math.max(1, ruler.width)) * 16))) }
                onPressed: (mouse) => seekTo(mouse.x)
                onPositionChanged: (mouse) => { if (pressed) seekTo(mouse.x) }
            }
        }

        Item {
            id: lanesArea
            anchors.left: parent.left; anchors.right: parent.right; anchors.top: ruler.bottom; anchors.bottom: parent.bottom
            clip: true
            Repeater {
                model: root.lanes
                delegate: Item {
                    id: laneItem
                    property int laneIndex: index
                    readonly property color tc: PTheme.trackColor(modelData.colorSlot)
                    readonly property bool selected: index === root.selectedLane
                    readonly property var lanePoints: root.lanes[laneIndex] ? root.lanes[laneIndex].points : []
                    readonly property real rangeMin: root.lanes[laneIndex] ? root.lanes[laneIndex].min : 0
                    readonly property real rangeMax: root.lanes[laneIndex] ? root.lanes[laneIndex].max : 1
                    y: index * root.laneH
                    width: lanesArea.width
                    height: root.laneH

                    Rectangle { anchors.fill: parent; color: selected ? PTheme.bg1 : PTheme.bg0 }
                    Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }

                    Canvas {
                        id: curveCanvas
                        anchors.fill: parent
                        property var pts: laneItem.lanePoints
                        property color lineColor: laneItem.tc
                        property real vMin: laneItem.rangeMin
                        property real vMax: laneItem.rangeMax
                        property int selPoint: laneItem.selected ? root.selectedPoint : -1
                        property bool laneSelected: laneItem.selected
                        property string paintVariant: PTheme.variant
                        onPaintVariantChanged: requestPaint()
                        onPtsChanged: requestPaint()
                        onLineColorChanged: requestPaint()
                        onWidthChanged: requestPaint()
                        onHeightChanged: requestPaint()
                        onSelPointChanged: requestPaint()
                        onLaneSelectedChanged: requestPaint()
                        function pxFor(bar, w) { return (bar - 1) / 16 * w }
                        function pyFor(v, h) {
                            var pad = 9
                            var norm = (v - vMin) / Math.max(0.0001, vMax - vMin)
                            return pad + (1 - Math.max(0, Math.min(1, norm))) * (h - pad * 2)
                        }
                        onPaint: {
                            var ctx = getContext("2d")
                            ctx.clearRect(0, 0, width, height)
                            var pad = 9
                            // Rejilla horizontal de valores
                            for (var g = 0; g <= 3; ++g) {
                                var gy = Math.round(pad + (g / 3) * (height - pad * 2)) + 0.5
                                ctx.strokeStyle = PTheme.grid
                                ctx.globalAlpha = 0.55
                                ctx.lineWidth = 1
                                ctx.beginPath(); ctx.moveTo(0, gy); ctx.lineTo(width, gy); ctx.stroke()
                            }
                            // Linea de 0 dB si aplica
                            if (vMin < 0 && vMax > 0) {
                                var zy = Math.round(pyFor(0, height)) + 0.5
                                ctx.strokeStyle = PTheme.gridStrong
                                ctx.globalAlpha = 0.85
                                ctx.beginPath(); ctx.moveTo(0, zy); ctx.lineTo(width, zy); ctx.stroke()
                            }
                            // Rejilla vertical de compases
                            var bw = width / 16
                            for (var b = 0; b <= 16; ++b) {
                                var gx = Math.round(b * bw) + 0.5
                                ctx.strokeStyle = (b % 4 === 0) ? PTheme.gridStrong : PTheme.grid
                                ctx.globalAlpha = (b % 4 === 0) ? 0.75 : 0.45
                                ctx.beginPath(); ctx.moveTo(gx, 0); ctx.lineTo(gx, height); ctx.stroke()
                            }
                            ctx.globalAlpha = 1
                            if (!pts || pts.length === 0) return
                            // Relleno bajo la curva
                            ctx.beginPath()
                            for (var i = 0; i < pts.length; ++i) {
                                var x = pxFor(pts[i].bar, width)
                                var y = pyFor(pts[i].value, height)
                                if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                            }
                            ctx.lineTo(pxFor(pts[pts.length - 1].bar, width), height)
                            ctx.lineTo(pxFor(pts[0].bar, width), height)
                            ctx.closePath()
                            ctx.fillStyle = lineColor
                            ctx.globalAlpha = laneSelected ? 0.13 : 0.07
                            ctx.fill()
                            // Curva
                            ctx.beginPath()
                            for (var j = 0; j < pts.length; ++j) {
                                var cx = pxFor(pts[j].bar, width)
                                var cy = pyFor(pts[j].value, height)
                                if (j === 0) ctx.moveTo(cx, cy); else ctx.lineTo(cx, cy)
                            }
                            ctx.strokeStyle = lineColor
                            ctx.globalAlpha = laneSelected ? 1 : 0.8
                            ctx.lineWidth = laneSelected ? 2 : 1.6
                            ctx.lineJoin = "round"
                            ctx.lineCap = "round"
                            ctx.stroke()
                            ctx.globalAlpha = 1
                            // Puntos
                            for (var k = 0; k < pts.length; ++k) {
                                var px = pxFor(pts[k].bar, width)
                                var py = pyFor(pts[k].value, height)
                                var isSel = k === selPoint
                                ctx.beginPath()
                                ctx.arc(px, py, isSel ? 4.6 : 3.3, 0, Math.PI * 2)
                                ctx.fillStyle = isSel ? PTheme.text : PTheme.bg0
                                ctx.fill()
                                ctx.lineWidth = isSel ? 2 : 1.5
                                ctx.strokeStyle = lineColor
                                ctx.stroke()
                            }
                        }
                    }
                    MouseArea {
                        id: laneMouse
                        anchors.fill: parent
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: (mouse) => {
                            root.selectedLane = laneItem.laneIndex
                            var pts = laneItem.lanePoints
                            var pad = 9
                            var best = -1
                            var bestD = 12 * 12
                            for (var i = 0; i < pts.length; ++i) {
                                var px = (pts[i].bar - 1) / 16 * laneMouse.width
                                var norm = (pts[i].value - laneItem.rangeMin) / Math.max(0.0001, laneItem.rangeMax - laneItem.rangeMin)
                                var py = pad + (1 - norm) * (laneMouse.height - pad * 2)
                                var d = (px - mouse.x) * (px - mouse.x) + (py - mouse.y) * (py - mouse.y)
                                if (d < bestD) { bestD = d; best = i }
                            }
                            root.selectedPoint = best
                            if (mouse.button === Qt.RightButton) {
                                var pt = mapToItem(root, mouse.x, mouse.y)
                                laneMenu.openAt([
                                    { label: "Añadir punto aquí", icon: "plus", action: "add" },
                                    { label: "Eliminar punto seleccionado", icon: "trash", action: "remove", danger: true, disabled: root.selectedPoint < 0 },
                                    { label: "Suavizar curva (DEMO)", icon: "activity", action: "smooth", separatorBefore: true }
                                ], pt.x, pt.y)
                            }
                        }
                        onDoubleClicked: (mouse) => {
                            var pad = 9
                            var norm = 1 - (mouse.y - pad) / Math.max(1, laneMouse.height - pad * 2)
                            norm = Math.max(0, Math.min(1, norm))
                            var bar = 1 + mouse.x / Math.max(1, laneMouse.width) * 16
                            var value = laneItem.rangeMin + norm * (laneItem.rangeMax - laneItem.rangeMin)
                            root.addPoint(laneItem.laneIndex, bar, value)
                        }
                    }
                }
            }
        }

        // Playhead
        Item {
            anchors.fill: parent
            z: 10
            Item {
                x: Math.max(0, Math.min(parent.width, (root.playhead - 1) / 16 * parent.width))
                width: 1
                height: parent.height
                Rectangle { x: -0.75; y: 0; width: 1.5; height: parent.height; color: PTheme.playhead; opacity: 0.92 }
                Rectangle { x: -4.5; y: 0; width: 9; height: 7; radius: 1; color: PTheme.playhead }
            }
        }
    }

    PContextMenu {
        id: laneMenu
        onTriggered: (action) => {
            if (action === "remove") root.removeSelectedPoint()
            else if (action === "add") root.notify("Añadir punto: doble clic sobre la línea — estado local DEMO")
            else if (action === "smooth") root.notify("Suavizar curva — acción DEMO sin efecto real")
        }
    }
}
