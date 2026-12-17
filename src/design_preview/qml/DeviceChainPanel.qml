import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Panel inferior contextual: cadena de dispositivos compacta de la pista
// seleccionada. Reutiliza el mismo modelo de cadena que DeviceRackView.
Item {
    id: root
    property var tracks: preview.tracks
    property int selectedTrackIndex: 4
    property int selectedDeviceIndex: 0
    property var chain: []

    readonly property var currentTrack: (selectedTrackIndex >= 0 && selectedTrackIndex < tracks.length) ? tracks[selectedTrackIndex] : null
    readonly property int trackColorSlot: currentTrack ? currentTrack.colorSlot : 0

    signal notify(string message)

    function kindIcon(kind) {
        if (kind === "polySynth") return "piano"
        if (kind === "bassSynth") return "audio-lines"
        if (kind === "drumMachine") return "layout-grid"
        if (kind === "sampler") return "audio-waveform"
        if (kind === "eq") return "sliders-horizontal"
        if (kind === "comp") return "activity"
        if (kind === "limiter") return "shield"
        if (kind === "delay") return "timer"
        if (kind === "reverb") return "sparkles"
        return "cpu"
    }
    function deviceColor(dev) {
        if (!dev) return PTheme.accent
        var k = dev.kind
        if (k === "polySynth" || k === "bassSynth" || k === "drumMachine" || k === "sampler") return PTheme.trackColor(root.trackColorSlot)
        if (k === "eq") return PTheme.green
        if (k === "comp") return PTheme.yellow
        if (k === "delay") return PTheme.blue
        if (k === "reverb") return PTheme.trackColor(2)
        return PTheme.accent
    }
    function insertsForTrack(trackId) {
        var chs = preview.mixerChannels || []
        for (var i = 0; i < chs.length; ++i) if (chs[i].id === trackId) return chs[i].inserts || []
        return []
    }
    function buildChain() {
        var tr = root.currentTrack
        if (!tr) return []
        var list = []
        var tid = tr.id
        var insName = "Instrumento"
        var insKind = "polySynth"
        if (tid === "Bateria") { insName = "Drum Machine"; insKind = "drumMachine" }
        else if (tid === "Bajo") { insName = "Bass Synth"; insKind = "bassSynth" }
        else if (tid === "Percusion" || tid === "Voz guia") { insName = tr.instrument; insKind = "sampler" }
        else if (tr.kind === "audio") { insName = "Reproductor de audio"; insKind = "sampler" }
        else { insName = "Poly Synth"; insKind = "polySynth" }
        list.push({ name: insName, kind: insKind, type: "Instrumento" })
        var ins = insertsForTrack(tid)
        for (var i = 0; i < ins.length; ++i) {
            var raw = ins[i]
            var kd = "eq"
            var nm = raw
            if (raw === "EQ") { kd = "eq"; nm = "EQ de canal" }
            else if (raw === "Compresor") { kd = "comp" }
            else if (raw === "Delay") { kd = "delay" }
            else if (raw === "Reverb") { kd = "reverb" }
            else if (raw === "Limiter") { kd = "limiter" }
            list.push({ name: nm, kind: kd, type: "Efecto" })
        }
        return list
    }
    Component.onCompleted: chain = buildChain()
    onSelectedTrackIndexChanged: { chain = buildChain(); selectedDeviceIndex = 0 }
    onTracksChanged: chain = buildChain()

    Rectangle {
        anchors.fill: parent
        color: PTheme.bg0
        Flickable {
            id: flick
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.margins: 8
            contentWidth: Math.max(width, tilesRow.width)
            contentHeight: height
            flickableDirection: Flickable.HorizontalFlick
            interactive: contentWidth > width
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            Row {
                id: tilesRow
                y: Math.max(0, Math.round((flick.height - height) / 2))
                height: Math.min(88, flick.height)
                spacing: 6
                Repeater {
                    model: root.chain
                    delegate: Rectangle {
                        id: tile
                        readonly property color dc: root.deviceColor(modelData)
                        readonly property bool selected: index === root.selectedDeviceIndex
                        width: 138
                        height: tilesRow.height
                        radius: 3
                        color: selected ? PTheme.bg2 : PTheme.bg1
                        border.width: selected ? 2 : 1
                        border.color: selected ? tile.dc : PTheme.lineSoft
                        Rectangle { x: 1; y: 1; width: 3; height: parent.height - 2; radius: 1.5; color: tile.dc }
                        Rectangle {
                            x: 10; y: 8
                            width: 20; height: 20; radius: 3
                            color: Qt.rgba(tile.dc.r, tile.dc.g, tile.dc.b, 0.16)
                            SvgIcon { anchors.centerIn: parent; name: root.kindIcon(modelData.kind); color: tile.dc; width: 12; height: 12 }
                        }
                        Text {
                            x: 36; y: 8
                            width: parent.width - 44
                            text: modelData.name
                            color: PTheme.text
                            font.family: PTheme.fontFamily
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Text {
                            x: 36; y: 23
                            width: parent.width - 44
                            text: modelData.type
                            color: PTheme.text2
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                        }
                        Text {
                            x: 36; y: 37
                            width: parent.width - 44
                            text: modelData.type === "Instrumento" ? "Fuente de sonido · sin audio" : "Efecto de inserción · DEMO"
                            color: PTheme.text3
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            elide: Text.ElideRight
                        }
                        Text {
                            x: 10; anchors.bottom: parent.bottom; anchors.bottomMargin: 7
                            width: parent.width - 20
                            text: "Abrir editor · doble clic"
                            color: PTheme.text3
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            elide: Text.ElideRight
                        }
                        MouseArea {
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                root.selectedDeviceIndex = index
                                root.notify("Dispositivo seleccionado: " + modelData.name + " (DEMO)")
                            }
                            onDoubleClicked: root.notify("Abrir editor de " + modelData.name + " — DEMO")
                        }
                    }
                }
                // Conector visual al final
                Item {
                    width: 24
                    height: tilesRow.height
                    visible: root.chain.length > 0
                    SvgIcon { anchors.centerIn: parent; name: "chevron-right"; color: PTheme.text3; width: 12; height: 12 }
                }
            }
        }
    }
}
