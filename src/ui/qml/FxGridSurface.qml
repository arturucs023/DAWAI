// FxGridSurface (Fase 2B.6): editor modular real de FX Grid.
// Consume app.fxGrid (comandos fxgrid.* + ChangeSets/snapshot + telemetria
// real del motor) y reutiliza GraphCanvas/GraphCanvasItem. No simula senal:
// los medidores/osciloscopio muestran datos del motor o estado honesto.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root
    anchors.fill: parent
    visible: app.agentActivity.activeEditor === "fx_grid"
    objectName: "fxGridSurface"
    color: Theme.bg0

    property alias graph: canvasView
    property bool inspectorVisible: true
    property string libSearch: ""
    property string libCategory: "Todas"
    property string canvasSearch: ""
    property string presetPath: ""
    property string newMacroName: ""
    property string selectedMacroId: ""
    property string lastMessage: ""
    property bool lastOk: true
    property string pendingFollowKey: ""

    readonly property var fx: app.fxGrid
    readonly property var selNode: app.fxGrid.selectedNodeInfo
    readonly property var selConn: app.fxGrid.selectedConnectionInfo
    readonly property bool hasNodeSel: selNode !== undefined && selNode !== null &&
                                       selNode.id !== undefined && String(selNode.id).length > 0
    readonly property bool hasConnSel: selConn !== undefined && selConn !== null &&
                                       selConn.id !== undefined && String(selConn.id).length > 0
    readonly property var nodeLevel: {
        var rev = app.fxGrid.levelsRevision
        return root.hasNodeSel ? app.fxGrid.levelForNode(String(root.selNode.id)) : ({ available: false })
    }
    readonly property var nodeMods: {
        var dep = app.fxGrid.connections
        return root.hasNodeSel ? app.fxGrid.modulationForNode(String(root.selNode.id)) : []
    }
    readonly property var nodeAutos: {
        var dep1 = app.fxGrid.automationLanes
        var dep2 = app.fxGrid.connections
        return root.hasNodeSel ? app.fxGrid.automationForNode(String(root.selNode.id)) : []
    }
    readonly property var followedContext: app.agentActivity.followContext
    readonly property string followChipText: {
        if (!followedContext || Object.keys(followedContext).length === 0) return "Follow: sin contexto"
        if (followedContext.target !== "fx_grid") return "Follow: " + (followedContext.targetLabel ? followedContext.targetLabel : followedContext.target)
        if (followedContext.fxGridId) return "Follow: " + (followedContext.fxGridEntityType || "nodo") + " " + followedContext.fxGridId
        return "Follow: FX Grid"
    }

    function notify(kind) { app.agentActivity.notifyManualInteraction(kind) }
    function showStatus(ok, msg) { root.lastOk = ok; root.lastMessage = msg; messageTimer.restart() }
    function fmtNum(v, decimals) {
        var n = Number(v)
        if (!isFinite(n)) return "-"
        return n.toFixed(decimals === undefined ? 2 : decimals)
    }
    function fmtDb(v) {
        var n = Number(v)
        if (!isFinite(n) || n <= -119) return "-inf dB"
        return n.toFixed(1) + " dB"
    }
    function paramText(p) {
        if (!p) return ""
        if (p.type === "boolean") return p.value === true ? "ON" : "OFF"
        if (p.type === "enum") {
            var opts = p.enumValues || []
            for (var i = 0; i < opts.length; ++i)
                if (String(opts[i].value) === String(p.value)) return String(opts[i].label)
            return String(p.value)
        }
        var v = Number(p.real)
        var text = Math.abs(v) >= 100 ? v.toFixed(0) : (Math.abs(v) >= 10 ? v.toFixed(1) : v.toFixed(2))
        var u = String(p.unit || "")
        if (u.length > 0 && u !== "normalized" && u !== "enum" && u !== "boolean" && u !== "index") text += " " + u
        return text
    }
    function paramNormalized(p) {
        if (!p) return 0
        var n = Number(p.normalized)
        if (isFinite(n)) return Math.max(0, Math.min(1, n))
        return 0
    }
    function setParamNormalized(nodeId, p, normalized) {
        if (!p) return
        var n = Math.max(0, Math.min(1, Number(normalized)))
        var mn = Number(p.minValue), mx = Number(p.maxValue)
        var real = mn + n * (mx - mn)
        if (p.type === "integer") real = Math.round(real)
        root.notify("parametro fxgrid")
        app.fxGrid.setParameter(String(nodeId), String(p.id), real)
    }
    function nodeColorHex(id, fallback) {
        var info = app.fxGrid.nodeInfo(String(id))
        if (info && info.color && String(info.color).length > 0) return String(info.color)
        return fallback ? fallback : Theme.accent
    }
    function selectMacro(id) {
        root.selectedMacroId = root.selectedMacroId === String(id) ? "" : String(id)
        if (root.selectedMacroId.length > 0) showStatus(true, "Macro seleccionado para mapear: " + root.selectedMacroId)
    }
    function syncCombo() {
        var idx = -1
        var list = app.fxGrid.instances || []
        for (var i = 0; i < list.length; ++i)
            if (String(list[i].id) === app.fxGrid.currentInstanceId) idx = i
        if (instanceCombo.currentIndex !== idx) instanceCombo.currentIndex = idx
    }
    function scheduleFollowFocus() {
        var ctx = app.agentActivity.followContext
        if (!ctx || ctx.target !== "fx_grid" || !ctx.fxGridId) return
        pendingFollowKey = String(ctx.fxGridEntityType || "fxgrid_node") + ":" + String(ctx.fxGridId) +
                           ":" + String(ctx.eventSeq || 0)
        Qt.callLater(applyFollowFocus)
    }
    function applyFollowFocus() {
        if (!visible || pendingFollowKey.length === 0) return
        if (app.agentActivity.activeEditor !== "fx_grid") return
        if (app.agentActivity.followMode === "free_navigation" || app.agentActivity.suspended) return
        if (app.agentActivity.followSurface !== "main_editor") return
        var ctx = app.agentActivity.followContext
        if (!ctx || ctx.target !== "fx_grid" || !ctx.fxGridId) { pendingFollowKey = ""; return }
        var etype = String(ctx.fxGridEntityType || "fxgrid_node")
        var eid = String(ctx.fxGridId)
        if (etype === "fxgrid_connection") {
            if (app.fxGrid.connectionInfo(eid).id === undefined) { followRetryTimer.restart(); return }
            app.fxGrid.selectConnection(eid)
            canvasView.graph.focusRoutingEntity("routing_connection", eid)
        } else if (etype === "fxgrid_macro") {
            root.selectedMacroId = eid
        } else {
            if (app.fxGrid.nodeInfo(eid).id === undefined) { followRetryTimer.restart(); return }
            app.fxGrid.selectNode(eid)
            canvasView.graph.focusRoutingEntity("fxgrid_node", eid)
        }
        showStatus(true, "Live Follow FX Grid: " + eid)
        pendingFollowKey = ""
    }

    Component.onCompleted: {
        root.syncCombo()
        root.scheduleFollowFocus()
    }
    onVisibleChanged: {
        app.fxGrid.setViewActive(visible)
        if (visible) {
            app.fxGrid.refresh()
            app.fxGrid.refreshNodeTypes()
            root.syncCombo()
            root.scheduleFollowFocus()
        }
    }
    Connections {
        target: app.fxGrid
        function onInstancesChanged() { root.syncCombo() }
        function onInstanceChanged() { root.syncCombo() }
        function onActionFinished(ok, code, message) {
            if (!ok) root.showStatus(false, String(code) + ": " + String(message))
            else root.showStatus(true, "FX Grid actualizado")
        }
        function onValidationChanged() {
            if (!app.fxGrid.valid) root.showStatus(false, app.fxGrid.validationText)
        }
    }
    Connections {
        target: app.agentActivity
        function onFollowContextChanged() { root.scheduleFollowFocus() }
    }
    Connections {
        target: app.fxGrid
        function onLevelsChanged() { if (oscCanvas.visible) oscCanvas.requestPaint() }
    }
    Timer {
        id: messageTimer
        interval: 3200
        onTriggered: root.lastMessage = ""
    }
    Timer {
        id: followRetryTimer
        interval: 160
        repeat: false
        onTriggered: Qt.callLater(root.applyFollowFocus)
    }

    component GraphField: TextField {
        id: fld
        property string accessibleName: ""
        implicitHeight: 26
        leftPadding: 7
        rightPadding: 7
        verticalAlignment: TextInput.AlignVCenter
        selectByMouse: true
        color: Theme.text
        placeholderTextColor: Theme.textSecondary
        selectionColor: Theme.accent
        selectedTextColor: Theme.bg0
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeCaption
        Accessible.name: accessibleName.length > 0 ? accessibleName : placeholderText
        background: Rectangle {
            radius: Theme.radiusControl
            color: Theme.bg0
            border.width: fld.activeFocus ? 2 : 1
            border.color: fld.activeFocus ? Theme.accent : Theme.lineStrong
        }
    }

    component MiniLabel: Text {
        color: Theme.textSecondary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeMicro
        font.weight: Font.DemiBold
        font.letterSpacing: 0.8
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ------------------------------------------------------------------
        // Top bar: instancia, bypass, preset, busqueda, zoom, validacion
        // ------------------------------------------------------------------
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 44
            color: Theme.panel
            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: Theme.line }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                spacing: 6

                Text {
                    text: "FX GRID"
                    color: Theme.accent
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeCaption
                    font.weight: Font.Bold
                    font.letterSpacing: 1.0
                }
                Rectangle { width: 1; height: 22; color: Theme.line }
                ComboBox {
                    id: instanceCombo
                    Layout.preferredWidth: 170
                    implicitHeight: 28
                    model: app.fxGrid.instances
                    textRole: "name"
                    objectName: "fxGridInstanceCombo"
                    enabled: app.fxGrid.instances.length > 0
                    Accessible.name: "Dispositivo FX Grid"
                    onActivated: function(index) {
                        root.notify("seleccion instancia fxgrid")
                        var list = app.fxGrid.instances || []
                        if (index >= 0 && index < list.length) app.fxGrid.selectInstance(String(list[index].id))
                    }
                }
                DButton {
                    text: app.fxGrid.currentBypass ? "BYPASS ON" : "Bypass"
                    compact: true
                    variant: app.fxGrid.currentBypass ? "toggle" : "secondary"
                    selected: app.fxGrid.currentBypass
                    enabled: app.fxGrid.currentInstanceId.length > 0
                    objectName: "fxGridBypassButton"
                    tooltip: "Activar/desactivar bypass del dispositivo FX Grid"
                    onClicked: {
                        root.notify("bypass fxgrid")
                        app.fxGrid.setBypass(!app.fxGrid.currentBypass)
                    }
                }
                DIconButton {
                    iconName: "undo-2"
                    buttonSize: 28
                    iconSize: 14
                    tooltip: "Deshacer"
                    onClicked: app.fxGrid.undo()
                }
                DIconButton {
                    iconName: "redo-2"
                    buttonSize: 28
                    iconSize: 14
                    tooltip: "Rehacer"
                    onClicked: app.fxGrid.redo()
                }
                Rectangle { width: 1; height: 22; color: Theme.line }
                GraphField {
                    id: canvasSearchField
                    Layout.preferredWidth: 118
                    placeholderText: "Buscar nodo..."
                    accessibleName: "Buscar nodo en FX Grid"
                    onTextChanged: {
                        root.canvasSearch = text
                        canvasView.searchText = text
                    }
                }
                DIconButton {
                    iconName: "zoom-out"
                    buttonSize: 28
                    iconSize: 14
                    tooltip: "Alejar"
                    onClicked: canvasView.graph.zoomBy(0.82)
                }
                DIconButton {
                    iconName: "zoom-in"
                    buttonSize: 28
                    iconSize: 14
                    tooltip: "Acercar"
                    onClicked: canvasView.graph.zoomBy(1.22)
                }
                DIconButton {
                    iconName: "maximize-2"
                    buttonSize: 28
                    iconSize: 14
                    tooltip: "Ajustar vista"
                    onClicked: canvasView.graph.fitAll()
                }
                Item { Layout.fillWidth: true }
                Rectangle {
                    radius: Theme.radiusControl
                    color: app.fxGrid.valid ? Theme.bg0 : "#3A1E1E"
                    border.color: app.fxGrid.valid ? Theme.line : Theme.red
                    border.width: 1
                    implicitHeight: 24
                    implicitWidth: validText.implicitWidth + 14
                    Text {
                        id: validText
                        anchors.centerIn: parent
                        text: app.fxGrid.valid ? "VALIDO" : "INVALIDO"
                        color: app.fxGrid.valid ? Theme.green : Theme.red
                        font.family: Theme.fontFamily
                        font.pixelSize: 9
                        font.weight: Font.DemiBold
                    }
                    ToolTip.visible: validMouse.containsMouse
                    ToolTip.text: app.fxGrid.validationText
                    MouseArea { id: validMouse; anchors.fill: parent; hoverEnabled: true }
                }
                Rectangle {
                    radius: Theme.radiusControl
                    color: Theme.bg0
                    border.color: Theme.line
                    border.width: 1
                    implicitHeight: 24
                    implicitWidth: pdcText.implicitWidth + 14
                    Text {
                        id: pdcText
                        anchors.centerIn: parent
                        text: "PDC " + app.fxGrid.outputLatencySamples + " (" + root.fmtNum(app.fxGrid.outputLatencyMs, 2) + " ms)"
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: 9
                        font.features: ({ "tnum": 1 })
                    }
                }
                DIconButton {
                    iconName: "panel-right"
                    buttonSize: 28
                    iconSize: 14
                    variant: root.inspectorVisible ? "toggle" : "secondary"
                    selected: root.inspectorVisible
                    tooltip: root.inspectorVisible ? "Ocultar inspector" : "Mostrar inspector"
                    onClicked: root.inspectorVisible = !root.inspectorVisible
                }
            }
        }

        // ------------------------------------------------------------------
        // Segunda fila: preset + follow + engine summary
        // ------------------------------------------------------------------
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 34
            color: Theme.bg1
            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: Theme.line }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                spacing: 6
                MiniLabel { text: "PRESET" }
                GraphField {
                    id: presetPathField
                    Layout.preferredWidth: 210
                    placeholderText: "ruta .fxgrid.json permitida"
                    text: root.presetPath
                    accessibleName: "Ruta de preset FX Grid"
                    onTextChanged: root.presetPath = text
                }
                DButton {
                    text: "Guardar"
                    compact: true
                    enabled: app.fxGrid.currentInstanceId.length > 0 && presetPathField.text.length > 0
                    onClicked: {
                        root.notify("guardar preset fxgrid")
                        app.fxGrid.savePreset(presetPathField.text, "", app.fxGrid.currentInstanceName, "", "Custom", true)
                    }
                }
                DButton {
                    text: "Cargar"
                    compact: true
                    enabled: presetPathField.text.length > 0
                    onClicked: {
                        root.notify("cargar preset fxgrid")
                        app.fxGrid.loadPreset(presetPathField.text)
                    }
                }
                Rectangle { width: 1; height: 18; color: Theme.line }
                Rectangle {
                    radius: Theme.radiusControl
                    color: Theme.panel
                    border.color: Theme.line
                    border.width: 1
                    implicitHeight: 22
                    implicitWidth: followText.implicitWidth + 14
                    Text {
                        id: followText
                        anchors.centerIn: parent
                        text: root.followChipText
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: 9
                        elide: Text.ElideRight
                    }
                }
                Item { Layout.fillWidth: true }
                Text {
                    Layout.maximumWidth: 300
                    text: app.fxGrid.engineSummary
                    color: Theme.textSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: 9
                    elide: Text.ElideRight
                    font.features: ({ "tnum": 1 })
                }
                DButton {
                    text: "Crear Master FX"
                    compact: true
                    variant: "ghost"
                    tooltip: "Crea un dispositivo FX Grid nuevo en la cadena Master"
                    onClicked: {
                        root.notify("crear fxgrid master")
                        app.fxGrid.createInstance(0, "FX Grid Master")
                    }
                }
            }
        }

        // ------------------------------------------------------------------
        // Cuerpo: libreria + canvas + inspector/macros
        // ------------------------------------------------------------------
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // ------------------------- MODULE LIBRARY -------------------------
            Rectangle {
                objectName: "fxGridLibrary"
                Layout.fillHeight: true
                Layout.preferredWidth: 204
                color: Theme.bg1
                Rectangle { anchors.right: parent.right; anchors.top: parent.top; anchors.bottom: parent.bottom; width: 1; color: Theme.line }
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 6
                    RowLayout {
                        Layout.fillWidth: true
                        MiniLabel { text: "MODULE LIBRARY" }
                        Item { Layout.fillWidth: true }
                        Text {
                            text: app.fxGrid.nodeTypes.length
                            color: Theme.textSecondary
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeMicro
                            font.features: ({ "tnum": 1 })
                        }
                    }
                    GraphField {
                        Layout.fillWidth: true
                        placeholderText: "Filtrar modulos..."
                        accessibleName: "Filtrar libreria de modulos FX"
                        onTextChanged: root.libSearch = text
                    }
                    ComboBox {
                        Layout.fillWidth: true
                        implicitHeight: 26
                        model: ["Todas"].concat(app.fxGrid.nodeCategories)
                        currentIndex: Math.max(0, model.indexOf(root.libCategory))
                        Accessible.name: "Categoria de modulos FX"
                        onActivated: function(index) { root.libCategory = String(model[index]) }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 16
                        color: "transparent"
                        RowLayout {
                            anchors.fill: parent
                            spacing: 4
                            MiniLabel { text: "Arrastra:" }
                            Text {
                                text: "click anade al grafo"
                                color: Theme.textDisabled
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMicro
                            }
                        }
                    }
                    ListView {
                        id: libraryList
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 3
                        model: {
                            var types = app.fxGrid.nodeTypes
                            var q = root.libSearch.trim().toLowerCase()
                            var cat = root.libCategory === "Todas" ? "" : root.libCategory
                            var out = []
                            for (var i = 0; i < types.length; ++i) {
                                var t = types[i]
                                if (cat.length > 0 && String(t.category || "") !== cat) continue
                                if (q.length > 0) {
                                    var hay = (String(t.typeId || "") + " " + String(t.name || "") + " " +
                                               String(t.description || "") + " " + String(t.category || "")).toLowerCase()
                                    if (hay.indexOf(q) < 0) continue
                                }
                                out.push(t)
                            }
                            return out
                        }
                        delegate: Rectangle {
                            width: libraryList.width
                            height: 42
                            radius: Theme.radiusControl
                            color: libMouse.containsMouse ? Theme.panel2 : Theme.panel
                            border.width: 1
                            border.color: libMouse.containsMouse ? Theme.accent : Theme.line
                            Rectangle {
                                width: 4; height: parent.height - 8; radius: 2
                                anchors.left: parent.left; anchors.leftMargin: 4; anchors.verticalCenter: parent.verticalCenter
                                color: app.fxGrid.categoryColor(modelData.category || "")
                            }
                            Column {
                                anchors.left: parent.left; anchors.leftMargin: 14; anchors.right: parent.right; anchors.rightMargin: 6
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 1
                                Text {
                                    width: parent.width
                                    text: modelData.name || modelData.typeId
                                    color: Theme.text
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeCaption
                                    font.weight: Font.Medium
                                    elide: Text.ElideRight
                                }
                                Text {
                                    width: parent.width
                                    text: (modelData.category || "") + "  ·  " + (modelData.typeId || "")
                                    color: Theme.textSecondary
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeMicro
                                    elide: Text.ElideRight
                                }
                            }
                            ToolTip.visible: libMouse.containsMouse && modelData.description !== undefined
                            ToolTip.text: modelData.description || ""
                            ToolTip.delay: 400
                            MouseArea {
                                id: libMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    root.notify("anadir nodo fxgrid")
                                    app.fxGrid.addNodeFromLibrary(String(modelData.typeId))
                                }
                            }
                        }
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    }
                    Text {
                        Layout.fillWidth: true
                        visible: libraryList.count === 0
                        text: "Sin modulos para el filtro"
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMicro
                        wrapMode: Text.WordWrap
                    }
                }
            }

            // ------------------------- CANVAS + INSPECTOR -------------------------
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 0

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        color: Theme.bg0
                        clip: true

                        GraphCanvas {
                            id: canvasView
                            anchors.fill: parent
                            controller: app.fxGrid
                            searchText: root.canvasSearch
                            canvasObjectName: "fxGridGraphCanvas"
                            accessibleGraphName: "Grafo de efectos FX Grid"
                            accessibleGraphDescription: "Nodos de efectos, puertos, conexiones y medidores reales del dispositivo FX Grid"
                        }

                        // Estado vacio honesto
                        Rectangle {
                            anchors.centerIn: parent
                            visible: app.fxGrid.currentInstanceId.length === 0 || app.fxGrid.nodeCount === 0
                            width: Math.min(360, parent.width - 40)
                            height: emptyCol.implicitHeight + 28
                            radius: Theme.radiusCard
                            color: Theme.panel
                            border.color: Theme.line
                            border.width: 1
                            ColumnLayout {
                                id: emptyCol
                                anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
                                anchors.margins: 14
                                spacing: 8
                                Text {
                                    Layout.fillWidth: true
                                    text: app.fxGrid.currentInstanceId.length === 0
                                          ? "Sin dispositivo FX Grid en el proyecto"
                                          : "FX Grid sin nodos"
                                    color: Theme.text
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeTitle
                                    font.weight: Font.DemiBold
                                    horizontalAlignment: Text.AlignHCenter
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: "Crea un FX Grid desde el Device Rack, el API/MCP/CLI o el boton Crear Master FX. Anade modulos desde la libreria para construir cadenas, paralelo o sidechain."
                                    color: Theme.textSecondary
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeCaption
                                    wrapMode: Text.WordWrap
                                    horizontalAlignment: Text.AlignHCenter
                                }
                                DButton {
                                    Layout.alignment: Qt.AlignHCenter
                                    text: "Crear FX Grid en Master"
                                    variant: "primary"
                                    onClicked: {
                                        root.notify("crear fxgrid master")
                                        app.fxGrid.createInstance(0, "FX Grid Master")
                                    }
                                }
                            }
                        }

                        // Barra de estado flotante del canvas
                        Rectangle {
                            anchors.left: parent.left; anchors.bottom: parent.bottom
                            anchors.margins: 8
                            visible: root.lastMessage.length > 0
                            radius: Theme.radiusControl
                            color: root.lastOk ? Theme.panel : "#3A1E1E"
                            border.color: root.lastOk ? Theme.line : Theme.red
                            border.width: 1
                            height: 24
                            width: Math.min(parent.width - 16, statusCanvasText.implicitWidth + 16)
                            Text {
                                id: statusCanvasText
                                anchors.centerIn: parent
                                text: root.lastMessage
                                color: root.lastOk ? Theme.text : Theme.red
                                font.family: Theme.fontFamily
                                font.pixelSize: 10
                                elide: Text.ElideRight
                            }
                        }
                    }

                    // ------------------------- INSPECTOR / MACROS -------------------------
                    Rectangle {
                        objectName: "fxGridInspector"
                        visible: root.inspectorVisible
                        Layout.fillHeight: true
                        Layout.preferredWidth: root.inspectorVisible ? Math.min(332, Math.max(252, root.width * 0.255)) : 0
                        color: Theme.bg1
                        Rectangle { anchors.left: parent.left; anchors.top: parent.top; anchors.bottom: parent.bottom; width: 1; color: Theme.line }

                        Flickable {
                            anchors.fill: parent
                            contentWidth: width
                            contentHeight: inspectorCol.implicitHeight + 24
                            clip: true
                            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                            ColumnLayout {
                                id: inspectorCol
                                anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
                                anchors.margins: 10
                                spacing: 8

                                RowLayout {
                                    Layout.fillWidth: true
                                    MiniLabel { text: "INSPECTOR" }
                                    Item { Layout.fillWidth: true }
                                    Text {
                                        text: app.fxGrid.currentInstanceName
                                        color: Theme.textSecondary
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                        elide: Text.ElideRight
                                        Layout.maximumWidth: 150
                                    }
                                }

                                // ---- Nodo seleccionado ----
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    visible: root.hasNodeSel
                                    spacing: 6
                                    Rectangle {
                                        Layout.fillWidth: true
                                        implicitHeight: nodeHeadCol.implicitHeight + 16
                                        radius: Theme.radiusCard
                                        color: Theme.panel
                                        border.color: Theme.line
                                        border.width: 1
                                        ColumnLayout {
                                            id: nodeHeadCol
                                            anchors.fill: parent; anchors.margins: 8
                                            spacing: 3
                                            RowLayout {
                                                Layout.fillWidth: true
                                                Rectangle {
                                                    width: 8; height: 8; radius: 4
                                                    color: root.hasNodeSel ? root.nodeColorHex(root.selNode.id, Theme.accent) : Theme.accent
                                                }
                                                Text {
                                                    Layout.fillWidth: true
                                                    text: root.hasNodeSel ? String(root.selNode.name || root.selNode.id) : ""
                                                    color: Theme.text
                                                    font.family: Theme.fontFamily
                                                    font.pixelSize: Theme.fontSizeTitle
                                                    font.weight: Font.DemiBold
                                                    elide: Text.ElideRight
                                                }
                                                DButton {
                                                    text: root.hasNodeSel && root.selNode.bypass === true ? "Bypass ON" : "Bypass"
                                                    compact: true
                                                    variant: root.hasNodeSel && root.selNode.bypass === true ? "toggle" : "secondary"
                                                    selected: root.hasNodeSel && root.selNode.bypass === true
                                                    tooltip: "Bypass del nodo (pass-through)"
                                                    onClicked: {
                                                        if (!root.hasNodeSel) return
                                                        root.notify("bypass nodo fxgrid")
                                                        app.fxGrid.setNodeBypass(String(root.selNode.id), !(root.selNode.bypass === true))
                                                    }
                                                }
                                            }
                                            Text {
                                                Layout.fillWidth: true
                                                text: root.hasNodeSel ? (String(root.selNode.typeId) + "  ·  " + String(root.selNode.category || "") +
                                                                         (Number(root.selNode.latencySamples || 0) > 0 ? "  ·  PDC " + Number(root.selNode.latencySamples) + " samp" : "")) : ""
                                                color: Theme.textSecondary
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeMicro
                                                elide: Text.ElideRight
                                            }
                                            Text {
                                                Layout.fillWidth: true
                                                visible: root.hasNodeSel && root.selNode.description !== undefined && String(root.selNode.description).length > 0
                                                text: root.hasNodeSel ? String(root.selNode.description || "") : ""
                                                color: Theme.textSecondary
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeMicro
                                                wrapMode: Text.WordWrap
                                                maximumLineCount: 3
                                                elide: Text.ElideRight
                                            }
                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 4
                                                DButton {
                                                    text: "Duplicar"
                                                    compact: true
                                                    variant: "ghost"
                                                    enabled: root.hasNodeSel
                                                    onClicked: {
                                                        root.notify("duplicar nodo fxgrid")
                                                        app.fxGrid.duplicateNode(String(root.selNode.id))
                                                    }
                                                }
                                                DButton {
                                                    text: "Eliminar"
                                                    compact: true
                                                    variant: "ghost"
                                                    enabled: root.hasNodeSel
                                                    onClicked: {
                                                        root.notify("eliminar nodo fxgrid")
                                                        app.fxGrid.removeNode(String(root.selNode.id))
                                                    }
                                                }
                                                Item { Layout.fillWidth: true }
                                                Text {
                                                    visible: root.selectedMacroId.length > 0
                                                    text: "Mapear a " + root.selectedMacroId
                                                    color: Theme.accent
                                                    font.family: Theme.fontFamily
                                                    font.pixelSize: 9
                                                    font.weight: Font.DemiBold
                                                    elide: Text.ElideRight
                                                    Layout.maximumWidth: 120
                                                }
                                            }
                                        }
                                    }

                                    // Parametros reales del nodo (controles especificos por tipo)
                                    RowLayout {
                                        Layout.fillWidth: true
                                        MiniLabel { text: "PARAMETROS REALES" }
                                        Item { Layout.fillWidth: true }
                                        Text {
                                            text: (root.hasNodeSel && root.selNode.parameters) ? root.selNode.parameters.length + " params" : ""
                                            color: Theme.textSecondary
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeMicro
                                            font.features: ({ "tnum": 1 })
                                        }
                                    }
                                    Repeater {
                                        model: root.hasNodeSel && root.selNode.parameters ? root.selNode.parameters : []
                                        delegate: Rectangle {
                                            id: paramDelegate
                                            Layout.fillWidth: true
                                            implicitHeight: paramCol.implicitHeight + 12
                                            radius: Theme.radiusControl
                                            color: Theme.panel
                                            border.color: Theme.line
                                            border.width: 1
                                            property var pdata: modelData
                                            property bool editable: !(pdata.requiresRecompile === true)
                                            property int autoCount: {
                                                var dep = app.fxGrid.automationLanes
                                                return root.hasNodeSel ? app.fxGrid.automationForParameter(String(root.selNode.id), String(pdata.id)).length : 0
                                            }
                                            ColumnLayout {
                                                id: paramCol
                                                anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
                                                anchors.margins: 6
                                                spacing: 2
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 4
                                                    Text {
                                                        Layout.fillWidth: true
                                                        text: String(paramDelegate.pdata.name || paramDelegate.pdata.id)
                                                        color: Theme.text
                                                        font.family: Theme.fontFamily
                                                        font.pixelSize: Theme.fontSizeCaption
                                                        elide: Text.ElideRight
                                                    }
                                                    Text {
                                                        visible: paramDelegate.pdata.modulable === true
                                                        text: "MOD"
                                                        color: "#6EDCCD"
                                                        font.family: Theme.fontFamily
                                                        font.pixelSize: 8
                                                        font.weight: Font.DemiBold
                                                    }
                                                    Text {
                                                        visible: paramDelegate.autoCount > 0
                                                        text: "AUTO"
                                                        color: Theme.accent
                                                        font.family: Theme.fontFamily
                                                        font.pixelSize: 8
                                                        font.weight: Font.DemiBold
                                                    }
                                                    Text {
                                                        text: root.paramText(paramDelegate.pdata)
                                                        color: Theme.accent
                                                        font.family: Theme.fontFamily
                                                        font.pixelSize: Theme.fontSizeMicro
                                                        font.features: ({ "tnum": 1 })
                                                    }
                                                    DButton {
                                                        visible: root.selectedMacroId.length > 0
                                                        text: "-> Macro"
                                                        compact: true
                                                        variant: "ghost"
                                                        onClicked: {
                                                            root.notify("mapear macro fxgrid")
                                                            app.fxGrid.mapMacro(root.selectedMacroId, String(root.selNode.id), String(paramDelegate.pdata.id))
                                                        }
                                                    }
                                                }
                                                // Float / Integer: slider normalizado 0..1
                                                Slider {
                                                    id: paramSlider
                                                    Layout.fillWidth: true
                                                    visible: paramDelegate.pdata.type === "float" || paramDelegate.pdata.type === "integer"
                                                    enabled: paramDelegate.editable
                                                    from: 0
                                                    to: 1
                                                    stepSize: 0.001
                                                    value: root.paramNormalized(paramDelegate.pdata)
                                                    onMoved: {
                                                        root.setParamNormalized(String(root.selNode.id), paramDelegate.pdata, value)
                                                    }
                                                    background: Rectangle {
                                                        x: paramSlider.leftPadding
                                                        y: paramSlider.topPadding + paramSlider.availableHeight / 2 - height / 2
                                                        width: paramSlider.availableWidth
                                                        height: 4
                                                        radius: 2
                                                        color: Theme.bg0
                                                        Rectangle {
                                                            width: paramSlider.visualPosition * parent.width
                                                            height: parent.height
                                                            radius: 2
                                                            color: paramSlider.enabled ? Theme.accent : Theme.textDisabled
                                                        }
                                                    }
                                                    handle: Rectangle {
                                                        x: paramSlider.leftPadding + paramSlider.visualPosition * (paramSlider.availableWidth - width)
                                                        y: paramSlider.topPadding + paramSlider.availableHeight / 2 - height / 2
                                                        width: 12; height: 12; radius: 6
                                                        color: paramSlider.pressed ? Theme.accentHover : (paramSlider.enabled ? Theme.accent : Theme.textDisabled)
                                                        border.color: Theme.bg0
                                                        border.width: 1
                                                    }
                                                }
                                                // Boolean
                                                CheckBox {
                                                    id: paramCheck
                                                    visible: paramDelegate.pdata.type === "boolean"
                                                    enabled: paramDelegate.editable
                                                    text: paramDelegate.pdata.value === true ? "Activado" : "Desactivado"
                                                    checked: paramDelegate.pdata.value === true
                                                    onClicked: {
                                                        root.notify("parametro fxgrid")
                                                        app.fxGrid.setParameter(String(root.selNode.id), String(paramDelegate.pdata.id), checked)
                                                    }
                                                    contentItem: Text {
                                                        text: paramCheck.text
                                                        color: Theme.text
                                                        font.family: Theme.fontFamily
                                                        font.pixelSize: Theme.fontSizeMicro
                                                        leftPadding: 4
                                                        verticalAlignment: Text.AlignVCenter
                                                    }
                                                }
                                                // Enum
                                                ComboBox {
                                                    id: paramEnumCombo
                                                    Layout.fillWidth: true
                                                    visible: paramDelegate.pdata.type === "enum"
                                                    enabled: paramDelegate.editable
                                                    implicitHeight: 26
                                                    model: paramDelegate.pdata.enumValues || []
                                                    textRole: "label"
                                                    currentIndex: {
                                                        var opts = paramDelegate.pdata.enumValues || []
                                                        for (var i = 0; i < opts.length; ++i)
                                                            if (String(opts[i].value) === String(paramDelegate.pdata.value)) return i
                                                        return 0
                                                    }
                                                    onActivated: function(idx) {
                                                        var opts = paramDelegate.pdata.enumValues || []
                                                        if (idx >= 0 && idx < opts.length) {
                                                            root.notify("parametro fxgrid")
                                                            app.fxGrid.setParameter(String(root.selNode.id), String(paramDelegate.pdata.id), String(opts[idx].value))
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }

                                    // Modulacion y automatizacion reales del nodo seleccionado
                                    Rectangle {
                                        objectName: "fxGridNodeModAuto"
                                        Layout.fillWidth: true
                                        implicitHeight: modAutoCol.implicitHeight + 14
                                        radius: Theme.radiusCard
                                        color: Theme.panel
                                        border.color: Theme.line
                                        border.width: 1
                                        ColumnLayout {
                                            id: modAutoCol
                                            anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
                                            anchors.margins: 8
                                            spacing: 4
                                            RowLayout {
                                                Layout.fillWidth: true
                                                MiniLabel { text: "MODULACION / AUTOMATIZACION" }
                                                Item { Layout.fillWidth: true }
                                                Text {
                                                    text: root.nodeMods.length + " mod · " + root.nodeAutos.length + " auto"
                                                    color: Theme.textSecondary
                                                    font.family: Theme.fontFamily
                                                    font.pixelSize: 9
                                                    font.features: ({ "tnum": 1 })
                                                }
                                            }
                                            Text {
                                                Layout.fillWidth: true
                                                visible: root.nodeMods.length === 0 && root.nodeAutos.length === 0
                                                text: "Sin modulacion ni automatizacion en este nodo"
                                                color: Theme.textSecondary
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeMicro
                                                wrapMode: Text.WordWrap
                                            }
                                            Repeater {
                                                model: root.nodeMods
                                                delegate: RowLayout {
                                                    objectName: "fxGridNodeMod_" + String(modelData.edgeId || "")
                                                    Layout.fillWidth: true
                                                    spacing: 5
                                                    Rectangle {
                                                        width: 34; height: 15; radius: 3
                                                        color: Theme.bg0; border.color: Theme.line; border.width: 1
                                                        Text {
                                                            anchors.centerIn: parent
                                                            text: "MOD"
                                                            color: "#6EDCCD"
                                                            font.family: Theme.fontFamily
                                                            font.pixelSize: 8
                                                            font.weight: Font.DemiBold
                                                        }
                                                    }
                                                    Text {
                                                        Layout.fillWidth: true
                                                        text: String(modelData.sourceName || modelData.source) + " -> " + String(modelData.targetPort || "mod")
                                                        color: Theme.text
                                                        font.family: Theme.fontFamily
                                                        font.pixelSize: Theme.fontSizeMicro
                                                        elide: Text.ElideRight
                                                    }
                                                }
                                            }
                                            Repeater {
                                                model: root.nodeAutos
                                                delegate: RowLayout {
                                                    objectName: "fxGridNodeAuto_" + String(modelData.paramId || modelData.key || "")
                                                    Layout.fillWidth: true
                                                    spacing: 5
                                                    Rectangle {
                                                        width: 34; height: 15; radius: 3
                                                        color: Theme.bg0; border.color: Theme.line; border.width: 1
                                                        Text {
                                                            anchors.centerIn: parent
                                                            text: "AUTO"
                                                            color: Theme.accent
                                                            font.family: Theme.fontFamily
                                                            font.pixelSize: 8
                                                            font.weight: Font.DemiBold
                                                        }
                                                    }
                                                    Text {
                                                        Layout.fillWidth: true
                                                        text: String(modelData.label || modelData.key || modelData.paramId || "")
                                                        color: Theme.text
                                                        font.family: Theme.fontFamily
                                                        font.pixelSize: Theme.fontSizeMicro
                                                        elide: Text.ElideRight
                                                    }
                                                    Text {
                                                        text: String(modelData.pointCount || 0) + " pts"
                                                        color: Theme.textSecondary
                                                        font.family: Theme.fontFamily
                                                        font.pixelSize: 9
                                                        font.features: ({ "tnum": 1 })
                                                    }
                                                }
                                            }
                                        }
                                    }

                                    // Telemetria real del nodo seleccionado
                                    Rectangle {
                                        Layout.fillWidth: true
                                        implicitHeight: telemetryCol.implicitHeight + 14
                                        radius: Theme.radiusCard
                                        color: Theme.panel
                                        border.color: Theme.line
                                        border.width: 1
                                        ColumnLayout {
                                            id: telemetryCol
                                            anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
                                            anchors.margins: 8
                                            spacing: 5
                                            RowLayout {
                                                Layout.fillWidth: true
                                                MiniLabel { text: "TELEMETRIA REAL" }
                                                Item { Layout.fillWidth: true }
                                                Text {
                                                    text: root.nodeLevel.available === true ? "motor activo" : "sin motor/telemetria"
                                                    color: root.nodeLevel.available === true ? Theme.green : Theme.textSecondary
                                                    font.family: Theme.fontFamily
                                                    font.pixelSize: 9
                                                }
                                            }
                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 8
                                                DMeter {
                                                    Layout.preferredWidth: 82
                                                    Layout.preferredHeight: 8
                                                    orientation: Qt.Horizontal
                                                    segments: 12
                                                    levelDb: root.nodeLevel.available === true ? Number(root.nodeLevel.peakLDb || -120) : -120
                                                    holdDb: root.nodeLevel.available === true ? Number(root.nodeLevel.peakLDb || -120) : -120
                                                    accessibleName: "Medidor L del nodo FX Grid"
                                                }
                                                Text {
                                                    text: "L " + root.fmtDb(root.nodeLevel.available === true ? root.nodeLevel.peakLDb : -120)
                                                    color: Theme.textSecondary
                                                    font.family: Theme.fontFamily
                                                    font.pixelSize: Theme.fontSizeMicro
                                                    font.features: ({ "tnum": 1 })
                                                }
                                            }
                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 8
                                                DMeter {
                                                    Layout.preferredWidth: 82
                                                    Layout.preferredHeight: 8
                                                    orientation: Qt.Horizontal
                                                    segments: 12
                                                    levelDb: root.nodeLevel.available === true ? Number(root.nodeLevel.peakRDb || -120) : -120
                                                    holdDb: root.nodeLevel.available === true ? Number(root.nodeLevel.peakRDb || -120) : -120
                                                    accessibleName: "Medidor R del nodo FX Grid"
                                                }
                                                Text {
                                                    text: "R " + root.fmtDb(root.nodeLevel.available === true ? root.nodeLevel.peakRDb : -120)
                                                    color: Theme.textSecondary
                                                    font.family: Theme.fontFamily
                                                    font.pixelSize: Theme.fontSizeMicro
                                                    font.features: ({ "tnum": 1 })
                                                }
                                            }
                                            RowLayout {
                                                Layout.fillWidth: true
                                                Text {
                                                    text: "RMS " + root.fmtDb(root.nodeLevel.available === true ? Number(root.nodeLevel.rmsDb || -120) : -120)
                                                    color: Theme.textSecondary
                                                    font.family: Theme.fontFamily
                                                    font.pixelSize: Theme.fontSizeMicro
                                                    font.features: ({ "tnum": 1 })
                                                }
                                                Text {
                                                    text: "GR " + root.fmtNum(root.nodeLevel.gainReductionDb || 0, 1) + " dB"
                                                    color: Number(root.nodeLevel.gainReductionDb || 0) > 0.05 ? Theme.accent : Theme.textSecondary
                                                    font.family: Theme.fontFamily
                                                    font.pixelSize: Theme.fontSizeMicro
                                                    font.features: ({ "tnum": 1 })
                                                }
                                                Text {
                                                    visible: root.nodeLevel.clipped === true
                                                    text: "CLIP"
                                                    color: Theme.red
                                                    font.family: Theme.fontFamily
                                                    font.pixelSize: 9
                                                    font.weight: Font.Bold
                                                }
                                            }
                                            // Osciloscopio real (solo waveform del motor)
                                            Rectangle {
                                                Layout.fillWidth: true
                                                implicitHeight: 62
                                                visible: root.hasNodeSel && String(root.selNode.typeId) === "fx.oscilloscope"
                                                radius: Theme.radiusControl
                                                color: Theme.bg0
                                                border.color: Theme.line
                                                border.width: 1
                                                Canvas {
                                                    id: oscCanvas
                                                    anchors.fill: parent
                                                    anchors.margins: 3
                                                    visible: root.hasNodeSel && String(root.selNode.typeId) === "fx.oscilloscope"
                                                    onPaint: {
                                                        var ctx = getContext("2d")
                                                        ctx.clearRect(0, 0, width, height)
                                                        ctx.strokeStyle = Theme.grid
                                                        ctx.lineWidth = 1
                                                        ctx.beginPath(); ctx.moveTo(0, height / 2); ctx.lineTo(width, height / 2); ctx.stroke()
                                                        var lv = root.hasNodeSel ? app.fxGrid.levelForNode(String(root.selNode.id)) : ({})
                                                        var wave = lv && lv.available === true ? lv.waveform : null
                                                        if (!wave || wave.length === 0) return
                                                        ctx.strokeStyle = Theme.accent
                                                        ctx.lineWidth = 1.4
                                                        ctx.beginPath()
                                                        for (var i = 0; i < wave.length; ++i) {
                                                            var x = wave.length > 1 ? i * width / (wave.length - 1) : 0
                                                            var y = height / 2 - Math.max(-1, Math.min(1, Number(wave[i]))) * (height / 2 - 2)
                                                            if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                                                        }
                                                        ctx.stroke()
                                                    }
                                                    Text {
                                                        anchors.centerIn: parent
                                                        visible: !(root.nodeLevel && root.nodeLevel.waveform && root.nodeLevel.waveform.length > 0)
                                                        text: "Sin waveform real (requiere reproduccion/motor)"
                                                        color: Theme.textSecondary
                                                        font.family: Theme.fontFamily
                                                        font.pixelSize: 9
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }

                                // ---- Conexion seleccionada ----
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    visible: root.hasConnSel
                                    spacing: 4
                                    MiniLabel { text: "CONEXION" }
                                    Rectangle {
                                        Layout.fillWidth: true
                                        implicitHeight: connCol.implicitHeight + 14
                                        radius: Theme.radiusCard
                                        color: Theme.panel
                                        border.color: Theme.line
                                        border.width: 1
                                        ColumnLayout {
                                            id: connCol
                                            anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
                                            anchors.margins: 8
                                            spacing: 4
                                            Text {
                                                Layout.fillWidth: true
                                                text: root.hasConnSel
                                                      ? (String(root.selConn.source) + ":" + String(root.selConn.fromPort || "out") +
                                                         " -> " + String(root.selConn.target) + ":" + String(root.selConn.toPort || "in"))
                                                      : ""
                                                color: Theme.text
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeCaption
                                                elide: Text.ElideRight
                                            }
                                            Text {
                                                Layout.fillWidth: true
                                                text: root.hasConnSel
                                                      ? ("senal " + String(root.selConn.signalType || root.selConn.type || "") +
                                                         (root.selConn.feedback === true ? "  ·  feedback x" + root.fmtNum(root.selConn.feedbackGain, 2) : "") +
                                                         (Number(root.selConn.delaySamples || 0) > 0 ? "  ·  PDC " + Number(root.selConn.delaySamples) : ""))
                                                      : ""
                                                color: Theme.textSecondary
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeMicro
                                                elide: Text.ElideRight
                                            }
                                            DButton {
                                                text: "Desconectar"
                                                compact: true
                                                variant: "ghost"
                                                onClicked: {
                                                    root.notify("desconectar fxgrid")
                                                    app.fxGrid.disconnectConnection(String(root.selConn.id))
                                                }
                                            }
                                        }
                                    }
                                }

                                // ---- Macros reales ----
                                Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }
                                RowLayout {
                                    Layout.fillWidth: true
                                    MiniLabel { text: "MACROS" }
                                    Item { Layout.fillWidth: true }
                                    Text {
                                        text: app.fxGrid.macros.length + " / 32"
                                        color: Theme.textSecondary
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeMicro
                                        font.features: ({ "tnum": 1 })
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    GraphField {
                                        id: macroNameField
                                        Layout.fillWidth: true
                                        placeholderText: "Nombre macro"
                                        accessibleName: "Nombre de nuevo macro"
                                        text: root.newMacroName
                                        onTextChanged: root.newMacroName = text
                                    }
                                    DButton {
                                        text: "Crear macro"
                                        compact: true
                                        onClicked: {
                                            root.notify("crear macro fxgrid")
                                            app.fxGrid.createMacro(macroNameField.text.trim())
                                            macroNameField.text = ""
                                        }
                                    }
                                }
                                Text {
                                    Layout.fillWidth: true
                                    visible: app.fxGrid.macros.length === 0
                                    text: "Sin macros. Crea un macro, seleccionalo y usa -> Macro en un parametro del nodo."
                                    color: Theme.textSecondary
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeMicro
                                    wrapMode: Text.WordWrap
                                }
                                Repeater {
                                    model: app.fxGrid.macros
                                    delegate: Rectangle {
                                        id: macroDelegate
                                        Layout.fillWidth: true
                                        implicitHeight: macroCol.implicitHeight + 12
                                        radius: Theme.radiusControl
                                        color: root.selectedMacroId === String(modelData.id) ? Theme.accentMuted : Theme.panel
                                        border.color: root.selectedMacroId === String(modelData.id) ? Theme.accent : Theme.line
                                        border.width: 1
                                        property var mdata: modelData
                                        property var autoLane: {
                                            var dep = app.fxGrid.automationLanes
                                            return app.fxGrid.automationForMacro(String(mdata.id))
                                        }
                                        ColumnLayout {
                                            id: macroCol
                                            anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
                                            anchors.margins: 6
                                            spacing: 2
                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 4
                                                Text {
                                                    Layout.fillWidth: true
                                                    text: String(macroDelegate.mdata.name || macroDelegate.mdata.id)
                                                    color: Theme.text
                                                    font.family: Theme.fontFamily
                                                    font.pixelSize: Theme.fontSizeCaption
                                                    font.weight: Font.Medium
                                                    elide: Text.ElideRight
                                                }
                                                Text {
                                                    visible: macroDelegate.autoLane !== undefined && macroDelegate.autoLane.key !== undefined
                                                    text: "AUTO " + (macroDelegate.autoLane !== undefined && macroDelegate.autoLane.pointCount !== undefined ? String(macroDelegate.autoLane.pointCount) + " pts" : "")
                                                    color: Theme.accent
                                                    font.family: Theme.fontFamily
                                                    font.pixelSize: 8
                                                    font.weight: Font.DemiBold
                                                }
                                                Text {
                                                    text: root.fmtNum(macroDelegate.mdata.value, 2)
                                                    color: Theme.accent
                                                    font.family: Theme.fontFamily
                                                    font.pixelSize: Theme.fontSizeMicro
                                                    font.features: ({ "tnum": 1 })
                                                }
                                                DButton {
                                                    text: root.selectedMacroId === String(macroDelegate.mdata.id) ? "Mapeando" : "Mapear"
                                                    compact: true
                                                    variant: root.selectedMacroId === String(macroDelegate.mdata.id) ? "toggle" : "ghost"
                                                    onClicked: root.selectMacro(String(macroDelegate.mdata.id))
                                                }
                                            }
                                            Slider {
                                                id: macroSlider
                                                Layout.fillWidth: true
                                                from: Number(macroDelegate.mdata.minValue || 0)
                                                to: Number(macroDelegate.mdata.maxValue || 1)
                                                stepSize: 0.001
                                                value: Number(macroDelegate.mdata.value || 0)
                                                onMoved: {
                                                    root.notify("macro fxgrid")
                                                    app.fxGrid.setMacro(String(macroDelegate.mdata.id), value)
                                                }
                                                background: Rectangle {
                                                    x: macroSlider.leftPadding
                                                    y: macroSlider.topPadding + macroSlider.availableHeight / 2 - height / 2
                                                    width: macroSlider.availableWidth
                                                    height: 4; radius: 2; color: Theme.bg0
                                                    Rectangle {
                                                        width: macroSlider.visualPosition * parent.width
                                                        height: parent.height; radius: 2; color: Theme.accent
                                                    }
                                                }
                                                handle: Rectangle {
                                                    x: macroSlider.leftPadding + macroSlider.visualPosition * (macroSlider.availableWidth - width)
                                                    y: macroSlider.topPadding + macroSlider.availableHeight / 2 - height / 2
                                                    width: 12; height: 12; radius: 6
                                                    color: macroSlider.pressed ? Theme.accentHover : Theme.accent
                                                    border.color: Theme.bg0; border.width: 1
                                                }
                                            }
                                        }
                                    }
                                }
                                Item { Layout.preferredHeight: 8 }
                            }
                        }
                    }
                }
            }
        }
    }
}
