import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Dawai.Studio

Button {
    id: root
    property string variant: "default" // accent | default | ghost | danger | quiet
    property string iconName: ""
    property bool compact: false
    property bool selected: false
    property string tooltip: ""
    property int fontSize: compact ? PTheme.fontCaption : PTheme.fontBody

    readonly property color fillColor: {
        if (variant === "accent") return down ? Qt.darker(PTheme.accent, 1.1) : (hovered ? PTheme.accentHover : PTheme.accent)
        if (variant === "danger") return down ? Qt.darker(PTheme.red, 1.1) : (hovered ? Qt.lighter(PTheme.red, 1.06) : PTheme.red)
        if (variant === "ghost" || variant === "quiet") return (hovered || down) ? PTheme.hover : (selected ? PTheme.accentSoft : "transparent")
        if (selected) return PTheme.accentSoft
        return down ? PTheme.bg1 : (hovered ? PTheme.hover : PTheme.bg2)
    }
    readonly property color edgeColor: {
        if (activeFocus && enabled) return PTheme.focus
        if (variant === "accent" || variant === "danger") return "transparent"
        if (selected) return PTheme.accent
        if (variant === "ghost" || variant === "quiet") return "transparent"
        return hovered ? PTheme.lineStrong : PTheme.line
    }
    readonly property color labelColor: {
        if (!enabled) return PTheme.text3
        if (variant === "accent" || variant === "danger") return PTheme.accentOn
        if (selected) return PTheme.accent
        if (variant === "quiet") return hovered ? PTheme.text : PTheme.text2
        return PTheme.text
    }

    implicitHeight: compact ? PTheme.controlHSmall : PTheme.controlH
    implicitWidth: Math.ceil((iconName.length > 0 ? 14 + 6 : 0) + btnLabel.implicitWidth + (compact ? 16 : 22))
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    padding: 0
    font.family: PTheme.fontFamily
    font.pixelSize: fontSize
    font.weight: Font.Medium
    Accessible.name: text
    Accessible.description: tooltip
    Accessible.focusable: true

    background: Rectangle {
        radius: PTheme.controlRadius
        color: root.fillColor
        border.color: root.edgeColor
        border.width: root.activeFocus && root.enabled ? 2 : 1
        opacity: root.enabled ? 1 : 0.5
    }
    contentItem: Item {
        Row {
            anchors.centerIn: parent
            spacing: 6
            SvgIcon {
                visible: root.iconName.length > 0
                name: root.iconName
                color: root.labelColor
                width: 13
                height: 13
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                id: btnLabel
                text: root.text
                color: root.labelColor
                font.family: root.font.family
                font.pixelSize: root.font.pixelSize
                font.weight: root.font.weight
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
    ToolTip {
        visible: root.hovered && root.tooltip.length > 0
        text: root.tooltip
        delay: 450
        padding: 0
        background: Rectangle {
            color: PTheme.bg2
            border.color: PTheme.lineStrong
            border.width: 1
            radius: PTheme.controlRadius
            implicitWidth: tipLabelB.implicitWidth + 14
            implicitHeight: tipLabelB.implicitHeight + 8
        }
        contentItem: Text {
            id: tipLabelB
            text: root.tooltip
            color: PTheme.text
            font.family: PTheme.fontFamily
            font.pixelSize: PTheme.fontCaption
        }
    }
}
