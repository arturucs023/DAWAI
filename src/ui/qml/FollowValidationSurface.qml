// Superficie de validacion de Live Agent Follow (Fase 2B.3).
// No es la UI final de producto (Fase 3): usa datos reales del puente
// (AppController/ProjectController/AgentActivityController), A1 tokens,
// componentes existentes y contracts semanticos. No reutiliza datos DEMO.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root
    objectName: "followValidationSurface"
    color: Theme.bg0

    property int highlightTick: 0
    property var selectedTrackData: ({})
    property var selectedClipData: ({})
    property real highlightedOpacity: 1
    readonly property bool motionReduced: !app.agentActivity.animationsEnabled || app.agentActivity.reduceMotion
    property var modeOptions: [
        { key: "live_follow", label: "Live Follow", icon: "eye", tip: "Sigue automaticamente el contexto musical del cliente seleccionado" },
        { key: "overview", label: "Overview", icon: "layout-grid", tip: "Vista general del proyecto y actividad sin cambios constantes de editor" },
        { key: "free_navigation", label: "Free Navigation", icon: "move-horizontal", tip: "Los modelos se actualizan; editor, seleccion y contexto del usuario no cambian" }
    ]
    property var surfaceOptions: [
        { key: "main_editor", label: "Editor", tip: "Seguimiento en el editor principal" },
        { key: "context_panel", label: "Panel", tip: "Seguimiento reflejado en el panel contextual; el editor principal no cambia" },
        { key: "highlights_only", label: "Highlights", tip: "Solo highlights temporales; sin navegacion automatica" },
        { key: "activity_only", label: "Actividad", tip: "Solo timeline de actividad; sin highlights ni navegacion" }
    ]
    property var editorTabs: [
        { key: "arrangement", label: "Arrangement" },
        { key: "piano_roll", label: "Piano Roll" },
        { key: "channel_rack", label: "Channel Rack" },
        { key: "device_rack", label: "Device Rack" },
        { key: "mixer", label: "Mixer" },
        { key: "automation", label: "Automatizacion" },
        { key: "routing_grid", label: "Routing Grid" },
        { key: "fx_grid", label: "FX Grid" },
        { key: "overview", label: "Overview" }
    ]

    function pitchName(p) {
        var names = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
        var n = Math.max(0, Math.min(127, p))
        return names[n % 12] + (Math.floor(n / 12) - 1)
    }
    function kindColor(kind) {
        if (kind === "created") return Theme.green
        if (kind === "deleted" || kind === "conflict") return Theme.red
        if (kind === "pending") return Theme.yellow
        if (kind === "selected") return Theme.blue
        return Theme.accent
    }
    function kindAlpha(kind) {
        if (kind === "created") return Qt.rgba(0.35, 0.80, 0.51, 0.12)
        if (kind === "deleted" || kind === "conflict") return Qt.rgba(1.0, 0.42, 0.42, 0.10)
        if (kind === "selected") return Qt.rgba(0.32, 0.64, 0.94, 0.10)
        return Qt.rgba(1.0, 0.56, 0.17, 0.10)
    }
    function hl(entityType, entityId) {
        var tick = highlightTick
        if (!app || !app.agentActivity || entityId === undefined || entityId === null || entityId === 0)
            return { found: false }
        var h = app.agentActivity.highlightFor(entityType, entityId)
        return h ? h : { found: false }
    }
    function refreshContextInfo() {
        if (!app || !app.project) return
        selectedTrackData = app.project.trackInfo(app.project.selectedTrackId)
        selectedClipData = app.project.clipInfo(app.project.selectedClipId)
    }
    function notesHighlight() {
        var tick = highlightTick
        if (!app || !app.project || app.project.selectedClipId === 0) return { found: false }
        return hl("notes", app.project.selectedClipId)
    }
    function trackHighlight() {
        var tick = highlightTick
        if (!app || !app.project || app.project.selectedTrackId === 0) return { found: false }
        return hl("track", app.project.selectedTrackId)
    }
    function mixHighlight(id) {
        var tick = highlightTick
        return hl("mixer", id)
    }
    function clipHighlight(id) {
        var tick = highlightTick
        return hl("clip", id)
    }
    function formatDb(db) { return Number(db).toFixed(1) + " dB" }
    function formatPan(pan) {
        var v = Number(pan)
        if (Math.abs(v) < 0.005) return "C"
        return (v < 0 ? "L" : "R") + Math.round(Math.abs(v) * 100)
    }
    function targetLabelForContext() {
        var ctx = app.agentActivity.followContext
        if (!ctx || Object.keys(ctx).length === 0) return "Sin contexto seguido aun"
        var label = ctx.targetLabel ? ctx.targetLabel : (ctx.target ? ctx.target : "contexto")
        var extra = []
        if (ctx.trackId) extra.push("pista " + ctx.trackId)
        if (ctx.clipId) extra.push("clip " + ctx.clipId)
        if (ctx.operation) extra.push(ctx.operation)
        return label + (extra.length > 0 ? " · " + extra.join(" · ") : "")
    }
    function surfaceTip(key) {
        for (var i = 0; i < surfaceOptions.length; ++i)
            if (surfaceOptions[i].key === key) return surfaceOptions[i].tip
        return ""
    }
    function modeTip(key) {
        for (var i = 0; i < modeOptions.length; ++i)
            if (modeOptions[i].key === key) return modeOptions[i].tip
        return ""
    }
    function selectedTrackColor() {
        if (!selectedTrackData || !selectedTrackData.color || selectedTrackData.color.length === 0)
            return Theme.blue
        return selectedTrackData.color
    }

    Component.onCompleted: refreshContextInfo()

    Connections {
        target: app.agentActivity.highlights
        function onHighlightChanged() { root.highlightTick++ }
        function onCountChanged() { root.highlightTick++ }
    }
    Connections {
        target: app.project
        function onSelectedTrackIdChanged() { root.refreshContextInfo() }
        function onSelectedClipIdChanged() { root.refreshContextInfo() }
        function onSelectedClipChanged() { root.refreshContextInfo() }
        function onChangeSetApplied() { root.refreshContextInfo() }
        function onRefreshCountChanged() { root.refreshContextInfo() }
        function onNoteCountChanged() { root.refreshContextInfo() }
        function onProjectMetaChanged() { root.refreshContextInfo() }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ------------------------------------------------------------------
        // Barra de Live Follow: modo, cliente, superficie, pausa visual
        // ------------------------------------------------------------------
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: followColumn.implicitHeight + 20
            color: Theme.bg1
            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: Theme.line }

            ColumnLayout {
                id: followColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                anchors.topMargin: 10
                spacing: 7

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Text {
                        text: "LIVE FOLLOW"
                        color: Theme.accent
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        font.weight: Font.DemiBold
                        font.letterSpacing: 1.0
                    }
                    Rectangle { width: 1; height: 14; color: Theme.line }
                    RowLayout {
                        spacing: 4
                        Repeater {
                            model: root.modeOptions
                            delegate: DButton {
                                text: modelData.label
                                iconName: modelData.icon
                                compact: true
                                variant: app.agentActivity.followMode === modelData.key ? "toggle" : "secondary"
                                selected: app.agentActivity.followMode === modelData.key
                                tooltip: modelData.tip
                                Accessible.description: modelData.tip
                                onClicked: app.agentActivity.setFollowMode(modelData.key)
                            }
                        }
                    }
                    Item { Layout.fillWidth: true }
                    RowLayout {
                        spacing: 6
                        Rectangle {
                            width: 7; height: 7; radius: 3.5
                            color: app.client.connectionState === "connected" ? Theme.green
                                   : (app.connectedMode ? Theme.accent : Theme.textSecondary)
                            Layout.alignment: Qt.AlignVCenter
                        }
                        Text {
                            text: app.connectedMode ? (app.agentActivity.followModeLabel === "Overview" ? "Sesion compartida · Overview" : "Sesion compartida · " + app.agentActivity.activeEditorLabel)
                                                    : "Standalone · sin sesion compartida"
                            color: Theme.textSecondary
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeMicro
                            font.features: ({ "tnum": 1 })
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Text {
                        text: "CLIENTE"
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        font.weight: Font.DemiBold
                        font.letterSpacing: 0.8
                    }
                    RowLayout {
                        spacing: 5
                        Repeater {
                            model: app.agentActivity.clients
                            delegate: Rectangle {
                                visible: !model.isLocal
                                height: 28
                                width: chipRow.implicitWidth + 16
                                radius: Theme.radiusControl
                                color: model.selected ? Theme.accentMuted : (chipMouse.containsMouse ? Theme.panel : Theme.panel2)
                                border.width: 1
                                border.color: model.selected ? Theme.accent : Theme.line
                                Accessible.role: Accessible.Button
                                Accessible.name: model.displayName + ", " + model.statusText + ", " + (model.selected ? "seleccionado" : "no seleccionado")
                                RowLayout {
                                    id: chipRow
                                    anchors.centerIn: parent
                                    spacing: 5
                                    Rectangle {
                                        width: 6; height: 6; radius: 3
                                        color: model.connectedKnown ? (model.connected ? Theme.green : Theme.textDisabled) : Theme.textSecondary
                                    }
                                    Text {
                                        text: model.displayName
                                        color: model.selected ? Theme.accent : Theme.text
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeCaption
                                        font.weight: Font.Medium
                                        elide: Text.ElideRight
                                        Layout.maximumWidth: 130
                                    }
                                    Text {
                                        visible: model.operationCount > 0
                                        text: String(model.operationCount)
                                        color: Theme.textSecondary
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                        font.features: ({ "tnum": 1 })
                                    }
                                }
                                ToolTip.visible: chipMouse.containsMouse
                                ToolTip.text: model.displayName + "\n" + model.statusText + "\n" + model.metadataText + "\nActor: " + model.actor + "\nEtiqueta declarada por el cliente (no es prueba de identidad)"
                                ToolTip.delay: 350
                                MouseArea {
                                    id: chipMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: app.agentActivity.followClient(model.actor)
                                }
                            }
                        }
                    }
                    Text {
                        visible: app.agentActivity.selectedClientActor.length === 0
                        text: "Sin cliente externo seleccionado"
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeCaption
                    }
                    Item { Layout.fillWidth: true }
                    DButton {
                        text: app.agentActivity.suspended ? "Reanudar seguimiento" : "Pausar seguimiento visual"
                        iconName: app.agentActivity.suspended ? "play" : "circle-pause"
                        variant: app.agentActivity.suspended ? "primary" : "secondary"
                        compact: true
                        tooltip: "Pausa solo el seguimiento visual (navegacion/highlights). No cancela operaciones locales ni detiene al cliente/agente externo; el control del agente no existe hasta 2B.9."
                        Accessible.description: tooltip
                        onClicked: app.agentActivity.toggleSuspend()
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Rectangle {
                        visible: app.agentActivity.suspended
                        radius: Theme.radiusControl
                        color: Theme.accentMuted
                        border.color: Theme.accent
                        border.width: 1
                        implicitHeight: 20
                        implicitWidth: suspendedText.implicitWidth + 12
                        Text {
                            id: suspendedText
                            anchors.centerIn: parent
                            text: "SOLO VISUAL - el agente externo sigue conectado" + (app.agentActivity.interactionSuspended && app.agentActivity.suspendRemainingMs > 0
                                  ? " ? reanuda en " + (Math.ceil(app.agentActivity.suspendRemainingMs / 100) / 10).toFixed(1) + " s" : "")
                            color: Theme.accent
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeMicro
                            font.weight: Font.DemiBold
                        }
                    }
                    Text {
                        Layout.fillWidth: true
                        text: app.agentActivity.suspended
                              ? (app.agentActivity.suspendReason.length > 0 ? app.agentActivity.suspendReason : "Seguimiento visual pausado")
                              : app.agentActivity.followedClientStatus
                        color: app.agentActivity.suspended ? Theme.accent : Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeCaption
                        elide: Text.ElideRight
                        ToolTip.visible: statusHover.hovered
                        ToolTip.text: app.agentActivity.followedClientStatus + "\n" + app.agentActivity.followedClientStatusDetail
                        ToolTip.delay: 350
                        HoverHandler { id: statusHover }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Text {
                        text: "SEGUIR EN"
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        font.weight: Font.DemiBold
                        font.letterSpacing: 0.6
                    }
                    RowLayout {
                        spacing: 3
                        Repeater {
                            model: root.surfaceOptions
                            delegate: DButton {
                                text: modelData.label
                                compact: true
                                variant: app.agentActivity.followSurface === modelData.key ? "toggle" : "ghost"
                                selected: app.agentActivity.followSurface === modelData.key
                                tooltip: modelData.tip
                                Accessible.description: modelData.tip
                                onClicked: app.agentActivity.setFollowSurface(modelData.key)
                            }
                        }
                    }
                    Rectangle { width: 1; height: 14; color: Theme.line }
                    DButton {
                        text: "Anim."
                        compact: true
                        variant: app.agentActivity.animationsEnabled ? "toggle" : "ghost"
                        selected: app.agentActivity.animationsEnabled
                        tooltip: "Animaciones de highlights activadas/desactivadas (preferencia visual persistente)"
                        onClicked: app.agentActivity.setAnimationsEnabled(!app.agentActivity.animationsEnabled)
                    }
                    DButton {
                        text: "Reducir mov."
                        compact: true
                        variant: app.agentActivity.reduceMotion ? "toggle" : "ghost"
                        selected: app.agentActivity.reduceMotion
                        tooltip: "Reduce el movimiento de la superficie (preferencia visual persistente)"
                        onClicked: app.agentActivity.setReduceMotion(!app.agentActivity.reduceMotion)
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                        text: app.connectedMode
                              ? (app.agentActivity.followedClientStatusDetail.length > 0 ? "Solo hechos verificables de la sesion" : "")
                              : "Sin sesion compartida"
                        color: Theme.textDisabled
                        font.family: Theme.fontFamily
                        font.pixelSize: 9
                    }
                }
            }
        }

        // ------------------------------------------------------------------
        // Franja de highlights temporales (simbolo + etiqueta, no solo color)
        // ------------------------------------------------------------------
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? 40 : 0
            visible: app.agentActivity.highlights.count > 0
            color: Theme.bg0
            border.color: Theme.line
            border.width: 0
            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: Theme.line }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 8
                Text {
                    text: "HIGHLIGHTS"
                    color: Theme.textSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMicro
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.8
                }
                ListView {
                    id: highlightStrip
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    orientation: Qt.Horizontal
                    spacing: 6
                    clip: true
                    model: app.agentActivity.highlights
                    interactive: contentWidth > width
                    delegate: Rectangle {
                        id: hlChip
                        height: 26
                        width: Math.min(280, hlText.implicitWidth + 46)
                        radius: Theme.radiusControl
                        color: root.kindAlpha(model.kind)
                        border.color: root.kindColor(model.kind)
                        border.width: 1
                        opacity: 1
                        Behavior on border.color { enabled: !root.motionReduced; ColorAnimation { duration: Theme.motionView } }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 6
                            anchors.rightMargin: 8
                            spacing: 6
                            Rectangle {
                                width: 16; height: 16; radius: 3
                                color: root.kindColor(model.kind)
                                Text {
                                    anchors.centerIn: parent
                                    text: model.symbol
                                    color: Theme.bg0
                                    font.family: Theme.fontFamily
                                    font.pixelSize: 9
                                    font.weight: Font.Bold
                                }
                            }
                            Text {
                                id: hlText
                                text: model.kindLabel + ": " + model.description
                                color: Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                font.weight: Font.Medium
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                        }
                        ToolTip.visible: hlHover.hovered
                        ToolTip.text: model.kindLabel + " · " + model.description + "\nevSeq " + model.eventSeq + " · rev " + model.revision
                        ToolTip.delay: 350
                        HoverHandler { id: hlHover }
                    }
                }
            }
        }

        // ------------------------------------------------------------------
        // Cabecera de contexto + pestanas de editor (navegacion manual)
        // ------------------------------------------------------------------
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: editorHeader.implicitHeight + 14
            color: Theme.bg0
            ColumnLayout {
                id: editorHeader
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                anchors.topMargin: 8
                spacing: 6
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Text {
                        text: "CONTEXTO"
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        font.weight: Font.DemiBold
                        font.letterSpacing: 0.8
                    }
                    Text {
                        text: app.agentActivity.activeEditorLabel
                        color: Theme.text
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeCaption
                        font.weight: Font.DemiBold
                    }
                    Rectangle {
                        visible: app.agentActivity.followSurface === "context_panel"
                        radius: 3
                        color: Theme.panel2
                        border.color: Theme.line
                        border.width: 1
                        implicitHeight: 20
                        implicitWidth: ctxText.implicitWidth + 12
                        Text {
                            id: ctxText
                            anchors.centerIn: parent
                            text: "Panel contextual · " + root.targetLabelForContext()
                            color: Theme.textSecondary
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeMicro
                            elide: Text.ElideRight
                        }
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                        text: "Nav. " + app.agentActivity.navigationAppliedCount + " · Sup. " + app.agentActivity.navigationSuppressedCount + " · Agrup. " + app.agentActivity.coalescedEvents
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        font.features: ({ "tnum": 1 })
                        ToolTip.visible: navHover.hovered
                        ToolTip.text: "Solicitudes de navegacion semantica aplicadas / suprimidas por modo, pausa o superficie, y eventos agrupados."
                        ToolTip.delay: 350
                        HoverHandler { id: navHover }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Repeater {
                        model: root.editorTabs
                        delegate: DButton {
                            text: modelData.label
                            compact: true
                            variant: app.agentActivity.activeEditor === modelData.key ? "toggle" : "secondary"
                            selected: app.agentActivity.activeEditor === modelData.key
                            tooltip: "Abrir contexto " + modelData.label + " manualmente (interaccion humana: pausa temporalmente el seguimiento si esta en Live Follow)"
                            onClicked: {
                                app.agentActivity.notifyManualInteraction("cambio de editor")
                                app.agentActivity.openEditor(modelData.key)
                            }
                        }
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                        text: "Routing Grid (2B.5) y FX Grid (2B.6) disponibles; Sound Grid y AI Producer: contratos futuros"
                        color: Theme.textDisabled
                        font.family: Theme.fontFamily
                        font.pixelSize: 9
                        elide: Text.ElideRight
                    }
                }
            }
        }

        // ------------------------------------------------------------------
        // Editor contextual activo
        // ------------------------------------------------------------------
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            // ============================ ARRANGEMENT ============================
            Item {
                anchors.fill: parent
                visible: app.agentActivity.activeEditor === "arrangement"
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8
                    DSectionHeader {
                        Layout.fillWidth: true
                        text: app.project.selectedTrackId !== 0
                              ? ("Arrangement · " + (root.selectedTrackData.name ? root.selectedTrackData.name : ""))
                              : "Arrangement"
                        meta: app.project.trackCount + " pistas · " + app.project.clipCount + " clips"
                    }
                    Rectangle {
                        visible: root.trackHighlight().found === true
                        Layout.fillWidth: true
                        implicitHeight: 26
                        radius: Theme.radiusControl
                        color: root.kindAlpha(root.trackHighlight().kind)
                        border.color: root.kindColor(root.trackHighlight().kind)
                        border.width: 1
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            spacing: 6
                            Text {
                                text: root.trackHighlight().found ? (root.trackHighlight().symbol + "  " + root.trackHighlight().kindLabel) : ""
                                color: root.kindColor(root.trackHighlight().kind)
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                font.weight: Font.Bold
                            }
                            Text {
                                text: root.trackHighlight().found ? root.trackHighlight().description : ""
                                color: Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeCaption
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            Text {
                                text: root.trackHighlight().found ? ("seq " + root.trackHighlight().eventSeq + " · rev " + root.trackHighlight().revision) : ""
                                color: Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                font.features: ({ "tnum": 1 })
                            }
                        }
                    }
                    // Linea temporal real con los clips de la pista seleccionada
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 86
                        color: Theme.bg1
                        radius: Theme.radiusControl
                        border.color: Theme.line
                        border.width: 1
                        clip: true
                        visible: app.project.selectedTrackId !== 0 && app.project.trackClips.count > 0
                        Item {
                            anchors.fill: parent
                            anchors.margins: 8
                            Repeater {
                                model: app.project.trackClips
                                delegate: Rectangle {
                                    readonly property real span: Math.max(7680, app.project.maxClipEndTick())
                                    x: (model.startTick / span) * parent.width
                                    y: 6 + (model.clipIndex % 3) * 20
                                    width: Math.max(18, (Math.max(1, model.lengthTicks) / span) * parent.width)
                                    height: 16
                                    radius: 3
                                    color: model.kind === "midi" ? Qt.rgba(0.32, 0.64, 0.94, 0.22) : Qt.rgba(0.35, 0.80, 0.51, 0.20)
                                    border.width: model.clipId === app.project.selectedClipId || root.clipHighlight(model.clipId).found ? 1 : 0
                                    border.color: root.clipHighlight(model.clipId).found ? root.kindColor(root.clipHighlight(model.clipId).kind) : Theme.blue
                                    Text {
                                        anchors.left: parent.left
                                        anchors.leftMargin: 4
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: model.name
                                        color: Theme.text
                                        font.family: Theme.fontFamily
                                        font.pixelSize: 9
                                        elide: Text.ElideRight
                                        width: Math.max(0, parent.width - 8)
                                    }
                                }
                            }
                        }
                    }
                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        ListView {
                            anchors.fill: parent
                            clip: true
                            spacing: 3
                            model: app.project.trackClips
                            visible: count > 0
                            delegate: Rectangle {
                                width: ListView.view ? ListView.view.width : 400
                                height: 40
                                radius: Theme.radiusControl
                                property var clipHl: root.clipHighlight(model.clipId)
                                color: model.clipId === app.project.selectedClipId ? Theme.panel2 : (clipMouse.containsMouse ? Theme.panel : Theme.bg1)
                                border.width: 1
                                border.color: clipHl.found ? root.kindColor(clipHl.kind) : (model.clipId === app.project.selectedClipId ? Theme.blue : Theme.line)
                                Accessible.role: Accessible.ListItem
                                Accessible.name: model.name + ", " + model.kind + ", " + model.startTick + " ticks, " + model.noteCount + " notas"
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 8
                                    anchors.rightMargin: 8
                                    spacing: 8
                                    Rectangle {
                                        width: 38; height: 18; radius: 3
                                        color: model.kind === "midi" ? Qt.rgba(0.32, 0.64, 0.94, 0.16) : Qt.rgba(0.35, 0.80, 0.51, 0.16)
                                        Text {
                                            anchors.centerIn: parent
                                            text: model.kind === "midi" ? "MIDI" : "AUDIO"
                                            color: model.kind === "midi" ? Theme.blue : Theme.green
                                            font.family: Theme.fontFamily
                                            font.pixelSize: 8
                                            font.weight: Font.DemiBold
                                        }
                                    }
                                    Text {
                                        text: model.name
                                        color: Theme.text
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeCaption
                                        font.weight: Font.Medium
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                    Text {
                                        text: "inicio " + model.startTick + " · " + model.lengthTicks + " ticks" + (model.kind === "midi" ? " · " + model.noteCount + " notas" : "")
                                        color: Theme.textSecondary
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                        font.features: ({ "tnum": 1 })
                                    }
                                    Text {
                                        visible: clipHl.found
                                        text: clipHl.found ? (clipHl.symbol + " " + clipHl.kindLabel) : ""
                                        color: root.kindColor(clipHl.kind)
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                        font.weight: Font.DemiBold
                                    }
                                }
                                MouseArea {
                                    id: clipMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        app.agentActivity.notifyManualInteraction("seleccion de clip")
                                        app.project.selectClip(model.clipId)
                                    }
                                }
                            }
                        }
                        DEmptyState {
                            anchors.centerIn: parent
                            width: Math.min(320, parent.width - 32)
                            visible: app.project.selectedTrackId === 0
                            iconName: "list-music"
                            title: "Selecciona una pista"
                            description: "El seguimiento de un agente externo selecciona automaticamente pista y clip; tambien puedes elegir una pista en el panel izquierdo."
                        }
                        DEmptyState {
                            anchors.centerIn: parent
                            width: Math.min(320, parent.width - 32)
                            visible: app.project.selectedTrackId !== 0 && app.project.trackClips.count === 0
                            iconName: "folder"
                            title: "Sin clips en esta pista"
                            description: "La pista seleccionada aun no tiene clips MIDI ni de audio."
                        }
                    }
                }
            }

            // ============================ PIANO ROLL ============================
            Item {
                anchors.fill: parent
                visible: app.agentActivity.activeEditor === "piano_roll"
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8
                    DSectionHeader {
                        Layout.fillWidth: true
                        text: app.project.selectedClipId !== 0 && app.project.selectedClipKind === "midi"
                              ? ("Piano Roll · " + app.project.selectedClipName)
                              : "Piano Roll"
                        meta: app.project.noteCount + " notas · clip " + app.project.selectedClipId
                    }
                    Rectangle {
                        id: notesBanner
                        property var h: root.notesHighlight()
                        visible: h.found === true
                        Layout.fillWidth: true
                        implicitHeight: 26
                        radius: Theme.radiusControl
                        color: root.kindAlpha(h.kind)
                        border.color: root.kindColor(h.kind)
                        border.width: 1
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            spacing: 6
                            Text {
                                text: notesBanner.h.found ? (notesBanner.h.symbol + "  " + notesBanner.h.kindLabel) : ""
                                color: root.kindColor(notesBanner.h.kind)
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                font.weight: Font.Bold
                            }
                            Text {
                                text: notesBanner.h.found ? notesBanner.h.description : ""
                                color: Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeCaption
                                font.weight: Font.Medium
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            Text {
                                text: notesBanner.h.found ? ("rev " + notesBanner.h.revision + " · seq " + notesBanner.h.eventSeq) : ""
                                color: Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                font.features: ({ "tnum": 1 })
                            }
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumHeight: 170
                        color: Theme.bg1
                        radius: Theme.radiusControl
                        border.color: notesBanner.h.found ? root.kindColor(notesBanner.h.kind) : Theme.line
                        border.width: 1
                        clip: true
                        MidiPreviewItem {
                            id: midiPreview
                            anchors.fill: parent
                            anchors.margins: 1
                            notesModel: app.project.notes
                            clipLengthTicks: root.selectedClipData.lengthTicks ? root.selectedClipData.lengthTicks : 0
                            highlightKind: root.notesHighlight().found ? root.notesHighlight().kind : ""
                            noteColor: root.selectedTrackColor()
                        }
                        // Etiquetas de rango de pitch (min/max reales)
                        DEmptyState {
                            anchors.centerIn: parent
                            width: Math.min(320, parent.width - 32)
                            visible: app.project.selectedClipId === 0
                            iconName: "piano"
                            title: "Selecciona un clip MIDI"
                            description: "Las notas se cargan con midi.get_clip desde el estado autoritativo del daemon."
                        }
                        DEmptyState {
                            anchors.centerIn: parent
                            width: Math.min(320, parent.width - 32)
                            visible: app.project.selectedClipId !== 0 && app.project.selectedClipKind === "audio"
                            iconName: "audio-lines"
                            title: "Clip de audio"
                            description: "Los clips de audio no contienen notas MIDI."
                        }
                        DEmptyState {
                            anchors.centerIn: parent
                            width: Math.min(320, parent.width - 32)
                            visible: app.project.selectedClipId !== 0 && app.project.selectedClipKind === "midi" && app.project.noteCount === 0
                            iconName: "piano"
                            title: "Clip sin notas"
                            description: "El clip MIDI seleccionado no tiene notas."
                        }
                    }
                    // Lista real de notas (acceso a detalle, virtualizada)
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 118
                        color: Theme.bg1
                        radius: Theme.radiusControl
                        border.color: Theme.line
                        border.width: 1
                        clip: true
                        ListView {
                            anchors.fill: parent
                            anchors.margins: 4
                            clip: true
                            spacing: 1
                            model: app.project.notes
                            visible: app.project.noteCount > 0
                            delegate: Rectangle {
                                width: ListView.view ? ListView.view.width : 400
                                height: 22
                                radius: 2
                                color: noteRowMouse.containsMouse ? Theme.panel : "transparent"
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 6
                                    anchors.rightMargin: 6
                                    spacing: 8
                                    Text {
                                        text: root.pitchName(model.pitch)
                                        color: root.selectedTrackColor()
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeCaption
                                        font.weight: Font.DemiBold
                                        Layout.preferredWidth: 34
                                    }
                                    Text {
                                        text: "pitch " + model.pitch
                                        color: Theme.text
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                        font.features: ({ "tnum": 1 })
                                        Layout.preferredWidth: 58
                                    }
                                    Text {
                                        text: "inicio " + model.startTick + " · dur " + model.lengthTicks
                                        color: Theme.textSecondary
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                        font.features: ({ "tnum": 1 })
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                    }
                                    Rectangle {
                                        width: 52; height: 4; radius: 2; color: Theme.panel2
                                        Layout.alignment: Qt.AlignVCenter
                                        Rectangle {
                                            width: parent.width * Math.max(0, Math.min(1, model.velocity / 127))
                                            height: parent.height; radius: 2; color: Theme.accent
                                        }
                                    }
                                    Text {
                                        text: String(model.velocity)
                                        color: Theme.textSecondary
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                        font.features: ({ "tnum": 1 })
                                        Layout.preferredWidth: 22
                                        horizontalAlignment: Text.AlignRight
                                    }
                                }
                                MouseArea { id: noteRowMouse; anchors.fill: parent; hoverEnabled: true }
                            }
                        }
                        Text {
                            anchors.centerIn: parent
                            visible: app.project.noteCount === 0
                            text: "Sin notas para mostrar"
                            color: Theme.textSecondary
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeCaption
                        }
                    }
                }
            }

            // ============================ CHANNEL RACK ============================
            Item {
                anchors.fill: parent
                visible: app.agentActivity.activeEditor === "channel_rack"
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8
                    DSectionHeader { Layout.fillWidth: true; text: "Channel Rack"; meta: app.project.trackCount + " pistas" }
                    ListView {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 3
                        model: app.project.tracks
                        delegate: Rectangle {
                            property var trHl: root.hl("track", model.trackId)
                            width: ListView.view ? ListView.view.width : 400
                            height: 42
                            radius: Theme.radiusControl
                            color: model.trackId === app.project.selectedTrackId ? Theme.panel2 : (rackMouse.containsMouse ? Theme.panel : Theme.bg1)
                            border.width: 1
                            border.color: trHl.found ? root.kindColor(trHl.kind) : (model.trackId === app.project.selectedTrackId ? Theme.accent : Theme.line)
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 8
                                anchors.rightMargin: 8
                                spacing: 8
                                Rectangle { width: 3; height: 24; radius: 1.5; color: Theme.trackColor(model.trackIndex) }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0
                                    Text {
                                        text: model.name
                                        color: Theme.text
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeCaption
                                        font.weight: Font.Medium
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                    Text {
                                        text: model.kind.toUpperCase() + (model.instrumentLabel.length > 0 ? " · " + model.instrumentLabel : " · sin instrumento")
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
                                Text {
                                    visible: trHl.found
                                    text: trHl.found ? (trHl.symbol + " " + trHl.kindLabel) : ""
                                    color: root.kindColor(trHl.kind)
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeMicro
                                    font.weight: Font.DemiBold
                                }
                            }
                            MouseArea {
                                id: rackMouse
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
                }
            }

            // ============================ DEVICE RACK ============================
            Item {
                anchors.fill: parent
                visible: app.agentActivity.activeEditor === "device_rack"
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8
                    DSectionHeader {
                        Layout.fillWidth: true
                        text: root.selectedTrackData.found ? ("Device Rack · " + root.selectedTrackData.name) : "Device Rack"
                        meta: app.project.selectedTrackId !== 0 ? ("pista " + app.project.selectedTrackId) : "sin pista seleccionada"
                    }
                    Text {
                        visible: app.project.selectedTrackId === 0
                        Layout.fillWidth: true
                        text: "Selecciona o sigue una pista para inspeccionar su instrumento y cadena de efectos."
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeCaption
                        wrapMode: Text.WordWrap
                    }
                    Rectangle {
                        visible: app.project.selectedTrackId !== 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: 152
                        radius: Theme.radiusCard
                        color: Theme.bg1
                        border.color: root.hl("instrument", app.project.selectedTrackId).found ? root.kindColor(root.hl("instrument", app.project.selectedTrackId).kind) : Theme.line
                        border.width: 1
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 6
                            RowLayout {
                                Layout.fillWidth: true
                                DSectionHeader { Layout.fillWidth: true; text: "Instrumento"; meta: root.selectedTrackData.kind ? root.selectedTrackData.kind.toUpperCase() : "" }
                                Text {
                                    property var ih: root.hl("instrument", app.project.selectedTrackId)
                                    visible: ih.found === true
                                    text: ih.found ? (ih.symbol + " " + ih.kindLabel + " · " + ih.description) : ""
                                    color: root.kindColor(ih.found ? ih.kind : "modified")
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeMicro
                                    font.weight: Font.DemiBold
                                    elide: Text.ElideRight
                                    Layout.maximumWidth: 280
                                }
                            }
                            Text {
                                text: root.selectedTrackData.instrumentLabel && root.selectedTrackData.instrumentLabel.length > 0
                                      ? root.selectedTrackData.instrumentLabel
                                      : "Sin instrumento asignado"
                                color: Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: 16
                                font.weight: Font.DemiBold
                            }
                            GridLayout {
                                Layout.fillWidth: true
                                columns: 2
                                columnSpacing: 10
                                rowSpacing: 4
                                Text { text: "Tipo"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro }
                                Text { text: root.selectedTrackData.instrumentKind && root.selectedTrackData.instrumentKind.length > 0 ? root.selectedTrackData.instrumentKind : "—"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; elide: Text.ElideRight; Layout.fillWidth: true }
                                Text { text: "Preset"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro }
                                Text { text: root.selectedTrackData.instrumentPreset && root.selectedTrackData.instrumentPreset.length > 0 ? root.selectedTrackData.instrumentPreset : "—"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; elide: Text.ElideRight; Layout.fillWidth: true }
                                Text { text: "Parámetros"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro }
                                Text {
                                    text: root.selectedTrackData.instrumentParams && root.selectedTrackData.instrumentParams.length > 0
                                          ? root.selectedTrackData.instrumentParams
                                          : "Sin parámetros expuestos por el modelo en esta sesión"
                                    color: Theme.text
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeCaption
                                    font.features: ({ "tnum": 1 })
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                            }
                        }
                    }
                    Rectangle {
                        visible: app.project.selectedTrackId !== 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: 84
                        radius: Theme.radiusCard
                        color: Theme.bg1
                        border.color: Theme.line
                        border.width: 1
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 6
                            DSectionHeader { Layout.fillWidth: true; text: "Cadena de efectos"; meta: "pista " + app.project.selectedTrackId }
                            Text {
                                text: root.selectedTrackData.effectsSummary && root.selectedTrackData.effectsSummary.length > 0
                                      ? root.selectedTrackData.effectsSummary
                                      : "Sin efectos"
                                color: Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeCaption
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            Text {
                                text: "Los cambios de instrumento/efectos confirmados generan highlight temporal y actividad; los parámetros mostrados provienen del proyecto autoritativo."
                                color: Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }
                    }
                    Rectangle {
                        visible: app.project.selectedTrackId !== 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: 96
                        radius: Theme.radiusCard
                        color: Theme.bg1
                        border.color: Theme.line
                        border.width: 1
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 6
                            RowLayout {
                                Layout.fillWidth: true
                                DSectionHeader { Layout.fillWidth: true; text: "FX Grid"; meta: app.fxGrid.instances.length + " dispositivos" }
                                DButton {
                                    text: "Abrir FX Grid"
                                    compact: true
                                    variant: "primary"
                                    tooltip: "Abrir el editor modular FX Grid (Fase 2B.6)"
                                    onClicked: {
                                        app.agentActivity.notifyManualInteraction("abrir fx grid")
                                        app.agentActivity.openEditor("fx_grid")
                                    }
                                }
                            }
                            Text {
                                Layout.fillWidth: true
                                text: app.fxGrid.instances.length > 0
                                      ? ("Dispositivos: " + app.fxGrid.instances.map(function(i) { return i.name }).join(", "))
                                      : "Sin dispositivos FX Grid. Crea uno desde Master o desde una pista via fxgrid.create o FX Grid > Crear Master FX."
                                color: Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                elide: Text.ElideRight
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                DButton {
                                    text: "Crear en pista seleccionada"
                                    compact: true
                                    enabled: app.project.selectedTrackId !== 0
                                    onClicked: {
                                        app.agentActivity.notifyManualInteraction("crear fx grid")
                                        app.fxGrid.createInstance(app.project.selectedTrackId, "FX Grid")
                                        app.agentActivity.openEditor("fx_grid")
                                    }
                                }
                                DButton {
                                    text: "Crear en Master"
                                    compact: true
                                    onClicked: {
                                        app.agentActivity.notifyManualInteraction("crear fx grid master")
                                        app.fxGrid.createInstance(0, "FX Grid Master")
                                        app.agentActivity.openEditor("fx_grid")
                                    }
                                }
                            }
                        }
                    }
                    Item { Layout.fillHeight: true }
                }
            }

            // ============================ MIXER ============================
            Item {
                anchors.fill: parent
                visible: app.agentActivity.activeEditor === "mixer"
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8
                    DSectionHeader {
                        Layout.fillWidth: true
                        text: "Mixer"
                        meta: root.selectedTrackData.found ? root.selectedTrackData.name : "sin pista seleccionada"
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 176
                            radius: Theme.radiusCard
                            color: Theme.bg1
                            border.color: root.mixHighlight(app.project.selectedTrackId).found ? root.kindColor(root.mixHighlight(app.project.selectedTrackId).kind) : Theme.line
                            border.width: 1
                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 12
                                spacing: 6
                                RowLayout {
                                    Layout.fillWidth: true
                                    DSectionHeader { Layout.fillWidth: true; text: root.selectedTrackData.found ? root.selectedTrackData.name : "Canal"; meta: "pista " + app.project.selectedTrackId }
                                    Text {
                                        property var mh: root.mixHighlight(app.project.selectedTrackId)
                                        visible: mh.found === true
                                        text: mh.found ? (mh.symbol + " " + mh.kindLabel) : ""
                                        color: root.kindColor(mh.found ? mh.kind : "modified")
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                        font.weight: Font.DemiBold
                                    }
                                }
                                Text {
                                    text: root.selectedTrackData.found ? ("Ganancia  " + root.formatDb(root.selectedTrackData.gainDb) + "    Pan  " + root.formatPan(root.selectedTrackData.pan)) : "—"
                                    color: Theme.text
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeCaption
                                    font.features: ({ "tnum": 1 })
                                }
                                // Fader real de ganancia (-60..24 dB)
                                Rectangle {
                                    Layout.fillWidth: true
                                    height: 10; radius: 5; color: Theme.panel2
                                    Rectangle {
                                        anchors.left: parent.left
                                        anchors.verticalCenter: parent.verticalCenter
                                        height: parent.height; radius: 5
                                        width: parent.width * Math.max(0, Math.min(1, ((root.selectedTrackData.gainDb ? root.selectedTrackData.gainDb : 0) + 60) / 84))
                                        color: Theme.accent
                                    }
                                }
                                RowLayout {
                                    spacing: 6
                                    Rectangle {
                                        visible: root.selectedTrackData.mute === true
                                        radius: 3; color: Qt.rgba(1.0, 0.42, 0.42, 0.14); border.color: Theme.red; border.width: 1
                                        implicitHeight: 18; implicitWidth: 48
                                        Text { anchors.centerIn: parent; text: "MUTE"; color: Theme.red; font.family: Theme.fontFamily; font.pixelSize: 8; font.weight: Font.Bold }
                                    }
                                    Rectangle {
                                        visible: root.selectedTrackData.solo === true
                                        radius: 3; color: Theme.accentMuted; border.color: Theme.accent; border.width: 1
                                        implicitHeight: 18; implicitWidth: 48
                                        Text { anchors.centerIn: parent; text: "SOLO"; color: Theme.accent; font.family: Theme.fontFamily; font.pixelSize: 8; font.weight: Font.Bold }
                                    }
                                    Text {
                                        visible: !(root.selectedTrackData.mute === true || root.selectedTrackData.solo === true)
                                        text: "Sin mute/solo"
                                        color: Theme.textSecondary
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                    }
                                }
                            }
                        }
                        Rectangle {
                            Layout.preferredWidth: 168
                            Layout.preferredHeight: 176
                            radius: Theme.radiusCard
                            color: Theme.bg1
                            border.color: root.mixHighlight(0).found ? root.kindColor(root.mixHighlight(0).kind) : Theme.line
                            border.width: 1
                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 12
                                spacing: 6
                                DSectionHeader { Layout.fillWidth: true; text: "Master"; meta: "proyecto" }
                                Text {
                                    text: root.formatDb(app.project.masterGainDb)
                                    color: Theme.text
                                    font.family: Theme.fontFamily
                                    font.pixelSize: 18
                                    font.weight: Font.DemiBold
                                    font.features: ({ "tnum": 1 })
                                }
                                Rectangle {
                                    Layout.fillWidth: true
                                    height: 10; radius: 5; color: Theme.panel2
                                    Rectangle {
                                        anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter
                                        height: parent.height; radius: 5
                                        width: parent.width * Math.max(0, Math.min(1, (app.project.masterGainDb + 60) / 72))
                                        color: Theme.green
                                    }
                                }
                                Text {
                                    property var mh: root.mixHighlight(0)
                                    visible: mh.found === true
                                    text: mh.found ? (mh.symbol + " " + mh.kindLabel + ": " + mh.description) : ""
                                    color: root.kindColor(mh.found ? mh.kind : "modified")
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeMicro
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                                Text {
                                    text: "Master gain del proyecto"
                                    color: Theme.textSecondary
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeMicro
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }
                            }
                        }
                    }
                    ListView {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 2
                        model: app.project.tracks
                        delegate: Rectangle {
                            width: ListView.view ? ListView.view.width : 400
                            height: 26
                            radius: 3
                            color: model.trackId === app.project.selectedTrackId ? Theme.panel2 : (mixRow.containsMouse ? Theme.panel : "transparent")
                            border.width: model.trackId === app.project.selectedTrackId ? 1 : 0
                            border.color: root.mixHighlight(model.trackId).found ? root.kindColor(root.mixHighlight(model.trackId).kind) : Theme.accent
                            RowLayout {
                                anchors.fill: parent; anchors.leftMargin: 6; anchors.rightMargin: 6; spacing: 8
                                Text { text: model.name; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; elide: Text.ElideRight; Layout.fillWidth: true }
                                Text { text: root.formatDb(model.gainDb); color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; font.features: ({ "tnum": 1 }); Layout.preferredWidth: 58; horizontalAlignment: Text.AlignRight }
                                Text { text: root.formatPan(model.pan); color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; font.features: ({ "tnum": 1 }); Layout.preferredWidth: 30; horizontalAlignment: Text.AlignRight }
                                Text { visible: model.mute || model.solo; text: (model.mute ? "M" : "") + (model.solo ? "S" : ""); color: Theme.accent; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; font.weight: Font.Bold }
                            }
                            MouseArea {
                                id: mixRow; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    app.agentActivity.notifyManualInteraction("seleccion de pista")
                                    app.project.selectTrack(model.trackId)
                                }
                            }
                        }
                    }
                }
            }

            // ============================ AUTOMATION ============================
            Item {
                anchors.fill: parent
                visible: app.agentActivity.activeEditor === "automation"
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8
                    DSectionHeader { Layout.fillWidth: true; text: "Automation"; meta: "contrato semántico" }
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 52
                        radius: Theme.radiusControl
                        color: Theme.bg1
                        border.color: Theme.line
                        border.width: 1
                        ColumnLayout {
                            anchors.fill: parent; anchors.margins: 8; spacing: 2
                            Text { text: "Contexto seguido: " + root.targetLabelForContext(); color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; font.weight: Font.Medium; elide: Text.ElideRight; Layout.fillWidth: true }
                            Text { text: "Superficie de validación 2B.3: navegación semántica y highlights de automatización; el editor completo de lanes llega en Fase 3."; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; elide: Text.ElideRight; Layout.fillWidth: true }
                        }
                    }
                    DSectionHeader { Layout.fillWidth: true; text: "Highlights de automatización"; meta: "temporales" }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Repeater {
                            model: app.agentActivity.highlights
                            delegate: Rectangle {
                                visible: model.entityType === "automation" || model.entityType === "project"
                                Layout.fillWidth: true
                                implicitHeight: 28
                                radius: Theme.radiusControl
                                color: root.kindAlpha(model.kind)
                                border.color: root.kindColor(model.kind)
                                border.width: 1
                                RowLayout {
                                    anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 8; spacing: 6
                                    Text { text: model.symbol + " " + model.kindLabel; color: root.kindColor(model.kind); font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; font.weight: Font.DemiBold }
                                    Text { text: model.description; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; elide: Text.ElideRight; Layout.fillWidth: true }
                                    Text { text: "seq " + model.eventSeq; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; font.features: ({ "tnum": 1 }) }
                                }
                            }
                        }
                        Text {
                            visible: app.agentActivity.highlights.count === 0
                            text: "Sin highlights activos. Los cambios confirmados de automatización aparecerán aquí y en la actividad."
                            color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; wrapMode: Text.WordWrap
                        }
                    }
                    Item { Layout.fillHeight: true }
                }
            }

            // ============================ ROUTING GRID ============================
            RoutingGridSurface {
                anchors.fill: parent
            }

            // ============================ FX GRID ============================
            FxGridSurface {
                anchors.fill: parent
            }

            // ============================ OVERVIEW ============================
            Item {
                anchors.fill: parent
                visible: app.agentActivity.activeEditor === "overview"
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Rectangle {
                            Layout.fillWidth: true; implicitHeight: 58; radius: Theme.radiusCard; color: Theme.bg1; border.color: Theme.line; border.width: 1
                            ColumnLayout { anchors.fill: parent; anchors.margins: 8; spacing: 2
                                Text { text: app.project.projectName; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; font.weight: Font.DemiBold; elide: Text.ElideRight; Layout.fillWidth: true }
                                Text { text: "Proyecto · rev " + app.client.revision + " · evSeq " + app.client.eventSeq; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; font.features: ({ "tnum": 1 }) }
                            }
                        }
                        Rectangle {
                            Layout.preferredWidth: 155; implicitHeight: 58; radius: Theme.radiusCard; color: Theme.bg1; border.color: Theme.line; border.width: 1
                            ColumnLayout { anchors.fill: parent; anchors.margins: 8; spacing: 2
                                Text { text: "Seguimiento"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro }
                                Text { text: app.agentActivity.followModeLabel + (app.agentActivity.suspended ? " (pausa visual)" : ""); color: app.agentActivity.suspended ? Theme.accent : Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; font.weight: Font.DemiBold; elide: Text.ElideRight; Layout.fillWidth: true }
                                Text { text: app.agentActivity.selectedClientLabel; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; elide: Text.ElideRight; Layout.fillWidth: true }
                            }
                        }
                        Rectangle {
                            Layout.preferredWidth: 165; implicitHeight: 58; radius: Theme.radiusCard; color: Theme.bg1; border.color: Theme.line; border.width: 1
                            ColumnLayout { anchors.fill: parent; anchors.margins: 8; spacing: 2
                                Text { text: "Actividad / Highlights"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro }
                                Text { text: app.agentActivity.activity.count + " grupos · " + app.agentActivity.highlights.count + " highlights"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; font.weight: Font.DemiBold; elide: Text.ElideRight; Layout.fillWidth: true }
                                Text { text: "Datos reales de sesión"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro }
                            }
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        spacing: 10
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: 4
                            DSectionHeader { Layout.fillWidth: true; text: "Pistas"; meta: app.project.trackCount + " · " + app.project.clipCount + " clips · " + app.project.noteCount + " notas" }
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                color: Theme.bg1
                                radius: Theme.radiusControl
                                border.color: Theme.line
                                border.width: 1
                                clip: true
                                ListView {
                                    anchors.fill: parent
                                    anchors.margins: 4
                                    clip: true
                                    spacing: 2
                                    model: app.project.tracks
                                    delegate: Rectangle {
                                        property var trHl: root.hl("track", model.trackId)
                                        width: ListView.view ? ListView.view.width : 300
                                        height: 38
                                        radius: 3
                                        color: model.trackId === app.project.selectedTrackId ? Theme.panel2 : "transparent"
                                        border.color: trHl.found ? root.kindColor(trHl.kind) : "transparent"
                                        border.width: trHl.found ? 1 : 0
                                        RowLayout {
                                            anchors.fill: parent; anchors.leftMargin: 6; anchors.rightMargin: 6; spacing: 6
                                            Rectangle { width: 3; height: 22; radius: 1.5; color: Theme.trackColor(model.trackIndex) }
                                            ColumnLayout {
                                                Layout.fillWidth: true; spacing: 0
                                                Text { text: model.name; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; font.weight: Font.Medium; elide: Text.ElideRight; Layout.fillWidth: true }
                                                Text { text: model.kind.toUpperCase() + " · " + model.midiClipCount + "M " + model.audioClipCount + "A" + (model.instrumentLabel.length > 0 ? " · " + model.instrumentLabel : ""); color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight; Layout.fillWidth: true }
                                            }
                                            Text { visible: trHl.found; text: trHl.found ? trHl.symbol : ""; color: root.kindColor(trHl.kind); font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; font.weight: Font.Bold }
                                        }
                                    }
                                }
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: 4
                            DSectionHeader { Layout.fillWidth: true; text: "Clips"; meta: app.project.clipCount + " reales" }
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                color: Theme.bg1
                                radius: Theme.radiusControl
                                border.color: Theme.line
                                border.width: 1
                                clip: true
                                ListView {
                                    anchors.fill: parent
                                    anchors.margins: 4
                                    clip: true
                                    spacing: 2
                                    model: app.project.clips
                                    delegate: Rectangle {
                                        property var clipHl: root.clipHighlight(model.clipId)
                                        width: ListView.view ? ListView.view.width : 300
                                        height: 34
                                        radius: 3
                                        color: "transparent"
                                        border.color: clipHl.found ? root.kindColor(clipHl.kind) : "transparent"
                                        border.width: clipHl.found ? 1 : 0
                                        RowLayout {
                                            anchors.fill: parent; anchors.leftMargin: 6; anchors.rightMargin: 6; spacing: 6
                                            Rectangle { width: 30; height: 16; radius: 2; color: model.kind === "midi" ? Qt.rgba(0.32, 0.64, 0.94, 0.16) : Qt.rgba(0.35, 0.80, 0.51, 0.16)
                                                Text { anchors.centerIn: parent; text: model.kind === "midi" ? "MID" : "AUD"; color: model.kind === "midi" ? Theme.blue : Theme.green; font.family: Theme.fontFamily; font.pixelSize: 8; font.weight: Font.DemiBold } }
                                            ColumnLayout {
                                                Layout.fillWidth: true; spacing: 0
                                                Text { text: model.name; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; font.weight: Font.Medium; elide: Text.ElideRight; Layout.fillWidth: true }
                                                Text { text: "pista " + model.trackId + (model.kind === "midi" ? " · " + model.noteCount + " notas" : "") + " · inicio " + model.startTick; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight; Layout.fillWidth: true }
                                            }
                                            Text { visible: clipHl.found; text: clipHl.found ? clipHl.symbol : ""; color: root.kindColor(clipHl.kind); font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; font.weight: Font.Bold }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
