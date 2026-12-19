// DAWAI Studio - Shell de validacion (Fase 2B.6: FX Grid + Routing Grid + Live Agent Follow).
// NO es una vista definitiva de producto: Arrangement, Piano Roll, Mixer,
// Channel Rack, Device Rack y AI Producer se disenan en Fase 2A/3. Todos los
// datos y acciones de esta pantalla son reales y pasan por DispatcherClient.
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
    property int highlightTick: 0
    property string expandedGroupId: ""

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
    function kindColor(kind) {
        if (kind === "created") return Theme.green
        if (kind === "deleted" || kind === "conflict") return Theme.red
        if (kind === "pending") return Theme.yellow
        if (kind === "selected") return Theme.blue
        return Theme.accent
    }
    function hl(entityType, entityId) {
        var tick = highlightTick
        if (!app || !app.agentActivity || !entityId) return { found: false }
        return app.agentActivity.highlightFor(entityType, entityId)
    }
    function severityColor(sev) {
        if (sev === "error") return Theme.red
        if (sev === "warning") return Theme.accent
        if (sev === "info") return Theme.blue
        if (sev === "muted") return Theme.textSecondary
        return Theme.green
    }
    function compactSessionId(id) {
        if (!id) return "—"
        return id.length > 14 ? id.substring(0, 11) + "…" : id
    }

    Connections {
        target: app.agentActivity.highlights
        function onHighlightChanged() { window.highlightTick++ }
        function onCountChanged() { window.highlightTick++ }
    }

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
                    Text { id: phaseBadge; anchors.centerIn: parent; text: "FASE 2B.6 - FX GRID"; color: Theme.accent; font.family: Theme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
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
                        app.agentActivity.notifyManualInteraction("transporte")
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
                    onClicked: {
                        app.agentActivity.notifyManualInteraction("transporte")
                        app.transport.stop()
                    }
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

            // Medidor de salida real
            RowLayout {
                spacing: 6
                DMeter {
                    id: outputMeter
                    orientation: Qt.Horizontal
                    implicitWidth: 72
                    Layout.preferredWidth: 72
                    Layout.preferredHeight: 8
                    Layout.alignment: Qt.AlignVCenter
                    segments: 12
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
                    Layout.preferredWidth: 46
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
                    Layout.maximumWidth: 175
                    ToolTip.visible: audioStatusMouse.containsMouse && app.client.audioError.length > 0
                    ToolTip.text: app.client.audioError
                    ToolTip.delay: 300
                    MouseArea { id: audioStatusMouse; anchors.fill: parent; hoverEnabled: true }
                }
            }

            // Estado de conexion real (standalone / sesion compartida)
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
        }
    }

    // Cuerpo principal: proyecto (izq) + Live Follow contextual (centro) + actividad/diagnostico (der)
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
            SplitView.preferredWidth: 228
            color: Theme.bg1
            border.color: "transparent"

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8

                DSectionHeader { text: "Proyecto"; meta: window.bridgeStateLabel() }
                Text {
                    text: app.project.projectName
                    color: Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Text {
                    text: app.project.trackCount + " pistas · " + app.project.clipCount + " clips · " + app.project.noteCount + " notas"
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
                            height: 44
                            radius: Theme.radiusControl
                            property bool isSelected: model.trackId === app.project.selectedTrackId
                            property var trHl: window.hl("track", model.trackId)
                            color: isSelected ? Theme.panel2 : (trackMouse.containsMouse ? Theme.panel : "transparent")
                            border.width: 1
                            border.color: trHl.found ? window.kindColor(trHl.kind) : (isSelected ? Theme.accent : "transparent")
                            Accessible.role: Accessible.ListItem
                            Accessible.name: model.name + ", " + model.kind + ", " + model.midiClipCount + " clips MIDI, " + model.audioClipCount + " clips de audio"
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 8
                                anchors.rightMargin: 8
                                spacing: 7
                                Rectangle {
                                    width: 3; height: 24; radius: 1.5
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
                                    visible: trHl.found === true
                                    text: trHl.found ? (trHl.symbol + " " + trHl.kindLabel) : ""
                                    color: trHl.found ? window.kindColor(trHl.kind) : Theme.textSecondary
                                    font.family: Theme.fontFamily
                                    font.pixelSize: 9
                                    font.weight: Font.DemiBold
                                    Layout.maximumWidth: 58
                                    elide: Text.ElideRight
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
                                onClicked: {
                                    app.agentActivity.notifyManualInteraction("seleccion de pista")
                                    app.project.selectTrack(model.trackId)
                                }
                            }
                        }
                    }

                    DEmptyState {
                        anchors.centerIn: parent
                        width: Math.min(200, parent.width)
                        visible: app.project.trackCount === 0
                        iconName: "layers"
                        title: "Proyecto vacio"
                        description: "Carga un proyecto .daw.json o deja que un agente externo cree una pista en la sesion compartida."
                    }
                }

                DButton {
                    Layout.fillWidth: true
                    text: "Anadir pista MIDI"
                    iconName: "plus"
                    variant: "secondary"
                    compact: true
                    enabled: app.client.ready && !app.client.closing
                    tooltip: "Ejecuta track.create (midi) por el Dispatcher"
                    onClicked: {
                        app.agentActivity.notifyManualInteraction("crear pista")
                        app.project.createTrack("midi", "Pista MIDI")
                    }
                }
                Text {
                    Layout.fillWidth: true
                    text: "Shell de validacion 2B.5. No es la UI final de producto."
                    color: Theme.textDisabled
                    font.family: Theme.fontFamily
                    font.pixelSize: 9
                    wrapMode: Text.WordWrap
                }
            }
        }

        // ---------------- Panel central: Live Agent Follow ----------------
        FollowValidationSurface {
            SplitView.fillWidth: true
            SplitView.minimumWidth: 420
        }

        // ---------------- Panel derecho: actividad real + diagnostico compacto ----------------
        Rectangle {
            SplitView.minimumWidth: 280
            SplitView.preferredWidth: 330
            color: Theme.bg1

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 6

                DSectionHeader {
                    Layout.fillWidth: true
                    text: "Actividad reciente"
                    meta: app.agentActivity.activityFilter.count + " / " + app.agentActivity.activity.count
                }

                // Filtros reales: cliente, tipo de operacion, resultado
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 6
                    rowSpacing: 4

                    ComboBox {
                        id: clientFilterCombo
                        Layout.fillWidth: true
                        Layout.columnSpan: 2
                        implicitHeight: 26
                        model: app.agentActivity.activityClientFilterOptions
                        textRole: "label"
                        valueRole: "value"
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        background: Rectangle { color: Theme.panel2; border.color: clientFilterCombo.hovered ? Theme.lineStrong : Theme.line; border.width: 1; radius: Theme.radiusControl }
                        contentItem: Text { leftPadding: 8; rightPadding: 20; text: clientFilterCombo.displayText; color: Theme.text; font: clientFilterCombo.font; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight }
                        indicator: SvgIcon { x: clientFilterCombo.width - width - 6; y: (clientFilterCombo.height - height) / 2; name: "chevron-down"; color: Theme.textSecondary; width: 12; height: 12 }
                        delegate: ItemDelegate {
                            width: clientFilterCombo.width
                            height: 24
                            contentItem: Text { text: model.label; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight }
                            background: Rectangle { color: highlighted ? Theme.panel3 : Theme.panel2 }
                        }
                        onActivated: app.agentActivity.activityFilter.clientFilter = currentValue
                    }
                    ComboBox {
                        id: kindFilterCombo
                        Layout.fillWidth: true
                        implicitHeight: 26
                        model: app.agentActivity.activityKindFilterOptions
                        textRole: "label"
                        valueRole: "value"
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        background: Rectangle { color: Theme.panel2; border.color: kindFilterCombo.hovered ? Theme.lineStrong : Theme.line; border.width: 1; radius: Theme.radiusControl }
                        contentItem: Text { leftPadding: 6; rightPadding: 18; text: kindFilterCombo.displayText; color: Theme.text; font: kindFilterCombo.font; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight }
                        indicator: SvgIcon { x: kindFilterCombo.width - width - 5; y: (kindFilterCombo.height - height) / 2; name: "chevron-down"; color: Theme.textSecondary; width: 11; height: 11 }
                        delegate: ItemDelegate {
                            width: 220
                            height: 24
                            contentItem: Text { text: model.label; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; verticalAlignment: Text.AlignVCenter }
                            background: Rectangle { color: highlighted ? Theme.panel3 : Theme.panel2 }
                        }
                        onActivated: app.agentActivity.activityFilter.operationFilter = currentValue
                    }
                    ComboBox {
                        id: resultFilterCombo
                        Layout.fillWidth: true
                        implicitHeight: 26
                        model: app.agentActivity.activityResultFilterOptions
                        textRole: "label"
                        valueRole: "value"
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        background: Rectangle { color: Theme.panel2; border.color: resultFilterCombo.hovered ? Theme.lineStrong : Theme.line; border.width: 1; radius: Theme.radiusControl }
                        contentItem: Text { leftPadding: 6; rightPadding: 18; text: resultFilterCombo.displayText; color: Theme.text; font: resultFilterCombo.font; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight }
                        indicator: SvgIcon { x: resultFilterCombo.width - width - 5; y: (resultFilterCombo.height - height) / 2; name: "chevron-down"; color: Theme.textSecondary; width: 11; height: 11 }
                        delegate: ItemDelegate {
                            width: 220
                            height: 24
                            contentItem: Text { text: model.label; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; verticalAlignment: Text.AlignVCenter }
                            background: Rectangle { color: highlighted ? Theme.panel3 : Theme.panel2 }
                        }
                        onActivated: app.agentActivity.activityFilter.resultFilter = currentValue
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: 180
                    color: Theme.bg0
                    radius: Theme.radiusControl
                    border.color: Theme.line
                    border.width: 1
                    clip: true

                    ListView {
                        id: activityList
                        anchors.fill: parent
                        anchors.margins: 4
                        clip: true
                        spacing: 4
                        model: app.agentActivity.activityFilter
                        function scrollToLatest() {
                            if (app.agentActivity.followMode !== "free_navigation" && count > 0)
                                positionViewAtEnd()
                        }
                        onCountChanged: Qt.callLater(scrollToLatest)
                        onHeightChanged: Qt.callLater(scrollToLatest)
                        Component.onCompleted: Qt.callLater(scrollToLatest)
                        delegate: Rectangle {
                            id: actRow
                            width: ListView.view ? ListView.view.width : 300
                            height: actCol.implicitHeight + 12
                            radius: Theme.radiusControl
                            property bool expanded: window.expandedGroupId === String(model.groupId)
                            color: actMouse.containsMouse ? Theme.panel : Theme.bg1
                            border.width: 1
                            border.color: (model.result === "error" || model.result === "conflict") ? Theme.red
                                          : (model.result === "simulated" ? Qt.rgba(0.93, 0.78, 0.31, 0.55) : Theme.line)
                            opacity: model.historical ? 0.80 : 1.0
                            ColumnLayout {
                                id: actCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.leftMargin: 7
                                anchors.rightMargin: 7
                                anchors.topMargin: 6
                                spacing: 2
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Text {
                                        text: model.timeLabel
                                        color: Theme.textSecondary
                                        font.family: Theme.fontFamily
                                        font.pixelSize: 9
                                        font.features: ({ "tnum": 1 })
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: model.clientLabel
                                        color: model.isLocal ? Theme.textSecondary : Theme.text
                                        font.family: Theme.fontFamily
                                        font.pixelSize: 10
                                        font.weight: Font.Medium
                                        elide: Text.ElideRight
                                    }
                                    Rectangle {
                                        radius: 2
                                        color: Qt.rgba(0, 0, 0, 0.18)
                                        border.color: window.severityColor(model.severity)
                                        border.width: 1
                                        implicitHeight: 15
                                        implicitWidth: resultLabelText.implicitWidth + 8
                                        Text {
                                            id: resultLabelText
                                            anchors.centerIn: parent
                                            text: model.resultSymbol + " " + model.resultLabel
                                            color: window.severityColor(model.severity)
                                            font.family: Theme.fontFamily
                                            font.pixelSize: 8
                                            font.weight: Font.DemiBold
                                        }
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Rectangle {
                                        visible: model.batch === true
                                        radius: 2
                                        color: Theme.accentMuted
                                        border.color: Theme.accent
                                        border.width: 1
                                        implicitHeight: 14
                                        implicitWidth: batchText.implicitWidth + 6
                                        Text { id: batchText; anchors.centerIn: parent; text: "LOTE x" + model.batchItems; color: Theme.accent; font.family: Theme.fontFamily; font.pixelSize: 8; font.weight: Font.DemiBold }
                                    }
                                    Rectangle {
                                        visible: model.historical === true
                                        radius: 2
                                        color: Theme.panel2
                                        border.color: Theme.line
                                        border.width: 1
                                        implicitHeight: 14
                                        implicitWidth: histText.implicitWidth + 6
                                        Text { id: histText; anchors.centerIn: parent; text: "HISTORIAL"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: 8; font.weight: Font.DemiBold }
                                    }
                                    Rectangle {
                                        visible: model.isLocal === true
                                        radius: 2
                                        color: Theme.panel2
                                        border.color: Theme.line
                                        border.width: 1
                                        implicitHeight: 14
                                        implicitWidth: localText.implicitWidth + 6
                                        Text { id: localText; anchors.centerIn: parent; text: "LOCAL"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: 8; font.weight: Font.DemiBold }
                                    }
                                    Item { Layout.fillWidth: true }
                                    Text {
                                        text: "rev " + model.revision + " · seq " + model.eventSeq
                                        color: Theme.textDisabled
                                        font.family: Theme.fontFamily
                                        font.pixelSize: 8
                                        font.features: ({ "tnum": 1 })
                                    }
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: model.description
                                    color: (model.result === "error" || model.result === "conflict") ? Theme.red : Theme.text
                                    font.family: Theme.fontFamily
                                    font.pixelSize: 11
                                    font.weight: Font.Medium
                                    wrapMode: Text.Wrap
                                    maximumLineCount: 2
                                    elide: Text.ElideRight
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: model.kindLabel + " · " + (model.operation.length > 0 ? model.operation : "—")
                                    color: Theme.textSecondary
                                    font.family: Theme.fontFamily
                                    font.pixelSize: 9
                                    elide: Text.ElideRight
                                }
                                Text {
                                    Layout.fillWidth: true
                                    visible: actRow.expanded
                                    text: model.detail + (model.errorCode.length > 0 ? "\nError: " + model.errorCode : "") + (model.batchId.length > 0 ? "\nbatchId: " + model.batchId : "") + (model.opId.length > 0 ? "\nopId: " + model.opId : "")
                                    color: Theme.textSecondary
                                    font.family: Theme.fontFamily
                                    font.pixelSize: 9
                                    wrapMode: Text.Wrap
                                }
                            }
                            MouseArea {
                                id: actMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    var id = String(model.groupId)
                                    window.expandedGroupId = (window.expandedGroupId === id) ? "" : id
                                }
                            }
                            ToolTip.visible: actHover.hovered
                            ToolTip.text: model.description + "\n" + model.detail + "\nClic para " + (actRow.expanded ? "ocultar" : "ver") + " detalle"
                            ToolTip.delay: 500
                            HoverHandler { id: actHover }
                        }
                    }
                    Text {
                        anchors.centerIn: parent
                        visible: app.agentActivity.activityFilter.count === 0
                        text: app.connectedMode ? "Sin actividad registrada aun para este filtro" : "Conecta a una sesion compartida para ver actividad de agentes"
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeCaption
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        width: Math.min(240, parent.width - 24)
                    }
                }

                Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }

                DSectionHeader { Layout.fillWidth: true; text: "Puente"; meta: "rev " + app.client.revision + " · evSeq " + app.client.eventSeq }

                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 8
                    rowSpacing: 2
                    Repeater {
                        model: [
                            { label: "Modo", value: app.connectedMode ? "sesion compartida" : "standalone" },
                            { label: "Sesion", value: window.compactSessionId(app.client.sessionId) },
                            { label: "Perfil", value: app.client.profile.length > 0 ? app.client.profile : "—" },
                            { label: "Revision", value: String(app.client.revision) },
                            { label: "EventSeq", value: String(app.client.eventSeq) },
                            { label: "Audio", value: app.client.audioReady ? "activo" : (app.client.audioError.length > 0 ? "error" : (app.client.ready ? "sin audio" : "—")) }
                        ]
                        delegate: RowLayout {
                            Layout.fillWidth: true
                            Layout.columnSpan: 2
                            spacing: 6
                            Text {
                                text: modelData.label
                                color: Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: 9
                                Layout.preferredWidth: 60
                            }
                            Text {
                                text: modelData.value
                                color: Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: 9
                                font.features: ({ "tnum": 1 })
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                        }
                    }
                }

                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 6
                    rowSpacing: 4
                    DButton {
                        Layout.fillWidth: true
                        text: "Recargar"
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
                }
            }
        }
    }

    DStatusBar {
        id: statusBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        leftText: (app.connectedMode ? ("Sesion: " + window.bridgeStateLabel() + (app.client.sessionId.length > 0 ? " [" + app.client.sessionId + "]" : "")) : ("Puente: " + window.bridgeStateLabel()))
                 + "  ·  rev " + app.client.revision
                 + "  ·  " + app.project.projectName
                 + "  ·  " + app.agentActivity.followModeLabel
                 + (app.agentActivity.suspended ? " (pausa visual)" : "")
                 + "  ·  " + (app.transport.playing ? "REPRODUCIENDO" : "DETENIDO") + " " + app.transport.positionTicks + " ticks"
        rightText: "Fase 2B.6 - FX Grid + Routing Grid + Live Follow - shell de validacion (no UI final)"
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
