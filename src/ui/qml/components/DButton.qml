// Boton reutilizable del sistema de diseño. No ejecuta logica de producto:
// el consumidor conecta onClicked a una accion real del controlador.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Button {
    id: root

    property string variant: "secondary" // primary | secondary | ghost | danger | toggle
    property string iconName: ""
    property bool selected: false
    property bool compact: false
    property string tooltip: ""
    property bool showFocus: activeFocus && enabled

    readonly property bool isToggleSelected: variant === "toggle" && selected
    readonly property int hPadding: compact ? 7 : 10
    readonly property color fillColor: {
        if (variant === "primary") return down ? Qt.darker(Theme.accent, 1.12) : (hovered ? Theme.accentHover : Theme.accent)
        if (variant === "danger") return down ? Qt.darker(Theme.redFill, 1.15) : (hovered ? Qt.lighter(Theme.redFill, 1.08) : Theme.redFill)
        if (variant === "ghost") return (hovered || down) ? Theme.panel2 : "transparent"
        if (isToggleSelected) return Theme.accentMuted
        return down ? Theme.bg1 : (hovered ? Theme.panel3 : Theme.panel2)
    }
    readonly property color edgeColor: {
        if (!enabled) return Theme.line
        if (showFocus) return Theme.accent
        if (variant === "primary" || variant === "danger") return hovered ? Theme.accentHover : "transparent"
        if (isToggleSelected) return Theme.accent
        if (variant === "ghost") return hovered ? Theme.line : "transparent"
        return hovered ? Theme.lineStrong : Theme.line
    }
    readonly property color labelColor: {
        if (!enabled) return Theme.textDisabled
        if (variant === "primary" || variant === "danger") return Theme.bg0
        if (isToggleSelected) return Theme.accent
        if (variant === "ghost") return hovered ? Theme.text : Theme.textSecondary
        return Theme.text
    }

    implicitHeight: compact ? Theme.controlHeightSmall : Theme.controlHeight
    implicitWidth: Math.ceil((iconName.length > 0 ? 14 + 6 : 0) + label.implicitWidth + hPadding * 2)
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    padding: 0
    font.family: Theme.fontFamily
    font.pixelSize: compact ? Theme.fontSizeCaption : Theme.fontSizeBody
    font.weight: Font.Medium
    Accessible.name: text.length > 0 ? text : tooltip
    Accessible.description: tooltip
    Accessible.focusable: true

    background: Rectangle {
        radius: Theme.radiusControl
        color: root.fillColor
        border.color: root.edgeColor
        border.width: root.showFocus ? 2 : 1
        opacity: root.enabled ? 1.0 : 0.55
        Behavior on color { ColorAnimation { duration: Theme.motionHover } }
    }

    contentItem: Item {
        implicitWidth: contentRow.implicitWidth
        implicitHeight: contentRow.implicitHeight
        RowLayout {
            id: contentRow
            anchors.centerIn: parent
            spacing: 6
            SvgIcon {
                visible: root.iconName.length > 0
                name: root.iconName
                color: root.labelColor
                Layout.preferredWidth: 14
                Layout.preferredHeight: 14
            }
            Text {
                id: label
                text: root.text
                color: root.labelColor
                font.family: root.font.family
                font.pixelSize: root.font.pixelSize
                font.weight: root.font.weight
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }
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
            implicitWidth: tipLabel.implicitWidth + 14
            implicitHeight: tipLabel.implicitHeight + 8
        }
        contentItem: Text {
            id: tipLabel
            text: root.tooltip
            color: Theme.text
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeCaption
        }
    }
}
