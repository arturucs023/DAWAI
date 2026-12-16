// Encabezado de seccion compacto: titulo en mayusculas + metadato opcional.
import QtQuick
import QtQuick.Layouts

Item {
    id: root
    property string text: ""
    property string meta: ""
    property bool uppercase: true
    property color titleColor: Theme.textSecondary
    implicitHeight: 18
    implicitWidth: row.implicitWidth

    RowLayout {
        id: row
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        spacing: 8
        Text {
            text: root.uppercase ? root.text.toUpperCase() : root.text
            color: root.titleColor
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeMicro
            font.weight: Font.DemiBold
            font.letterSpacing: root.uppercase ? 1.0 : 0.2
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        Text {
            visible: root.meta.length > 0
            text: root.meta
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeMicro
            font.weight: Font.Medium
            font.features: ({ "tnum": 1 })
        }
    }
}
