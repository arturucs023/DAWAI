// Medidor segmentado (vertical u horizontal) con peak-hold. Dibuja todos los
// segmentos en un unico Canvas; el consumidor le pasa valores reales en dBFS.
import QtQuick

Item {
    id: root

    property real levelDb: -100
    property real holdDb: -100
    property real minDb: -60
    property real maxDb: 0
    property int segments: 16
    property int orientation: Qt.Vertical
    property string accessibleName: "Medidor"
    property color offColor: Theme.grid

    readonly property real levelNorm: Math.max(0, Math.min(1, (levelDb - minDb) / Math.max(0.001, maxDb - minDb)))
    readonly property real holdNorm: Math.max(0, Math.min(1, (holdDb - minDb) / Math.max(0.001, maxDb - minDb)))
    readonly property bool clipping: levelDb >= (maxDb - 0.05) || holdDb >= (maxDb - 0.05)

    implicitWidth: orientation === Qt.Vertical ? 10 : 140
    implicitHeight: orientation === Qt.Vertical ? 84 : 10
    Accessible.name: accessibleName
    Accessible.description: levelDb.toFixed(1) + " dB"

    function segmentColor(fraction) {
        if (fraction >= 0.88) return Theme.red
        if (fraction >= 0.68) return Theme.accent
        return Theme.green
    }

    Canvas {
        id: canvas
        anchors.fill: parent
        antialiasing: false
        onPaint: {
            var ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            var n = Math.max(1, root.segments)
            var vertical = root.orientation === Qt.Vertical
            var gap = 2
            var total = vertical ? height : width
            var segSize = Math.max(1, (total - gap * (n - 1)) / n)
            var thickness = vertical ? width : height
            var lit = Math.round(root.levelNorm * n)

            for (var i = 0; i < n; ++i) {
                var fraction = (i + 0.5) / n
                var isLit = i < lit
                var color = isLit ? root.segmentColor(fraction) : (fraction >= 0.88 ? Qt.rgba(1, 0.42, 0.42, 0.18) : root.offColor)
                ctx.fillStyle = color
                if (vertical) {
                    var y = total - (i + 1) * segSize - i * gap
                    ctx.fillRect(0, y, thickness, segSize)
                } else {
                    var x = i * (segSize + gap)
                    ctx.fillRect(x, 0, segSize, thickness)
                }
            }

            if (root.holdNorm > 0) {
                var holdColor = root.holdDb >= (root.maxDb - 0.05) ? Theme.red : Theme.accentHover
                ctx.fillStyle = holdColor
                if (vertical) {
                    var hy = Math.max(0, Math.min(height - 2, height - root.holdNorm * height))
                    ctx.fillRect(0, hy, thickness, 2)
                } else {
                    var hx = Math.max(0, Math.min(width - 2, root.holdNorm * width - 2))
                    ctx.fillRect(hx, 0, 2, thickness)
                }
            }
        }
    }

    onLevelDbChanged: canvas.requestPaint()
    onHoldDbChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()
    onHeightChanged: canvas.requestPaint()
    onSegmentsChanged: canvas.requestPaint()
    onOrientationChanged: canvas.requestPaint()
}
