// SplitView con asa discreta (linea + pill) para paneles redimensionables.
import QtQuick
import QtQuick.Controls

SplitView {
    id: root
    handle: Rectangle {
        implicitWidth: 1
        implicitHeight: 1
        color: SplitHandle.pressed ? Theme.accent : (SplitHandle.hovered ? Theme.lineStrong : Theme.line)
        Rectangle {
            anchors.centerIn: parent
            width: root.orientation === Qt.Horizontal ? 3 : 18
            height: root.orientation === Qt.Horizontal ? 18 : 3
            radius: 1.5
            color: SplitHandle.pressed ? Theme.accent : (SplitHandle.hovered ? Theme.lineStrong : Theme.line)
            opacity: SplitHandle.hovered || SplitHandle.pressed ? 1.0 : 0.0
            Behavior on opacity { NumberAnimation { duration: Theme.motionHover } }
        }
    }
}
