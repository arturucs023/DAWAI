import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Control segmentado (pestanas compactas) con opciones de texto y/o icono.
// Controlado: no modifica currentIndex por si mismo; emite selected(index).
Item {
    id: root
    property string options: ""
    property string icons: ""
    property int currentIndex: 0
    property bool compact: false
    property bool fullWidth: false
    readonly property var optionList: options.length > 0 ? options.split("|") : []
    readonly property var iconList: icons.length > 0 ? icons.split("|") : []
    signal selected(int index)
    implicitHeight: compact ? PTheme.controlHSmall : PTheme.controlH
    implicitWidth: segRow.implicitWidth + 2

    Rectangle {
        anchors.fill: parent
        radius: PTheme.controlRadius
        color: PTheme.bg0
        border.color: PTheme.line
        border.width: 1
    }
    Row {
        id: segRow
        x: 1
        y: 1
        spacing: 1
        Repeater {
            model: root.optionList.length
            delegate: SegButton {
                text: root.optionList[index]
                iconName: index < root.iconList.length ? root.iconList[index] : ""
                checked: index === root.currentIndex
                compact: root.compact
                height: root.implicitHeight - 2
                width: root.fullWidth
                       ? Math.max(implicitWidth, Math.floor((root.width - 2 - (root.optionList.length - 1)) / Math.max(1, root.optionList.length)))
                       : implicitWidth
                onClicked: root.selected(index)
            }
        }
    }

    component SegButton: AbstractButton {
        id: sb
        property string iconName: ""
        property bool compact: false
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        implicitHeight: compact ? PTheme.controlHSmall - 2 : PTheme.controlH - 2
        implicitWidth: Math.max(compact ? 26 : 34,
                                (iconName.length > 0 ? 12 + (text.length > 0 ? 4 : 0) : 0)
                                + sbLabel.implicitWidth + (compact ? 12 : 16))
        Accessible.role: Accessible.Button
        Accessible.name: text
        Accessible.checkable: true
        Accessible.checked: checked
        Accessible.focusable: true

        background: Rectangle {
            radius: Math.max(1, PTheme.controlRadius - 1)
            color: sb.checked ? PTheme.accentSoft : (sb.hovered ? PTheme.hover : "transparent")
            border.color: sb.activeFocus && sb.enabled ? PTheme.focus : "transparent"
            border.width: sb.activeFocus && sb.enabled ? 2 : 0
        }
        contentItem: Item {
            Row {
                anchors.centerIn: parent
                spacing: 4
                SvgIcon {
                    visible: sb.iconName.length > 0
                    anchors.verticalCenter: parent.verticalCenter
                    name: sb.iconName
                    color: sb.checked ? PTheme.accent : (sb.hovered ? PTheme.text : PTheme.text2)
                    width: 12
                    height: 12
                }
                Text {
                    id: sbLabel
                    anchors.verticalCenter: parent.verticalCenter
                    text: sb.text
                    color: sb.checked ? PTheme.accent : (sb.hovered ? PTheme.text : PTheme.text2)
                    font.family: PTheme.fontFamily
                    font.pixelSize: sb.compact ? PTheme.fontMicro : PTheme.fontCaption
                    font.weight: sb.checked ? Font.DemiBold : Font.Medium
                }
            }
        }
        Keys.onLeftPressed: {
            if (index > 0) {
                root.selected(index - 1)
            }
        }
        Keys.onRightPressed: {
            if (index < root.optionList.length - 1) {
                root.selected(index + 1)
            }
        }
    }
}
