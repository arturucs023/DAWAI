import QtQuick
import QtQuick.Controls
import Dawai.Studio

TextField {
    id: root
    signal cleared()
    property string placeholder: "Buscar"
    property string accessibleName: placeholder
    implicitHeight: PTheme.controlHSmall
    implicitWidth: 180
    leftPadding: 25
    rightPadding: text.length > 0 ? 22 : 7
    verticalAlignment: TextInput.AlignVCenter
    selectByMouse: true
    color: PTheme.text
    placeholderText: placeholder
    placeholderTextColor: PTheme.text2
    selectionColor: PTheme.accent
    selectedTextColor: PTheme.accentOn
    font.family: PTheme.fontFamily
    font.pixelSize: PTheme.fontCaption
    Accessible.name: accessibleName
    Accessible.focusable: true
    background: Rectangle {
        radius: PTheme.controlRadius
        color: PTheme.bg0
        border.width: root.activeFocus ? 2 : 1
        border.color: root.activeFocus ? PTheme.focus : PTheme.line
    }
    SvgIcon {
        anchors.left: parent.left
        anchors.leftMargin: 7
        anchors.verticalCenter: parent.verticalCenter
        name: "search"
        color: root.activeFocus ? PTheme.text : PTheme.text2
        width: 12
        height: 12
        z: 2
    }
    MouseArea {
        visible: root.text.length > 0
        anchors.right: parent.right
        anchors.rightMargin: 3
        anchors.verticalCenter: parent.verticalCenter
        width: 18
        height: 18
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: {
            root.text = ""
            root.cleared()
            root.forceActiveFocus()
        }
        SvgIcon {
            anchors.centerIn: parent
            name: "x"
            color: parent.containsMouse ? PTheme.text : PTheme.text2
            width: 11
            height: 11
        }
    }
}
