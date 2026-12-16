// Knob rotativo compacto (pan/parametros): arrastre vertical, rueda, teclado
// y doble clic para reset. Dibuja arco y aguja en un unico Canvas.
import QtQuick
import QtQuick.Controls

Item {
    id: root

    property real value: 0
    property real minimumValue: -1
    property real maximumValue: 1
    property real defaultValue: 0
    property real stepSize: 0.01
    property string unit: ""
    property string accessibleName: "Knob"
    property color accentColor: Theme.accent

    readonly property real normalized: {
        var span = maximumValue - minimumValue
        return span > 0 ? Math.max(0, Math.min(1, (value - minimumValue) / span)) : 0
    }
    readonly property bool hot: mouseArea.pressed || mouseArea.containsMouse || activeFocus
    property real _startY: 0
    property real _startValue: 0

    signal moved(real value)
    signal committed(real value)

    implicitWidth: 40
    implicitHeight: 40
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
    function setValueFromControl(v, commit) {
        var next = clamp(v)
        if (Math.abs(next - value) > 1e-9) {
            value = next
            moved(next)
        }
        if (commit) committed(value)
    }

    Canvas {
        id: canvas
        anchors.fill: parent
        antialiasing: true
        onPaint: {
            var ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            var cx = width / 2
            var cy = height / 2
            var r = Math.min(width, height) / 2 - 3
            var start = Math.PI * 0.75
            var sweep = Math.PI * 1.5
            var end = start + sweep * root.normalized

            ctx.beginPath()
            ctx.arc(cx, cy, r, 0, Math.PI * 2)
            ctx.fillStyle = Theme.panel2
            ctx.fill()
            ctx.lineWidth = 1
            ctx.strokeStyle = root.activeFocus ? Theme.accent : (root.hot ? Theme.lineStrong : Theme.line)
            ctx.stroke()

            ctx.lineCap = "round"
            ctx.lineWidth = 2.5
            ctx.beginPath()
            ctx.arc(cx, cy, r - 2.5, start, start + sweep)
            ctx.strokeStyle = Theme.grid
            ctx.stroke()

            ctx.beginPath()
            ctx.arc(cx, cy, r - 2.5, start, end)
            ctx.strokeStyle = root.enabled ? root.accentColor : Theme.textDisabled
            ctx.stroke()

            var px = cx + Math.cos(end) * (r - 6)
            var py = cy + Math.sin(end) * (r - 6)
            ctx.beginPath()
            ctx.moveTo(cx + Math.cos(end) * 3, cy + Math.sin(end) * 3)
            ctx.lineTo(px, py)
            ctx.lineWidth = 2
            ctx.strokeStyle = root.enabled ? Theme.text : Theme.textDisabled
            ctx.stroke()
        }
    }

    onValueChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()
    onHeightChanged: canvas.requestPaint()
    onActiveFocusChanged: canvas.requestPaint()
    onEnabledChanged: canvas.requestPaint()
    onAccentColorChanged: canvas.requestPaint()

    MouseArea {
        id: mouseArea
        anchors.fill: parent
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
            root.setValueFromControl(root._startValue + delta, false)
        }
        onReleased: root.committed(root.value)
        onDoubleClicked: root.setValueFromControl(root.defaultValue, true)
        onWheel: (wheel) => {
            var steps = wheel.angleDelta.y / 120
            var mult = (wheel.modifiers & Qt.ShiftModifier) ? 10 : 1
            root.setValueFromControl(root.value + steps * root.stepSize * mult, true)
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
        root.setValueFromControl(next, true)
        event.accepted = true
    }
}
