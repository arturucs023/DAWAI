// Notificacion efimera. El componente solo presenta los datos; el ciclo de
// vida (ttl, cola, descarte) lo gestiona ToastModel/AppController.
import QtQuick
import QtQuick.Layouts

Rectangle {
    id: root
    property string message: ""
    property string severity: "info" // info | success | warning | error
    property string code: ""
    readonly property color accentColor: Theme.severityColor(severity)

    implicitWidth: 340
    implicitHeight: content.implicitHeight + 14
    radius: Theme.radiusCard
    color: Theme.panel
    border.color: Theme.line
    border.width: 1
    Accessible.name: message
    Accessible.description: severity + (code.length > 0 ? " " + code : "")

    Rectangle {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.leftMargin: 0
        width: 3
        radius: 1.5
        color: root.accentColor
    }

    RowLayout {
        id: content
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: 12
        anchors.rightMargin: 10
        anchors.verticalCenter: parent.verticalCenter
        spacing: 8

        Text {
            text: root.message
            color: Theme.text
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeCaption
            lineHeight: 1.2
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        Text {
            visible: root.code.length > 0
            text: root.code
            color: root.accentColor
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeMicro
            font.weight: Font.DemiBold
            font.features: ({ "tnum": 1 })
            Layout.alignment: Qt.AlignTop
        }
    }
}
