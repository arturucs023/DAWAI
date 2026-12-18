// RoutingGridSurface (Fase 2B.5): editor real de Routing Grid.
// Consume exclusivamente app.routing (snapshot + ChangeSets del Dispatcher) y
// app.project/app.agentActivity. No guarda estado musical ni duplica el grafo:
// cada interaccion emite comandos routing.* / mixer.* y la vista se reconcilia
// con la respuesta autoritativa. Los medidores muestran telemetria real del
// motor en vivo; sin motor no se simula senal.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    anchors.fill: parent
    visible: app.agentActivity.activeEditor === "routing_grid"
    objectName: "routingGridSurface"

    property alias graph: canvasView
    property bool inspectorVisible: true
    property bool creatingBus: true
    property string copiedConnectionId: ""
    property var copiedConnectionData: ({
        source: "", target: "", kind: "", sendMode: "post_fader", gainDb: 0, targetEffectId: 0
    })
    property string lastMessage: ""
    property bool lastOk: true
    property string pendingFollowKey: ""

    readonly property var selNode: app.routing.selectedNodeInfo
    readonly property var selConn: app.routing.selectedConnectionInfo
    readonly property bool isMulti: selNode.multi === true
    readonly property bool hasNodeSel: !isMulti && selNode.id !== undefined && String(selNode.id).length > 0
    readonly property bool hasConnSel: selConn.id !== undefined && String(selConn.id).length > 0
    readonly property bool nodeHasTrackControls: hasNodeSel && selNode.kind !== "master" && Number(selNode.trackId) > 0
    readonly property bool isMasterSel: hasNodeSel && selNode.kind === "master"
    readonly property bool textInputFocused: searchField.activeFocus || createNameField.activeFocus ||
                                             nodeGainField.activeFocus || nodePanField.activeFocus ||
                                             masterGainField.activeFocus || connGainField.activeFocus
    readonly property var nodeLevel: {
        var rev = app.routing.levelsRevision
        return root.hasNodeSel ? app.routing.levelForNode(root.selNode.id) : ({ available: false })
    }
    readonly property var followedContext: app.agentActivity.followContext
    readonly property string followChipText: {
        if (!followedContext || Object.keys(followedContext).length === 0) return "Follow: sin contexto"
        if (followedContext.target !== "routing_grid") return "Follow: " + (followedContext.targetLabel ? followedContext.targetLabel : followedContext.target)
        if (followedContext.routingEntityType === "routing_connection")
            return "Follow: conexion " + followedContext.routingId
        if (followedContext.routingId) return "Follow: nodo " + followedContext.routingId
        return "Follow: Routing Grid"
    }
    readonly property var latencyNodes: {
        var tick = app.routing.revision + app.routing.nodeCount + app.routing.outputLatencySamples
        var out = []
        var nodes = app.routing.nodes
        for (var i = 0; i < nodes.length && out.length < 8; ++i) {
            var nd = nodes[i]
            if (Number(nd.chainLatencySamples || 0) > 0 || Number(nd.nodeLatencySamples || 0) > 0)
                out.push(nd)
        }
        return out
    }

    function nodeTypeLabel(nd) {
        if (!nd || !nd.id) return ""
        if (nd.kind === "master") return "MASTER"
        if (nd.kind === "bus") return "BUS"
        if (nd.kind === "return") return "RETURN"
        if (nd.trackKind === "audio") return "PISTA AUDIO"
        if (nd.trackKind === "midi" || nd.instrumentKind) return "PISTA MIDI"
        return String(nd.type ? nd.type : nd.kind).toUpperCase()
    }
    function nodeColorOf(nd) {
        if (!nd) return Theme.accent
        var md = nd.metadata ? nd.metadata : null
        if (md && md.ui && md.ui.color && String(md.ui.color).length > 0) return md.ui.color
        if (nd.color && String(nd.color).length > 0) return nd.color
        if (nd.kind === "master") return Theme.accent
        if (nd.kind === "return") return "#3EC4C4"
        if (nd.kind === "bus") return Theme.yellow
        return Theme.trackColor(Number(nd.trackId || 0))
    }
    function fmtDb(v) {
        var n = Number(v)
        if (!isFinite(n) || n <= -119) return "-inf dB"
        return n.toFixed(1) + " dB"
    }
    function connTypeLabel(c) {
        if (!c || !c.id) return ""
        if (c.type === "send") return c.sendMode === "pre_fader" ? "ENVIO PRE-FADER" : "ENVIO POST-FADER"
        if (c.type === "sidechain") return "SIDECHAIN"
        return "RUTA DIRECTA"
    }
    function connTypeColor(t) {
        if (t === "sidechain") return Theme.yellow
        if (t === "send") return Theme.blue
        return Theme.textSecondary
    }
    function highlightText(hl) {
        if (!hl || !hl.found) return ""
        return hl.symbol + " " + hl.kindLabel + (hl.description ? " · " + hl.description : "")
    }
    function engineTip() {
        var e = app.routing.engineInfo
        if (!e || !e.available) return app.routing.engineSummary
        return "Motor: " + (e.deviceName ? e.deviceName : "WASAPI") + " @ " + e.sampleRate + " Hz\n" +
               "Latencia salida: " + e.outputLatencySamples + " samp\n" +
               "Callbacks: " + e.callbacks + " · overruns: " + e.callbackOverruns + "\n" +
               "Callback ult/med/max: " + Number(e.lastCallbackUs || 0).toFixed(1) + " / " +
               Number(e.maxCallbackUs || 0).toFixed(1) + " us (presupuesto " + Number(e.callbackBudgetUs || 0).toFixed(1) + " us)\n" +
               "Publicaciones: " + e.fullPublications + " · hot params: " + e.hotParameterUpdates +
               " (aplicados " + e.liveParameterOpsApplied + ")\n" +
               "Transiciones topologia: " + e.topologyTransitions + " · retiradas tras fade: " + e.retiredAfterFade +
               " (pendientes " + e.pendingRetired + ")\n" +
               "Crossfade " + Number(e.fadeMs || 10).toFixed(1) + " ms · smoothing " + Number(e.hotSmoothingMs || 5).toFixed(1) + " ms"
    }
    function syncInspector() {
        if (root.hasNodeSel) {
            nodeGainSlider.value = Number(root.selNode.gainDb || 0)
            nodePanSlider.value = Number(root.selNode.pan || 0)
            if (!nodeGainField.activeFocus) nodeGainField.text = Number(root.selNode.gainDb || 0).toFixed(1)
            if (!nodePanField.activeFocus) nodePanField.text = Number(root.selNode.pan || 0).toFixed(2)
        }
        if (root.isMasterSel) {
            masterGainSlider.value = Number(app.project.masterGainDb || 0)
            if (!masterGainField.activeFocus) masterGainField.text = Number(app.project.masterGainDb || 0).toFixed(1)
        }
        if (root.hasConnSel) {
            connGainSlider.value = Number(root.selConn.gainDb || 0)
            if (!connGainField.activeFocus) connGainField.text = Number(root.selConn.gainDb || 0).toFixed(1)
        }
    }
    function applyNodeGain() {
        if (!root.hasNodeSel) return
        var v = parseFloat(nodeGainField.text)
        if (!isFinite(v)) { nodeGainField.text = Number(root.selNode.gainDb || 0).toFixed(1); return }
        app.agentActivity.notifyManualInteraction("ganancia nodo routing")
        app.routing.setTrackGain(Number(root.selNode.trackId), v)
    }
    function applyNodePan() {
        if (!root.hasNodeSel) return
        var v = parseFloat(nodePanField.text)
        if (!isFinite(v)) { nodePanField.text = Number(root.selNode.pan || 0).toFixed(2); return }
        app.agentActivity.notifyManualInteraction("pan nodo routing")
        app.routing.setTrackPan(Number(root.selNode.trackId), v)
    }
    function applyMasterGain() {
        var v = parseFloat(masterGainField.text)
        if (!isFinite(v)) { masterGainField.text = Number(app.project.masterGainDb || 0).toFixed(1); return }
        app.agentActivity.notifyManualInteraction("master gain routing")
        app.routing.setMasterGain(v)
    }
    function applyConnGain() {
        if (!root.hasConnSel) return
        var v = parseFloat(connGainField.text)
        if (!isFinite(v)) { connGainField.text = Number(root.selConn.gainDb || 0).toFixed(1); return }
        app.agentActivity.notifyManualInteraction("ganancia conexion routing")
        app.routing.setConnectionGain(String(root.selConn.id), v)
    }
    function copySelectedConnection() {
        if (!root.hasConnSel) return
        var c = root.selConn
        root.copiedConnectionId = String(c.id)
        root.copiedConnectionData = {
            source: String(c.source), target: String(c.target), kind: String(c.type || c.kind),
            sendMode: String(c.sendMode || "post_fader"), gainDb: Number(c.gainDb || 0),
            targetEffectId: Number(c.targetEffectId || 0)
        }
        root.lastOk = true
        root.lastMessage = "Configuracion copiada: " + c.source + " -> " + c.target + " (" + (c.type || c.kind) + ")"
        messageTimer.restart()
    }
    function pasteConnection() {
        if (root.copiedConnectionId.length === 0) return
        var d = root.copiedConnectionData
        var sel = app.routing.selectedNodeIds
        var src = d.source
        var dst = d.target
        if (sel.length === 2) { src = sel[0]; dst = sel[1] }
        else if (sel.length === 1 && sel[0] !== d.source) { dst = sel[0] }
        else if (sel.length === 1 && sel[0] === d.source) { dst = d.target }
        if (!src || !dst || src === dst) {
            root.lastOk = false
            root.lastMessage = "Pegar: selecciona 2 nodos (origen y destino) o un nodo distinto al origen"
            messageTimer.restart()
            return
        }
        var targetInfo = app.routing.nodeInfo(dst)
        var effectId = 0
        if (d.kind === "sidechain") {
            var comps = targetInfo.compressorEffectIds ? targetInfo.compressorEffectIds : []
            if (comps.length > 0) effectId = Number(comps[0])
        }
        app.agentActivity.notifyManualInteraction("pegar conexion routing")
        app.routing.connectNodes(src, dst, d.kind, d.sendMode, Number(d.gainDb || 0), effectId, d.kind === "direct", "")
        root.lastOk = true
        root.lastMessage = "Pegando conexion " + d.kind + ": " + src + " -> " + dst
        messageTimer.restart()
    }
    function createNodeFromDialog() {
        var nm = createNameField.text.trim()
        app.agentActivity.notifyManualInteraction("crear nodo routing")
        if (root.creatingBus) app.routing.createBus(nm)
        else app.routing.createReturn(nm)
        createDialog.close()
    }
    function openCreateDialog(bus) {
        creatingBus = bus
        createNameField.text = (bus ? "Bus " : "Return ") + (app.routing.nodeCount + 1)
        createDialog.open()
        createNameField.forceActiveFocus()
        createNameField.selectAll()
    }
    function scheduleFollowFocus() {
        var ctx = app.agentActivity.followContext
        if (!ctx || ctx.target !== "routing_grid" || !ctx.routingId) return
        pendingFollowKey = String(ctx.routingEntityType || "routing_node") + ":" + String(ctx.routingId) +
                           ":" + String(ctx.eventSeq || 0)
        Qt.callLater(applyFollowFocus)
    }
    function applyFollowFocus() {
        if (!visible || pendingFollowKey.length === 0) return
        if (app.agentActivity.activeEditor !== "routing_grid") return
        if (app.agentActivity.followMode === "free_navigation" || app.agentActivity.suspended) return
        if (app.agentActivity.followSurface !== "main_editor") return
        var ctx = app.agentActivity.followContext
        if (!ctx || ctx.target !== "routing_grid" || !ctx.routingId) { pendingFollowKey = ""; return }
        var etype = String(ctx.routingEntityType || "routing_node")
        var rid = String(ctx.routingId)
        if (etype === "routing_connection") {
            if (app.routing.connectionInfo(rid).id === undefined) { followRetryTimer.restart(); return }
            app.routing.selectConnection(rid)
            canvasView.graph.focusRoutingEntity("routing_connection", rid)
            lastOk = true
            lastMessage = "Live Follow: conexion " + rid
            messageTimer.restart()
            pendingFollowKey = ""
        } else {
            if (app.routing.nodeInfo(rid).id === undefined) { followRetryTimer.restart(); return }
            app.routing.selectNode(rid)
            canvasView.graph.focusRoutingEntity("routing_node", rid)
            lastOk = true
            lastMessage = "Live Follow: nodo " + app.routing.nodeName(rid)
            messageTimer.restart()
            pendingFollowKey = ""
        }
    }

    component GraphSlider: Slider {
        id: ctl
        property string accessibleName: ""
        implicitHeight: 24
        Accessible.name: accessibleName
        Accessible.role: Accessible.Slider
        background: Rectangle {
            x: ctl.leftPadding
            y: ctl.topPadding + ctl.availableHeight / 2 - height / 2
            width: ctl.availableWidth
            height: 4
            radius: 2
            color: Theme.panel2
            Rectangle {
                width: ctl.visualPosition * parent.width
                height: parent.height
                radius: 2
                color: ctl.enabled ? Theme.accent : Theme.textDisabled
            }
        }
        handle: Rectangle {
            x: ctl.leftPadding + ctl.visualPosition * (ctl.availableWidth - width)
            y: ctl.topPadding + ctl.availableHeight / 2 - height / 2
            width: 12
            height: 12
            radius: 6
            color: ctl.pressed ? Theme.accentHover : (ctl.enabled ? Theme.accent : Theme.textDisabled)
            border.color: Theme.bg0
            border.width: 1
        }
    }

    component GraphField: TextField {
        id: fld
        property string accessibleName: ""
        implicitHeight: 26
        leftPadding: 7
        rightPadding: 7
        verticalAlignment: TextInput.AlignVCenter
        horizontalAlignment: TextInput.AlignRight
        selectByMouse: true
        color: Theme.text
        selectionColor: Theme.accent
        selectedTextColor: Theme.bg0
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeCaption
        font.features: ({ "tnum": 1 })
        Accessible.name: accessibleName.length > 0 ? accessibleName : placeholderText
        background: Rectangle {
            radius: Theme.radiusControl
            color: Theme.bg0
            border.width: fld.activeFocus ? 2 : 1
            border.color: fld.activeFocus ? Theme.accent : Theme.lineStrong
        }
    }

    Component.onCompleted: {
        app.routing.setViewActive(visible)
        app.routing.setPlaying(app.transport.playing)
        syncInspector()
        if (visible) scheduleFollowFocus()
    }

    onVisibleChanged: {
        app.routing.setViewActive(visible)
        if (visible) {
            app.routing.refresh()
            app.routing.refreshLatency()
            app.routing.refreshEngineInfo()
            app.routing.refreshLevels()
            Qt.callLater(function() { if (pendingFollowKey.length > 0) applyFollowFocus() })
        }
    }

    Timer {
        id: messageTimer
        interval: 4500
        onTriggered: root.lastMessage = ""
    }
    Timer {
        id: followRetryTimer
        interval: 700
        onTriggered: {
            if (root.pendingFollowKey.length > 0) {
                root.applyFollowFocus()
                if (root.pendingFollowKey.length > 0) root.pendingFollowKey = ""
            }
        }
    }

    Connections {
        target: app.routing
        function onActionFinished(ok, code, message) {
            if (ok) {
                root.lastOk = true
                if (root.lastMessage.length === 0) { root.lastMessage = "Cambio aplicado"; messageTimer.restart() }
            } else {
                root.lastOk = false
                root.lastMessage = (code.length > 0 ? "[" + code + "] " : "") + message
                messageTimer.restart()
            }
        }
        function onSelectionChanged() { root.syncInspector() }
        function onRoutingChanged() {
            root.syncInspector()
            if (root.pendingFollowKey.length > 0) Qt.callLater(root.applyFollowFocus)
        }
        function onLevelsChanged() {
            if (root.lastMessage.length === 0) return
        }
    }
    Connections {
        target: app.agentActivity
        function onFollowContextChanged() { root.scheduleFollowFocus() }
        function onActiveEditorChanged() {
            if (app.agentActivity.activeEditor === "routing_grid") {
                app.routing.setViewActive(true)
                root.scheduleFollowFocus()
            } else {
                app.routing.setViewActive(false)
            }
        }
    }

    Shortcut { sequence: "Ctrl+F"; onActivated: { searchField.forceActiveFocus(); searchField.selectAll() } }
    Shortcut { sequence: "Ctrl+Z"; enabled: !root.textInputFocused; onActivated: { app.agentActivity.notifyManualInteraction("deshacer routing"); app.routing.undo() } }
    Shortcut { sequence: "Ctrl+Y"; enabled: !root.textInputFocused; onActivated: { app.agentActivity.notifyManualInteraction("rehacer routing"); app.routing.redo() } }
    Shortcut { sequence: "Ctrl+Shift+Z"; enabled: !root.textInputFocused; onActivated: { app.agentActivity.notifyManualInteraction("rehacer routing"); app.routing.redo() } }
    Shortcut { sequence: "Ctrl+C"; enabled: !root.textInputFocused && root.hasConnSel; onActivated: root.copySelectedConnection() }
    Shortcut { sequence: "Ctrl+V"; enabled: !root.textInputFocused && root.copiedConnectionId.length > 0; onActivated: root.pasteConnection() }
    Shortcut { sequence: "F"; enabled: !root.textInputFocused; onActivated: canvasView.graph.fitAll() }
    Shortcut { sequence: "Escape"; enabled: !root.textInputFocused; onActivated: app.routing.clearSelection() }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 6

        // ------------------------------------------------------------------
        // Toolbar: busqueda, vista, creacion, historial, estado del motor
        // ------------------------------------------------------------------
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 5

            RowLayout {
                Layout.fillWidth: true
                spacing: 5

                DSearchField {
                    id: searchField
                    Layout.preferredWidth: Math.min(230, Math.max(140, root.width * 0.24))
                    placeholder: "Buscar nodo, pista, tipo, instrumento..."
                    accessibleName: "Buscar en Routing Grid"
                    onTextChanged: canvasView.searchText = text
                    onAccepted: canvasView.graph.focusSearch(text)
                    onCleared: {
                        canvasView.searchText = ""
                        canvasView.graph.focusSearch("")
                    }
                }
                Text {
                    visible: searchField.text.length > 0
                    text: app.routing.connectionCount >= 0 && canvasView.graph.searchMatchCount >= 0
                          ? (canvasView.graph.searchMatchCount + " coincidencia(s)") : ""
                    color: Theme.textSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMicro
                    font.features: ({ "tnum": 1 })
                    Layout.maximumWidth: 96
                    elide: Text.ElideRight
                }
                Rectangle { width: 1; height: 18; color: Theme.line }

                DIconButton {
                    iconName: "maximize"
                    buttonSize: 24; iconSize: 13
                    tooltip: "Ajustar todo el grafo (F)"
                    accessibleName: "Ajustar vista"
                    onClicked: canvasView.graph.fitAll()
                }
                DIconButton {
                    iconName: "zoom-in"
                    buttonSize: 24; iconSize: 13
                    tooltip: "Acercar (+)"
                    accessibleName: "Acercar"
                    onClicked: canvasView.graph.zoomBy(1.2)
                }
                DIconButton {
                    iconName: "zoom-out"
                    buttonSize: 24; iconSize: 13
                    tooltip: "Alejar (-)"
                    accessibleName: "Alejar"
                    onClicked: canvasView.graph.zoomBy(1.0 / 1.2)
                }
                DButton {
                    text: "Pan"
                    iconName: "move-horizontal"
                    compact: true
                    variant: canvasView.graph.panMode ? "toggle" : "secondary"
                    selected: canvasView.graph.panMode
                    tooltip: "Modo pan: arrastrar con boton izquierdo. Tambien Alt+arrastrar, boton central o mantener Espacio."
                    onClicked: canvasView.graph.panMode = !canvasView.graph.panMode
                }
                Rectangle { width: 1; height: 18; color: Theme.line }

                DButton {
                    iconName: "plus"
                    text: "Bus"
                    compact: true
                    tooltip: "Crear nodo Bus de retorno/agrupacion (routing.create_bus)"
                    onClicked: root.openCreateDialog(true)
                }
                DButton {
                    iconName: "plus"
                    text: "Return"
                    compact: true
                    tooltip: "Crear nodo Return de efecto (routing.create_return)"
                    onClicked: root.openCreateDialog(false)
                }
                Rectangle { width: 1; height: 18; color: Theme.line }
                DIconButton {
                    iconName: "undo-2"
                    buttonSize: 24; iconSize: 13
                    tooltip: "Deshacer ultimo comando (Ctrl+Z)"
                    accessibleName: "Deshacer"
                    onClicked: { app.agentActivity.notifyManualInteraction("deshacer routing"); app.routing.undo() }
                }
                DIconButton {
                    iconName: "redo-2"
                    buttonSize: 24; iconSize: 13
                    tooltip: "Rehacer (Ctrl+Y)"
                    accessibleName: "Rehacer"
                    onClicked: { app.agentActivity.notifyManualInteraction("rehacer routing"); app.routing.redo() }
                }
                Item { Layout.fillWidth: true }
                DIconButton {
                    iconName: "refresh-cw"
                    buttonSize: 24; iconSize: 13
                    tooltip: "Resincronizar desde el proyecto autoritativo (snapshot completo)"
                    accessibleName: "Resincronizar"
                    onClicked: {
                        app.agentActivity.notifyManualInteraction("resync routing")
                        app.requestResync()
                    }
                }
                DButton {
                    compact: true
                    text: app.agentActivity.suspended ? "Reanudar follow" : "Pausar follow"
                    iconName: app.agentActivity.suspended ? "play" : "circle-pause"
                    variant: app.agentActivity.suspended ? "primary" : "secondary"
                    tooltip: "Pausa/reanuda solo el seguimiento visual de Live Follow; no afecta al agente ni al audio."
                    onClicked: app.agentActivity.toggleSuspend()
                }
                DIconButton {
                    iconName: "panel-right"
                    buttonSize: 24; iconSize: 13
                    variant: root.inspectorVisible ? "secondary" : "ghost"
                    selected: root.inspectorVisible
                    tooltip: root.inspectorVisible ? "Ocultar inspector" : "Mostrar inspector"
                    accessibleName: root.inspectorVisible ? "Ocultar inspector" : "Mostrar inspector"
                    onClicked: root.inspectorVisible = !root.inspectorVisible
                }
            }

            // Segunda fila: chips de estado reales
            Flow {
                Layout.fillWidth: true
                spacing: 6

                Rectangle {
                    height: 22
                    radius: Theme.radiusControl
                    color: Theme.bg1
                    border.color: Theme.line
                    border.width: 1
                    width: countsText.implicitWidth + 16
                    Text {
                        id: countsText
                        anchors.centerIn: parent
                        text: app.routing.nodeCount + " nodos · " + app.routing.connectionCount + " conexiones · rev " + app.routing.revision
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        font.features: ({ "tnum": 1 })
                    }
                }
                Rectangle {
                    height: 22
                    radius: Theme.radiusControl
                    color: app.routing.valid ? Qt.rgba(0.35, 0.80, 0.51, 0.12) : Qt.rgba(1.0, 0.42, 0.42, 0.14)
                    border.color: app.routing.valid ? Theme.green : Theme.red
                    border.width: 1
                    width: valRow.implicitWidth + 14
                    RowLayout {
                        id: valRow
                        anchors.centerIn: parent
                        spacing: 4
                        SvgIcon {
                            name: app.routing.valid ? "check" : "octagon-x"
                            color: app.routing.valid ? Theme.green : Theme.red
                            width: 11; height: 11
                        }
                        Text {
                            text: app.routing.valid ? "Routing valido" : app.routing.validationText
                            color: app.routing.valid ? Theme.green : Theme.red
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeMicro
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                    }
                }
                Rectangle {
                    height: 22
                    radius: Theme.radiusControl
                    color: Theme.bg1
                    border.color: Theme.line
                    border.width: 1
                    width: latText.implicitWidth + 16
                    Text {
                        id: latText
                        anchors.centerIn: parent
                        text: "PDC " + app.routing.outputLatencySamples + " samp · " + app.routing.outputLatencyMs.toFixed(2) + " ms"
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        font.features: ({ "tnum": 1 })
                    }
                    HoverHandler { id: latHover }
                    ToolTip.visible: latHover.hovered
                    ToolTip.text: "Latencia de compensacion del plan de routing (PDC). No incluye la latencia de monitorizacion del dispositivo."
                    ToolTip.delay: 300
                }
                Rectangle {
                    height: 22
                    radius: Theme.radiusControl
                    color: Theme.bg1
                    border.color: app.routing.levelsAvailable ? Qt.rgba(0.35, 0.80, 0.51, 0.45) : Theme.line
                    border.width: 1
                    width: levelChip.implicitWidth + 16
                    Text {
                        id: levelChip
                        anchors.centerIn: parent
                        text: app.routing.levelsAvailable
                              ? (app.transport.playing ? "Medidores en vivo" : "Medidores en pausa")
                              : "Sin telemetria de niveles"
                        color: app.routing.levelsAvailable ? Theme.green : Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                    }
                }
                Rectangle {
                    height: 22
                    radius: Theme.radiusControl
                    color: Theme.bg1
                    border.color: Theme.line
                    border.width: 1
                    width: Math.min(360, engineChip.implicitWidth + 16)
                    Text {
                        id: engineChip
                        anchors.centerIn: parent
                        width: parent.width - 14
                        text: app.routing.engineSummary
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                    }
                    HoverHandler { id: engHover }
                    ToolTip.visible: engHover.hovered
                    ToolTip.text: root.engineTip()
                    ToolTip.delay: 300
                }
                Rectangle {
                    height: 22
                    radius: Theme.radiusControl
                    color: app.agentActivity.suspended ? Theme.accentMuted : Theme.bg1
                    border.color: app.agentActivity.suspended ? Theme.accent : Theme.line
                    border.width: 1
                    width: followChip.implicitWidth + 16
                    Text {
                        id: followChip
                        anchors.centerIn: parent
                        text: (app.agentActivity.suspended ? "PAUSA VISUAL · " : "") + root.followChipText
                        color: app.agentActivity.suspended ? Theme.accent : Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        elide: Text.ElideRight
                        width: Math.min(260, implicitWidth)
                    }
                }
                Rectangle {
                    visible: app.connectedMode && app.client.connectionState !== "connected"
                    height: 22
                    radius: Theme.radiusControl
                    color: Theme.accentMuted
                    border.color: Theme.accent
                    border.width: 1
                    width: connChip.implicitWidth + 16
                    Text {
                        id: connChip
                        anchors.centerIn: parent
                        text: app.client.connectionStateLabel
                        color: Theme.accent
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                    }
                }
            }
        }

        // ------------------------------------------------------------------
        // Canvas + Inspector
        // ------------------------------------------------------------------
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 8

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 220
                color: Theme.bg0
                radius: Theme.radiusCard
                border.color: Theme.line
                border.width: 1
                clip: true

                GraphCanvas {
                    id: canvasView
                    anchors.fill: parent
                    controller: app.routing
                    onContextRequested: function(x, y, kind, id) {
                        contextMenu.kind = kind
                        contextMenu.entityId = id
                        contextMenu.x = Math.min(x, Math.max(0, root.width - 220))
                        contextMenu.y = Math.min(y, Math.max(0, root.height - 260))
                        contextMenu.open()
                    }
                }

                // Leyenda compacta (no depende solo del color)
                Rectangle {
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 8
                    radius: Theme.radiusControl
                    color: Qt.rgba(0.09, 0.10, 0.12, 0.90)
                    border.color: Theme.line
                    border.width: 1
                    width: legendCol.implicitWidth + 16
                    height: legendCol.implicitHeight + 12
                    Column {
                        id: legendCol
                        anchors.centerIn: parent
                        spacing: 3
                        RowLayout {
                            spacing: 6
                            Rectangle { width: 18; height: 2; color: "#7A8CA8" }
                            Text { text: "directa"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: 9 }
                        }
                        RowLayout {
                            spacing: 6
                            Rectangle { width: 18; height: 2; color: Theme.blue }
                            Text { text: "envio (guiones)"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: 9 }
                        }
                        RowLayout {
                            spacing: 6
                            Rectangle { width: 18; height: 2; color: Theme.yellow }
                            Text { text: "sidechain (diamante)"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: 9 }
                        }
                        RowLayout {
                            spacing: 6
                            Rectangle { width: 10; height: 10; radius: 2; color: Theme.panel; border.color: Theme.accent; border.width: 1 }
                            Text { text: "seleccion"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: 9 }
                        }
                    }
                }

                // Zoom / estado vacio
                Text {
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    anchors.margins: 8
                    text: "Zoom " + Math.round(canvasView.zoomLevel * 100) + "%" +
                          (canvasView.graph.searchText.length > 0 ? " · filtro activo" : "")
                    color: Theme.textDisabled
                    font.family: Theme.fontFamily
                    font.pixelSize: 9
                    font.features: ({ "tnum": 1 })
                }
                Rectangle {
                    visible: app.project.trackCount === 0 && app.routing.nodeCount <= 1
                    anchors.centerIn: parent
                    width: Math.min(360, parent.width - 40)
                    height: emptyCol.implicitHeight + 32
                    radius: Theme.radiusCard
                    color: Theme.bg1
                    border.color: Theme.line
                    border.width: 1
                    ColumnLayout {
                        id: emptyCol
                        anchors.centerIn: parent
                        width: parent.width - 32
                        spacing: 6
                        SvgIcon { name: "workflow"; color: Theme.accent; width: 22; height: 22; Layout.alignment: Qt.AlignHCenter }
                        Text { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; text: "Sin pistas en el proyecto"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; font.weight: Font.DemiBold }
                        Text { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; text: "Crea una pista MIDI/Audio o un Bus/Return para empezar a enrutar. Master ya esta disponible."; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; wrapMode: Text.WordWrap }
                    }
                }

                // Hover / preview de conexion (parte inferior)
                Rectangle {
                    visible: (canvasView.graph.hoverInfo.length > 0 || canvasView.graph.previewMessage.length > 0)
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 8
                    height: 24
                    radius: Theme.radiusControl
                    color: Qt.rgba(0.09, 0.10, 0.12, 0.94)
                    border.color: canvasView.graph.previewMessage.indexOf("Error") >= 0 ||
                                  canvasView.graph.previewMessage.indexOf("no admiten") >= 0 ||
                                  canvasView.graph.previewMessage.indexOf("ciclo") >= 0 ||
                                  canvasView.graph.previewMessage.indexOf("No se puede") >= 0 ||
                                  canvasView.graph.previewMessage.indexOf("requiere") >= 0 ? Theme.red : Theme.lineStrong
                    border.width: 1
                    width: Math.min(parent.width - 24, hintText.implicitWidth + 20)
                    Text {
                        id: hintText
                        anchors.centerIn: parent
                        width: parent.width - 16
                        text: canvasView.graph.previewMessage.length > 0 ? canvasView.graph.previewMessage : canvasView.graph.hoverInfo
                        color: Theme.text
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                    }
                }
            }

            // ------------------------- INSPECTOR -------------------------
            Rectangle {
                visible: root.inspectorVisible
                Layout.preferredWidth: root.inspectorVisible ? Math.min(310, Math.max(232, root.width * 0.30)) : 0
                Layout.fillHeight: true
                radius: Theme.radiusCard
                color: Theme.bg1
                border.color: Theme.line
                border.width: 1
                clip: true

                Flickable {
                    anchors.fill: parent
                    clip: true
                    contentWidth: width
                    contentHeight: inspectorCol.implicitHeight + 24
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                    ColumnLayout {
                        id: inspectorCol
                        x: 12
                        y: 10
                        width: parent.width - 24
                        spacing: 8

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Text {
                                text: "INSPECTOR"
                                color: Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                font.weight: Font.DemiBold
                                font.letterSpacing: 0.8
                            }
                            Item { Layout.fillWidth: true }
                            Rectangle {
                                visible: root.hasNodeSel
                                radius: 3
                                color: Theme.panel2
                                border.color: Theme.line
                                border.width: 1
                                implicitHeight: 18
                                implicitWidth: selBadge.implicitWidth + 10
                                Text {
                                    id: selBadge
                                    anchors.centerIn: parent
                                    text: root.hasNodeSel ? root.nodeTypeLabel(root.selNode) : ""
                                    color: Theme.textSecondary
                                    font.family: Theme.fontFamily
                                    font.pixelSize: 9
                                    font.weight: Font.DemiBold
                                }
                            }
                            Rectangle {
                                visible: root.hasConnSel
                                radius: 3
                                color: Theme.panel2
                                border.color: root.connTypeColor(root.selConn.type)
                                border.width: 1
                                implicitHeight: 18
                                implicitWidth: connBadge.implicitWidth + 10
                                Text {
                                    id: connBadge
                                    anchors.centerIn: parent
                                    text: root.hasConnSel ? root.connTypeLabel(root.selConn) : ""
                                    color: root.connTypeColor(root.selConn.type)
                                    font.family: Theme.fontFamily
                                    font.pixelSize: 9
                                    font.weight: Font.DemiBold
                                }
                            }
                            Rectangle {
                                visible: root.isMulti
                                radius: 3
                                color: Theme.panel2
                                border.color: Theme.line
                                border.width: 1
                                implicitHeight: 18
                                implicitWidth: multiBadge.implicitWidth + 10
                                Text {
                                    id: multiBadge
                                    anchors.centerIn: parent
                                    text: root.isMulti ? (root.selNode.count + " seleccionados") : ""
                                    color: Theme.textSecondary
                                    font.family: Theme.fontFamily
                                    font.pixelSize: 9
                                    font.weight: Font.DemiBold
                                }
                            }
                        }

                        // ---------- Sin seleccion ----------
                        ColumnLayout {
                            visible: !root.hasNodeSel && !root.hasConnSel && !root.isMulti
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                Layout.fillWidth: true
                                text: "Ningun nodo o cable seleccionado"
                                color: Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeCaption
                                font.weight: Font.DemiBold
                            }
                            Text {
                                Layout.fillWidth: true
                                text: "Selecciona un nodo para ajustar ganancia/pan/mute/solo, o un cable para editar ganancia, modo de envio y estado. Arrastra desde el puerto derecho de un nodo para conectar; Shift al soltar en un Bus crea un envio; el puerto inferior crea sidechain hacia un compresor."
                                color: Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                wrapMode: Text.WordWrap
                            }
                            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }
                            Text {
                                text: "Latencia / PDC por nodo"
                                color: Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                font.weight: Font.DemiBold
                            }
                            Text {
                                visible: root.latencyNodes.length === 0
                                text: "Sin latencias de cadena declaradas en el plan actual."
                                color: Theme.textDisabled
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                            Repeater {
                                model: root.latencyNodes
                                delegate: RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    Text {
                                        text: modelData.name
                                        color: Theme.text
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                    Text {
                                        text: Number(modelData.chainLatencySamples || 0) + " lat · " +
                                              Number(modelData.nodeLatencySamples || 0) + " llegada samp"
                                        color: Theme.textSecondary
                                        font.family: Theme.fontFamily
                                        font.pixelSize: 9
                                        font.features: ({ "tnum": 1 })
                                    }
                                }
                            }
                            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }
                            Text {
                                text: "Atajos"
                                color: Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                font.weight: Font.DemiBold
                            }
                            Text {
                                Layout.fillWidth: true
                                text: "F / Home: ajustar · +/-: zoom · Alt/central/Espacio: pan · Ctrl+F: buscar · Tab: siguiente nodo · Ctrl+A: todos · Delete: borrar cable · Ctrl+C/V: copiar/pegar configuracion de conexion · Ctrl+Z/Y: deshacer/rehacer"
                                color: Theme.textDisabled
                                font.family: Theme.fontFamily
                                font.pixelSize: 9
                                wrapMode: Text.WordWrap
                            }
                        }

                        // ---------- Multi seleccion ----------
                        ColumnLayout {
                            visible: root.isMulti
                            Layout.fillWidth: true
                            spacing: 6
                            Text {
                                text: root.isMulti ? (root.selNode.count + " nodos seleccionados") : ""
                                color: Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeCaption
                                font.weight: Font.DemiBold
                            }
                            Text {
                                Layout.fillWidth: true
                                text: "Arrastra para mover el grupo (metadato visual, sin recompilar DSP). Ctrl+V pega la configuracion de conexion copiada entre los dos primeros nodos seleccionados."
                                color: Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                wrapMode: Text.WordWrap
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: 4
                                Repeater {
                                    model: root.isMulti ? root.selNode.ids : []
                                    delegate: Rectangle {
                                        radius: 3
                                        color: Theme.panel2
                                        border.color: Theme.line
                                        border.width: 1
                                        height: 20
                                        width: idText.implicitWidth + 10
                                        Text {
                                            id: idText
                                            anchors.centerIn: parent
                                            text: String(modelData)
                                            color: Theme.textSecondary
                                            font.family: Theme.fontFamily
                                            font.pixelSize: 9
                                        }
                                    }
                                }
                            }
                            RowLayout {
                                spacing: 6
                                DButton { compact: true; text: "Ajustar seleccion"; onClicked: canvasView.graph.fitSelection() }
                                DButton { compact: true; text: "Limpiar"; onClicked: app.routing.clearSelection() }
                            }
                        }

                        // ---------- Nodo seleccionado ----------
                        ColumnLayout {
                            visible: root.hasNodeSel
                            Layout.fillWidth: true
                            spacing: 8

                            Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: nodeHead.implicitHeight + 16
                                radius: Theme.radiusCard
                                color: Theme.panel
                                border.color: Theme.line
                                border.width: 1
                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.top: parent.top
                                    anchors.bottom: parent.bottom
                                    width: 4
                                    radius: 2
                                    color: root.nodeColorOf(root.selNode)
                                }
                                ColumnLayout {
                                    id: nodeHead
                                    anchors.fill: parent
                                    anchors.leftMargin: 14
                                    anchors.rightMargin: 10
                                    anchors.topMargin: 8
                                    anchors.bottomMargin: 8
                                    spacing: 2
                                    Text {
                                        Layout.fillWidth: true
                                        text: root.hasNodeSel ? root.selNode.name : ""
                                        color: Theme.text
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeTitle
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: root.hasNodeSel ? (root.selNode.id + " · " + root.nodeTypeLabel(root.selNode)) : ""
                                        color: Theme.textSecondary
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                        font.features: ({ "tnum": 1 })
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        visible: root.hasNodeSel && root.selNode.instrumentKind && root.selNode.instrumentKind.length > 0
                                        Layout.fillWidth: true
                                        text: root.hasNodeSel ? ("Instrumento: " + root.selNode.instrumentKind +
                                              (root.selNode.instrumentPreset ? " / " + root.selNode.instrumentPreset : "")) : ""
                                        color: Theme.textSecondary
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                        elide: Text.ElideRight
                                    }
                                }
                            }

                            Text {
                                visible: root.hasNodeSel && app.routing.highlightForNode(root.selNode.id).found === true
                                Layout.fillWidth: true
                                text: root.hasNodeSel ? root.highlightText(app.routing.highlightForNode(root.selNode.id)) : ""
                                color: Theme.accent
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }

                            // Medidores reales del nodo
                            ColumnLayout {
                                visible: root.hasNodeSel
                                Layout.fillWidth: true
                                spacing: 3
                                RowLayout {
                                    Layout.fillWidth: true
                                    Text { text: "Nivel en vivo"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; font.weight: Font.DemiBold }
                                    Item { Layout.fillWidth: true }
                                    Text {
                                        text: root.nodeLevel.available
                                              ? ("L " + root.fmtDb(root.nodeLevel.peakLDb) + " · R " + root.fmtDb(root.nodeLevel.peakRDb) + " · RMS " + root.fmtDb(root.nodeLevel.rmsDb))
                                              : "sin telemetria"
                                        color: root.nodeLevel.clipped ? Theme.red : Theme.textSecondary
                                        font.family: Theme.fontFamily
                                        font.pixelSize: 9
                                        font.features: ({ "tnum": 1 })
                                        elide: Text.ElideRight
                                        Layout.maximumWidth: 170
                                    }
                                }
                                Rectangle {
                                    Layout.fillWidth: true; height: 4; radius: 2; color: Theme.panel2
                                    Rectangle {
                                        height: parent.height; radius: 2
                                        width: parent.width * Math.max(0, Math.min(1, root.nodeLevel.available ? Number(root.nodeLevel.peakL || 0) : 0))
                                        color: root.nodeLevel.clipped ? Theme.red : (Number(root.nodeLevel.peakL || 0) > 0.7 ? Theme.yellow : Theme.green)
                                    }
                                }
                                Rectangle {
                                    Layout.fillWidth: true; height: 4; radius: 2; color: Theme.panel2
                                    Rectangle {
                                        height: parent.height; radius: 2
                                        width: parent.width * Math.max(0, Math.min(1, root.nodeLevel.available ? Number(root.nodeLevel.peakR || 0) : 0))
                                        color: root.nodeLevel.clipped ? Theme.red : (Number(root.nodeLevel.peakR || 0) > 0.7 ? Theme.yellow : Theme.green)
                                    }
                                }
                                Text {
                                    visible: !root.nodeLevel.available
                                    Layout.fillWidth: true
                                    text: "Los medidores solo muestran senal real del motor en vivo; sin reproduccion o sin motor no se simula actividad."
                                    color: Theme.textDisabled
                                    font.family: Theme.fontFamily
                                    font.pixelSize: 9
                                    wrapMode: Text.WordWrap
                                }
                            }

                            Text {
                                Layout.fillWidth: true
                                text: root.hasNodeSel ? ("Cadena " + Number(root.selNode.chainLatencySamples || 0) +
                                      " samp · llegada " + Number(root.selNode.nodeLatencySamples || 0) + " samp") : ""
                                color: Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                font.features: ({ "tnum": 1 })
                            }

                            // Efectos/compresores del nodo
                            ColumnLayout {
                                visible: root.hasNodeSel && root.selNode.effects !== undefined && root.selNode.effects.length > 0
                                Layout.fillWidth: true
                                spacing: 3
                                Text { text: "Cadena de efectos"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; font.weight: Font.DemiBold }
                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Repeater {
                                        model: root.hasNodeSel && root.selNode.effects !== undefined ? root.selNode.effects : []
                                        delegate: Rectangle {
                                            radius: 3
                                            color: modelData.kind === "compressor" ? Qt.rgba(0.93, 0.78, 0.31, 0.14) : Theme.panel2
                                            border.color: modelData.kind === "compressor" ? Theme.yellow : Theme.line
                                            border.width: 1
                                            height: 20
                                            width: fxText.implicitWidth + 10
                                            Text {
                                                id: fxText
                                                anchors.centerIn: parent
                                                text: modelData.kind + " #" + modelData.id + (modelData.enabled === false ? " (off)" : "")
                                                color: modelData.kind === "compressor" ? Theme.yellow : Theme.textSecondary
                                                font.family: Theme.fontFamily
                                                font.pixelSize: 9
                                            }
                                        }
                                    }
                                }
                                Text {
                                    visible: root.hasNodeSel && root.selNode.compressorEffectIds !== undefined && root.selNode.compressorEffectIds.length > 0
                                    Layout.fillWidth: true
                                    text: "Admite sidechain (compresor): " + (root.hasNodeSel ? root.selNode.compressorEffectIds.join(", ") : "")
                                    color: Theme.yellow
                                    font.family: Theme.fontFamily
                                    font.pixelSize: 9
                                    elide: Text.ElideRight
                                }
                            }

                            // Controles de pista / bus / return
                            ColumnLayout {
                                visible: root.nodeHasTrackControls
                                Layout.fillWidth: true
                                spacing: 5
                                RowLayout {
                                    Layout.fillWidth: true
                                    Text { text: "Ganancia"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro }
                                    Item { Layout.fillWidth: true }
                                    GraphField {
                                        id: nodeGainField
                                        Layout.preferredWidth: 70
                                        text: root.hasNodeSel ? Number(root.selNode.gainDb || 0).toFixed(1) : "0.0"
                                        accessibleName: "Ganancia de pista en dB"
                                        onEditingFinished: root.applyNodeGain()
                                    }
                                    Text { text: "dB"; color: Theme.textDisabled; font.family: Theme.fontFamily; font.pixelSize: 9 }
                                }
                                GraphSlider {
                                    id: nodeGainSlider
                                    Layout.fillWidth: true
                                    from: -60; to: 24; stepSize: 0.1
                                    accessibleName: "Ganancia de pista en dB"
                                    onValueChanged: if (root.hasNodeSel && !activeFocus) nodeGainField.text = value.toFixed(1)
                                    onPressedChanged: if (!pressed && root.hasNodeSel) {
                                        app.agentActivity.notifyManualInteraction("ganancia nodo routing")
                                        app.routing.setTrackGain(Number(root.selNode.trackId), value)
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    Text { text: "Pan"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro }
                                    Item { Layout.fillWidth: true }
                                    GraphField {
                                        id: nodePanField
                                        Layout.preferredWidth: 70
                                        text: root.hasNodeSel ? Number(root.selNode.pan || 0).toFixed(2) : "0.00"
                                        accessibleName: "Panorama -1 a 1"
                                        onEditingFinished: root.applyNodePan()
                                    }
                                    Text { text: "L/R"; color: Theme.textDisabled; font.family: Theme.fontFamily; font.pixelSize: 9 }
                                }
                                GraphSlider {
                                    id: nodePanSlider
                                    Layout.fillWidth: true
                                    from: -1; to: 1; stepSize: 0.01
                                    accessibleName: "Panorama"
                                    onValueChanged: if (root.hasNodeSel && !activeFocus) nodePanField.text = value.toFixed(2)
                                    onPressedChanged: if (!pressed && root.hasNodeSel) {
                                        app.agentActivity.notifyManualInteraction("pan nodo routing")
                                        app.routing.setTrackPan(Number(root.selNode.trackId), value)
                                    }
                                }
                                RowLayout {
                                    spacing: 6
                                    DButton {
                                        compact: true
                                        text: "Mute"
                                        variant: root.hasNodeSel && root.selNode.mute ? "toggle" : "secondary"
                                        selected: root.hasNodeSel && root.selNode.mute === true
                                        tooltip: "Silenciar/activar pista (mixer.set_mute)"
                                        onClicked: if (root.hasNodeSel) {
                                            app.agentActivity.notifyManualInteraction("mute routing")
                                            app.routing.toggleTrackMute(Number(root.selNode.trackId))
                                        }
                                    }
                                    DButton {
                                        compact: true
                                        text: "Solo"
                                        variant: root.hasNodeSel && root.selNode.solo ? "toggle" : "secondary"
                                        selected: root.hasNodeSel && root.selNode.solo === true
                                        tooltip: "Aislar pista (mixer.set_solo)"
                                        onClicked: if (root.hasNodeSel) {
                                            app.agentActivity.notifyManualInteraction("solo routing")
                                            app.routing.toggleTrackSolo(Number(root.selNode.trackId))
                                        }
                                    }
                                    Item { Layout.fillWidth: true }
                                    DButton {
                                        compact: true
                                        text: "Ajustar"
                                        tooltip: "Centrar y ajustar seleccion"
                                        onClicked: canvasView.graph.fitSelection()
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Text { text: "Color"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro }
                                    Repeater {
                                        model: Theme.trackColors
                                        delegate: Rectangle {
                                            width: 16; height: 16; radius: 3
                                            color: modelData
                                            border.color: root.hasNodeSel && String(root.nodeColorOf(root.selNode)).toLowerCase() === String(modelData).toLowerCase() ? Theme.text : Theme.line
                                            border.width: root.hasNodeSel && String(root.nodeColorOf(root.selNode)).toLowerCase() === String(modelData).toLowerCase() ? 2 : 1
                                            Accessible.role: Accessible.Button
                                            Accessible.name: "Color de nodo " + modelData
                                            MouseArea {
                                                anchors.fill: parent
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: if (root.hasNodeSel) {
                                                    app.agentActivity.notifyManualInteraction("color nodo routing")
                                                    app.routing.setNodeColor(String(root.selNode.id), String(modelData))
                                                }
                                            }
                                        }
                                    }
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: "El color es metadato visual (routing.update_node_metadata); no altera el audio ni recompila el plan."
                                    color: Theme.textDisabled; font.family: Theme.fontFamily; font.pixelSize: 9; wrapMode: Text.WordWrap
                                }
                            }

                            // Master gain
                            ColumnLayout {
                                visible: root.isMasterSel
                                Layout.fillWidth: true
                                spacing: 5
                                RowLayout {
                                    Layout.fillWidth: true
                                    Text { text: "Master gain"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro }
                                    Item { Layout.fillWidth: true }
                                    GraphField {
                                        id: masterGainField
                                        Layout.preferredWidth: 70
                                        text: Number(app.project.masterGainDb || 0).toFixed(1)
                                        accessibleName: "Ganancia master en dB"
                                        onEditingFinished: root.applyMasterGain()
                                    }
                                    Text { text: "dB"; color: Theme.textDisabled; font.family: Theme.fontFamily; font.pixelSize: 9 }
                                }
                                GraphSlider {
                                    id: masterGainSlider
                                    Layout.fillWidth: true
                                    from: -60; to: 12; stepSize: 0.1
                                    accessibleName: "Ganancia master en dB"
                                    onValueChanged: if (root.isMasterSel && !activeFocus) masterGainField.text = value.toFixed(1)
                                    onPressedChanged: if (!pressed && root.isMasterSel) {
                                        app.agentActivity.notifyManualInteraction("master gain routing")
                                        app.routing.setMasterGain(value)
                                    }
                                }
                            }

                            // Conexiones del nodo
                            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }
                            ColumnLayout {
                                visible: root.hasNodeSel && ((root.selNode.outgoing && root.selNode.outgoing.length > 0) ||
                                                             (root.selNode.incoming && root.selNode.incoming.length > 0))
                                Layout.fillWidth: true
                                spacing: 4
                                Text {
                                    Layout.fillWidth: true
                                    text: root.hasNodeSel ? ("Conexiones · " +
                                          ((root.selNode.outgoing ? root.selNode.outgoing.length : 0) +
                                           (root.selNode.incoming ? root.selNode.incoming.length : 0))) : ""
                                    color: Theme.textSecondary
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeMicro
                                    font.weight: Font.DemiBold
                                }
                                Repeater {
                                    model: root.hasNodeSel
                                           ? ((root.selNode.outgoing ? root.selNode.outgoing : []).concat(root.selNode.incoming ? root.selNode.incoming : []))
                                           : []
                                    delegate: Rectangle {
                                        Layout.fillWidth: true
                                        height: 24
                                        radius: 3
                                        color: connRowMouse.containsMouse ? Theme.panel2 : Theme.panel
                                        border.color: root.hasConnSel && String(root.selConn.id) === String(modelData) ? Theme.accent : Theme.line
                                        border.width: 1
                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 6
                                            anchors.rightMargin: 6
                                            spacing: 4
                                            Text {
                                                Layout.fillWidth: true
                                                text: {
                                                    var ci = app.routing.connectionInfo(String(modelData))
                                                    if (!ci || ci.id === undefined) return String(modelData)
                                                    var sName = app.routing.nodeName(ci.source)
                                                    var tName = app.routing.nodeName(ci.target)
                                                    return sName + " -> " + tName + " · " + (ci.type || ci.kind)
                                                }
                                                color: Theme.text
                                                font.family: Theme.fontFamily
                                                font.pixelSize: 9
                                                elide: Text.ElideRight
                                            }
                                            Text {
                                                text: {
                                                    var ci = app.routing.connectionInfo(String(modelData))
                                                    return ci && ci.id !== undefined ? (Number(ci.gainDb || 0).toFixed(1) + " dB" + (ci.enabled === false ? " off" : "")) : ""
                                                }
                                                color: Theme.textSecondary
                                                font.family: Theme.fontFamily
                                                font.pixelSize: 9
                                                font.features: ({ "tnum": 1 })
                                            }
                                        }
                                        MouseArea {
                                            id: connRowMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: app.routing.selectConnection(String(modelData))
                                        }
                                    }
                                }
                            }

                            RowLayout {
                                visible: root.nodeHasTrackControls
                                spacing: 6
                                DButton {
                                    compact: true
                                    text: "Ver en Mixer"
                                    iconName: "sliders-horizontal"
                                    tooltip: "Abrir la pista en el editor Mixer"
                                    onClicked: if (root.hasNodeSel) {
                                        app.project.selectTrack(Number(root.selNode.trackId))
                                        app.agentActivity.notifyManualInteraction("abrir mixer desde routing")
                                        app.agentActivity.openEditor("mixer")
                                    }
                                }
                            }
                            Text {
                                visible: root.selNode.kind === "bus" || root.selNode.kind === "return"
                                Layout.fillWidth: true
                                text: "Los nodos Bus/Return se gestionan como pistas del proyecto; su borrado usa el comando de pistas con confirmacion, no se eliminan desde el grafo."
                                color: Theme.textDisabled; font.family: Theme.fontFamily; font.pixelSize: 9; wrapMode: Text.WordWrap
                            }
                        }

                        // ---------- Conexion seleccionada ----------
                        ColumnLayout {
                            visible: root.hasConnSel
                            Layout.fillWidth: true
                            spacing: 8

                            Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: connHead.implicitHeight + 16
                                radius: Theme.radiusCard
                                color: Theme.panel
                                border.color: Theme.accent
                                border.width: 1
                                ColumnLayout {
                                    id: connHead
                                    anchors.fill: parent
                                    anchors.margins: 9
                                    anchors.leftMargin: 12
                                    spacing: 2
                                    Text {
                                        Layout.fillWidth: true
                                        text: root.hasConnSel ? (String(root.selConn.sourceName) + " -> " + String(root.selConn.targetName)) : ""
                                        color: Theme.text
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeCaption
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: root.hasConnSel ? (String(root.selConn.id) + " · " + root.connTypeLabel(root.selConn)) : ""
                                        color: root.connTypeColor(root.hasConnSel ? root.selConn.type : "")
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                        font.features: ({ "tnum": 1 })
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                            Text {
                                visible: root.hasConnSel && root.selConn.highlight !== undefined && root.selConn.highlight.found === true
                                Layout.fillWidth: true
                                text: root.hasConnSel ? root.highlightText(root.selConn.highlight) : ""
                                color: Theme.accent
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                Text { text: "Ganancia"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro }
                                Item { Layout.fillWidth: true }
                                GraphField {
                                    id: connGainField
                                    Layout.preferredWidth: 70
                                    text: root.hasConnSel ? Number(root.selConn.gainDb || 0).toFixed(1) : "0.0"
                                    accessibleName: "Ganancia de conexion en dB"
                                    onEditingFinished: root.applyConnGain()
                                }
                                Text { text: "dB"; color: Theme.textDisabled; font.family: Theme.fontFamily; font.pixelSize: 9 }
                            }
                            GraphSlider {
                                id: connGainSlider
                                Layout.fillWidth: true
                                from: -60; to: 12; stepSize: 0.1
                                accessibleName: "Ganancia de conexion en dB"
                                onValueChanged: if (root.hasConnSel && !activeFocus) connGainField.text = value.toFixed(1)
                                onPressedChanged: if (!pressed && root.hasConnSel) {
                                    app.agentActivity.notifyManualInteraction("ganancia conexion routing")
                                    app.routing.setConnectionGain(String(root.selConn.id), value)
                                }
                            }
                            Text {
                                Layout.fillWidth: true
                                text: "Ganancia, mute/solo y pan se aplican por la via caliente (hot params, smoothing 5 ms) sin recompilar el plan DSP."
                                color: Theme.textDisabled; font.family: Theme.fontFamily; font.pixelSize: 9; wrapMode: Text.WordWrap
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                DButton {
                                    compact: true
                                    text: root.hasConnSel && root.selConn.enabled === false ? "Activar" : "Desactivar"
                                    variant: "secondary"
                                    tooltip: "Activar o desactivar la conexion (routing.update_connection)"
                                    onClicked: if (root.hasConnSel) {
                                        app.agentActivity.notifyManualInteraction("activar conexion routing")
                                        app.routing.setConnectionEnabled(String(root.selConn.id), root.selConn.enabled === false)
                                    }
                                }
                                DButton {
                                    compact: true
                                    text: "Aislar"
                                    tooltip: "Ajustar vista a origen y destino"
                                    onClicked: canvasView.graph.fitSelection()
                                }
                            }

                            ColumnLayout {
                                visible: root.hasConnSel && root.selConn.type === "send"
                                Layout.fillWidth: true
                                spacing: 4
                                Text { text: "Modo de envio"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; font.weight: Font.DemiBold }
                                RowLayout {
                                    spacing: 4
                                    DButton {
                                        compact: true
                                        text: "Post-fader"
                                        variant: root.hasConnSel && root.selConn.sendMode !== "pre_fader" ? "toggle" : "secondary"
                                        selected: root.hasConnSel && root.selConn.sendMode !== "pre_fader"
                                        tooltip: "Envio despues del fader de pista (afectado por ganancia/mute/solo)"
                                        onClicked: if (root.hasConnSel) {
                                            app.agentActivity.notifyManualInteraction("modo envio routing")
                                            app.routing.setSendMode(String(root.selConn.id), "post_fader")
                                        }
                                    }
                                    DButton {
                                        compact: true
                                        text: "Pre-fader"
                                        variant: root.hasConnSel && root.selConn.sendMode === "pre_fader" ? "toggle" : "secondary"
                                        selected: root.hasConnSel && root.selConn.sendMode === "pre_fader"
                                        tooltip: "Envio antes del fader (senal independiente de ganancia/mute/solo)"
                                        onClicked: if (root.hasConnSel) {
                                            app.agentActivity.notifyManualInteraction("modo envio routing")
                                            app.routing.setSendMode(String(root.selConn.id), "pre_fader")
                                        }
                                    }
                                }
                            }

                            Text {
                                visible: root.hasConnSel
                                Layout.fillWidth: true
                                text: root.hasConnSel ? ("Origen: " + String(root.selConn.source) + " · Destino: " + String(root.selConn.target) +
                                      (Number(root.selConn.targetEffectId || 0) > 0 ? " · efecto compresor #" + root.selConn.targetEffectId : "") +
                                      " · retardo PDC compensacion " + Number(app.routing.connectionDelay(String(root.selConn.id))) + " samp") : ""
                                color: Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: 9
                                font.features: ({ "tnum": 1 })
                                wrapMode: Text.WordWrap
                            }

                            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                DButton {
                                    compact: true
                                    text: "Copiar"
                                    iconName: "copy"
                                    tooltip: "Copiar configuracion de la conexion (Ctrl+C). Luego selecciona 2 nodos o un destino y pega (Ctrl+V)."
                                    onClicked: root.copySelectedConnection()
                                }
                                DButton {
                                    compact: true
                                    text: "Eliminar conexion"
                                    iconName: "trash"
                                    variant: "danger"
                                    tooltip: "Eliminar la conexion con routing.disconnect"
                                    onClicked: {
                                        if (!root.hasConnSel) return
                                        app.agentActivity.notifyManualInteraction("eliminar conexion routing")
                                        var id = String(root.selConn.id)
                                        root.lastOk = true
                                        root.lastMessage = "Desconectando " + id
                                        messageTimer.restart()
                                        app.routing.disconnectConnection(id)
                                    }
                                }
                            }
                            Text {
                                visible: root.copiedConnectionId.length > 0
                                Layout.fillWidth: true
                                text: "Portapapeles: " + root.copiedConnectionId + " (" + root.copiedConnectionData.kind + ")"
                                color: Theme.textDisabled; font.family: Theme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight
                            }
                        }

                        Item { Layout.fillHeight: true }
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------------
    // Mensaje de accion / error estructurado
    // ------------------------------------------------------------------
    Rectangle {
        visible: root.lastMessage.length > 0
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 14
        z: 50
        height: 26
        radius: Theme.radiusControl
        color: root.lastOk ? Qt.rgba(0.12, 0.16, 0.14, 0.96) : Qt.rgba(0.22, 0.12, 0.12, 0.96)
        border.color: root.lastOk ? Theme.green : Theme.red
        border.width: 1
        width: Math.min(parent.width - 40, msgText.implicitWidth + 24)
        Text {
            id: msgText
            anchors.centerIn: parent
            width: parent.width - 16
            text: root.lastMessage
            color: root.lastOk ? Theme.text : Theme.red
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeMicro
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
        }
    }

    // ------------------------------------------------------------------
    // Dialogo crear Bus / Return
    // ------------------------------------------------------------------
    Popup {
        id: createDialog
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        x: Math.max(8, (root.width - width) / 2)
        y: Math.max(40, (root.height - height) / 2)
        width: 320
        height: 142
        padding: 0
        background: Rectangle {
            color: Theme.panel
            radius: Theme.radiusCard
            border.color: Theme.lineStrong
            border.width: 1
        }
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 8
            Text {
                text: root.creatingBus ? "Nuevo Bus" : "Nuevo Return"
                color: Theme.text
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeTitle
                font.weight: Font.DemiBold
            }
            Text {
                Layout.fillWidth: true
                text: root.creatingBus
                      ? "Crea un bus de agrupacion. Las pistas pueden enrutarse a el con ruta directa o envio."
                      : "Crea un return de efectos (envios pre/post-fader)."
                color: Theme.textSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeMicro
                wrapMode: Text.WordWrap
            }
            TextField {
                id: createNameField
                Layout.fillWidth: true
                implicitHeight: 28
                placeholderText: root.creatingBus ? "Nombre del bus" : "Nombre del return"
                color: Theme.text
                placeholderTextColor: Theme.textSecondary
                selectionColor: Theme.accent
                selectedTextColor: Theme.bg0
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeCaption
                Accessible.name: placeholderText
                background: Rectangle {
                    radius: Theme.radiusControl
                    color: Theme.bg0
                    border.width: createNameField.activeFocus ? 2 : 1
                    border.color: createNameField.activeFocus ? Theme.accent : Theme.lineStrong
                }
                onAccepted: root.createNodeFromDialog()
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                DButton { compact: true; text: "Cancelar"; onClicked: createDialog.close() }
                DButton {
                    id: createDialogAccept
                    compact: true
                    text: "Crear"
                    variant: "primary"
                    onClicked: root.createNodeFromDialog()
                }
            }
        }
    }

    // ------------------------------------------------------------------
    // Menu contextual
    // ------------------------------------------------------------------
    Menu {
        id: contextMenu
        property string kind: "canvas"
        property string entityId: ""
        width: 232
        padding: 4
        background: Rectangle {
            color: Theme.panel
            radius: Theme.radiusControl
            border.color: Theme.lineStrong
            border.width: 1
        }
        MenuItem {
            visible: contextMenu.kind === "node"
            implicitHeight: 26
            contentItem: Text { leftPadding: 8; text: "Centrar nodo"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; verticalAlignment: Text.AlignVCenter }
            background: Rectangle { color: parent.highlighted ? Theme.panel3 : "transparent" }
            onTriggered: {
                app.routing.selectNode(contextMenu.entityId)
                canvasView.graph.centerOnNode(contextMenu.entityId)
            }
        }
        MenuItem {
            visible: contextMenu.kind === "node"
            implicitHeight: 26
            contentItem: Text { leftPadding: 8; text: "Ajustar seleccion"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; verticalAlignment: Text.AlignVCenter }
            background: Rectangle { color: parent.highlighted ? Theme.panel3 : "transparent" }
            onTriggered: { app.routing.selectNode(contextMenu.entityId); canvasView.graph.fitSelection() }
        }
        MenuItem {
            visible: contextMenu.kind === "node" && root.canMuteNode(contextMenu.entityId)
            implicitHeight: 26
            contentItem: Text { leftPadding: 8; text: "Alternar Mute"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; verticalAlignment: Text.AlignVCenter }
            background: Rectangle { color: parent.highlighted ? Theme.panel3 : "transparent" }
            onTriggered: {
                var info = app.routing.nodeInfo(contextMenu.entityId)
                if (info.id !== undefined && Number(info.trackId) > 0) {
                    app.agentActivity.notifyManualInteraction("mute routing")
                    app.routing.toggleTrackMute(Number(info.trackId))
                }
            }
        }
        MenuItem {
            visible: contextMenu.kind === "node" && root.canMuteNode(contextMenu.entityId)
            implicitHeight: 26
            contentItem: Text { leftPadding: 8; text: "Alternar Solo"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; verticalAlignment: Text.AlignVCenter }
            background: Rectangle { color: parent.highlighted ? Theme.panel3 : "transparent" }
            onTriggered: {
                var info = app.routing.nodeInfo(contextMenu.entityId)
                if (info.id !== undefined && Number(info.trackId) > 0) {
                    app.agentActivity.notifyManualInteraction("solo routing")
                    app.routing.toggleTrackSolo(Number(info.trackId))
                }
            }
        }
        MenuItem {
            visible: contextMenu.kind === "edge"
            implicitHeight: 26
            contentItem: Text { leftPadding: 8; text: "Seleccionar conexion"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; verticalAlignment: Text.AlignVCenter }
            background: Rectangle { color: parent.highlighted ? Theme.panel3 : "transparent" }
            onTriggered: app.routing.selectConnection(contextMenu.entityId)
        }
        MenuItem {
            visible: contextMenu.kind === "edge"
            implicitHeight: 26
            contentItem: Text { leftPadding: 8; text: "Activar / desactivar"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; verticalAlignment: Text.AlignVCenter }
            background: Rectangle { color: parent.highlighted ? Theme.panel3 : "transparent" }
            onTriggered: {
                var c = app.routing.connectionInfo(contextMenu.entityId)
                if (c.id !== undefined) {
                    app.agentActivity.notifyManualInteraction("activar conexion routing")
                    app.routing.setConnectionEnabled(String(c.id), c.enabled === false)
                }
            }
        }
        MenuItem {
            visible: contextMenu.kind === "edge"
            implicitHeight: 26
            contentItem: Text { leftPadding: 8; text: "Copiar configuracion"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; verticalAlignment: Text.AlignVCenter }
            background: Rectangle { color: parent.highlighted ? Theme.panel3 : "transparent" }
            onTriggered: { app.routing.selectConnection(contextMenu.entityId); root.copySelectedConnection() }
        }
        MenuItem {
            visible: contextMenu.kind === "edge"
            implicitHeight: 26
            contentItem: Text { leftPadding: 8; text: "Eliminar conexion"; color: Theme.red; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; verticalAlignment: Text.AlignVCenter }
            background: Rectangle { color: parent.highlighted ? Theme.panel3 : "transparent" }
            onTriggered: {
                app.agentActivity.notifyManualInteraction("eliminar conexion routing")
                app.routing.disconnectConnection(contextMenu.entityId)
            }
        }
        MenuItem {
            visible: contextMenu.kind === "canvas"
            implicitHeight: 26
            contentItem: Text { leftPadding: 8; text: "Ajustar vista (F)"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; verticalAlignment: Text.AlignVCenter }
            background: Rectangle { color: parent.highlighted ? Theme.panel3 : "transparent" }
            onTriggered: canvasView.graph.fitAll()
        }
        MenuItem {
            visible: contextMenu.kind === "canvas" && root.copiedConnectionId.length > 0
            implicitHeight: 26
            contentItem: Text { leftPadding: 8; text: "Pegar configuracion de conexion (Ctrl+V)"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; verticalAlignment: Text.AlignVCenter }
            background: Rectangle { color: parent.highlighted ? Theme.panel3 : "transparent" }
            onTriggered: root.pasteConnection()
        }
        MenuItem {
            visible: contextMenu.kind === "canvas"
            implicitHeight: 26
            contentItem: Text { leftPadding: 8; text: "Crear Bus"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; verticalAlignment: Text.AlignVCenter }
            background: Rectangle { color: parent.highlighted ? Theme.panel3 : "transparent" }
            onTriggered: root.openCreateDialog(true)
        }
        MenuItem {
            visible: contextMenu.kind === "canvas"
            implicitHeight: 26
            contentItem: Text { leftPadding: 8; text: "Crear Return"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption; verticalAlignment: Text.AlignVCenter }
            background: Rectangle { color: parent.highlighted ? Theme.panel3 : "transparent" }
            onTriggered: root.openCreateDialog(false)
        }
    }

    function canMuteNode(id) {
        var info = app.routing.nodeInfo(id)
        return info.id !== undefined && info.kind !== "master" && Number(info.trackId) > 0
    }
}
