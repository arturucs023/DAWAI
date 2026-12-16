// Fader vertical de precision: arrastre, rueda, teclado (flechas/Home/End),
// doble clic para reset. Emite moved(value) durante el arrastre y
// committed(value) al soltar/terminar. No conoce el modelo de proyecto: el
// consumidor decide que comando real ejecutar (preview + commit).
import QtQuick
import QtQuick.Controls

Item {
    id: root

    property real value: 0
    property real minimumValue: -60
    property real maximumValue: 24
    property real defaultValue: 0
    property real stepSize: 0.1
    property string unit: "dB"
    property string accessibleName: "Fader"
    property color accentColor: Theme.accent
    property color trackColor: Theme.grid
    property bool compact: false

    readonly property real normalized: {
        var span = maximumValue - minimumValue
        return span > 0 ? Math.max(0, Math.min(1, (value - minimumValue) / span)) : 0
    }
    readonly property real trackTop: compact ? 5 : 8
    readonly property real trackBottom: height - (compact ? 5 : 8)
    readonly property real trackHeight: Math.max(1, trackBottom - trackTop)
    readonly property real handleHeight: compact ? 10 : 12
    readonly property real handleWidth: Math.min(width - 2, compact ? 20 : 26)
    readonly property real handleY: trackBottom - normalized * trackHeight - handleHeight / 2
    readonly property bool hot: mouseArea.pressed || mouseArea.containsMouse || activeFocus
    property real _startY: 0
    property real _startValue: 0

    signal moved(real value)
    signal committed(real value)

    implicitWidth: compact ? 26 : 32
    implicitHeight: compact ? 120 : 168
    focus: true
    activeFocusOnTab: enabled
    Accessible.role: Accessible.Slider
    Accessible.name: accessibleName
    Accessible.description: value.toFixed(1) + " " + unit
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

    Rectangle {
        id: rail
        anchors.horizontalCenter: parent.horizontalCenter
        y: root.trackTop
        width: 4
        height: root.trackHeight
        radius: 2
        color: root.trackColor
    }

    Rectangle {
        id: fill
        anchors.horizontalCenter: rail.horizontalCenter
        width: 4
        radius: 2
        color: root.accentColor
        opacity: root.enabled ? 0.9 : 0.4
        y: Math.max(root.trackTop, Math.min(root.trackBottom, root.handleY + root.handleHeight / 2))
        height: Math.max(0, root.trackBottom - y)
    }

    Rectangle {
        id: handle
        width: root.handleWidth
        height: root.handleHeight
        x: Math.round((root.width - width) / 2)
        y: Math.round(root.handleY)
        radius: 3
        color: root.enabled ? (root.hot ? root.accentColor : Theme.text) : Theme.textDisabled
        border.width: root.activeFocus && root.enabled ? 2 : 1
        border.color: root.activeFocus && root.enabled ? Theme.accentHover : Theme.bg0
        Rectangle {
            anchors.centerIn: parent
            width: parent.width - 10
            height: 2
            radius: 1
            color: Theme.bg0
            opacity: 0.7
        }
    }

    MouseArea {
        id: mouseArea
        anchors.fill: parent
        anchors.leftMargin: -4
        anchors.rightMargin: -4
        hoverEnabled: root.enabled
        enabled: root.enabled
        cursorShape: Qt.PointingHandCursor
        preventStealing: true
        onPressed: (mouse) => {
            root.forceActiveFocus()
            root._startY = mouse.y
            root._startValue = root.value
        }
        onPositionChanged: (mouse) => {
            if (!pressed) return
            var delta = (root._startY - mouse.y) / root.trackHeight * (root.maximumValue - root.minimumValue)
            root.setValueFromControl(root._startValue + delta, false)
        }
        onReleased: root.committed(root.value)
        onDoubleClicked: {
            root.setValueFromControl(root.defaultValue, true)
        }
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
