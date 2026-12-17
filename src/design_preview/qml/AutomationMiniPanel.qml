import QtQuick

// Panel inferior contextual: automatizacion compacta de Master · Volumen
// (curva DEMO del PreviewController). Solo representacion visual.
Item {
    id: root
    property var points: preview.automationPoints
    property real playhead: 7.5
    property color lineColor: PTheme.accent

    Text {
        x: 34; y: 4
        text: "Master · Volumen (dB) — curva DEMO"
        color: PTheme.text2
        font.family: PTheme.fontFamily
        font.pixelSize: 9
        font.weight: Font.DemiBold
    }
    Canvas {
        id: canvas
        anchors.fill: parent
        property var pts: root.points
        property real ph: root.playhead
        property color ink: root.lineColor
        property string paintVariant: PTheme.variant
        onPaintVariantChanged: requestPaint()
        onPtsChanged: requestPaint()
        onPhChanged: requestPaint()
        onInkChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            var ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            if (width <= 40 || height <= 20) return
            ctx.fillStyle = PTheme.bg0
            ctx.fillRect(0, 0, width, height)
            var padL = 32, padR = 12, padT = 20, padB = 16
            var w = width - padL - padR
            var h = height - padT - padB
            var minDb = -12, maxDb = 2
            function xFor(bar) { return padL + (bar - 1) / 16 * w }
            function yFor(db) { return padT + (1 - (db - minDb) / (maxDb - minDb)) * h }
            // Rejilla horizontal y etiquetas dB
            var levels = [-12, -8, -4, 0]
            ctx.font = "500 8px Inter"
            ctx.textBaseline = "middle"
            for (var l = 0; l < levels.length; ++l) {
                var gy = Math.round(yFor(levels[l])) + 0.5
                ctx.strokeStyle = levels[l] === 0 ? PTheme.gridStrong : PTheme.grid
                ctx.globalAlpha = levels[l] === 0 ? 0.85 : 0.5
                ctx.lineWidth = 1
                ctx.beginPath(); ctx.moveTo(padL, gy); ctx.lineTo(width - padR, gy); ctx.stroke()
                ctx.globalAlpha = 1
                ctx.fillStyle = PTheme.text2
                ctx.fillText(String(levels[l]), 4, gy)
            }
            // Rejilla vertical y compases
            var bars = [1, 5, 9, 13, 16]
            for (var b = 0; b < bars.length; ++b) {
                var gx = Math.round(xFor(bars[b])) + 0.5
                ctx.strokeStyle = bars[b] === 1 ? PTheme.grid : PTheme.gridStrong
                ctx.globalAlpha = 0.6
                ctx.beginPath(); ctx.moveTo(gx, padT); ctx.lineTo(gx, height - padB); ctx.stroke()
                ctx.globalAlpha = 1
                ctx.fillStyle = PTheme.text2
                var tx = bars[b] === 16 ? gx - 12 : gx + 2
                ctx.fillText(String(bars[b]), tx, height - 7)
            }
            // Curva
            if (!pts || pts.length === 0) return
            ctx.beginPath()
            for (var i = 0; i < pts.length; ++i) {
                var x = xFor(pts[i].bar)
                var y = yFor(pts[i].db)
                if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
            }
            ctx.lineTo(xFor(pts[pts.length - 1].bar), height - padB)
            ctx.lineTo(xFor(pts[0].bar), height - padB)
            ctx.closePath()
            ctx.fillStyle = ink
            ctx.globalAlpha = 0.12
            ctx.fill()
            ctx.beginPath()
            for (var j = 0; j < pts.length; ++j) {
                var cx = xFor(pts[j].bar)
                var cy = yFor(pts[j].db)
                if (j === 0) ctx.moveTo(cx, cy); else ctx.lineTo(cx, cy)
            }
            ctx.strokeStyle = ink
            ctx.globalAlpha = 0.95
            ctx.lineWidth = 1.8
            ctx.lineJoin = "round"
            ctx.stroke()
            ctx.globalAlpha = 1
            for (var k = 0; k < pts.length; ++k) {
                var px = xFor(pts[k].bar)
                var py = yFor(pts[k].db)
                ctx.beginPath()
                ctx.arc(px, py, 3, 0, Math.PI * 2)
                ctx.fillStyle = PTheme.bg0
                ctx.fill()
                ctx.strokeStyle = ink
                ctx.lineWidth = 1.5
                ctx.stroke()
            }
            // Playhead
            var pxx = xFor(Math.max(1, Math.min(16, ph)))
            ctx.strokeStyle = PTheme.playhead
            ctx.globalAlpha = 0.85
            ctx.lineWidth = 1.25
            ctx.beginPath(); ctx.moveTo(pxx, padT); ctx.lineTo(pxx, height - padB); ctx.stroke()
            ctx.globalAlpha = 1
        }
    }
}
