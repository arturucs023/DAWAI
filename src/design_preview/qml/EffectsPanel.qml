import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Panel inferior contextual: efectos / inserts de la pista seleccionada (DEMO).
Item {
    id: root
    property var tracks: preview.tracks
    property int selectedTrackIndex: 4
    property var bypassMap: ({})
    readonly property var currentTrack: (selectedTrackIndex >= 0 && selectedTrackIndex < tracks.length) ? tracks[selectedTrackIndex] : null
    readonly property string currentTrackId: currentTrack ? currentTrack.id : ""
    readonly property var inserts: insertsFor(currentTrackId)
    readonly property color tc: currentTrack ? PTheme.trackColor(currentTrack.colorSlot) : PTheme.accent

    signal notify(string message)
    signal openDevicesRequested()

    function insertsFor(trackId) {
        var chs = preview.mixerChannels || []
        for (var i = 0; i < chs.length; ++i) if (chs[i].id === trackId) return chs[i].inserts || []
        return []
    }
    function describeEffect(name) {
        if (name === "EQ") return "Ecualizador · 4 bandas"
        if (name === "Compresor") return "Dinámica · umbral −18 dB · ratio 3:1"
        if (name === "Delay") return "Retardo · 1/8 · feedback 38%"
        if (name === "Reverb") return "Reverb · sala media · mezcla 28%"
        if (name === "Limiter") return "Limitador · techo −1.0 dB"
        return "Efecto de inserción"
    }
    function toggleBypass(name) {
        var next = {}
        for (var k in bypassMap) next[k] = bypassMap[k]
        next[name] = !(bypassMap[name] === true)
        bypassMap = next
        root.notify((next[name] ? "Bypass activado: " : "Bypass desactivado: ") + name + " (DEMO, sin audio)")
    }

    Item {
        anchors.fill: parent

        // Resumen de pista
        Rectangle { x: 10; y: 9; width: 3; height: 14; radius: 1.5; color: root.tc }
        Text {
            x: 19; y: 8
            text: root.currentTrack ? root.currentTrack.name : "Sin pista"
            color: PTheme.text
            font.family: PTheme.fontFamily
            font.pixelSize: PTheme.fontBody
            font.weight: Font.DemiBold
        }
        Text {
            x: 12; y: 28
            text: root.currentTrack ? root.currentTrack.instrument + "  ·  cadena de inserts" : ""
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
        }
        PButton {
            x: 12
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 8
            compact: true
            variant: "ghost"
            iconName: "cpu"
            text: "Abrir Device Rack"
            tooltip: "Abrir la cadena completa en la vista Device Rack"
            onClicked: root.openDevicesRequested()
        }
        // Lista de efectos
        Item {
            x: 244
            y: 6
            width: parent.width - x - 10
            height: parent.height - 12
            Text {
                x: 2; y: 0
                text: "EFECTOS (" + root.inserts.length + ")"
                color: PTheme.text3
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                font.weight: Font.DemiBold
                font.letterSpacing: 0.6
            }
            Column {
                id: fxCol
                x: 0
                y: 15
                width: parent.width
                spacing: 4
                Repeater {
                    model: root.inserts
                    delegate: Rectangle {
                        readonly property bool bypassed: root.bypassMap[modelData] === true
                        width: fxCol.width
                        height: 26
                        radius: 3
                        color: PTheme.bg1
                        border.width: 1
                        border.color: PTheme.lineSoft
                        opacity: bypassed ? 0.55 : 1
                        Rectangle { x: 7; anchors.verticalCenter: parent.verticalCenter; width: 5; height: 5; radius: 2.5; color: root.tc }
                        Text {
                            x: 19; anchors.verticalCenter: parent.verticalCenter
                            width: 118
                            text: modelData
                            color: PTheme.text
                            font.family: PTheme.fontFamily
                            font.pixelSize: 10
                            font.weight: Font.Medium
                            elide: Text.ElideRight
                        }
                        Text {
                            x: 141; anchors.verticalCenter: parent.verticalCenter
                            width: parent.width - x - 122
                            text: root.describeEffect(modelData) + (bypassed ? "  ·  BYPASS" : "")
                            color: PTheme.text2
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            elide: Text.ElideRight
                        }
                        PToggle {
                            anchors.right: parent.right
                            anchors.rightMargin: 4
                            anchors.verticalCenter: parent.verticalCenter
                            text: "B"; compact: true; tone: "yellow"
                            checked: bypassed
                            tooltip: "Bypass de " + modelData + " (DEMO)"
                            onClicked: root.toggleBypass(modelData)
                        }
                    }
                }
            }
            Text {
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                text: root.inserts.length === 0 ? "Esta pista no tiene efectos de inserción." : "Doble clic en un efecto del Mixer abre su editor (DEMO); el orden de inserts es fijo en el prototipo."
                color: PTheme.text3
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                elide: Text.ElideRight
                width: parent.width
            }
        }
    }
}
