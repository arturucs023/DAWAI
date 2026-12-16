// Campo de busqueda compacto con icono Lucide y boton de limpiar.
// No filtra por si mismo: emite accepted(text) y cleared() para que el
// consumidor consulte al controlador/dispatcher correspondiente.
import QtQuick
import QtQuick.Controls

TextField {
    id: root
    signal cleared()

    property string placeholder: "Buscar"
    property string accessibleName: placeholder
    property alias fieldText: root.text

    implicitHeight: Theme.controlHeight
    implicitWidth: 200
    leftPadding: 28
    rightPadding: text.length > 0 ? 26 : 8
    verticalAlignment: TextInput.AlignVCenter
    selectByMouse: true
    color: Theme.text
    placeholderText: placeholder
    placeholderTextColor: Theme.textSecondary
    selectionColor: Theme.accent
    selectedTextColor: Theme.bg0
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSizeBody
    Accessible.name: accessibleName
    Accessible.description: placeholderText
    Accessible.focusable: true

    background: Rectangle {
        radius: Theme.radiusControl
        color: Theme.bg0
        border.width: root.activeFocus ? 2 : 1
        border.color: root.activeFocus ? Theme.accent : Theme.lineStrong
    }

    SvgIcon {
        anchors.left: parent.left
        anchors.leftMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        name: "search"
        color: root.activeFocus ? Theme.text : Theme.textSecondary
        width: 14
        height: 14
        z: 2
    }

    DIconButton {
        visible: root.text.length > 0
        anchors.right: parent.right
        anchors.rightMargin: 2
        anchors.verticalCenter: parent.verticalCenter
        iconName: "x"
        iconSize: 12
        buttonSize: 22
        variant: "ghost"
        tooltip: "Limpiar busqueda"
        accessibleName: "Limpiar busqueda"
        onClicked: {
            root.text = ""
            root.cleared()
            root.forceActiveFocus()
        }
        z: 2
    }
}
