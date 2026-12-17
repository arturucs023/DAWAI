import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Panel inferior contextual: Mixer compacto tipo puente de medidores (DEMO).
Item {
    id: root
    property var channels: preview.mixerChannels
    property var muted: ({})
    property var soloed: ({})
    property string selectedChannelId: ""

    readonly property int count: Math.max(1, channels.length)
    readonly property real colW: Math.max(54, (flick.width - 8 - (count - 1) * 3) / count)
    readonly property real rowTotal: 8 + count * colW + (count - 1) * 3

    signal notify(string message)
    signal channelSelected(string channelId)
    signal muteToggled(string channelId)
    signal soloToggled(string channelId)

    function dbText(v) { return (v >= 0 ? "+" : "") + v.toFixed(1) }

    Flickable {
        id: flick
        anchors.fill: parent
        contentWidth: Math.max(width, root.rowTotal)
        contentHeight: height
        flickableDirection: Flickable.HorizontalFlick
        interactive: contentWidth > width
        boundsBehavior: Flickable.StopAtBounds
        clip: true

        Row {
            id: colsRow
            x: 4
            y: 0
            height: flick.height
            spacing: 3
            Repeater {
                model: root.channels
                delegate: Item {
                    id: miniCol
                    property var chData: modelData
                    readonly property color tc: PTheme.trackColor(modelData.colorSlot)
                    readonly property bool selected: modelData.id === root.selectedChannelId
                    width: root.colW
                    height: flick.height

                    Rectangle {
                        anchors.fill: parent
                        radius: 2
                        color: selected ? PTheme.bg2 : (modelData.kind === "master" ? PTheme.header : PTheme.bg1)
                        border.width: 1
                        border.color: selected ? PTheme.lineStrong : PTheme.lineSoft
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.channelSelected(miniCol.chData.id)
                    }
                    Rectangle {
                        x: 2; y: 2; width: parent.width - 4; height: 2
                        radius: 1
                        color: miniCol.tc
                    }
                    Text {
                        x: 2; y: 7
                        width: parent.width - 4
                        horizontalAlignment: Text.AlignHCenter
                        text: miniCol.chData.name
                        color: PTheme.text
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    PMeter {
                        x: 4
                        y: 22
                        width: parent.width - 8
                        height: 6
                        orientation: Qt.Horizontal
                        segments: 16
                        minDb: -60
                        maxDb: 0
                        levelDb: miniCol.chData.meterDb
                        holdDb: miniCol.chData.holdDb
                        accessibleName: "Medidor " + miniCol.chData.name + " (DEMO)"
                    }
                    Text {
                        x: 2; y: 30
                        width: parent.width - 4
                        horizontalAlignment: Text.AlignHCenter
                        text: root.dbText(miniFader.value) + " dB"
                        color: PTheme.text2
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        font.features: ({ "tnum": 1 })
                    }
                    PSlider {
                        id: miniFader
                        x: 4
                        y: 44
                        width: parent.width - 8
                        height: 14
                        minimumValue: -60
                        maximumValue: 6
                        defaultValue: 0
                        stepSize: 0.1
                        value: miniCol.chData.volumeDb
                        accessibleName: "Volumen " + miniCol.chData.name + " (DEMO)"
                        onCommitted: (v) => root.notify("Volumen " + miniCol.chData.name + " → " + root.dbText(v) + " dB (DEMO, sin audio)")
                    }
                    Row {
                        x: 3
                        y: 62
                        spacing: 2
                        PToggle {
                            width: Math.max(16, (miniCol.width - 8) / 2)
                            height: 17
                            compact: true
                            text: "M"; tone: "yellow"
                            checked: root.muted[miniCol.chData.id] === true
                            tooltip: "Silenciar " + miniCol.chData.name + " (DEMO)"
                            onClicked: root.muteToggled(miniCol.chData.id)
                        }
                        PToggle {
                            width: Math.max(16, (miniCol.width - 8) / 2)
                            height: 17
                            compact: true
                            text: "S"; tone: "blue"
                            checked: root.soloed[miniCol.chData.id] === true
                            tooltip: "Solo " + miniCol.chData.name + " (DEMO)"
                            onClicked: root.soloToggled(miniCol.chData.id)
                        }
                    }
                }
            }
        }
    }
}
