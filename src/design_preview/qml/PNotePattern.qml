import QtQuick

// Previsualizacion ligera de notas MIDI dentro de un clip (Canvas). Recibe
// notas con pitch/startTick/lengthTicks/velocity; repite el patron si el clip
// es mas largo que la fuente. No es un editor: solo representacion visual.
Canvas {
    id: root
    property var notes: []
    property real totalTicks: 7680
    property real sourceTicks: 7680
    property color color: PTheme.accent
    property real opacityLevel: 0.9
    antialiasing: true
    onNotesChanged: requestPaint()
    onTotalTicksChanged: requestPaint()
    onSourceTicksChanged: requestPaint()
    onColorChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    onPaint: {
        var ctx = getContext("2d")
        ctx.clearRect(0, 0, width, height)
        var list = root.notes
        if (!list || list.length === 0 || width <= 0 || height <= 0) return
        var minPitch = 999
        var maxPitch = -1
        for (var i = 0; i < list.length; ++i) {
            var p = list[i].pitch
            if (p < minPitch) minPitch = p
            if (p > maxPitch) maxPitch = p
        }
        if (maxPitch < 0) return
        var rows = Math.max(5, maxPitch - minPitch + 1)
        var pad = Math.min(2.0, height * 0.08)
        var usable = height - pad * 2
        var rowH = usable / rows
        var noteH = Math.max(1.4, rowH * 0.72)
        var total = Math.max(1, root.totalTicks)
        var src = Math.max(1, root.sourceTicks)
        var loops = Math.max(1, Math.ceil(total / src))
        for (var l = 0; l < loops; ++l) {
            var base = l * src
            for (var n = 0; n < list.length; ++n) {
                var note = list[n]
                var start = base + note.startTick
                if (start >= total) continue
                var x = (start / total) * width
                var w = Math.max(1.4, (note.lengthTicks / total) * width - 0.6)
                if (x + w > width) w = Math.max(1.2, width - x)
                var y = pad + (maxPitch - note.pitch) * rowH + (rowH - noteH) * 0.5
                var vel = Math.max(0.35, Math.min(1.0, (note.velocity || 96) / 127))
                ctx.globalAlpha = root.opacityLevel * (0.62 + 0.38 * vel)
                ctx.fillStyle = root.color
                var r = Math.min(1.4, noteH / 2, w / 2)
                ctx.beginPath()
                ctx.moveTo(x + r, y)
                ctx.lineTo(x + w - r, y)
                ctx.quadraticCurveTo(x + w, y, x + w, y + r)
                ctx.lineTo(x + w, y + noteH - r)
                ctx.quadraticCurveTo(x + w, y + noteH, x + w - r, y + noteH)
                ctx.lineTo(x + r, y + noteH)
                ctx.quadraticCurveTo(x, y + noteH, x, y + noteH - r)
                ctx.lineTo(x, y + r)
                ctx.quadraticCurveTo(x, y, x + r, y)
                ctx.closePath()
                ctx.fill()
            }
        }
        ctx.globalAlpha = 1
    }
}
