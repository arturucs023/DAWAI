import QtQuick
import QtQuick.Controls

// Knob rotativo de mezclador/dispositivo: arco de rango, disco interior con
// aguja, estados hover/foco/deshabilitado, arrastre vertical, rueda, teclado,
// doble clic reset. Un unico Canvas por control.
Item {
    id: root
    property real value: 0
    property real minimumValue: -1
    property real maximumValue: 1
    property real defaultValue: 0
    property real stepSize: 0.01
    property string unit: ""
    property color color: PTheme.accent
    property bool compact: false
    property bool centered: true
    property string accessibleName: "Knob"

    readonly property real normalized: {
        var span = maximumValue - minimumValue
        return span > 0 ? Math.max(0, Math.min(1, (value - minimumValue) / span)) : 0
    }
    readonly property bool hot: area.pressed || area.containsMouse || activeFocus
    property real _startY: 0
    property real _startValue: 0
    signal moved(real value)
    signal committed(real value)

    implicitWidth: compact ? 26 : 34
    implicitHeight: compact ? 26 : 34
    focus: true
    activeFocusOnTab: enabled
    Accessible.role: Accessible.Slider
    Accessible.name: accessibleName
    Accessible.description: value.toFixed(2) + (unit.length > 0 ? " " + unit : "")
    Accessible.focusable: enabled

    function clamp(v) {
        v = Math.max(minimumValue, Math.min(maximumValue, v))
        if (stepSize > 0) v = Math.round((v - minimumValue) / stepSize) * stepSize + minimumValue
        return Math.max(minimumValue, Math.min(maximumValue, v))
    }
    function setFromControl(v, commit) {
        var next = clamp(v)
        if (Math.abs(next - value) > 1e-9) {
            value = next
            moved(next)
        }
        if (commit) committed(value)
    }

    property string paintVariant: PTheme.variant
    onPaintVariantChanged: canvas.requestPaint()

    Canvas {
        id: canvas
        anchors.fill: parent
        antialiasing: true
        onPaint: {
            var ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            var cx = width / 2
            var cy = height / 2
            var r = Math.min(width, height) / 2 - 1.5
            var start = Math.PI * 0.75
            var sweep = Math.PI * 1.5
            var end = start + sweep * root.normalized
            var arcR = r - 1.6
            var diskR = Math.max(4, r - 5.2)

            // Pista del arco
            ctx.lineCap = "round"
            ctx.lineWidth = 2.4
            ctx.beginPath()
            ctx.arc(cx, cy, arcR, start, start + sweep)
            ctx.strokeStyle = PTheme.inset
            ctx.stroke()

            // Disco del knob
            ctx.beginPath()
            ctx.arc(cx, cy, diskR, 0, Math.PI * 2)
            ctx.fillStyle = PTheme.bg2
            ctx.fill()
            ctx.lineWidth = 1
            ctx.strokeStyle = root.activeFocus && root.enabled ? PTheme.focus : (root.hot ? PTheme.lineStrong : PTheme.line)
            ctx.stroke()

            // Arco de valor
            if (root.normalized > 0.001) {
                ctx.beginPath()
                ctx.arc(cx, cy, arcR, start, end)
                ctx.strokeStyle = root.enabled ? root.color : PTheme.text3
                ctx.lineWidth = 2.4
                ctx.stroke()
            }

            // Aguja
            var inner = diskR * 0.28
            var outer = diskR * 0.82
            ctx.beginPath()
            ctx.moveTo(cx + Math.cos(end) * inner, cy + Math.sin(end) * inner)
            ctx.lineTo(cx + Math.cos(end) * outer, cy + Math.sin(end) * outer)
            ctx.strokeStyle = root.enabled ? (root.hot ? PTheme.text : PTheme.text2) : PTheme.text3
            ctx.lineWidth = 2
            ctx.stroke()

            // Centro
            ctx.beginPath()
            ctx.arc(cx, cy, 1.4, 0, Math.PI * 2)
            ctx.fillStyle = root.enabled ? PTheme.lineStrong : PTheme.line
            ctx.fill()
        }
    }
    onValueChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()
    onHeightChanged: canvas.requestPaint()
    onActiveFocusChanged: canvas.requestPaint()
    onEnabledChanged: canvas.requestPaint()
    onColorChanged: canvas.requestPaint()

    MouseArea {
        id: area
        anchors.fill: parent
        anchors.margins: -3
        hoverEnabled: true
        enabled: root.enabled
        cursorShape: Qt.PointingHandCursor
        preventStealing: true
        onEntered: canvas.requestPaint()
        onExited: canvas.requestPaint()
        onPressed: (mouse) => {
            root.forceActiveFocus()
            root._startY = mouse.y
            root._startValue = root.value
        }
        onPositionChanged: (mouse) => {
            if (!pressed) return
            var delta = (root._startY - mouse.y) / 90 * (root.maximumValue - root.minimumValue)
            root.setFromControl(root._startValue + delta, false)
        }
        onReleased: root.committed(root.value)
        onDoubleClicked: root.setFromControl(root.defaultValue, true)
        onWheel: (wheel) => {
            var steps = wheel.angleDelta.y / 120
            var mult = (wheel.modifiers & Qt.ShiftModifier) ? 10 : 1
            root.setFromControl(root.value + steps * root.stepSize * mult, true)
            wheel.accepted = true
        }
    }
    Keys.onPressed: (event) => {
        if (!root.enabled) return
        var mult = (event.modifiers & Qt.ShiftModifier) ? 10 : 1
        var next = root.value
        if (event.key === Qt.Key_Up || event.key === Qt.Key_Right) next += root.stepSize * mult
        else if (event.key === Qt.Key_Down || event.key === Qt.Key_Left) next -= root.stepSize * mult
        else if (event.key === Qt.Key_Home) next = root.minimumValue
        else if (event.key === Qt.Key_End) next = root.maximumValue
        else return
        root.setFromControl(next, true)
        event.accepted = true
    }
}
