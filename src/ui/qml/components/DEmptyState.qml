// Estado vacio honesto: icono Lucide, titulo, explicacion y accion opcional.
import QtQuick
import QtQuick.Layouts

Item {
    id: root
    property string iconName: "info"
    property string title: ""
    property string description: ""
    property string actionText: ""
    property string actionIcon: ""
    signal actionClicked()

    implicitWidth: 240
    implicitHeight: column.implicitHeight
    Accessible.name: title
    Accessible.description: description

    ColumnLayout {
        id: column
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.space2

        SvgIcon {
            name: root.iconName
            color: Theme.textSecondary
            Layout.preferredWidth: 22
            Layout.preferredHeight: 22
            Layout.alignment: Qt.AlignHCenter
            opacity: 0.8
        }
        Text {
            visible: root.title.length > 0
            text: root.title
            color: Theme.text
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeBody
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        Text {
            visible: root.description.length > 0
            text: root.description
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeCaption
            lineHeight: 1.25
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        DButton {
            visible: root.actionText.length > 0
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Theme.space1
            text: root.actionText
            iconName: root.actionIcon
            variant: "secondary"
            compact: true
            onClicked: root.actionClicked()
        }
    }
}
