// Panel/superficie elevada con cabecera opcional. Los hijos se declaran dentro
// (van al area de contenido) o se usa como contenedor con `contentData`.
import QtQuick
import QtQuick.Layouts

Rectangle {
    id: root
    default property alias contentData: body.data
    property string title: ""
    property string subtitle: ""
    property alias bodyItem: body
    property int padding: Theme.space3
    property bool elevated: true

    color: Theme.panel
    radius: Theme.radiusCard
    border.color: Theme.line
    border.width: 1
    implicitWidth: 240
    implicitHeight: inner.implicitHeight + padding * 2

    ColumnLayout {
        id: inner
        anchors.fill: parent
        anchors.margins: root.padding
        spacing: Theme.space2

        Text {
            visible: root.title.length > 0
            text: root.title
            color: Theme.text
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeTitle
            font.weight: Font.DemiBold
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        Text {
            visible: root.subtitle.length > 0
            text: root.subtitle
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeCaption
            elide: Text.ElideRight
            Layout.fillWidth: true
        }

        Item {
            id: body
            Layout.fillWidth: true
            Layout.fillHeight: true
            implicitHeight: childrenRect.height
            implicitWidth: 100
        }
    }
}
