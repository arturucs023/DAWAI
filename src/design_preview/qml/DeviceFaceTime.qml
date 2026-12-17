import QtQuick
import Dawai.Studio

// Faceplate de efectos temporales (Delay / Reverb) para Device Rack.
Item {
    id: root
    property var store: ({})
    property string deviceId: ""
    property color accent: PTheme.accent
    property bool bypass: false
    property string faceKind: "delay" // delay | reverb
    readonly property bool isDelay: faceKind === "delay"
    opacity: bypass ? 0.45 : 1

    function pv(name, def) {
        if (!store) return def
        var k = deviceId + ":" + name
        return (k in store) ? store[k] : def
    }
    function ps(name, v) { if (store) store[deviceId + ":" + name] = v }
    function pctText(v) { return Math.round(Math.max(0, Math.min(1, v)) * 100) + "%" }
    function delayMs(v) { return Math.round(20 + Math.max(0, Math.min(1, v)) * 880) + " ms" }
    function preMs(v) { return Math.round(Math.max(0, Math.min(1, v)) * 120) + " ms" }
    function decayText(v) { return (0.4 + Math.max(0, Math.min(1, v)) * 8.6).toFixed(1) + " s" }
    function hzText(v) {
        var hz = 800 * Math.pow(15, Math.max(0, Math.min(1, v)))
        return hz < 1000 ? Math.round(hz) + " Hz" : (hz / 1000).toFixed(1) + " kHz"
    }

    Item {
        id: visSec
        x: 0
        y: 0
        width: Math.round(root.width * 0.54)
        height: root.height
        Text {
            x: 4; y: 0
            text: root.isDelay ? "ECOS · LÍNEA DE RETARDO" : "COLA · DECAIMIENTO DIFUSO"
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
        }
        Rectangle {
            x: 4
            y: 18
            width: parent.width - 8
            height: parent.height - 24
            radius: 3
            color: PTheme.inset
            border.color: PTheme.lineSoft
            border.width: 1
            Canvas {
                anchors.fill: parent
                property real p1: timeK.value
                property real p2: feedbackK.value
                property real p3: mixK.value
                property real preDelay: extraK.value
                property color lineColor: root.accent
                property bool delayMode: root.isDelay
                property string paintVariant: PTheme.variant
                onPaintVariantChanged: requestPaint()
                onP1Changed: requestPaint()
                onP2Changed: requestPaint()
                onP3Changed: requestPaint()
                onPreDelayChanged: requestPaint()
                onLineColorChanged: requestPaint()
                onDelayModeChanged: requestPaint()
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    if (width <= 8 || height <= 8) return
                    var padX = 12, padY = 10
                    var w = width - padX * 2, h = height - padY * 2
                    var baseY = height - padY
                    // Rejilla vertical
                    for (var g = 0; g <= 8; ++g) {
                        var gx = Math.round(padX + g / 8 * w) + 0.5
                        ctx.strokeStyle = PTheme.grid
                        ctx.globalAlpha = 0.55
                        ctx.lineWidth = 1
                        ctx.beginPath(); ctx.moveTo(gx, padY); ctx.lineTo(gx, baseY); ctx.stroke()
                    }
                    ctx.globalAlpha = 1
                    if (delayMode) {
                        // Taps de eco decrecientes
                        var taps = 7
                        for (var t = 0; t < taps; ++t) {
                            var frac = (t + 1) / taps
                            var tx = padX + frac * w
                            var amp = Math.pow(0.25 + p2 * 0.72, t) * (0.55 + p3 * 0.45)
                            var th = Math.max(4, amp * h * 0.92)
                            ctx.fillStyle = lineColor
                            ctx.globalAlpha = 0.22 + 0.55 * (1 - t / taps)
                            var bw = Math.max(3, Math.min(10, w / 34))
                            ctx.fillRect(tx - bw / 2, baseY - th, bw, th)
                            ctx.globalAlpha = 0.9
                            ctx.beginPath()
                            ctx.arc(tx, baseY - th, 2.4, 0, Math.PI * 2)
                            ctx.fillStyle = lineColor
                            ctx.fill()
                        }
                        // Envolvente
                        ctx.beginPath()
                        ctx.moveTo(padX, baseY)
                        for (var e = 0; e <= taps; ++e) {
                            var fx = padX + (e / taps) * w
                            var fa = Math.pow(0.25 + p2 * 0.72, e)
                            var fy = baseY - fa * h * 0.85
                            ctx.lineTo(fx, fy)
                        }
                        ctx.strokeStyle = PTheme.text2
                        ctx.globalAlpha = 0.5
                        ctx.lineWidth = 1.2
                        ctx.stroke()
                        ctx.globalAlpha = 1
                    } else {
                        // Cola de reverb: envolvente exponencial + barras difusas deterministas
                        var pre = preDelay * 0.24
                        var decayRate = 6.5 - p2 * 5.2
                        var bars = 46
                        for (var b = 0; b < bars; ++b) {
                            var bt = b / bars
                            var local = Math.max(0, (bt - pre) / Math.max(0.01, 1 - pre))
                            var env = bt < pre ? 0 : Math.exp(-decayRate * local) * (0.72 + 0.28 * Math.abs(Math.sin(bt * Math.PI * (3 + p1 * 9))))
                            var noise = 0.45 + 0.55 * Math.abs(Math.sin(b * 12.9898 + p1 * 78.233) * 43758.5453 % 1)
                            var bh = Math.max(1, env * (0.55 + 0.45 * noise) * h * (0.55 + p3 * 0.45))
                            var bx = padX + bt * w
                            ctx.fillStyle = lineColor
                            ctx.globalAlpha = 0.35 + 0.4 * env
                            ctx.fillRect(bx, baseY - bh, Math.max(1.5, w / bars - 1.5), bh)
                        }
                        // Curva de decaimiento
                        ctx.beginPath()
                        ctx.moveTo(padX, baseY)
                        for (var s = 0; s <= 60; ++s) {
                            var st = s / 60
                            var sl = Math.max(0, (st - pre) / Math.max(0.01, 1 - pre))
                            var sy = baseY - (st < pre ? 0 : Math.exp(-decayRate * sl) * h * 0.88)
                            ctx.lineTo(padX + st * w, sy)
                        }
                        ctx.strokeStyle = PTheme.text2
                        ctx.globalAlpha = 0.6
                        ctx.lineWidth = 1.3
                        ctx.stroke()
                        ctx.globalAlpha = 1
                    }
                }
            }
        }
    }
    Rectangle { x: visSec.width + 4; y: 2; width: 1; height: parent.height - 4; color: PTheme.lineSoft }

    Item {
        id: ctlSec
        x: visSec.width + 10
        y: 0
        width: root.width - x
        height: root.height
        Text {
            x: 4; y: 0
            text: root.isDelay ? "RETARDO" : "ESPACIO"
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
        }
        Row {
            id: timeRow1
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(22, Math.round((root.height - 12 - 132) / 2))
            spacing: 26
            PParamKnob {
                id: timeK
                label: root.isDelay ? "TIEMPO" : "TAMAÑO"; width: 60
                value: root.pv(root.isDelay ? "time" : "size", root.isDelay ? 0.34 : 0.58)
                defaultValue: root.isDelay ? 0.34 : 0.58
                valueText: root.isDelay ? root.delayMs(timeK.value) : root.pctText(timeK.value)
                color: root.accent
                onMoved: (v) => root.ps(root.isDelay ? "time" : "size", v)
            }
            PParamKnob {
                id: feedbackK
                label: root.isDelay ? "FEEDBACK" : "DECAÍDO"; width: 60
                value: root.pv(root.isDelay ? "feedback" : "decay", root.isDelay ? 0.38 : 0.46)
                defaultValue: root.isDelay ? 0.38 : 0.46
                valueText: root.isDelay ? root.pctText(feedbackK.value) : root.decayText(feedbackK.value)
                color: root.accent
                onMoved: (v) => root.ps(root.isDelay ? "feedback" : "decay", v)
            }
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            y: timeRow1.y + 66
            spacing: 26
            PParamKnob {
                id: mixK
                label: "MEZCLA"; width: 60
                value: root.pv("mix", root.isDelay ? 0.22 : 0.28)
                defaultValue: root.isDelay ? 0.22 : 0.28
                valueText: root.pctText(mixK.value); color: root.accent
                onMoved: (v) => root.ps("mix", v)
            }
            PParamKnob {
                id: extraK
                label: root.isDelay ? "FILTRO" : "PRE-DELAY"; width: 60
                value: root.pv(root.isDelay ? "filter" : "predelay", root.isDelay ? 0.55 : 0.12)
                defaultValue: root.isDelay ? 0.55 : 0.12
                valueText: root.isDelay ? root.hzText(extraK.value) : root.preMs(extraK.value)
                color: root.accent
                onMoved: (v) => root.ps(root.isDelay ? "filter" : "predelay", v)
            }
        }
    }
}
