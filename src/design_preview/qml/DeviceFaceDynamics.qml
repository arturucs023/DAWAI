import QtQuick
import Dawai.Studio

// Faceplate de dinamica (Compresor / Compresor multibanda / Limitador).
Item {
    id: root
    property var store: ({})
    property string deviceId: ""
    property color accent: PTheme.accent
    property bool bypass: false
    property string faceKind: "comp" // comp | masterComp | limiter
    readonly property bool isLimiter: faceKind === "limiter"
    opacity: bypass ? 0.45 : 1

    function pv(name, def) {
        if (!store) return def
        var k = deviceId + ":" + name
        return (k in store) ? store[k] : def
    }
    function ps(name, v) { if (store) store[deviceId + ":" + name] = v }
    function dbText(v) { return (v >= 0 ? "+" : "") + v.toFixed(1) + " dB" }
    function ratioText(v) { return v.toFixed(1) + ":1" }
    function msText(v) { return Math.round(0.5 + Math.max(0, Math.min(1, v)) * 79.5) + " ms" }
    function relText(v) { return Math.round(20 + Math.max(0, Math.min(1, v)) * 480) + " ms" }
    function lookText(v) { return Math.round(Math.max(0, Math.min(1, v)) * 5) + " ms" }

    Item {
        id: graphSec
        x: 0
        y: 0
        width: Math.round(root.width * 0.48)
        height: root.height
        Text {
            x: 4; y: 0
            text: root.isLimiter ? "CURVA DE LIMITADOR · TECHO" : (root.faceKind === "masterComp" ? "TRANSFERENCIA MULTIBANDA" : "CURVA DE TRANSFERENCIA")
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
        }
        Rectangle {
            id: dynBox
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
                property real thresh: threshK.value
                property real ratio: ratioK.value
                property real ceiling: ceilK.value
                property color lineColor: root.accent
                property bool limiter: root.isLimiter
                property string paintVariant: PTheme.variant
                onPaintVariantChanged: requestPaint()
                onThreshChanged: requestPaint()
                onRatioChanged: requestPaint()
                onCeilingChanged: requestPaint()
                onLineColorChanged: requestPaint()
                onLimiterChanged: requestPaint()
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    if (width <= 10 || height <= 10) return
                    var pad = 12
                    var w = width - pad * 2, h = height - pad * 2
                    function xFor(db) { return pad + ((db + 60) / 60) * w }
                    function yFor(db) { return pad + (1 - (db + 60) / 60) * h }
                    // Rejilla
                    var marks = [-48, -36, -24, -12]
                    for (var m = 0; m < marks.length; ++m) {
                        var gy = Math.round(yFor(marks[m])) + 0.5
                        var gx = Math.round(xFor(marks[m])) + 0.5
                        ctx.strokeStyle = PTheme.grid
                        ctx.globalAlpha = 0.5
                        ctx.lineWidth = 1
                        ctx.beginPath(); ctx.moveTo(pad, gy); ctx.lineTo(width - pad, gy); ctx.stroke()
                        ctx.beginPath(); ctx.moveTo(gx, pad); ctx.lineTo(gx, height - pad); ctx.stroke()
                    }
                    // Marco
                    ctx.strokeStyle = PTheme.gridStrong
                    ctx.globalAlpha = 0.65
                    ctx.strokeRect(pad + 0.5, pad + 0.5, w - 1, h - 1)
                    // Diagonal identidad
                    ctx.setLineDash([3, 3])
                    ctx.beginPath(); ctx.moveTo(xFor(-60), yFor(-60)); ctx.lineTo(xFor(0), yFor(0)); ctx.stroke()
                    ctx.setLineDash([])
                    ctx.globalAlpha = 1
                    if (!limiter) {
                        var th = thresh * 60
                        var rt = 1 + ratio * 9
                        // Linea de umbral
                        ctx.strokeStyle = PTheme.lineStrong
                        ctx.globalAlpha = 0.6
                        ctx.beginPath(); ctx.moveTo(xFor(th), pad); ctx.lineTo(xFor(th), height - pad); ctx.stroke()
                        ctx.globalAlpha = 1
                        // Curva compresor
                        ctx.beginPath()
                        for (var i = 0; i <= 60; ++i) {
                            var inDb = -60 + i
                            var outDb = inDb <= th ? inDb : th + (inDb - th) / rt
                            var px = xFor(inDb), py = yFor(outDb)
                            if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py)
                        }
                        ctx.strokeStyle = lineColor
                        ctx.lineWidth = 2.4
                        ctx.lineJoin = "round"
                        ctx.stroke()
                        // Punto de umbral
                        ctx.beginPath()
                        ctx.arc(xFor(th), yFor(th), 3.4, 0, Math.PI * 2)
                        ctx.fillStyle = PTheme.inset
                        ctx.fill()
                        ctx.strokeStyle = lineColor
                        ctx.lineWidth = 1.6
                        ctx.stroke()
                    } else {
                        var ceilDb = ceiling * 6
                        // Zona limitada sombreada
                        ctx.fillStyle = lineColor
                        ctx.globalAlpha = 0.10
                        ctx.fillRect(pad, pad, w, Math.max(0, yFor(ceilDb) - pad))
                        ctx.globalAlpha = 1
                        // Linea de techo
                        ctx.strokeStyle = PTheme.lineStrong
                        ctx.globalAlpha = 0.65
                        ctx.beginPath(); ctx.moveTo(pad, Math.round(yFor(ceilDb)) + 0.5); ctx.lineTo(width - pad, Math.round(yFor(ceilDb)) + 0.5); ctx.stroke()
                        ctx.globalAlpha = 1
                        // Curva limitador con rodilla suave
                        ctx.beginPath()
                        for (var k = 0; k <= 60; ++k) {
                            var inDb2 = -60 + k
                            var over = inDb2 - ceilDb
                            var outDb2 = inDb2 <= ceilDb ? inDb2 : ceilDb + Math.log(1 + Math.max(0, over)) * 0.35
                            outDb2 = Math.min(outDb2, ceilDb + 0.8)
                            var px2 = xFor(inDb2), py2 = yFor(outDb2)
                            if (k === 0) ctx.moveTo(px2, py2); else ctx.lineTo(px2, py2)
                        }
                        ctx.strokeStyle = lineColor
                        ctx.lineWidth = 2.4
                        ctx.lineJoin = "round"
                        ctx.stroke()
                    }
                }
            }
        }
    }
    Rectangle { x: graphSec.width + 4; y: 2; width: 1; height: parent.height - 4; color: PTheme.lineSoft }

    Item {
        id: ctlSec
        x: graphSec.width + 10
        y: 0
        width: root.width - x
        height: root.height
        Text {
            x: 4; y: 0
            text: root.isLimiter ? "LIMITADOR" : "DINÁMICA"
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
        }
        Row {
            id: dynRow1
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(22, Math.round((root.height - 12 - 132) / 2))
            spacing: 28
            PParamKnob {
                id: threshK
                visible: !root.isLimiter
                label: "UMBRAL"; width: 62
                value: root.pv("threshold", -0.30); defaultValue: -0.30
                minimumValue: -1; maximumValue: 0; stepSize: 0.01
                valueText: root.dbText(threshK.value * 60); color: root.accent
                onMoved: (v) => root.ps("threshold", v)
            }
            PParamKnob {
                id: ratioK
                visible: !root.isLimiter
                label: "RATIO"; width: 56
                value: root.pv("ratio", 0.22); defaultValue: 0.22
                valueText: root.ratioText(1 + ratioK.value * 9); color: root.accent
                onMoved: (v) => root.ps("ratio", v)
            }
            PParamKnob {
                id: ceilK
                visible: root.isLimiter
                label: "TECHO"; width: 62
                value: root.pv("ceiling", -0.17); defaultValue: -0.17
                minimumValue: -1; maximumValue: 0; stepSize: 0.01
                valueText: root.dbText(ceilK.value * 6); color: root.accent
                onMoved: (v) => root.ps("ceiling", v)
            }
            PParamKnob {
                id: lookK
                visible: root.isLimiter
                label: "LOOKAHEAD"; width: 62
                value: root.pv("lookahead", 0.16); defaultValue: 0.16
                valueText: root.lookText(lookK.value); color: root.accent
                onMoved: (v) => root.ps("lookahead", v)
            }
        }
        Row {
            id: dynRow2
            anchors.horizontalCenter: parent.horizontalCenter
            y: dynRow1.y + 66
            spacing: 28
            PParamKnob {
                id: attackK
                visible: !root.isLimiter
                label: "ATAQUE"; width: 62
                value: root.pv("attack", 0.20); defaultValue: 0.20
                valueText: root.msText(attackK.value); color: root.accent
                onMoved: (v) => root.ps("attack", v)
            }
            PParamKnob {
                id: releaseK
                label: "LIBERACIÓN"; width: 64
                value: root.pv("release", 0.32); defaultValue: 0.32
                valueText: root.relText(releaseK.value); color: root.accent
                onMoved: (v) => root.ps("release", v)
            }
            PParamKnob {
                id: gainK
                visible: root.isLimiter
                label: "GANANCIA"; width: 62
                value: root.pv("gain", 0.5); defaultValue: 0.5
                minimumValue: -1; maximumValue: 1; stepSize: 0.01
                valueText: root.dbText(gainK.value * 6); color: root.accent
                onMoved: (v) => root.ps("gain", v)
            }
        }
    }
}
