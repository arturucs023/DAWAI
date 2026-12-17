import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Selector compacto (dropdown propio con Popup) para workspaces, snap, modos, etc.
AbstractButton {
    id: root
    property string options: "" // lista separada por '|' para simplificar bindings QML
    property int currentIndex: 0
    property string prefix: ""
    property string displayOverride: ""
    property bool accentValue: false
    property bool openUpward: false
    property string tooltip: ""
    property string accessibleName: ""
    readonly property var optionList: options.length > 0 ? options.split("|") : []
    readonly property string displayText: displayOverride.length > 0 ? displayOverride : (currentIndex >= 0 && currentIndex < optionList.length ? optionList[currentIndex] : "")
    readonly property bool open: menu.visible
    signal optionSelected(int index)

    implicitHeight: PTheme.controlH
    implicitWidth: Math.max(56, (prefix.length > 0 ? prefixText.implicitWidth + 6 : 0) + valueText.implicitWidth + 24)
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.name: accessibleName.length > 0 ? accessibleName : (prefix.length > 0 ? prefix + " " + displayText : displayText)
    Accessible.description: tooltip
    Accessible.focusable: true

    background: Rectangle {
        radius: PTheme.controlRadius
        color: root.down || root.open ? PTheme.bg1 : (root.hovered ? PTheme.hover : PTheme.bg2)
        border.color: root.activeFocus && root.enabled ? PTheme.focus : (root.hovered || root.open ? PTheme.lineStrong : PTheme.line)
        border.width: root.activeFocus && root.enabled ? 2 : 1
        opacity: root.enabled ? 1 : 0.5
    }
    contentItem: Item {
        Row {
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            anchors.leftMargin: 7
            spacing: 5
            Text {
                id: prefixText
                visible: root.prefix.length > 0
                text: root.prefix
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontCaption
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                id: valueText
                text: root.displayText
                color: root.accentValue ? PTheme.accent : PTheme.text
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontBody
                font.weight: Font.Medium
                anchors.verticalCenter: parent.verticalCenter
            }
        }
        SvgIcon {
            anchors.right: parent.right
            anchors.rightMargin: 5
            anchors.verticalCenter: parent.verticalCenter
            name: "chevron-down"
            color: root.hovered || root.open ? PTheme.text : PTheme.text2
            width: 12
            height: 12
        }
    }
    onClicked: {
        if (menu.visible) menu.close()
        else menu.open()
    }
    Keys.onPressed: (event) => {
        if (event.key === Qt.Key_Down && root.optionList.length > 0) {
            root.optionSelected(Math.min(root.optionList.length - 1, root.currentIndex + 1))
            event.accepted = true
        } else if (event.key === Qt.Key_Up && root.optionList.length > 0) {
            root.optionSelected(Math.max(0, root.currentIndex - 1))
            event.accepted = true
        }
    }

    Popup {
        id: menu
        parent: root
        x: 0
        y: root.openUpward ? -(root.optionList.length * 27 + 6) : root.height + 4
        width: Math.max(root.width, optColumn.implicitWidth + 20)
        padding: 0
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        background: Rectangle {
            color: PTheme.bg2
            border.color: PTheme.lineStrong
            border.width: 1
            radius: PTheme.controlRadius
        }
        contentItem: Column {
            id: optColumn
            spacing: 1
            Repeater {
                model: root.optionList
                delegate: Rectangle {
                    width: Math.max(menu.width - 8, 120)
                    height: 26
                    radius: 2
                    color: index === root.currentIndex ? PTheme.accentSoft : (optMouse.containsMouse ? PTheme.hover : "transparent")
                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: 8
                        anchors.right: checkIcon.left
                        anchors.rightMargin: 6
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData
                        color: index === root.currentIndex ? PTheme.accent : PTheme.text
                        font.family: PTheme.fontFamily
                        font.pixelSize: PTheme.fontCaption
                        font.weight: index === root.currentIndex ? Font.DemiBold : Font.Normal
                        elide: Text.ElideRight
                    }
                    SvgIcon {
                        id: checkIcon
                        visible: index === root.currentIndex
                        anchors.right: parent.right
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        name: "check"
                        color: PTheme.accent
                        width: 12
                        height: 12
                    }
                    MouseArea {
                        id: optMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: {
                            root.optionSelected(index)
                            menu.close()
                        }
                    }
                }
            }
        }
    }
}
