// Barra de estado inferior de 24 px, densa y sin bordes redundantes.
import QtQuick
import QtQuick.Layouts

Rectangle {
    id: root
    property string leftText: ""
    property string rightText: ""
    property color leftColor: Theme.textSecondary
    property color rightColor: Theme.textSecondary

    implicitHeight: Theme.statusBarHeight
    color: Theme.bg1

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: 1
        color: Theme.line
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        spacing: 12
        Text {
            text: root.leftText
            color: root.leftColor
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeMicro
            font.weight: Font.Medium
            font.features: ({ "tnum": 1 })
            elide: Text.ElideRight
            Layout.fillWidth: true
            verticalAlignment: Text.AlignVCenter
        }
        Text {
            text: root.rightText
            color: root.rightColor
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeMicro
            font.features: ({ "tnum": 1 })
            elide: Text.ElideLeft
            horizontalAlignment: Text.AlignRight
            verticalAlignment: Text.AlignVCenter
        }
    }
}
