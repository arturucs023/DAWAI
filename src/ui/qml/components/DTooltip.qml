// Tooltip estilizado reutilizable (usa el ToolTip de Qt Quick Controls).
import QtQuick
import QtQuick.Controls

ToolTip {
    id: root
    delay: 400
    padding: 0
    background: Rectangle {
        color: Theme.panel
        border.color: Theme.lineStrong
        border.width: 1
        radius: Theme.radiusControl
        implicitWidth: label.implicitWidth + 14
        implicitHeight: label.implicitHeight + 8
    }
    contentItem: Text {
        id: label
        text: root.text
        color: Theme.text
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeCaption
    }
}
