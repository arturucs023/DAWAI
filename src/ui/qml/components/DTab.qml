// Pestana compacta con indicador de acento (sin bordes innecesarios).
import QtQuick
import QtQuick.Controls

AbstractButton {
    id: root
    property bool selected: false
    property string iconName: ""
    property string meta: "" // texto secundario opcional (contador/estado)

    implicitHeight: 30
    implicitWidth: row.implicitWidth + 20
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.name: text
    Accessible.description: meta
    Accessible.focusable: true
    Accessible.role: Accessible.PageTab

    background: Rectangle {
        color: root.selected ? Theme.panel2 : (root.hovered ? Theme.panel : "transparent")
        radius: 0
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 2
            color: Theme.accent
            visible: root.selected
        }
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 2
            color: Theme.accent
            opacity: 0.7
            visible: root.activeFocus && !root.selected
        }
    }

    contentItem: Item {
        Row {
            id: row
            anchors.centerIn: parent
            spacing: 6
            SvgIcon {
                visible: root.iconName.length > 0
                name: root.iconName
                color: root.selected ? Theme.accent : Theme.textSecondary
                width: 14
                height: 14
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                text: root.text
                color: !root.enabled ? Theme.textDisabled : (root.selected ? Theme.accent : (root.hovered ? Theme.text : Theme.textSecondary))
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeBody
                font.weight: Font.Medium
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                visible: root.meta.length > 0
                text: root.meta
                color: Theme.textSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeMicro
                font.weight: Font.Medium
                font.features: ({ "tnum": 1 })
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
}
