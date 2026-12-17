import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Panel inferior contextual: editor de clips (DEMO). Muestra propiedades del
// clip seleccionado y una previsualizacion (notas MIDI o waveform DEMO).
Item {
    id: root
    property var clip: ({})
    property var track: ({})
    readonly property bool hasClip: clip && clip.id !== undefined && clip.id !== ""
    readonly property color tc: hasClip ? PTheme.trackColor(clip.colorSlot !== undefined ? clip.colorSlot : 0) : PTheme.accent
    readonly property bool isAudio: hasClip && clip.kind === "audio"
    readonly property int noteCount: hasClip && clip.notes ? clip.notes.length : 0

    signal notify(string message)
    signal openPianoRollRequested()

    PEmptyState {
        visible: !root.hasClip
        anchors.centerIn: parent
        width: Math.min(parent.width - 40, 320)
        iconName: "scissors"
        title: "Ningún clip seleccionado"
        description: "Selecciona un clip en Arrangement para ver sus propiedades y su vista previa."
    }

    Item {
        visible: root.hasClip
        anchors.fill: parent

        // --- Propiedades (izquierda)
        Rectangle { x: 10; y: 8; width: 3; height: 14; radius: 1.5; color: root.tc }
        Text {
            x: 19; y: 6
            width: 128
            text: root.hasClip ? root.clip.name : ""
            color: PTheme.text
            font.family: PTheme.fontFamily
            font.pixelSize: PTheme.fontBody
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }
        PBadge {
            anchors.left: parent.left; anchors.leftMargin: 152; y: 8
            text: root.isAudio ? "AUDIO" : "MIDI"
            tone: root.isAudio ? "green" : "blue"
            compact: true
        }
        Text {
            x: 12; y: 25
            width: 200
            text: "Pista: " + (root.clip.trackName || (root.track ? root.track.name : "—")) + " · " + (root.clip.isDemoSupplement === true ? "audio DEMO" : "fixture real")
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            elide: Text.ElideRight
        }
        Column {
            id: propsCol
            x: 12
            y: 42
            width: 200
            spacing: 3
            readonly property var rows: [
                { k: "Inicio", v: "Compás " + (root.clip.startBar || 1) },
                { k: "Duración", v: (root.clip.lengthBars || 1) + (root.clip.lengthBars === 1 ? " compás" : " compases") },
                { k: root.isAudio ? "Contenido" : "Notas", v: root.isAudio ? "Waveform DEMO" : (root.noteCount + " notas MIDI") },
                { k: "Origen", v: root.clip.isDemoSupplement === true ? "Audio sintético DEMO" : "Fixture fase2_demo.daw.json" }
            ]
            Repeater {
                model: propsCol.rows
                delegate: Item {
                    width: propsCol.width
                    height: 14
                    Text { anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; width: 62; text: modelData.k; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                    Text { anchors.left: parent.left; anchors.leftMargin: 64; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; text: modelData.v; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight }
                }
            }
        }
        PButton {
            x: 12
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 8
            compact: true
            variant: root.isAudio ? "ghost" : "accent"
            iconName: root.isAudio ? "sliders-horizontal" : "piano"
            text: root.isAudio ? "Ajustar audio (DEMO)" : "Abrir en Piano Roll"
            tooltip: root.isAudio ? "Los clips de audio son datos DEMO; sin edición real en el prototipo" : "Abrir el clip MIDI en la vista Piano Roll"
            onClicked: {
                if (root.isAudio) root.notify("Ajustar clip de audio — acción DEMO sin efecto real")
                else root.openPianoRollRequested()
            }
        }

        // --- Vista previa (derecha)
        Rectangle {
            x: 222
            y: 8
            width: parent.width - x - 10
            height: parent.height - 16
            radius: 3
            color: PTheme.inset
            border.width: 1
            border.color: PTheme.lineSoft
            clip: true
            PNotePattern {
                visible: root.hasClip && !root.isAudio
                anchors.fill: parent
                anchors.margins: 8
                notes: root.clip.notes || []
                totalTicks: root.clip.lengthTicks || 7680
                sourceTicks: root.clip.sourceLengthTicks || root.clip.lengthTicks || 7680
                color: Qt.lighter(root.tc, 1.2)
                opacityLevel: 0.92
            }
            PWaveform {
                visible: root.hasClip && root.isAudio
                anchors.fill: parent
                anchors.margins: 8
                seed: root.clip.seed || 1.0
                color: Qt.lighter(root.tc, 1.15)
                fillAlpha: PTheme.waveFillAlpha
                showCenterLine: false
            }
            Text {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 5
                text: root.isAudio ? "Waveform DEMO · sin audio" : "Vista previa MIDI · fixture real"
                color: PTheme.text3
                font.family: PTheme.fontFamily
                font.pixelSize: 9
            }
        }
    }
}
