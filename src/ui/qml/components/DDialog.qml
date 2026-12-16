// Dialogo modal reutilizable con botones y variante destructiva.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: root

    property string title: ""
    property string message: ""
    property string acceptText: "Aceptar"
    property string cancelText: "Cancelar"
    property bool showAccept: true
    property bool showCancel: true
    property bool destructive: false

    signal accepted()
    signal rejected()

    width: 420
    modal: true
    focus: true
    padding: 0
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
    Overlay.modal: Rectangle { color: Theme.overlay }
    background: Rectangle { color: "transparent" }

    contentItem: Rectangle {
        color: Theme.panel
        radius: Theme.radiusPill
        border.color: Theme.lineStrong
        border.width: 1
        implicitWidth: 420
        implicitHeight: layout.implicitHeight + 32

        ColumnLayout {
            id: layout
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 16
            spacing: 10

            Text {
                text: root.title
                color: Theme.text
                font.family: Theme.fontFamily
                font.pixelSize: 14
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            Text {
                visible: root.message.length > 0
                text: root.message
                color: Theme.textSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeBody
                lineHeight: 1.3
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 8
                spacing: 8
                Item { Layout.fillWidth: true }
                DButton {
                    visible: root.showCancel
                    text: root.cancelText
                    variant: "secondary"
                    onClicked: {
                        root.rejected()
                        root.close()
                    }
                }
                DButton {
                    visible: root.showAccept
                    text: root.acceptText
                    variant: root.destructive ? "danger" : "primary"
                    onClicked: {
                        root.accepted()
                        root.close()
                    }
                }
            }
        }
    }
}
