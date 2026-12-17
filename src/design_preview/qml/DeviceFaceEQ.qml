import QtQuick
import Dawai.Studio

// Faceplate de ecualizador (EQ de canal / EQ maestro) para Device Rack.
Item {
    id: root
    property var store: ({})
    property string deviceId: ""
    property color accent: PTheme.accent
    property bool bypass: false
    property string faceKind: "eq"
    opacity: bypass ? 0.45 : 1

    function pv(name, def) {
        if (!store) return def
        var k = deviceId + ":" + name
        return (k in store) ? store[k] : def
    }
    function ps(name, v) { if (store) store[deviceId + ":" + name] = v }
    function dbText(v) {
        var db = v * 12
        return (db >= 0 ? "+" : "") + db.toFixed(1) + " dB"
    }
    function hpText(v) { return "HP " + Math.round(20 * Math.pow(30, Math.max(0, v))) + " Hz" }

    Item {
        id: graphSec
        x: 0
        y: 0
        width: Math.round(root.width * 0.56)
        height: root.height
        Text {
            x: 4; y: 0
            text: root.faceKind === "masterEq" ? "CURVA MAESTRA · 4 BANDAS" : "RESPUESTA DE FRECUENCIA"
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
        }
        Rectangle {
            id: eqBox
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
                property real low: lowK.value
                property real mid: midK.value
                property real high: highK.value
                property real hp: hpK.value
                property color lineColor: root.accent
                property string paintVariant: PTheme.variant
                onPaintVariantChanged: requestPaint()
                onLowChanged: requestPaint()
                onMidChanged: requestPaint()
                onHighChanged: requestPaint()
                onHpChanged: requestPaint()
                onLineColorChanged: requestPaint()
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                function gainDb(f) {
                    var dbLow = low * 12
                    var dbMid = mid * 12
                    var dbHigh = high * 12
                    var hpHz = 20 * Math.pow(30, Math.max(0, Math.min(1, hp)))
                    var lowPart = dbLow / (1 + Math.pow(f / 120, 2))
                    var highPart = dbHigh * (f * f) / (f * f + 3500 * 3500)
                    var midPart = dbMid * Math.exp(-Math.pow(Math.log(f / 1000) / Math.LN2 / 1.15, 2))
                    var hpPart = -30 / (1 + Math.pow(f / Math.max(10, hpHz), 4))
                    return Math.max(-24, Math.min(18, lowPart + highPart + midPart + hpPart))
                }
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    if (width <= 8 || height <= 8) return
                    var padX = 10, padY = 10
                    var w = width - padX * 2, h = height - padY * 2
                    function xFor(f) { return padX + (Math.log(f / 20) / Math.log(1000)) * w }
                    function yFor(db) { return padY + (1 - (db + 24) / 42) * h }
                    // Rejilla horizontal (-12, 0, +12 dB)
                    var levels = [-12, 0, 12]
                    for (var l = 0; l < levels.length; ++l) {
                        var gy = Math.round(yFor(levels[l])) + 0.5
                        ctx.strokeStyle = levels[l] === 0 ? PTheme.gridStrong : PTheme.grid
                        ctx.globalAlpha = levels[l] === 0 ? 0.85 : 0.55
                        ctx.lineWidth = 1
                        ctx.beginPath(); ctx.moveTo(padX, gy); ctx.lineTo(width - padX, gy); ctx.stroke()
                    }
                    // Rejilla vertical logaritmica
                    var freqs = [50, 100, 500, 1000, 5000, 10000]
                    for (var g = 0; g < freqs.length; ++g) {
                        var gx = Math.round(xFor(freqs[g])) + 0.5
                        ctx.strokeStyle = (freqs[g] === 100 || freqs[g] === 1000 || freqs[g] === 10000) ? PTheme.gridStrong : PTheme.grid
                        ctx.globalAlpha = 0.55
                        ctx.beginPath(); ctx.moveTo(gx, padY); ctx.lineTo(gx, height - padY); ctx.stroke()
                    }
                    ctx.globalAlpha = 1
                    var zeroY = yFor(0)
                    var n = 86
                    var firstX = padX
                    // Relleno entre la curva y 0 dB
                    ctx.beginPath()
                    ctx.moveTo(padX, zeroY)
                    for (var i = 0; i <= n; ++i) {
                        var t = i / n
                        var f = 20 * Math.pow(1000, t)
                        var x = padX + t * w
                        var y = yFor(gainDb(f))
                        ctx.lineTo(x, y)
                    }
                    ctx.lineTo(width - padX, zeroY)
                    ctx.closePath()
                    ctx.fillStyle = lineColor
                    ctx.globalAlpha = 0.14
                    ctx.fill()
                    // Curva
                    ctx.beginPath()
                    for (var j = 0; j <= n; ++j) {
                        var t2 = j / n
                        var f2 = 20 * Math.pow(1000, t2)
                        var x2 = padX + t2 * w
                        var y2 = yFor(gainDb(f2))
                        if (j === 0) ctx.moveTo(x2, y2); else ctx.lineTo(x2, y2)
                    }
                    ctx.strokeStyle = lineColor
                    ctx.globalAlpha = 0.98
                    ctx.lineWidth = 2
                    ctx.lineJoin = "round"
                    ctx.stroke()
                    ctx.globalAlpha = 1
                    // Puntos de banda
                    var bandF = [120, 1000, 8000]
                    for (var b = 0; b < bandF.length; ++b) {
                        var bx = xFor(bandF[b])
                        var by = yFor(gainDb(bandF[b]))
                        ctx.beginPath()
                        ctx.arc(bx, by, 3.2, 0, Math.PI * 2)
                        ctx.fillStyle = PTheme.inset
                        ctx.fill()
                        ctx.strokeStyle = lineColor
                        ctx.lineWidth = 1.6
                        ctx.stroke()
                    }
                }
            }
        }
    }
    Rectangle { x: graphSec.width + 4; y: 2; width: 1; height: parent.height - 4; color: PTheme.lineSoft }

    Item {
        id: bandsSec
        x: graphSec.width + 10
        y: 0
        width: root.width - x
        height: root.height
        Text {
            x: 4; y: 0
            text: "BANDAS"
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
        }
        Row {
            id: bandsRow1
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(22, Math.round((root.height - 12 - 132) / 2))
            spacing: 26
            PParamKnob {
                id: lowK
                label: "GRAVES"; width: 62
                value: root.pv("low", 0.18); defaultValue: 0.18
                minimumValue: -1; maximumValue: 1; stepSize: 0.01
                valueText: root.dbText(lowK.value); color: root.accent
                onMoved: (v) => root.ps("low", v)
            }
            PParamKnob {
                id: midK
                label: "MEDIOS"; width: 62
                value: root.pv("mid", 0.14); defaultValue: 0.14
                minimumValue: -1; maximumValue: 1; stepSize: 0.01
                valueText: root.dbText(midK.value); color: root.accent
                onMoved: (v) => root.ps("mid", v)
            }
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            y: bandsRow1.y + 66
            spacing: 26
            PParamKnob {
                id: highK
                label: "AGUDOS"; width: 62
                value: root.pv("high", 0.16); defaultValue: 0.16
                minimumValue: -1; maximumValue: 1; stepSize: 0.01
                valueText: root.dbText(highK.value); color: root.accent
                onMoved: (v) => root.ps("high", v)
            }
            PParamKnob {
                id: hpK
                label: "CORTE HP"; width: 62
                value: root.pv("hp", 0.08); defaultValue: 0.08
                valueText: root.hpText(hpK.value); color: root.accent
                onMoved: (v) => root.ps("hp", v)
            }
        }
    }
}
