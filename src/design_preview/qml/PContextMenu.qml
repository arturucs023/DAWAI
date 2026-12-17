import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Menu contextual reutilizable del prototipo. items: [{ label, icon, shortcut,
// action, separatorBefore, danger, disabled, checked }]. No ejecuta comandos
// reales: emite triggered(action) para que la vista muestre el aviso DEMO.
Popup {
    id: menu
    property var items: []
    signal triggered(string action)
    width: 214
    padding: 0
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
    background: Rectangle {
        color: PTheme.bg2
        border.color: PTheme.lineStrong
        border.width: 1
        radius: PTheme.panelRadius
    }
    contentItem: Column {
        width: menu.width - 2
        Repeater {
            model: menu.items
            delegate: Column {
                width: parent.width
                Rectangle {
                    visible: modelData.separatorBefore === true
                    width: parent.width
                    height: visible ? 7 : 0
                    color: "transparent"
                    Rectangle {
                        anchors.centerIn: parent
                        width: parent.width - 12
                        height: 1
                        color: PTheme.lineSoft
                    }
                }
                Rectangle {
                    id: itemRow
                    width: parent.width
                    height: 26
                    radius: 2
                    color: modelData.danger === true
                           ? (itemMouse.containsMouse ? PTheme.alpha(PTheme.red, 0.16) : "transparent")
                           : (itemMouse.containsMouse ? PTheme.hover : "transparent")
                    opacity: modelData.disabled === true ? 0.42 : 1
                    Row {
                        anchors.left: parent.left
                        anchors.leftMargin: 8
                        anchors.right: parent.right
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 8
                        SvgIcon {
                            visible: (modelData.icon || "").length > 0
                            anchors.verticalCenter: parent.verticalCenter
                            name: modelData.icon || ""
                            color: modelData.danger === true ? PTheme.red : PTheme.text2
                            width: 13
                            height: 13
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width - 13 - 8 - shortcutText.width - 8
                            text: modelData.label || ""
                            color: modelData.danger === true ? PTheme.red : PTheme.text
                            font.family: PTheme.fontFamily
                            font.pixelSize: PTheme.fontCaption
                            elide: Text.ElideRight
                        }
                        Text {
                            id: shortcutText
                            anchors.verticalCenter: parent.verticalCenter
                            visible: text.length > 0
                            text: modelData.shortcut || ""
                            color: PTheme.text2
                            font.family: PTheme.fontFamily
                            font.pixelSize: PTheme.fontMicro
                        }
                    }
                    SvgIcon {
                        visible: modelData.checked === true
                        anchors.right: parent.right
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        name: "check"
                        color: PTheme.accent
                        width: 12
                        height: 12
                    }
                    MouseArea {
                        id: itemMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: modelData.disabled !== true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            menu.close()
                            menu.triggered(modelData.action || "")
                        }
                    }
                }
            }
        }
        Item { width: 1; height: 4 }
    }
    function openAt(list, px, py) {
        items = list || []
        var maxX = menu.parent && menu.parent.width ? Math.max(4, menu.parent.width - width - 4) : px
        var maxY = menu.parent && menu.parent.height ? Math.max(4, menu.parent.height - Math.min(height, 360) - 4) : py
        x = Math.max(4, Math.min(px, maxX))
        y = Math.max(4, Math.min(py, maxY))
        open()
    }
}
