import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Inspector del panel derecho: pista o clip seleccionado (DEMO). Ediciones
// locales de volumen/pan/M-S sin persistencia; no toca el proyecto.
Item {
    id: root
    property string inspectorMode: "track" // track | clip
    property var tracks: preview.tracks
    property int selectedTrackIndex: 4
    property string selectedClipId: "Melodia:0"
    property var muted: ({})
    property var soloed: ({})

    readonly property var currentTrack: (selectedTrackIndex >= 0 && selectedTrackIndex < tracks.length) ? tracks[selectedTrackIndex] : null
    readonly property color trackColor: currentTrack ? PTheme.trackColor(currentTrack.colorSlot) : PTheme.accent
    readonly property var selectedClip: findClip()
    readonly property var clipTrack: findClipTrack()
    readonly property color clipColor: selectedClip ? PTheme.trackColor(selectedClip.colorSlot) : PTheme.accent
    readonly property var trackChannel: findChannel(currentTrack ? currentTrack.id : "")
    readonly property var trackInserts: trackChannel ? (trackChannel.inserts || []) : []
    readonly property var clipNotes: (selectedClip && selectedClip.notes) ? selectedClip.notes : []

    signal notify(string message)
    signal openDevicesRequested()
    signal openPianoRollRequested()
    signal inspectClipRequested()
    signal muteToggled(string trackId)
    signal soloToggled(string trackId)

    function findClip() {
        for (var ti = 0; ti < tracks.length; ++ti) {
            var clips = tracks[ti].clips || []
            for (var ci = 0; ci < clips.length; ++ci) {
                if (clips[ci].id === selectedClipId) return clips[ci]
            }
        }
        return null
    }
    function findClipTrack() {
        for (var ti = 0; ti < tracks.length; ++ti) {
            var clips = tracks[ti].clips || []
            for (var ci = 0; ci < clips.length; ++ci) {
                if (clips[ci].id === selectedClipId) return tracks[ti]
            }
        }
        return currentTrack
    }
    function findChannel(id) {
        var chs = preview.mixerChannels || []
        for (var i = 0; i < chs.length; ++i) if (chs[i].id === id) return chs[i]
        return null
    }
    function dbText(v) { return (v >= 0 ? "+" : "") + v.toFixed(1) + " dB" }
    function panText(v) {
        if (Math.abs(v) < 0.005) return "C"
        return v < 0 ? "L" + Math.round(-v * 100) : "R" + Math.round(v * 100)
    }
    function pitchName(p) {
        var names = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
        var n = Math.max(0, Math.min(127, p))
        return names[n % 12] + (Math.floor(n / 12) - 1)
    }
    function notesSummary() {
        var list = root.clipNotes
        if (!list || list.length === 0) return "—"
        var lo = 127, hi = 0
        for (var i = 0; i < list.length; ++i) {
            if (list[i].pitch < lo) lo = list[i].pitch
            if (list[i].pitch > hi) hi = list[i].pitch
        }
        return root.pitchName(lo) + " – " + root.pitchName(hi)
    }
    function insertDescription(name) {
        if (name === "EQ") return "Ecualizador"
        if (name === "Compresor") return "Compresor"
        if (name === "Delay") return "Retardo"
        if (name === "Reverb") return "Reverb"
        if (name === "Limiter") return "Limitador"
        return name
    }
    function toggleMute() {
        if (!root.currentTrack) return
        root.muteToggled(root.currentTrack.id)
    }
    function toggleSolo() {
        if (!root.currentTrack) return
        root.soloToggled(root.currentTrack.id)
    }

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: Math.max(height, panelColumn.height)

        Column {
            id: panelColumn
            width: flick.width

            // ================================================= MODO PISTA
            Item {
                visible: root.inspectorMode !== "clip"
                width: parent.width
                height: trackContent.height

                Column {
                    id: trackContent
                    width: parent.width
                    visible: root.currentTrack !== null

                    // Identidad
                    Item {
                        width: parent.width
                        height: 72
                        Rectangle { x: 12; y: 10; width: 3; height: 28; radius: 1.5; color: root.trackColor }
                        Text {
                            x: 22; y: 8
                            width: parent.width - 34
                            text: root.currentTrack ? root.currentTrack.name : ""
                            color: PTheme.text
                            font.family: PTheme.fontFamily
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Row {
                            x: 22; y: 27
                            spacing: 4
                            PBadge { text: root.currentTrack && root.currentTrack.kind === "audio" ? "AUDIO" : "MIDI"; tone: root.currentTrack && root.currentTrack.kind === "audio" ? "green" : "blue"; compact: true }
                            PBadge { visible: root.currentTrack && root.currentTrack.isDemoSupplement === true; text: "AUDIO DEMO"; tone: "yellow"; compact: true }
                        }
                        Text {
                            x: 22; y: 46
                            width: parent.width - 34
                            text: root.currentTrack ? root.currentTrack.instrument : ""
                            color: PTheme.text2
                            font.family: PTheme.fontFamily
                            font.pixelSize: 10
                            elide: Text.ElideRight
                        }
                    }
                    Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

                    // Mezcla
                    Item {
                        width: parent.width
                        height: 128
                        Text { x: 12; y: 8; text: "MEZCLA"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                        Text { x: 12; y: 29; text: "Volumen"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        PSlider {
                            id: volSlider
                            x: 68; y: 24
                            width: parent.width - 68 - 56
                            height: 18
                            minimumValue: -60; maximumValue: 6; defaultValue: 0; stepSize: 0.1
                            value: root.currentTrack ? root.currentTrack.volumeDb : 0
                            accessibleName: "Volumen de pista (DEMO)"
                            onCommitted: (v) => root.notify("Volumen " + (root.currentTrack ? root.currentTrack.name : "") + " → " + root.dbText(v) + " (DEMO, sin cambios reales)")
                        }
                        Text {
                            anchors.right: parent.right; anchors.rightMargin: 12
                            y: 29
                            text: root.dbText(volSlider.value)
                            color: PTheme.text
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            font.features: ({ "tnum": 1 })
                        }
                        Text { x: 12; y: 57; text: "Pan"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        PSlider {
                            id: panSlider
                            x: 68; y: 52
                            width: parent.width - 68 - 56
                            height: 18
                            minimumValue: -1; maximumValue: 1; defaultValue: 0; stepSize: 0.01
                            value: root.currentTrack ? root.currentTrack.pan : 0
                            accessibleName: "Pan de pista (DEMO)"
                            onCommitted: (v) => root.notify("Pan " + (root.currentTrack ? root.currentTrack.name : "") + " → " + root.panText(v) + " (DEMO, sin audio)")
                        }
                        Text {
                            anchors.right: parent.right; anchors.rightMargin: 12
                            y: 57
                            text: root.panText(panSlider.value)
                            color: PTheme.text
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            font.features: ({ "tnum": 1 })
                        }
                        PToggle {
                            x: 68; y: 84
                            width: 24; height: 20
                            text: "M"; tone: "yellow"
                            checked: root.currentTrack && root.muted[root.currentTrack.id] === true
                            tooltip: "Silenciar pista (DEMO)"
                            onClicked: root.toggleMute()
                        }
                        Text { x: 98; y: 87; text: "Mute"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        PToggle {
                            x: 148; y: 84
                            width: 24; height: 20
                            text: "S"; tone: "blue"
                            checked: root.currentTrack && root.soloed[root.currentTrack.id] === true
                            tooltip: "Solo de pista (DEMO)"
                            onClicked: root.toggleSolo()
                        }
                        Text { x: 178; y: 87; text: "Solo"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                    }
                    Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

                    // Instrumento y cadena
                    Item {
                        width: parent.width
                        height: 118
                        Text { x: 12; y: 8; text: "INSTRUMENTO Y CADENA"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                        Text { x: 12; y: 25; text: root.currentTrack ? root.currentTrack.instrument : ""; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 10; font.weight: Font.Medium }
                        Repeater {
                            model: root.trackInserts.slice(0, 2)
                            delegate: Text {
                                x: 12; y: 43 + index * 15
                                text: "· " + modelData + " — " + root.insertDescription(modelData)
                                color: PTheme.text2
                                font.family: PTheme.fontFamily
                                font.pixelSize: 9
                            }
                        }
                        PButton {
                            x: 12; y: 76
                            compact: true
                            variant: "ghost"
                            iconName: "cpu"
                            text: "Abrir Device Rack"
                            tooltip: "Ver la cadena completa en Device Rack (DEMO)"
                            onClicked: root.openDevicesRequested()
                        }
                    }
                    Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

                    // Enrutamiento
                    Item {
                        width: parent.width
                        height: 94
                        Text { x: 12; y: 8; text: "ENRUTAMIENTO"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                        Text { x: 12; y: 26; text: "Salida"; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        Text { x: 84; y: 26; text: "Master"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        Text { x: 12; y: 44; text: "Entrada"; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        Text { x: 84; y: 44; width: parent.width - 96; text: root.currentTrack && root.currentTrack.kind === "audio" ? "Audio estéreo (DEMO)" : "MIDI · Todas las entradas · Canal 1"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight }
                        Text { x: 12; y: 62; text: "Envíos"; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        Text {
                            x: 84; y: 62; width: parent.width - 96
                            text: {
                                var sends = root.trackChannel ? (root.trackChannel.sends || []) : []
                                if (sends.length === 0) return "Sin envíos"
                                var parts = []
                                for (var i = 0; i < sends.length; ++i) parts.push(sends[i].target + " " + sends[i].db.toFixed(1) + " dB")
                                return parts.join(" · ")
                            }
                            color: PTheme.text
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            elide: Text.ElideRight
                        }
                    }
                    Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

                    // Clip seleccionado
                    Item {
                        width: parent.width
                        height: 78
                        Text { x: 12; y: 8; text: "CLIP SELECCIONADO"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                        Text {
                            x: 12; y: 25
                            width: parent.width - 24
                            text: root.selectedClip ? (root.selectedClip.name + " · " + (root.selectedClip.kind === "audio" ? "audio" : "MIDI") + " · compás " + root.selectedClip.startBar) : "Ningún clip seleccionado en Arrangement"
                            color: root.selectedClip ? PTheme.text : PTheme.text2
                            font.family: PTheme.fontFamily
                            font.pixelSize: 10
                            elide: Text.ElideRight
                        }
                        PButton {
                            x: 12; y: 44
                            visible: root.selectedClip !== null
                            compact: true
                            variant: "ghost"
                            iconName: "eye"
                            text: "Inspeccionar clip"
                            onClicked: root.inspectClipRequested()
                        }
                    }
                    Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }
                    Item {
                        width: parent.width
                        height: 58
                        Text {
                            x: 12; y: 8
                            width: parent.width - 24
                            text: "Inspector DEMO: los cambios de volumen, pan y M/S son locales al prototipo; la edición real pasará por el Dispatcher en Fase 3+."
                            color: PTheme.text3
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            wrapMode: Text.WordWrap
                            lineHeight: 1.1
                        }
                    }
                }
                PEmptyState {
                    visible: root.currentTrack === null
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 24, 260)
                    iconName: "sliders-horizontal"
                    title: "Sin pista seleccionada"
                    description: "Selecciona una pista en Arrangement, Channel Rack o Mixer."
                }
            }

            // ================================================= MODO CLIP
            Item {
                visible: root.inspectorMode === "clip"
                width: parent.width
                height: clipContent.height

                Column {
                    id: clipContent
                    width: parent.width

                    Item {
                        width: parent.width
                        height: 68
                        Rectangle { x: 12; y: 10; width: 3; height: 28; radius: 1.5; color: root.clipColor }
                        Text {
                            x: 22; y: 8
                            width: parent.width - 34
                            text: root.selectedClip ? root.selectedClip.name : "Clip"
                            color: PTheme.text
                            font.family: PTheme.fontFamily
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Row {
                            x: 22; y: 27
                            spacing: 4
                            PBadge { text: root.selectedClip && root.selectedClip.kind === "audio" ? "AUDIO" : "MIDI"; tone: root.selectedClip && root.selectedClip.kind === "audio" ? "green" : "blue"; compact: true }
                            PBadge { visible: root.selectedClip && root.selectedClip.isDemoSupplement === true; text: "DEMO"; tone: "yellow"; compact: true }
                            PBadge { text: root.clipTrack ? root.clipTrack.name : "—"; tone: "outline"; compact: true }
                        }
                        Text {
                            x: 22; y: 45
                            width: parent.width - 34
                            text: root.selectedClip ? ("Pista " + (root.selectedClip.trackName || (root.clipTrack ? root.clipTrack.name : "—")) + " · " + (root.clipTrack ? root.clipTrack.instrument : "")) : "Selecciona un clip en Arrangement"
                            color: PTheme.text2
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            elide: Text.ElideRight
                        }
                    }
                    Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

                    Item {
                        width: parent.width
                        height: 92
                        Text { x: 12; y: 8; text: "TIEMPO Y ESTRUCTURA"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                        Text { x: 12; y: 26; text: "Inicio"; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        Text { x: 98; y: 26; text: root.selectedClip ? ("Compás " + root.selectedClip.startBar) : "—"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        Text { x: 12; y: 44; text: "Duración"; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        Text { x: 98; y: 44; text: root.selectedClip ? (root.selectedClip.lengthBars + (root.selectedClip.lengthBars === 1 ? " compás" : " compases")) : "—"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        Text { x: 12; y: 62; text: "Origen"; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        Text { x: 98; y: 62; width: parent.width - 110; text: root.selectedClip ? (root.selectedClip.isDemoSupplement === true ? "Audio sintético DEMO" : "Fixture real phase2_demo") : "—"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight }
                    }
                    Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

                    Item {
                        width: parent.width
                        height: 176
                        visible: root.selectedClip !== null
                        Text { x: 12; y: 8; text: "CONTENIDO"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                        Text { x: 12; y: 25; text: root.selectedClip && root.selectedClip.kind === "audio" ? "Fuente" : "Notas"; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        Text { x: 98; y: 25; text: root.selectedClip ? (root.selectedClip.kind === "audio" ? "Waveform DEMO (sin audio real)" : (root.clipNotes.length + " notas")) : "—"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        Text { visible: root.selectedClip && root.selectedClip.kind !== "audio"; x: 12; y: 42; text: "Rango"; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        Text { visible: root.selectedClip && root.selectedClip.kind !== "audio"; x: 98; y: 42; text: root.notesSummary(); color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        Rectangle {
                            x: 12; y: 62
                            width: parent.width - 24
                            height: 104
                            radius: 3
                            color: PTheme.inset
                            border.width: 1
                            border.color: PTheme.lineSoft
                            clip: true
                            PNotePattern {
                                visible: root.selectedClip && root.selectedClip.kind !== "audio"
                                anchors.fill: parent
                                anchors.margins: 7
                                notes: root.selectedClip ? (root.selectedClip.notes || []) : []
                                totalTicks: root.selectedClip ? (root.selectedClip.lengthTicks || 7680) : 7680
                                sourceTicks: root.selectedClip ? (root.selectedClip.sourceLengthTicks || root.selectedClip.lengthTicks || 7680) : 7680
                                color: Qt.lighter(root.clipColor, 1.2)
                                opacityLevel: 0.92
                            }
                            PWaveform {
                                visible: root.selectedClip && root.selectedClip.kind === "audio"
                                anchors.fill: parent
                                anchors.margins: 7
                                seed: root.selectedClip ? (root.selectedClip.seed || 1.0) : 1.0
                                color: Qt.lighter(root.clipColor, 1.15)
                                fillAlpha: PTheme.waveFillAlpha
                                showCenterLine: false
                            }
                        }
                    }
                    Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

                    Item {
                        width: parent.width
                        height: 92
                        Text { x: 12; y: 8; text: "ACCIONES (DEMO)"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                        PButton {
                            x: 12; y: 26
                            visible: root.selectedClip !== null && root.selectedClip.kind !== "audio"
                            compact: true
                            variant: "accent"
                            iconName: "piano"
                            text: "Abrir en Piano Roll"
                            onClicked: root.openPianoRollRequested()
                        }
                        PButton {
                            x: 12; y: 52
                            compact: true
                            variant: "ghost"
                            iconName: "copy"
                            text: "Duplicar clip"
                            enabled: root.selectedClip !== null
                            onClicked: root.notify("Duplicar clip — acción DEMO sin efecto real")
                        }
                        Text {
                            x: 12; y: 76
                            width: parent.width - 24
                            text: "El prototipo muestra estados; no modifica clips ni proyectos."
                            color: PTheme.text3
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            elide: Text.ElideRight
                        }
                    }
                    Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }
                    Item {
                        width: parent.width
                        height: 54
                        Text {
                            x: 12; y: 8
                            width: parent.width - 24
                            text: "Inspector de clip DEMO. En la app final, las propiedades editables y el editor de audio real se conectarán al Dispatcher."
                            color: PTheme.text3
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            wrapMode: Text.WordWrap
                            lineHeight: 1.1
                        }
                    }
                }
            }
        }
    }
}
