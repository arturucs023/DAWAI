import QtQuick
import QtQuick.Controls

// Boton conmutable pequeno (M/S, bypass, favoritos, filtros). Foco visible,
// estado checked con color semantico, tooltip opcional.
AbstractButton {
    id: root
    property string tone: "accent" // accent | green | red | yellow | blue
    property string tooltip: ""
    property bool compact: false
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    implicitWidth: compact ? 18 : 23
    implicitHeight: compact ? 18 : 22
    readonly property color toneColor: {
        if (tone === "green") return PTheme.green
        if (tone === "red") return PTheme.red
        if (tone === "yellow") return PTheme.yellow
        if (tone === "blue") return PTheme.blue
        return PTheme.accent
    }
    Accessible.role: Accessible.Button
    Accessible.name: text.length > 0 ? text : tooltip
    Accessible.description: tooltip
    Accessible.checkable: true
    Accessible.checked: checked
    Accessible.focusable: true

    background: Rectangle {
        radius: 2
        color: root.checked ? PTheme.alpha(root.toneColor, 0.22) : (root.hovered ? PTheme.hover : PTheme.bg1)
        border.color: root.activeFocus && root.enabled ? PTheme.focus : (root.checked ? PTheme.alpha(root.toneColor, 0.8) : PTheme.line)
        border.width: root.activeFocus && root.enabled ? 2 : 1
        opacity: root.enabled ? 1 : 0.45
    }
    contentItem: Text {
        text: root.text
        color: root.checked ? root.toneColor : (root.hovered ? PTheme.text : PTheme.text2)
        font.family: PTheme.fontFamily
        font.pixelSize: root.compact ? 9 : PTheme.fontCaption
        font.weight: Font.DemiBold
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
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
