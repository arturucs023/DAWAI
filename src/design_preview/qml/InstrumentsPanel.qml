import QtQuick

// Panel inferior contextual: vista compacta de Instrumentos (mini Channel
// Rack) con los 8 canales derivados del fixture. Solo seleccion local.
Item {
    id: root
    property var rows: preview.rackRows
    property int selectedRow: 0
    signal channelSelected(int index)

    readonly property real pad: 8
    readonly property real gap: 6
    readonly property int cols: 4
    readonly property real tileW: Math.max(80, (width - pad * 2 - gap * (cols - 1)) / cols)
    readonly property real tileH: Math.max(34, (height - pad * 2 - gap) / 2)

    Repeater {
        model: root.rows
        delegate: Rectangle {
            id: tile
            property var rowData: modelData
            property int rowIndex: index
            readonly property color tc: PTheme.trackColor(modelData.colorSlot)
            readonly property bool selected: index === root.selectedRow
            readonly property int col: index % root.cols
            readonly property int lin: Math.floor(index / root.cols)
            x: root.pad + col * (root.tileW + root.gap)
            y: root.pad + lin * (root.tileH + root.gap)
            width: root.tileW
            height: root.tileH
            radius: 3
            color: selected ? PTheme.bg2 : PTheme.bg1
            border.width: selected ? 2 : 1
            border.color: selected ? tc : PTheme.lineSoft
            opacity: rowData.mute === true ? 0.55 : 1

            Rectangle {
                x: 1; y: 1
                width: 3; height: parent.height - 2
                radius: 1.5
                color: tile.tc
            }
            Text {
                x: 10; y: 4
                width: parent.width - 18
                text: tile.rowData.name
                color: PTheme.text
                font.family: PTheme.fontFamily
                font.pixelSize: 10
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Text {
                x: 10; y: 17
                width: parent.width - 18
                visible: tile.height >= 46
                text: tile.rowData.instrument
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                elide: Text.ElideRight
            }
            Item {
                id: stepsStrip
                x: 10
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 6
                width: parent.width - 20
                height: 7
                readonly property real cellW: Math.max(1.5, (width - 31) / 32)
                Repeater {
                    model: 32
                    delegate: Rectangle {
                        property int velocity: (tile.rowData.steps && tile.rowData.steps[index]) ? tile.rowData.steps[index] : 0
                        readonly property bool active: velocity > 0
                        x: index * (stepsStrip.cellW + 1)
                        width: stepsStrip.cellW
                        height: 7
                        radius: 1
                        color: active ? tile.tc : PTheme.inset
                        opacity: active ? (0.55 + 0.45 * Math.max(0, Math.min(1, velocity / 127))) : 0.9
                    }
                }
            }
            MouseArea {
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.channelSelected(tile.rowIndex)
            }
        }
    }
}
