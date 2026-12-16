// Capa de toasts apilados en la esquina superior derecha. Se enlaza a un
// QAbstractItemModel (ToastModel) con roles message, severity, code.
import QtQuick
import QtQuick.Controls

Item {
    id: root
    property var sourceModel: null
    property int maxWidth: 360

    visible: list.count > 0
    implicitWidth: maxWidth
    implicitHeight: list.contentHeight

    ListView {
        id: list
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        spacing: 6
        interactive: false
        clip: false
        model: root.sourceModel
        add: Transition {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionToast }
            NumberAnimation { property: "y"; from: -8; to: 0; duration: Theme.motionToast; easing.type: Easing.OutCubic }
        }
        remove: Transition {
            NumberAnimation { property: "opacity"; to: 0; duration: Theme.motionToast }
        }
        delegate: DToast {
            width: Math.min(root.maxWidth, Math.max(240, list.width))
            message: model.message !== undefined ? model.message : ""
            severity: model.severity !== undefined ? model.severity : "info"
            code: model.code !== undefined ? model.code : ""
        }
    }
}
