import QtQuick
import QtQuick.Controls

// Slider horizontal compacto: riel empotrado, relleno de valor, cap, teclado,
// rueda, doble clic reset y foco visible. Uso en parametros e inspectors.
Item {
    id: root
    property real value: 0
    property real minimumValue: 0
    property real maximumValue: 1
    property real defaultValue: 0
    property real stepSize: 0.01
    property color color: PTheme.accent
    property string accessibleName: "Slider"
    signal moved(real value)
    signal committed(real value)

    readonly property real normalized: {
        var span = maximumValue - minimumValue
        return span > 0 ? Math.max(0, Math.min(1, (value - minimumValue) / span)) : 0
    }
    property real _startX: 0
    property real _startValue: 0
    readonly property bool hot: area.pressed || area.containsMouse || activeFocus

    implicitWidth: 120
    implicitHeight: 18
    focus: true
    activeFocusOnTab: enabled
    Accessible.role: Accessible.Slider
    Accessible.name: accessibleName
    Accessible.description: value.toFixed(2)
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

    Rectangle {
        id: track
        anchors.verticalCenter: parent.verticalCenter
        x: 0
        width: root.width
        height: 4
        radius: 2
        color: PTheme.inset
        border.color: PTheme.lineSoft
        border.width: 1
    }
    Rectangle {
        anchors.verticalCenter: track.verticalCenter
        x: 1
        width: Math.max(0, root.normalized * (track.width - 2))
        height: 2
        radius: 1
        color: root.enabled ? root.color : PTheme.text3
        opacity: root.enabled ? (root.hot ? 1 : 0.85) : 0.4
    }
    Rectangle {
        id: handle
        x: Math.round(root.normalized * (root.width - width))
        anchors.verticalCenter: parent.verticalCenter
        width: 10
        height: 14
        radius: 2
        color: root.enabled ? (root.hot ? PTheme.text : PTheme.text2) : PTheme.text3
        border.width: root.activeFocus && root.enabled ? 2 : 1
        border.color: root.activeFocus && root.enabled ? PTheme.focus : PTheme.bg0
        Rectangle {
            anchors.centerIn: parent
            width: 1
            height: 6
            color: PTheme.bg0
        }
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: root.enabled
        enabled: root.enabled
        cursorShape: Qt.PointingHandCursor
        preventStealing: true
        onPressed: (mouse) => {
            root.forceActiveFocus()
            root._startX = mouse.x
            root._startValue = root.value
            var ratio = Math.max(0, Math.min(1, mouse.x / Math.max(1, root.width)))
            root.setFromControl(root.minimumValue + ratio * (root.maximumValue - root.minimumValue), false)
        }
        onPositionChanged: (mouse) => {
            if (!pressed) return
            var steps = (mouse.x - root._startX) / 120
            var span = root.maximumValue - root.minimumValue
            root.setFromControl(root._startValue + steps * span, false)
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
        if (event.key === Qt.Key_Right || event.key === Qt.Key_Up) next += root.stepSize * mult
        else if (event.key === Qt.Key_Left || event.key === Qt.Key_Down) next -= root.stepSize * mult
        else if (event.key === Qt.Key_Home) next = root.minimumValue
        else if (event.key === Qt.Key_End) next = root.maximumValue
        else return
        root.setFromControl(next, true)
        event.accepted = true
    }
}
