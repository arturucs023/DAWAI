// DAWAI Studio - Shell de validación de la Fase 2 (puente C++/QML).
// NO es una vista definitiva de producto: Arrangement, Piano Roll, Mixer,
// Channel Rack y AI Producer se diseñan en la Fase 2A y se implementan desde
// la Fase 3. Todos los datos y acciones de esta pantalla son reales y pasan
// por DispatcherClient (salvo las etiquetas de estado del propio puente).
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: window
    objectName: "phaseTwoShell"
    visible: true
    width: 1280
    height: 760
    minimumWidth: 1100
    minimumHeight: 640
    title: "DAWAI Studio"
    color: Theme.bg0

    property string appName: "DAWAI Studio"
    property string appVersion: "0.1.0"
    property string qtVersion: ""
    property string buildQtVersion: ""
    property string buildArch: ""

    function bridgeStateLabel() {
        if (!app || !app.client) return "sin puente"
        if (app.connectedMode) return app.client.connectionStateLabel
        if (app.client.closing) return "cerrando"
        if (app.client.ready) return "listo"
        return "iniciando"
    }
    function pitchName(p) {
        var names = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
        var n = Math.max(0, Math.min(127, p))
        return names[n % 12] + (Math.floor(n / 12) - 1)
    }
    function clipKindLabel(kind) { return kind === "midi" ? "MIDI" : "AUDIO" }
    function dbText(db) { return db <= -99 ? "-inf dB" : db.toFixed(1) + " dB" }

    Rectangle {
        id: topBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: Theme.topBarHeight
        color: Theme.panel

        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: Theme.line }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            spacing: 12

            // Marca + fase
            RowLayout {
                spacing: 8
                Rectangle {
                    width: 24; height: 24; radius: 5; color: Theme.accent
                    Text { anchors.centerIn: parent; text: "D"; color: Theme.bg0; font.family: Theme.fontFamily; font.pixelSize: 15; font.weight: Font.Bold }
                }
                Column {
                    spacing: 0
                    Text { text: "DAWAI"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: 14; font.weight: Font.Bold; font.letterSpacing: 1.0 }
                    Text { text: "STUDIO · AI-NATIVE DAW"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: 8; font.weight: Font.DemiBold; font.letterSpacing: 0.8 }
                }
                Rectangle {
                    Layout.leftMargin: 4
                    radius: Theme.radiusControl
                    color: Theme.accentMuted
                    border.color: Theme.accent
                    border.width: 1
                    implicitWidth: phaseBadge.implicitWidth + 12
                    implicitHeight: 20
                    Text { id: phaseBadge; anchors.centerIn: parent; text: "FASE 2 · PUENTE C++/QML"; color: Theme.accent; font.family: Theme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                }
            }

            Rectangle { width: 1; height: 22; color: Theme.line }

            // Transporte real (transport.play / transport.stop via dispatcher)
            RowLayout {
                spacing: 6
                DIconButton {
                    iconName: app.transport.playing ? "pause" : "play"
                    variant: "primary"
                    buttonSize: 28
                    iconSize: 15
                    enabled: app.client.ready && !app.client.closing
                    tooltip: app.transport.playing ? "Detener (transport.stop)" : "Reproducir (transport.play)"
                    accessibleName: app.transport.playing ? "Detener reproduccion" : "Reproducir"
                    onClicked: {
                        if (app.transport.playing) app.transport.stop()
                        else app.transport.play()
                    }
                }
                DIconButton {
                    iconName: "square"
                    variant: "secondary"
                    buttonSize: 28
                    iconSize: 13
                    enabled: app.client.ready && !app.client.closing
                    tooltip: "Detener (transport.stop)"
                    accessibleName: "Detener"
                    onClicked: app.transport.stop()
                }
                Column {
                    Layout.leftMargin: 4
                    spacing: 1
                    Text {
                        text: "TICK " + app.transport.positionTicks
                        color: app.transport.playing ? Theme.green : Theme.text
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeNumeric
                        font.weight: Font.DemiBold
                        font.features: ({ "tnum": 1 })
                    }
                    Text {
                        text: app.transport.tempoBpm.toFixed(1) + " BPM"
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        font.weight: Font.Medium
                        font.features: ({ "tnum": 1 })
                    }
                }
            }

            Rectangle { width: 1; height: 22; color: Theme.line }

            // Medidor de salida real (MeterBridge desde atomicos del WasapiEngine)
            RowLayout {
                spacing: 6
                DMeter {
                    id: outputMeter
                    orientation: Qt.Horizontal
                    implicitWidth: 84
                    Layout.preferredWidth: 84
                    Layout.preferredHeight: 8
                    Layout.alignment: Qt.AlignVCenter
                    segments: 14
                    levelDb: app.transport.outputPeakDb
                    holdDb: app.transport.peakHoldDb
                    accessibleName: "Medidor de salida real"
                }
                Text {
                    text: window.dbText(app.transport.outputPeakDb)
                    color: Theme.textSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMicro
                    font.features: ({ "tnum": 1 })
                    Layout.preferredWidth: 48
                }
            }

            Item { Layout.fillWidth: true }

            // Estado de audio real
            RowLayout {
                spacing: 6
                Rectangle {
                    width: 7; height: 7; radius: 3.5
                    color: app.client.audioReady ? Theme.green : (app.client.audioError.length > 0 ? Theme.red : Theme.textDisabled)
                    Layout.alignment: Qt.AlignVCenter
                }
                Text {
                    text: app.client.audioReady
                          ? (app.client.deviceName.length > 0 ? app.client.deviceName : "audio activo")
                          : (app.client.audioError.length > 0 ? "sin audio: " + app.client.audioError : "audio no disponible")
                    color: app.client.audioReady ? Theme.textSecondary : (app.client.audioError.length > 0 ? Theme.red : Theme.textSecondary)
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeCaption
                    elide: Text.ElideRight
                    Layout.maximumWidth: 210
                    ToolTip.visible: audioStatusMouse.containsMouse && app.client.audioError.length > 0
                    ToolTip.text: app.client.audioError
                    ToolTip.delay: 300
                    MouseArea { id: audioStatusMouse; anchors.fill: parent; hoverEnabled: true }
                }
            }

            // Estado de conexion (standalone / sesion compartida)
            RowLayout {
                spacing: 6
                Rectangle {
                    width: 7; height: 7; radius: 3.5
                    color: app.client.connectionState === "connected" ? Theme.green
                           : app.client.connectionState === "reconnecting" || app.client.connectionState === "connecting" ? Theme.accent
                           : app.client.connectionState === "auth_error" || app.client.connectionState === "daemon_unavailable"
                             || app.client.connectionState === "version_incompatible" || app.client.connectionState === "error" ? Theme.red
                           : Theme.textSecondary
                    Layout.alignment: Qt.AlignVCenter
                }
                Text {
                    text: app.client.connectionStateLabel + (app.client.revision > 0 ? " r" + app.client.revision : "")
                    color: Theme.textSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeCaption
                    font.features: ({ "tnum": 1 })
                    ToolTip.visible: connStatusMouse.containsMouse && app.client.connectionDetail.length > 0
                    ToolTip.text: app.client.connectionDetail
                    ToolTip.delay: 300
                    MouseArea { id: connStatusMouse; anchors.fill: parent; hoverEnabled: true }
                }
            }

            Text {
                text: "v" + app.client.stateVersion
                color: Theme.textSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeCaption
                font.weight: Font.DemiBold
                font.features: ({ "tnum": 1 })
                ToolTip.visible: hoveredVersion.hovered
                ToolTip.text: "stateVersion del Dispatcher (monotonico por mutacion)"
                ToolTip.delay: 300
                HoverHandler { id: hoveredVersion }
            }
        }
    }

    // Cuerpo principal: tres paneles redimensionables (SplitView)
    DSplitView {
        id: mainSplit
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: topBar.bottom
        anchors.bottom: statusBar.top
        orientation: Qt.Horizontal

        // ---------------- Panel izquierdo: proyecto y pistas reales ----------------
        Rectangle {
            SplitView.minimumWidth: 200
            SplitView.preferredWidth: 264
            color: Theme.bg1
            border.color: "transparent"

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8

                DSectionHeader { text: "Proyecto"; meta: window.bridgeStateLabel() }
                Text {
                    text: app.project.projectName
                    color: Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Text {
                    text: app.project.trackCount + " pistas  ·  " + app.project.clipCount + " clips  ·  " + app.project.noteCount + " notas"
                    color: Theme.textSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeCaption
                    font.features: ({ "tnum": 1 })
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }

                DSectionHeader { text: "Pistas"; meta: String(app.project.trackCount) }

                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    ListView {
                        id: trackList
                        anchors.fill: parent
                        clip: true
                        spacing: 2
                        model: app.project.tracks
                        visible: count > 0
                        delegate: Rectangle {
                            id: trackRow
                            width: ListView.view ? ListView.view.width : 200
                            height: 38
                            radius: Theme.radiusControl
                            property bool isSelected: model.trackId === app.project.selectedTrackId
                            color: isSelected ? Theme.panel2 : (trackMouse.containsMouse ? Theme.panel : "transparent")
                            border.width: 1
                            border.color: isSelected ? Theme.accent : "transparent"
                            Accessible.role: Accessible.ListItem
                            Accessible.name: model.name + ", " + model.kind + ", " + model.midiClipCount + " clips MIDI, " + model.audioClipCount + " clips de audio"
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 8
                                anchors.rightMargin: 8
                                spacing: 8
                                Rectangle {
                                    width: 3; height: 22; radius: 1.5
                                    color: Theme.trackColor(model.trackIndex)
                                    Layout.alignment: Qt.AlignVCenter
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0
                                    Text {
                                        text: model.name
                                        color: Theme.text
                                        font.family: Theme.fontFamily
                                        font.pixelSize: 12
                                        font.weight: Font.Medium
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                    Text {
                                        text: model.kind.toUpperCase() + (model.instrumentLabel.length > 0 ? " · " + model.instrumentLabel : "")
                                        color: Theme.textSecondary
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                }
                                Text {
                                    text: model.midiClipCount + "M " + model.audioClipCount + "A"
                                    color: Theme.textSecondary
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeMicro
                                    font.features: ({ "tnum": 1 })
                                }
                            }
                            MouseArea {
                                id: trackMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: app.project.selectTrack(model.trackId)
                            }
                        }
                    }

                    DEmptyState {
                        anchors.centerIn: parent
                        width: Math.min(220, parent.width)
                        visible: app.project.trackCount === 0
                        iconName: "layers"
                        title: "Proyecto vacío"
                        description: "Carga un archivo .daw.json por línea de comandos o crea una pista MIDI para validar el puente."
                    }
                }

                DButton {
                    Layout.fillWidth: true
                    text: "Añadir pista MIDI"
                    iconName: "plus"
                    variant: "secondary"
                    compact: true
                    enabled: app.client.ready && !app.client.closing
                    tooltip: "Ejecuta track.create (midi) por el Dispatcher"
                    onClicked: app.project.createTrack("midi", "Pista MIDI")
                }
            }
        }

        // ---------------- Panel central: clips y notas reales ----------------
        Rectangle {
            SplitView.fillWidth: true
            SplitView.minimumWidth: 420
            color: Theme.bg0

            DSplitView {
                anchors.fill: parent
                orientation: Qt.Vertical

                // Clips de la pista seleccionada
                Item {
                    SplitView.minimumHeight: 140
                    SplitView.preferredHeight: 210
                    SplitView.fillWidth: true

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 8

                        DSectionHeader {
                            text: "Clips de la pista"
                            meta: app.project.selectedTrackId !== 0 ? (app.project.trackClips.count + " clips") : "sin pista seleccionada"
                        }

                        Item {
                            Layout.fillWidth: true
                            Layout.fillHeight: true

                            ListView {
                                id: clipList
                                anchors.fill: parent
                                clip: true
                                spacing: 2
                                model: app.project.trackClips
                                visible: count > 0
                                delegate: Rectangle {
                                    width: ListView.view ? ListView.view.width : 400
                                    height: 34
                                    radius: Theme.radiusControl
                                    property bool isSelected: model.clipId === app.project.selectedClipId
                                    color: isSelected ? Theme.panel2 : (clipMouse.containsMouse ? Theme.panel : "transparent")
                                    border.width: 1
                                    border.color: isSelected ? Theme.blue : "transparent"
                                    Accessible.role: Accessible.ListItem
                                    Accessible.name: model.name + ", " + window.clipKindLabel(model.kind)
                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 8
                                        anchors.rightMargin: 8
                                        spacing: 8
                                        Rectangle {
                                            width: 42; height: 18; radius: 3
                                            color: model.kind === "midi" ? Qt.rgba(0.32, 0.64, 0.94, 0.16) : Qt.rgba(0.35, 0.80, 0.51, 0.16)
                                            Text {
                                                anchors.centerIn: parent
                                                text: window.clipKindLabel(model.kind)
                                                color: model.kind === "midi" ? Theme.blue : Theme.green
                                                font.family: Theme.fontFamily
                                                font.pixelSize: 9
                                                font.weight: Font.DemiBold
                                                font.letterSpacing: 0.6
                                            }
                                        }
                                        Text {
                                            text: model.name
                                            color: Theme.text
                                            font.family: Theme.fontFamily
                                            font.pixelSize: 12
                                            font.weight: Font.Medium
                                            elide: Text.ElideRight
                                            Layout.fillWidth: true
                                        }
                                        Text {
                                            text: "inicio " + model.startTick + "  ·  " + model.lengthTicks + " ticks" + (model.kind === "midi" ? "  ·  " + model.noteCount + " notas" : "")
                                            color: Theme.textSecondary
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeMicro
                                            font.features: ({ "tnum": 1 })
                                        }
                                    }
                                    MouseArea {
                                        id: clipMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: app.project.selectClip(model.clipId)
                                    }
                                }
                            }

                            DEmptyState {
                                anchors.centerIn: parent
                                width: Math.min(360, parent.width - 32)
                                visible: app.project.selectedTrackId === 0
                                iconName: "list-music"
                                title: "Selecciona una pista"
                                description: "Elige una pista en el panel izquierdo para ver sus clips reales."
                            }
                            DEmptyState {
                                anchors.centerIn: parent
                                width: Math.min(360, parent.width - 32)
                                visible: app.project.selectedTrackId !== 0 && app.project.trackClips.count === 0
                                iconName: "folder"
                                title: "Sin clips en esta pista"
                                description: "La pista seleccionada aún no tiene clips MIDI ni de audio."
                            }
                        }
                    }
                }

                // Notas del clip MIDI seleccionado
                Item {
                    SplitView.fillHeight: true
                    SplitView.minimumHeight: 160
                    SplitView.fillWidth: true

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 8

                        DSectionHeader {
                            text: app.project.selectedClipId !== 0
                                  ? ("Notas · " + app.project.selectedClipName)
                                  : "Notas del clip"
                            meta: app.project.selectedClipId !== 0 && app.project.selectedClipKind === "midi"
                                  ? (app.project.noteCount + " notas") : ""
                        }

                        Item {
                            Layout.fillWidth: true
                            Layout.fillHeight: true

                            ListView {
                                id: noteList
                                anchors.fill: parent
                                clip: true
                                spacing: 1
                                model: app.project.notes
                                visible: app.project.selectedClipKind === "midi" && app.project.noteCount > 0
                                delegate: Rectangle {
                                    width: ListView.view ? ListView.view.width : 400
                                    height: 26
                                    radius: 3
                                    color: noteMouse.containsMouse ? Theme.panel : "transparent"
                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 8
                                        anchors.rightMargin: 8
                                        spacing: 10
                                        Text {
                                            text: window.pitchName(model.pitch)
                                            color: Theme.blue
                                            font.family: Theme.fontFamily
                                            font.pixelSize: 11
                                            font.weight: Font.DemiBold
                                            Layout.preferredWidth: 34
                                        }
                                        Text {
                                            text: "pitch " + model.pitch
                                            color: Theme.text
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeCaption
                                            font.features: ({ "tnum": 1 })
                                            Layout.preferredWidth: 58
                                        }
                                        Text {
                                            text: "inicio " + model.startTick + "  ·  dur " + model.lengthTicks
                                            color: Theme.textSecondary
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeCaption
                                            font.features: ({ "tnum": 1 })
                                            Layout.fillWidth: true
                                            elide: Text.ElideRight
                                        }
                                        Rectangle {
                                            width: 64; height: 5; radius: 2.5; color: Theme.panel2
                                            Layout.alignment: Qt.AlignVCenter
                                            Rectangle {
                                                width: parent.width * Math.max(0, Math.min(1, model.velocity / 127))
                                                height: parent.height; radius: 2.5; color: Theme.accent
                                            }
                                        }
                                        Text {
                                            text: String(model.velocity)
                                            color: Theme.textSecondary
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeMicro
                                            font.features: ({ "tnum": 1 })
                                            Layout.preferredWidth: 24
                                            horizontalAlignment: Text.AlignRight
                                        }
                                    }
                                    MouseArea { id: noteMouse; anchors.fill: parent; hoverEnabled: true }
                                }
                            }

                            DEmptyState {
                                anchors.centerIn: parent
                                width: Math.min(360, parent.width - 32)
                                visible: app.project.selectedClipId === 0
                                iconName: "piano"
                                title: "Selecciona un clip MIDI"
                                description: "Las notas del clip se cargan con midi.get_clip a través del puente."
                            }
                            DEmptyState {
                                anchors.centerIn: parent
                                width: Math.min(360, parent.width - 32)
                                visible: app.project.selectedClipId !== 0 && app.project.selectedClipKind === "audio"
                                iconName: "audio-lines"
                                title: "Clip de audio"
                                description: "Los clips de audio no contienen notas MIDI."
                            }
                            DEmptyState {
                                anchors.centerIn: parent
                                width: Math.min(360, parent.width - 32)
                                visible: app.project.selectedClipId !== 0 && app.project.selectedClipKind === "midi" && app.project.noteCount === 0
                                iconName: "piano"
                                title: "Clip sin notas"
                                description: "El clip MIDI seleccionado no tiene notas."
                            }
                        }
                    }
                }
            }
        }

        // ---------------- Panel derecho: diagnóstico del puente ----------------
        Rectangle {
            SplitView.minimumWidth: 230
            SplitView.preferredWidth: 300
            color: Theme.bg1

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8

                DSectionHeader { text: "Puente C++ / QML"; meta: window.bridgeStateLabel() }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Repeater {
                        model: [
                            { label: "Estado", value: window.bridgeStateLabel() },
                            { label: "Modo", value: app.connectedMode ? "sesion compartida" : "standalone" },
                            { label: "Sesion", value: app.client.sessionId.length > 0 ? app.client.sessionId : "—" },
                            { label: "Perfil", value: app.client.profile.length > 0 ? app.client.profile : "—" },
                            { label: "Actor", value: app.client.actor.length > 0 ? app.client.actor : "—" },
                            { label: "Revision", value: String(app.client.revision) },
                            { label: "EventSeq", value: String(app.client.eventSeq) },
                            { label: "stateVersion", value: String(app.client.stateVersion) },
                            { label: "Pendientes", value: String(app.client.pendingCount) },
                            { label: "Coalescidas", value: String(app.client.coalescedCount) },
                            { label: "Completadas", value: String(app.client.completedCount) },
                            { label: "Audio", value: app.client.audioReady ? "activo" : (app.client.audioError.length > 0 ? "error" : (app.client.ready ? "sin audio" : "—")) },
                            { label: "Dispositivo", value: app.client.audioReady ? app.client.deviceName : (app.client.audioError.length > 0 ? app.client.audioError : "—") },
                            { label: "Frecuencia", value: app.transport.sampleRate > 0 ? (app.transport.sampleRate + " Hz") : "—" },
                            { label: "Reproduciendo", value: app.transport.playing ? "sí" : "no" },
                            { label: "Refrescos", value: String(app.project.refreshCount) }
                        ]
                        delegate: RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                text: modelData.label
                                color: Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeCaption
                                Layout.preferredWidth: 104
                            }
                            Text {
                                text: modelData.value
                                color: Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeCaption
                                font.weight: Font.Medium
                                font.features: ({ "tnum": 1 })
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                        }
                    }
                }

                Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }

                DSectionHeader { text: "Validación" }
                DButton {
                    Layout.fillWidth: true
                    text: "Recargar proyecto"
                    iconName: "rotate-ccw"
                    variant: "secondary"
                    compact: true
                    enabled: app.client.ready && !app.client.closing
                    tooltip: "Ejecuta project.get y reconstruye los modelos"
                    onClicked: app.project.refreshAll()
                }
                DButton {
                    Layout.fillWidth: true
                    text: "Resincronizar"
                    iconName: "refresh-cw"
                    variant: "secondary"
                    compact: true
                    enabled: app.client.ready && !app.client.closing
                    tooltip: "Solicita snapshot coherente de la sesion (IPC) o recarga el proyecto"
                    onClicked: app.requestResync()
                }
                DButton {
                    Layout.fillWidth: true
                    text: "Reconectar"
                    iconName: "plug"
                    variant: "secondary"
                    compact: true
                    enabled: app.connectedMode && !app.client.closing
                    tooltip: "Reconecta con el daemon usando la identidad logica (resumeToken)"
                    onClicked: app.reconnectDaemon()
                }
                DButton {
                    Layout.fillWidth: true
                    text: "Cerrar sesion"
                    iconName: "power"
                    variant: "secondary"
                    compact: true
                    enabled: app.connectedMode && app.client.ready && !app.client.closing
                    tooltip: "Cierra la sesion en el daemon (requiere owner)"
                    onClicked: app.closeRemoteSession()
                }

                Item { Layout.fillHeight: true }

                Text {
                    Layout.fillWidth: true
                    text: "Pantalla de validación de la Fase 2. No es una vista definitiva: las vistas de producto se diseñan en la Fase 2A y se implementan después. Los datos mostrados provienen del Dispatcher real."
                    color: Theme.textSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMicro
                    lineHeight: 1.25
                    wrapMode: Text.WordWrap
                }
                Text {
                    Layout.fillWidth: true
                    text: "Qt " + (window.qtVersion.length > 0 ? window.qtVersion : "—") + " · " + (window.buildArch.length > 0 ? window.buildArch : "—")
                    color: Theme.textDisabled
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMicro
                    font.features: ({ "tnum": 1 })
                }
            }
        }
    }

    DStatusBar {
        id: statusBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        leftText: (app.connectedMode ? ("Sesion: " + window.bridgeStateLabel() + (app.client.sessionId.length > 0 ? " [" + app.client.sessionId + "]" : "")) : ("Puente: " + window.bridgeStateLabel())) + "  ·  rev " + app.client.revision + "  ·  v" + app.client.stateVersion + "  ·  " + app.project.projectName + "  ·  " + (app.transport.playing ? "REPRODUCIENDO" : "DETENIDO") + "  ·  " + app.transport.positionTicks + " ticks"
        rightText: "Fase 2 · validación del puente · diseño visual pendiente (Fase 2A)"
    }

    DToastLayer {
        id: toastLayer
        anchors.top: topBar.bottom
        anchors.topMargin: 10
        anchors.right: parent.right
        anchors.rightMargin: 12
        width: 360
        z: 200
        sourceModel: app.toasts
    }

    Connections {
        target: app.project
        function onRefreshCountChanged() {
            if (app.project.trackCount > 0 && app.project.selectedTrackId === 0)
                app.project.selectFirstTrackAndClip()
        }
    }
}
