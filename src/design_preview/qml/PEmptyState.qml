import QtQuick
import Dawai.Studio

// Estado vacio reutilizable (paneles sin seleccion, busquedas sin resultados).
Item {
    id: root
    property string iconName: "info"
    property string title: ""
    property string description: ""
    property string actionText: ""
    signal actionClicked()
    implicitWidth: 240
    implicitHeight: emptyCol.implicitHeight

    Column {
        id: emptyCol
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        width: Math.min(parent.width - 24, 300)
        spacing: 6

        Rectangle {
            width: 34
            height: 34
            radius: 17
            color: PTheme.bg2
            border.color: PTheme.line
            border.width: 1
            anchors.horizontalCenter: parent.horizontalCenter
            SvgIcon {
                anchors.centerIn: parent
                name: root.iconName
                color: PTheme.text2
                width: 16
                height: 16
            }
        }
        Text {
            width: parent.width
            text: root.title
            color: PTheme.text
            font.family: PTheme.fontFamily
            font.pixelSize: PTheme.fontBody
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }
        Text {
            visible: root.description.length > 0
            width: parent.width
            text: root.description
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: PTheme.fontCaption
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            lineHeight: 1.25
        }
    }
}
