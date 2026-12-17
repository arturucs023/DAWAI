import QtQuick
import QtQuick.Controls
import Dawai.Studio

AbstractButton {
    id: root
    property string iconName: ""
    property string variant: "ghost" // ghost | surface | accent | danger | outline
    property bool selected: false
    property int buttonSize: PTheme.controlH
    property int iconSize: 14
    property string tooltip: ""
    property string accessibleName: ""
    property color iconColorOverride: "transparent"
    readonly property bool hot: hovered || down
    readonly property color fillColor: {
        if (variant === "accent") return down ? Qt.darker(PTheme.accent, 1.1) : (hovered ? PTheme.accentHover : PTheme.accent)
        if (variant === "danger") return down ? Qt.darker(PTheme.red, 1.1) : (hovered ? Qt.lighter(PTheme.red, 1.08) : PTheme.red)
        if (selected) return PTheme.accentSoft
        if (variant === "surface" || variant === "outline") return down ? PTheme.bg1 : (hovered ? PTheme.hover : PTheme.bg2)
        return hot ? PTheme.hover : "transparent"
    }
    readonly property color iconColor: {
        if (iconColorOverride.a > 0) return iconColorOverride
        if (variant === "accent" || variant === "danger") return PTheme.accentOn
        if (selected) return PTheme.accent
        return hovered ? PTheme.text : PTheme.text2
    }
    readonly property color edgeColor: {
        if (activeFocus && enabled) return PTheme.focus
        if (variant === "outline") return hot ? PTheme.lineStrong : PTheme.line
        if (selected && variant !== "ghost") return PTheme.accent
        return "transparent"
    }

    implicitWidth: buttonSize
    implicitHeight: buttonSize
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.name: accessibleName.length > 26 ? accessibleName : (accessibleName.length > 0 ? accessibleName : tooltip)
    Accessible.description: tooltip
    Accessible.focusable: true

    background: Rectangle {
        radius: PTheme.controlRadius
        color: root.fillColor
        border.color: root.edgeColor
        border.width: root.activeFocus && root.enabled ? 2 : 1
        opacity: root.enabled ? 1 : 0.45
    }
    contentItem: Item {
        SvgIcon {
            anchors.centerIn: parent
            name: root.iconName
            color: root.iconColor
            width: root.iconSize
            height: root.iconSize
            opacity: root.enabled ? 1 : 0.7
        }
    }
    ToolTip {
        visible: root.hovered && root.tooltip.length > 4 && root.tooltip !== root.accessibleName
        text: root.tooltip
        delay: 450
        padding: 0
        background: Rectangle {
            color: PTheme.bg2
            border.color: PTheme.lineStrong
            border.width: 1
            radius: PTheme.controlRadius
            implicitWidth: tipText.implicitWidth + 14
            implicitHeight: tipText.implicitHeight + 8
        }
        contentItem: Text {
            id: tipText
            text: root.tooltip
            color: PTheme.text
            font.family: PTheme.fontFamily
            font.pixelSize: PTheme.fontCaption
        }
    }
}
