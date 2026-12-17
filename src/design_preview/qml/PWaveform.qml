import QtQuick

// Forma de onda determinista para clips de audio DEMO (Canvas). No lee audio
// real: la envolvente se deriva de `seed` para que el prototipo sea estable.
Canvas {
    id: root
    property real seed: 1.0
    property color color: PTheme.accent
    property real fillAlpha: 0.7
    property bool showCenterLine: true
    antialiasing: true
    onSeedChanged: requestPaint()
    onColorChanged: requestPaint()
    onFillAlphaChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    onPaint: {
        var ctx = getContext("2d")
        ctx.clearRect(0, 0, width, height)
        if (width <= 0 || height <= 0) return
        var mid = height / 2
        var samples = Math.max(18, Math.min(96, Math.floor(width / 5)))
        var amp = height * 0.38
        function hash(n) {
            var x = Math.sin(n * 127.1 + root.seed * 311.7) * 43758.5453
            return x - Math.floor(x)
        }
        var top = []
        var bot = []
        for (var i = 0; i <= samples; ++i) {
            var t = i / samples
            var env = 0.35 + 0.65 * Math.abs(Math.sin(t * Math.PI * (2.0 + (Math.round(root.seed * 10) % 3))))
            env *= 0.55 + 0.45 * Math.sin(t * Math.PI * 7.0 + root.seed)
            if (t < 0.06) env *= 0.45 + t / 0.06 * 0.55
            if (t > 0.94) env *= 0.45 + (1 - t) / 0.06 * 0.55
            var h1 = hash(i * 1.71)
            var h2 = hash(i * 2.37 + 19.0)
            var a = Math.max(0.06, Math.min(1, Math.abs(env) * (0.55 + 0.45 * h1)))
            top.push(a)
            bot.push(Math.max(0.06, Math.min(1, Math.abs(env) * (0.55 + 0.45 * h2))))
        }
        ctx.globalAlpha = root.fillAlpha
        ctx.fillStyle = root.color
        ctx.beginPath()
        ctx.moveTo(0, mid)
        for (var j = 0; j <= samples; ++j) {
            var x = (j / samples) * width
            ctx.lineTo(x, mid - top[j] * amp)
        }
        for (var k = samples; k >= 0; --k) {
            var x2 = (k / samples) * width
            ctx.lineTo(x2, mid + bot[k] * amp * 0.85)
        }
        ctx.closePath()
        ctx.fill()
        ctx.globalAlpha = 1
        if (root.showCenterLine) {
            ctx.strokeStyle = PTheme.alpha(root.color, 0.45)
            ctx.lineWidth = 1
            ctx.beginPath()
            ctx.moveTo(0, Math.round(mid) + 0.5)
            ctx.lineTo(width, Math.round(mid) + 0.5)
            ctx.stroke()
        }
    }
}
