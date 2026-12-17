import QtQuick

// Barra de progreso fina y determinista (sin animacion). value en [0,1].
Item {
    id: root
    property real value: 0
    property color color: PTheme.accent
    property bool indeterminate: false
    implicitWidth: 120
    implicitHeight: 4
    Accessible.role: Accessible.ProgressBar
    Accessible.name: accessibleName.length > 0 ? accessibleName : "Progreso"
    property string accessibleName: ""
    Accessible.description: indeterminate ? "en curso" : Math.round(Math.max(0, Math.min(1, value)) * 100) + "%"
    Accessible.focusable: false

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: PTheme.inset
    }
    Rectangle {
        x: 0
        anchors.verticalCenter: parent.verticalCenter
        height: parent.height
        radius: height / 2
        width: root.indeterminate
               ? Math.max(12, parent.width * 0.28)
               : Math.max(0, Math.min(1, root.value)) * parent.width
        color: root.color
        opacity: root.indeterminate ? 0.55 : 1
    }
}
