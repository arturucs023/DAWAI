import QtQuick

// Medidor profesional en dBFS: barras segmentadas con zonas (verde/amarillo/rojo),
// peak-hold, indicador de clipping y escala dB opcional (vertical). Un Canvas.
Item {
    id: root
    property real levelDb: -100
    property real holdDb: -100
    property real minDb: -60
    property real maxDb: 0
    property int segments: 24
    property int orientation: Qt.Vertical
    property bool showScale: false
    property bool compact: false
    property string accessibleName: "Medidor"

    readonly property real levelNorm: Math.max(0, Math.min(1, (levelDb - minDb) / Math.max(0.001, maxDb - minDb)))
    readonly property real holdNorm: Math.max(0, Math.min(1, (holdDb - minDb) / Math.max(0.001, maxDb - minDb)))
    readonly property bool clipping: levelDb >= (maxDb - 0.05) || holdDb >= (maxDb - 0.05)
    readonly property bool vertical: orientation === Qt.Vertical
    readonly property real barThickness: vertical ? (compact ? 6 : 8) : (compact ? 6 : 8)

    implicitWidth: vertical ? (showScale ? 29 : barThickness + 2) : 120
    implicitHeight: vertical ? 120 : barThickness + 2
    Accessible.name: accessibleName
    Accessible.description: levelDb <= -99 ? "sin señal" : (levelDb.toFixed(1) + " dB" + (clipping ? ", clipping" : ""))

    function segmentColor(db) {
        if (db >= -3.0) return PTheme.red
        if (db >= -12.0) return PTheme.yellow
        return PTheme.green
    }

    property string paintVariant: PTheme.variant
    onPaintVariantChanged: canvas.requestPaint()

    Canvas {
        id: canvas
        anchors.fill: parent
        antialiasing: false
        onPaint: {
            var ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            var n = Math.max(1, root.segments)
            var gap = 2
            var m = root.barThickness
            if (root.vertical) {
                var capH = 3
                var usable = Math.max(1, height - capH - 1)
                var segH = Math.max(1, (usable - gap * (n - 1)) / n)
                var lit = Math.round(root.levelNorm * n)
                for (var i = 0; i < n; ++i) {
                    var frac = (i + 0.5) / n
                    var db = root.minDb + frac * (root.maxDb - root.minDb)
                    var on = i < lit
                    ctx.fillStyle = on ? root.segmentColor(db) : PTheme.bg0
                    var y = height - (i + 1) * segH - i * gap
                    ctx.fillRect(0, y, m, segH)
                }
                // Tapa de clipping
                ctx.fillStyle = root.clipping ? PTheme.red : PTheme.lineSoft
                ctx.fillRect(0, 0, m, capH)
                // Peak hold
                if (root.holdNorm > 0.001) {
                    var hy = Math.max(capH + 1, Math.min(height - 2, height - root.holdNorm * usable))
                    ctx.fillStyle = root.holdDb >= (root.maxDb - 0.1) ? PTheme.red : PTheme.text
                    ctx.fillRect(0, Math.round(hy) - 1, m, 2)
                }
                if (root.showScale) {
                    var labels = [-60, -36, -24, -12, -6, 0]
                    ctx.font = "500 9px Inter"
                    ctx.textBaseline = "middle"
                    for (var k = 0; k < labels.length; ++k) {
                        var ldb = labels[k]
                        if (ldb < root.minDb || ldb > root.maxDb) continue
                        var lnorm = (ldb - root.minDb) / (root.maxDb - root.minDb)
                        var ly = height - lnorm * usable
                        ly = Math.max(5, Math.min(height - 2, ly))
                        ctx.fillStyle = PTheme.lineStrong
                        ctx.fillRect(m + 1, Math.round(ly), 2, 1)
                        ctx.fillStyle = PTheme.text2
                        ctx.fillText(String(ldb), m + 5, ly)
                    }
                }
            } else {
                var usableW = Math.max(1, width - 4)
                var segW = Math.max(1, (usableW - gap * (n - 1)) / n)
                var litH = Math.round(root.levelNorm * n)
                for (var j = 0; j < n; ++j) {
                    var fr = (j + 0.5) / n
                    var d = root.minDb + fr * (root.maxDb - root.minDb)
                    ctx.fillStyle = j < litH ? root.segmentColor(d) : PTheme.bg0
                    ctx.fillRect(j * (segW + gap), 1, segW, m)
                }
                if (root.holdNorm > 0.001) {
                    var hx = Math.max(1, Math.min(width - 3, root.holdNorm * usableW))
                    ctx.fillStyle = root.holdDb >= (root.maxDb - 0.1) ? PTheme.red : PTheme.text
                    ctx.fillRect(Math.round(hx), 0, 2, m + 2)
                }
                // Indicador de clip a la derecha
                ctx.fillStyle = root.clipping ? PTheme.red : PTheme.lineSoft
                ctx.fillRect(width - 3, 0, 3, m + 2)
            }
        }
    }
    onLevelDbChanged: canvas.requestPaint()
    onHoldDbChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()
    onHeightChanged: canvas.requestPaint()
    onShowScaleChanged: canvas.requestPaint()
    onCompactChanged: canvas.requestPaint()
    onOrientationChanged: canvas.requestPaint()
}
