import QtQuick
import QtQuick.Controls

// Fader profesional de mezclador: riel empotrado, marca de 0 dB, cap con
// linea central, arrastre/rueda/teclado y doble clic reset.
Item {
    id: root
    property real value: 0
    property real minimumValue: -60
    property real maximumValue: 12
    property real defaultValue: 0
    property real stepSize: 0.1
    property string unit: "dB"
    property color color: PTheme.accent
    property bool compact: false
    property bool selected: false
    property string accessibleName: "Fader"

    readonly property real normalized: {
        var span = maximumValue - minimumValue
        return span > 0 ? Math.max(0, Math.min(1, (value - minimumValue) / span)) : 0
    }
    readonly property real trackTop: compact ? 7 : 9
    readonly property real trackBottom: height - (compact ? 7 : 9)
    readonly property real trackHeight: Math.max(1, trackBottom - trackTop)
    readonly property real capH: compact ? 11 : 14
    readonly property real capW: Math.min(width - 2, compact ? 20 : 26)
    readonly property real capY: trackBottom - normalized * trackHeight - capH / 2
    readonly property bool hot: area.pressed || area.containsMouse || activeFocus
    property real _startY: 0
    property real _startValue: 0

    signal moved(real value)
    signal committed(real value)

    implicitWidth: compact ? 26 : 34
    implicitHeight: compact ? 120 : 180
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
    function setFromControl(v, commit) {
        var next = clamp(v)
        if (Math.abs(next - value) > 1e-9) {
            value = next
            moved(next)
        }
        if (commit) committed(value)
    }
    function yForValue(v) {
        var span = maximumValue - minimumValue
        var norm = span > 0 ? Math.max(0, Math.min(1, (v - minimumValue) / span)) : 0
        return trackBottom - norm * trackHeight
    }

    // Riel empotrado
    Rectangle {
        id: rail
        anchors.horizontalCenter: parent.horizontalCenter
        y: root.trackTop
        width: root.compact ? 4 : 5
        height: root.trackHeight
        radius: width / 2
        color: PTheme.inset
        border.color: PTheme.lineSoft
        border.width: 1
    }
    // Marca de 0 dB
    Rectangle {
        visible: root.minimumValue <= 0 && root.maximumValue >= 0
        anchors.horizontalCenter: rail.horizontalCenter
        y: Math.round(root.yForValue(0))
        width: root.compact ? 12 : 15
        height: 1
        color: PTheme.lineStrong
        opacity: 0.75
    }
    // Columna de nivel
    Rectangle {
        anchors.horizontalCenter: rail.horizontalCenter
        width: rail.width - 2
        radius: (rail.width - 2) / 2
        color: root.color
        opacity: root.enabled ? (root.hot ? 0.95 : 0.72) : 0.3
        y: Math.max(root.trackTop + 1, Math.min(root.trackBottom - 1, root.capY + root.capH / 2))
        height: Math.max(0, root.trackBottom - 1 - y)
    }
    // Cap
    Rectangle {
        id: cap
        width: root.capW
        height: root.capH
        x: Math.round((root.width - width) / 2)
        y: Math.round(Math.max(0, Math.min(root.height - height, root.capY)))
        radius: 2.5
        color: !root.enabled ? PTheme.bg2 : (root.hot ? root.color : PTheme.text)
        border.width: root.activeFocus && root.enabled ? 2 : 1
        border.color: root.activeFocus && root.enabled ? PTheme.focus : PTheme.bg0
        Rectangle {
            anchors.centerIn: parent
            width: parent.width - 10
            height: 1.5
            color: PTheme.bg0
            opacity: 0.72
        }
    }

    MouseArea {
        id: area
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
