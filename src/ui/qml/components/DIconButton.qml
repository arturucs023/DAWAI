// Boton compacto solo-icono (Lucide) con estados completos y tooltip.
import QtQuick
import QtQuick.Controls

AbstractButton {
    id: root

    property string iconName: ""
    property string variant: "ghost" // ghost | secondary | primary | danger
    property bool selected: false
    property int buttonSize: Theme.controlHeight
    property int iconSize: 16
    property string tooltip: ""
    property string accessibleName: ""
    property bool showFocus: activeFocus && enabled

    readonly property color fillColor: {
        if (!enabled) return "transparent"
        if (variant === "primary") return down ? Qt.darker(Theme.accent, 1.12) : (hovered ? Theme.accentHover : Theme.accent)
        if (variant === "danger") return down ? Qt.darker(Theme.redFill, 1.15) : (hovered ? Qt.lighter(Theme.redFill, 1.08) : Theme.redFill)
        if (variant === "secondary") return down ? Theme.bg1 : (hovered ? Theme.panel3 : Theme.panel2)
        if (selected) return Theme.accentMuted
        return (hovered || down) ? Theme.panel2 : "transparent"
    }
    readonly property color iconColor: {
        if (!enabled) return Theme.textDisabled
        if (variant === "primary" || variant === "danger") return Theme.bg0
        if (selected) return Theme.accent
        return hovered ? Theme.text : Theme.textSecondary
    }
    readonly property color edgeColor: {
        if (!enabled) return "transparent"
        if (showFocus) return Theme.accent
        if (variant === "secondary") return hovered ? Theme.lineStrong : Theme.line
        if (selected) return Theme.accent
        return "transparent"
    }

    implicitWidth: buttonSize
    implicitHeight: buttonSize
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.name: accessibleName.length > 0 ? accessibleName : tooltip
    Accessible.description: tooltip
    Accessible.focusable: true

    background: Rectangle {
        radius: Theme.radiusControl
        color: root.fillColor
        border.color: root.edgeColor
        border.width: root.showFocus ? 2 : 1
        opacity: root.enabled ? 1.0 : 0.5
        Behavior on color { ColorAnimation { duration: Theme.motionHover } }
    }

    contentItem: Item {
        SvgIcon {
            anchors.centerIn: parent
            name: root.iconName
            color: root.iconColor
            width: root.iconSize
            height: root.iconSize
        }
    }

    ToolTip {
        visible: root.hovered && root.tooltip.length > 0
        text: root.tooltip
        delay: 400
        padding: 0
        background: Rectangle {
            color: Theme.panel
            border.color: Theme.lineStrong
            border.width: 1
            radius: Theme.radiusControl
            implicitWidth: tipLabel2.implicitWidth + 14
            implicitHeight: tipLabel2.implicitHeight + 8
        }
        contentItem: Text {
            id: tipLabel2
            text: root.tooltip
            color: Theme.text
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeCaption
        }
    }
}
