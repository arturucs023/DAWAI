import QtQuick
import Dawai.Studio

// Faceplate de instrumento sintetizador (Poly Synth / Bass Synth) para el
// prototipo Device Rack. Controles interactivos locales (DEMO, sin audio).
Item {
    id: root
    property var store: ({})
    property string deviceId: ""
    property color accent: PTheme.accent
    property bool bypass: false
    property string faceKind: "polySynth"
    opacity: bypass ? 0.45 : 1

    function pv(name, def) {
        if (!store) return def
        var k = deviceId + ":" + name
        return (k in store) ? store[k] : def
    }
    function ps(name, v) { if (store) store[deviceId + ":" + name] = v }
    function pctText(v) { return Math.round(Math.max(0, Math.min(1, v)) * 100) + "%" }
    function hzText(v) {
        var hz = 80 * Math.pow(16000 / 80, Math.max(0, Math.min(1, v)))
        if (hz < 1000) return Math.round(hz) + " Hz"
        return (hz / 1000).toFixed(2) + " kHz"
    }
    function msText(v) { return Math.round(5 + Math.max(0, Math.min(1, v)) * 2995) + " ms" }

    // ------------------------------------------------------- OSCILADORES
    Item {
        id: oscSec
        x: 0
        y: 0
        width: Math.round((root.width - 2) * 0.30)
        height: root.height
        Text {
            x: 2; y: 0
            text: "OSCILADORES"
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            y: 20
            spacing: 6
            PParamKnob {
                id: shapeK
                label: "FORMA"; width: 46
                value: root.pv("shape", 0.62); defaultValue: 0.62
                valueText: root.pctText(shapeK.value); color: root.accent
                onMoved: (v) => root.ps("shape", v)
            }
            PParamKnob {
                id: levelK
                label: "NIVEL"; width: 46
                value: root.pv("level", 0.78); defaultValue: 0.78
                valueText: root.pctText(levelK.value); color: root.accent
                onMoved: (v) => root.ps("level", v)
            }
            PParamKnob {
                id: detuneK
                label: "DETUNE"; width: 46
                value: root.pv("detune", 0.18); defaultValue: 0.18
                valueText: root.pctText(detuneK.value); color: root.accent
                onMoved: (v) => root.ps("detune", v)
            }
            PParamKnob {
                id: subK
                label: "SUB"; width: 46
                value: root.pv("sub", 0.32); defaultValue: 0.32
                valueText: root.pctText(subK.value); color: root.accent
                onMoved: (v) => root.ps("sub", v)
            }
        }
        Rectangle {
            x: 4; y: 94; width: parent.width - 8; height: 1; color: PTheme.lineSoft
        }
        Text {
            x: 4; y: 104; width: parent.width - 8
            text: root.faceKind === "bassSynth" ? "Mono · 2 osc + sub · Legato" : "8 voces · 2 osc + sub · Unísono"
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            wrapMode: Text.WordWrap
        }
        Rectangle {
            id: oscGraph
            x: 6
            y: 122
            width: parent.width - 12
            height: Math.max(36, parent.height - 146)
            radius: 3
            color: PTheme.inset
            border.width: 1
            border.color: PTheme.lineSoft
            Canvas {
                id: oscCanvas
                anchors.fill: parent
                property real shape: shapeK.value
                property real level: levelK.value
                property real detune: detuneK.value
                property real subAmt: subK.value
                property color ink: root.accent
                property string paintVariant: PTheme.variant
                onPaintVariantChanged: requestPaint()
                onShapeChanged: requestPaint()
                onLevelChanged: requestPaint()
                onDetuneChanged: requestPaint()
                onSubAmtChanged: requestPaint()
                onInkChanged: requestPaint()
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                function wave(ph, sh) {
                    var s = Math.sin(ph)
                    var saw = 2 * (ph / (2 * Math.PI) - Math.floor(0.5 + ph / (2 * Math.PI)))
                    if (sh < 0.5) {
                        var k = sh * 2
                        return s * (1 - k) + saw * k
                    }
                    var q = (sh - 0.5) * 2
                    var sq = Math.tanh(3.5 * s)
                    return saw * (1 - q) + sq * q
                }
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    if (width <= 10 || height <= 10) return
                    var padX = 8, padY = 8
                    var w = width - padX * 2, h = height - padY * 2
                    var mid = padY + h / 2
                    // Rejilla
                    for (var g = 1; g <= 3; ++g) {
                        var gx = Math.round(padX + g / 4 * w) + 0.5
                        ctx.strokeStyle = PTheme.grid
                        ctx.globalAlpha = 0.4
                        ctx.lineWidth = 1
                        ctx.beginPath(); ctx.moveTo(gx, padY); ctx.lineTo(gx, height - padY); ctx.stroke()
                    }
                    ctx.strokeStyle = PTheme.gridStrong
                    ctx.globalAlpha = 0.6
                    ctx.beginPath(); ctx.moveTo(padX, Math.round(mid) + 0.5); ctx.lineTo(width - padX, Math.round(mid) + 0.5); ctx.stroke()
                    ctx.globalAlpha = 1
                    // Mezcla de 2 osciladores + sub
                    var n = 120
                    var cycles = 2.2
                    var det = 1 + (detune - 0.5) * 0.08
                    var amp = h * 0.42 * (0.55 + 0.45 * level)
                    var tops = []
                    ctx.beginPath()
                    for (var i = 0; i <= n; ++i) {
                        var t = i / n
                        var ph = t * Math.PI * 2 * cycles
                        var o1 = wave(ph, shape)
                        var o2 = wave(ph * det + 1.1, shape)
                        var o3 = Math.sin(ph * 0.5)
                        var mix = (o1 * level + o2 * (1 - level) * 0.8 + o3 * subAmt * 0.75) / 1.55
                        var x = padX + t * w
                        var y = mid - mix * amp
                        tops.push([x, y])
                        if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                    }
                    ctx.lineTo(width - padX, mid)
                    ctx.lineTo(padX, mid)
                    ctx.closePath()
                    ctx.fillStyle = ink
                    ctx.globalAlpha = 0.12
                    ctx.fill()
                    ctx.beginPath()
                    for (var p = 0; p < tops.length; ++p) {
                        if (p === 0) ctx.moveTo(tops[p][0], tops[p][1]); else ctx.lineTo(tops[p][0], tops[p][1])
                    }
                    ctx.strokeStyle = ink
                    ctx.globalAlpha = 0.95
                    ctx.lineWidth = 1.8
                    ctx.lineJoin = "round"
                    ctx.stroke()
                    ctx.globalAlpha = 1
                }
            }
        }
        Text {
            x: 6; y: oscGraph.y + oscGraph.height + 3
            width: parent.width - 12
            text: "Mezcla de osciladores (DEMO)"
            color: PTheme.text3
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            elide: Text.ElideRight
        }
    }
    Rectangle { x: oscSec.width + 1; y: 2; width: 1; height: parent.height - 4; color: PTheme.lineSoft }

    // ------------------------------------------------------------- FILTRO
    Item {
        id: filterSec
        x: oscSec.width + 3
        y: 0
        width: Math.round((root.width - 2) * 0.36)
        height: root.height
        Text {
            x: 4; y: 0
            text: "FILTRO PASA-BAJOS"
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
        }
        Rectangle {
            id: filterGraph
            x: 6
            y: 18
            width: parent.width - 12
            height: Math.max(44, root.height - 104)
            radius: 3
            color: PTheme.inset
            border.color: PTheme.lineSoft
            border.width: 1
            Canvas {
                id: filterCanvas
                anchors.fill: parent
                property real cutoff: cutoffK.value
                property real resonance: resoK.value
                property color lineColor: root.accent
                property string paintVariant: PTheme.variant
                onPaintVariantChanged: requestPaint()
                onCutoffChanged: requestPaint()
                onResonanceChanged: requestPaint()
                onLineColorChanged: requestPaint()
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                function fcFor(v) { return 80 * Math.pow(16000 / 80, Math.max(0, Math.min(1, v))) }
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    if (width <= 2 || height <= 2) return
                    var padX = 8, padY = 8
                    var w = width - padX * 2, h = height - padY * 2
                    // Rejilla
                    var freqs = [100, 1000, 10000]
                    for (var g = 0; g < freqs.length; ++g) {
                        var gx = padX + (Math.log(freqs[g] / 20) / Math.log(1000)) * w
                        ctx.strokeStyle = PTheme.grid
                        ctx.globalAlpha = 0.65
                        ctx.lineWidth = 1
                        ctx.beginPath(); ctx.moveTo(Math.round(gx) + 0.5, padY); ctx.lineTo(Math.round(gx) + 0.5, height - padY); ctx.stroke()
                    }
                    var midY = padY + (18 / 54) * h // linea 0 dB en rango [-36, +18]
                    ctx.strokeStyle = PTheme.gridStrong
                    ctx.globalAlpha = 0.75
                    ctx.beginPath(); ctx.moveTo(padX, Math.round(midY) + 0.5); ctx.lineTo(width - padX, Math.round(midY) + 0.5); ctx.stroke()
                    ctx.globalAlpha = 1
                    // Curva pasa-bajos con resonancia
                    var fc = fcFor(cutoff)
                    var q = 0.72 + resonance * 11
                    var n = 72
                    var firstX = padX, firstY = 0, prevX = padX, prevY = 0
                    ctx.beginPath()
                    for (var i = 0; i <= n; ++i) {
                        var t = i / n
                        var f = 20 * Math.pow(1000, t)
                        var r = f / fc
                        var mag = 1 / Math.sqrt(Math.pow(1 - r * r, 2) + Math.pow(r / q, 2))
                        var db = 20 * Math.log(Math.max(0.0001, mag)) / Math.LN10
                        db = Math.max(-36, Math.min(18, db))
                        var x = padX + t * w
                        var y = padY + (1 - (db + 36) / 54) * h
                        if (i === 0) { firstX = x; firstY = y; ctx.moveTo(x, y) }
                        else ctx.lineTo(x, y)
                        prevX = x; prevY = y
                    }
                    ctx.lineTo(prevX, height - padY)
                    ctx.lineTo(firstX, height - padY)
                    ctx.closePath()
                    ctx.fillStyle = lineColor
                    ctx.globalAlpha = 0.13
                    ctx.fill()
                    ctx.beginPath()
                    for (var j = 0; j <= n; ++j) {
                        var t2 = j / n
                        var f2 = 20 * Math.pow(1000, t2)
                        var r2 = f2 / fc
                        var mag2 = 1 / Math.sqrt(Math.pow(1 - r2 * r2, 2) + Math.pow(r2 / q, 2))
                        var db2 = 20 * Math.log(Math.max(0.0001, mag2)) / Math.LN10
                        db2 = Math.max(-36, Math.min(18, db2))
                        var x2 = padX + t2 * w
                        var y2 = padY + (1 - (db2 + 36) / 54) * h
                        if (j === 0) ctx.moveTo(x2, y2); else ctx.lineTo(x2, y2)
                    }
                    ctx.strokeStyle = lineColor
                    ctx.globalAlpha = 0.95
                    ctx.lineWidth = 2
                    ctx.lineJoin = "round"
                    ctx.stroke()
                    ctx.globalAlpha = 1
                }
            }
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            y: filterGraph.y + filterGraph.height + 8
            spacing: 26
            PParamKnob {
                id: cutoffK
                label: "CORTE"; width: 54
                value: root.pv("cutoff", 0.62); defaultValue: 0.62
                valueText: root.hzText(cutoffK.value); color: root.accent
                onMoved: (v) => root.ps("cutoff", v)
            }
            PParamKnob {
                id: resoK
                label: "RESONANCIA"; width: 58
                value: root.pv("reso", 0.24); defaultValue: 0.24
                valueText: root.pctText(resoK.value); color: root.accent
                onMoved: (v) => root.ps("reso", v)
            }
        }
    }
    Rectangle { x: filterSec.x + filterSec.width; y: 2; width: 1; height: parent.height - 4; color: PTheme.lineSoft }

    // ---------------------------------------------------------- ENVOLVENTE
    Item {
        id: envSec
        x: filterSec.x + filterSec.width + 4
        y: 0
        width: root.width - x
        height: root.height
        Text {
            x: 4; y: 0
            text: "ENVOLVENTE ADSR"
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
        }
        Rectangle {
            id: envGraph
            x: 6
            y: 18
            width: parent.width - 12
            height: Math.max(44, root.height - 104)
            radius: 3
            color: PTheme.inset
            border.color: PTheme.lineSoft
            border.width: 1
            Canvas {
                anchors.fill: parent
                property real a: attackK.value
                property real d: decayK.value
                property real s: sustainK.value
                property real r: releaseK.value
                property color lineColor: root.accent
                property string paintVariant: PTheme.variant
                onPaintVariantChanged: requestPaint()
                onAChanged: requestPaint()
                onDChanged: requestPaint()
                onSChanged: requestPaint()
                onRChanged: requestPaint()
                onLineColorChanged: requestPaint()
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    if (width <= 4 || height <= 4) return
                    var padX = 8, padY = 8
                    var w = width - padX * 2, h = height - padY * 2
                    // Rejilla horizontal
                    for (var g = 1; g <= 2; ++g) {
                        var gy = Math.round(padY + g / 3 * h) + 0.5
                        ctx.strokeStyle = PTheme.grid
                        ctx.globalAlpha = 0.6
                        ctx.lineWidth = 1
                        ctx.beginPath(); ctx.moveTo(padX, gy); ctx.lineTo(width - padX, gy); ctx.stroke()
                    }
                    ctx.globalAlpha = 1
                    var at = 0.05 + a * 0.22
                    var dt = 0.07 + d * 0.22
                    var st = 0.30
                    var rt = 0.07 + r * 0.28
                    var total = at + dt + st + rt
                    var x0 = padX
                    var xA = x0 + at / total * w
                    var xD = xA + dt / total * w
                    var xS = xD + st / total * w
                    var xR = xS + rt / total * w
                    var yTop = padY
                    var yBottom = height - padY
                    var yS = yBottom - (s * (h - 0))
                    // relleno
                    ctx.beginPath()
                    ctx.moveTo(x0, yBottom)
                    ctx.lineTo(xA, yTop)
                    ctx.lineTo(xD, yS)
                    ctx.lineTo(xS, yS)
                    ctx.lineTo(xR, yBottom)
                    ctx.closePath()
                    ctx.fillStyle = lineColor
                    ctx.globalAlpha = 0.13
                    ctx.fill()
                    // curva
                    ctx.beginPath()
                    ctx.moveTo(x0, yBottom)
                    ctx.lineTo(xA, yTop)
                    ctx.lineTo(xD, yS)
                    ctx.lineTo(xS, yS)
                    ctx.lineTo(xR, yBottom)
                    ctx.strokeStyle = lineColor
                    ctx.globalAlpha = 0.95
                    ctx.lineWidth = 2
                    ctx.lineJoin = "round"
                    ctx.lineCap = "round"
                    ctx.stroke()
                    ctx.globalAlpha = 1
                    // nodos
                    var nodes = [[xA, yTop], [xD, yS], [xS, yS]]
                    for (var n = 0; n < nodes.length; ++n) {
                        ctx.beginPath()
                        ctx.arc(nodes[n][0], nodes[n][1], 2.6, 0, Math.PI * 2)
                        ctx.fillStyle = PTheme.inset
                        ctx.fill()
                        ctx.strokeStyle = lineColor
                        ctx.lineWidth = 1.4
                        ctx.stroke()
                    }
                }
            }
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            y: envGraph.y + envGraph.height + 8
            spacing: 2
            PParamKnob {
                id: attackK
                label: "A"; width: 42
                value: root.pv("attack", 0.16); defaultValue: 0.16
                valueText: root.msText(attackK.value); color: root.accent
                onMoved: (v) => root.ps("attack", v)
            }
            PParamKnob {
                id: decayK
                label: "D"; width: 42
                value: root.pv("decay", 0.34); defaultValue: 0.34
                valueText: root.msText(decayK.value); color: root.accent
                onMoved: (v) => root.ps("decay", v)
            }
            PParamKnob {
                id: sustainK
                label: "S"; width: 42
                value: root.pv("sustain", 0.62); defaultValue: 0.62
                valueText: root.pctText(sustainK.value); color: root.accent
                onMoved: (v) => root.ps("sustain", v)
            }
            PParamKnob {
                id: releaseK
                label: "R"; width: 42
                value: root.pv("release", 0.40); defaultValue: 0.40
                valueText: root.msText(releaseK.value); color: root.accent
                onMoved: (v) => root.ps("release", v)
            }
        }
    }
}
