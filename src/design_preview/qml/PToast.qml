import QtQuick
import Dawai.Studio

// Aviso transitorio del prototipo (acciones DEMO). Fondo solido, sin blur.
Item {
    id: root
    property string message: ""
    property bool showing: false
    opacity: showing ? 1 : 0
    visible: opacity > 0
    width: toastBg.width
    height: toastBg.height
    Behavior on opacity { NumberAnimation { duration: 110 } }

    function show(text) {
        message = text
        showing = true
        hideTimer.restart()
    }
    Timer {
        id: hideTimer
        interval: 2400
        onTriggered: root.showing = false
    }
    Rectangle {
        id: toastBg
        width: contentRow.implicitWidth + 26
        height: 30
        radius: PTheme.controlRadius
        color: PTheme.bg2
        border.color: PTheme.lineStrong
        border.width: 1
        Row {
            id: contentRow
            anchors.centerIn: parent
            spacing: 7
            SvgIcon {
                anchors.verticalCenter: parent.verticalCenter
                name: "info"
                color: PTheme.accent
                width: 13
                height: 13
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.message
                color: PTheme.text
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontCaption
            }
        }
    }
    Accessible.role: Accessible.AlertMessage
    Accessible.name: showing ? message : ""
}
