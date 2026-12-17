import QtQuick

// Panel inferior contextual: Piano Roll compacto (DEMO) del clip seleccionado.
// Dibuja teclado, cuadricula, notas y velocidades en un unico Canvas ligero.
Item {
    id: root
    property var notes: preview.pianoRoll.notes
    property real totalTicks: 7680
    property int colorSlot: 5
    readonly property int keyboardW: 30
    readonly property int velocityH: 16
    readonly property int highPitch: 84
    readonly property int lowPitch: 67
    readonly property int rowCount: 18
    readonly property color noteColor: PTheme.trackColor(colorSlot)
    Accessible.role: Accessible.Pane
    Accessible.name: "Piano Roll compacto (DEMO)"

    Canvas {
        id: canvas
        anchors.fill: parent
        property var noteList: root.notes
        property string paintVariant: PTheme.variant
        onPaintVariantChanged: requestPaint()
        onNoteListChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            var ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            if (width <= 0 || height <= 0) return
            var velH = root.velocityH
            var gridH = height - velH
            var kw = root.keyboardW
            var gw = Math.max(1, width - kw)
            var rh = gridH / root.rowCount

            // Teclado
            for (var r = 0; r < root.rowCount; ++r) {
                var pitch = root.highPitch - r
                var pc = ((pitch % 12) + 12) % 12
                var isBlack = (pc === 1 || pc === 3 || pc === 6 || pc === 8 || pc === 10)
                ctx.fillStyle = isBlack ? PTheme.pianoBlack : PTheme.pianoWhite
                ctx.fillRect(0, r * rh, kw, rh + 0.5)
            }
            ctx.strokeStyle = PTheme.line
            ctx.lineWidth = 1
            ctx.beginPath(); ctx.moveTo(kw + 0.5, 0); ctx.lineTo(kw + 0.5, gridH); ctx.stroke()

            // Fondo de cuadricula
            ctx.fillStyle = PTheme.bg0
            ctx.fillRect(kw, 0, gw, gridH)
            for (var r2 = 0; r2 < root.rowCount; ++r2) {
                var p2 = root.highPitch - r2
                var pc2 = ((p2 % 12) + 12) % 12
                var bk = (pc2 === 1 || pc2 === 3 || pc2 === 6 || pc2 === 8 || pc2 === 10)
                if (bk) {
                    ctx.fillStyle = Qt.rgba(0, 0, 0, 0.16)
                    ctx.fillRect(kw, r2 * rh, gw, rh)
                }
                ctx.strokeStyle = (pc2 === 0) ? PTheme.line : PTheme.lineSoft
                ctx.globalAlpha = 0.7
                ctx.lineWidth = 1
                ctx.beginPath()
                ctx.moveTo(kw, Math.round(r2 * rh) + 0.5)
                ctx.lineTo(width, Math.round(r2 * rh) + 0.5)
                ctx.stroke()
            }
            ctx.globalAlpha = 1
            // Divisiones verticales (32 semicorcheas, 2 compases)
            for (var s = 0; s <= 32; ++s) {
                var x = kw + Math.round(s / 32 * gw) + 0.5
                var isBar = (s === 0 || s === 16)
                var isBeat = (s % 4 === 0)
                ctx.strokeStyle = isBar ? PTheme.gridStrong : (isBeat ? PTheme.gridStrong : PTheme.grid)
                ctx.globalAlpha = isBar ? 1 : (isBeat ? 0.72 : 0.38)
                ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, gridH); ctx.stroke()
            }
            ctx.globalAlpha = 1

            // Notas
            var list = root.notes
            if (list && list.length > 0) {
                for (var n = 0; n < list.length; ++n) {
                    var note = list[n]
                    var nx = kw + note.startTick / root.totalTicks * gw
                    var nw = Math.max(3, note.lengthTicks / root.totalTicks * gw - 1)
                    var ny = (root.highPitch - note.pitch) * rh
                    var nh = Math.max(2.5, rh - 1)
                    ctx.globalAlpha = 0.58 + 0.42 * Math.max(0, Math.min(1, (note.velocity || 96) / 127))
                    ctx.fillStyle = root.noteColor
                    var rr = Math.min(2, nh / 2, nw / 2)
                    ctx.beginPath()
                    ctx.moveTo(nx + rr, ny)
                    ctx.lineTo(nx + nw - rr, ny)
                    ctx.quadraticCurveTo(nx + nw, ny, nx + nw, ny + rr)
                    ctx.lineTo(nx + nw, ny + nh - rr)
                    ctx.quadraticCurveTo(nx + nw, ny + nh, nx + nw - rr, ny + nh)
                    ctx.lineTo(nx + rr, ny + nh)
                    ctx.quadraticCurveTo(nx, ny + nh, nx, ny + nh - rr)
                    ctx.lineTo(nx, ny + rr)
                    ctx.quadraticCurveTo(nx, ny, nx + rr, ny)
                    ctx.closePath()
                    ctx.fill()
                }
                ctx.globalAlpha = 1
            }

            // Carril de velocidades
            ctx.fillStyle = PTheme.bg1
            ctx.fillRect(0, gridH, width, velH)
            ctx.strokeStyle = PTheme.line
            ctx.globalAlpha = 1
            ctx.beginPath()
            ctx.moveTo(0, gridH + 0.5)
            ctx.lineTo(width, gridH + 0.5)
            ctx.stroke()
            if (list && list.length > 0) {
                for (var v = 0; v < list.length; ++v) {
                    var vn = list[v]
                    var vx = kw + vn.startTick / root.totalTicks * gw + 0.5
                    var vw = Math.max(2, vn.lengthTicks / root.totalTicks * gw - 1)
                    var vh = Math.max(1.5, Math.max(0, Math.min(1, (vn.velocity || 0) / 127)) * (velH - 5))
                    ctx.fillStyle = root.noteColor
                    ctx.globalAlpha = 0.8
                    ctx.fillRect(vx, gridH + velH - 2 - vh, vw, vh)
                }
                ctx.globalAlpha = 1
            }
        }
    }
}
