import QtQuick
import QtQuick.Controls
import Dawai.Studio

// DAWAI Design Preview — entorno de prototipado visual de Fase 2A (DEMO).
// Shell modular con barra dev de prototipo, barra superior de transporte,
// navegador izquierdo, area central de editores, panel inferior contextual,
// panel derecho (Inspector / AI Producer / Actividad / Trabajos / Historial /
// Masterizacion), workspaces y barra de estado. Datos DEMO + fixture real;
// sin audio, sin Dispatcher, sin MCP/LLM. No es una vista definitiva.
ApplicationWindow {
    id: window
    objectName: "designPreviewWindow"
    visible: true
    width: 1280
    height: 720
    minimumWidth: 1180
    minimumHeight: 640
    title: "DAWAI Design Preview — Fase 2A · " + PTheme.variantLabel
    color: PTheme.bg0

    // ---------------------------------------------------- configuracion CLI
    property string variant: "A1"
    property var cliConfig: ({})

    // ---------------------------------------------------- estado workspace
    property string workspace: "production"
    property string centerEditor: "arrangement"
    property string bottomMode: "clip"
    property string rightMode: "inspectorTrack"
    property bool leftVisible: true
    property bool bottomVisible: true
    property bool rightVisible: true
    property bool bottomMaximized: false
    property bool rightMaximized: false
    property real leftWidth: 214
    property real bottomHeight: 170
    property real rightWidth: 244
    property bool workspaceDirty: false
    property bool applyingWorkspace: false
    property bool devBarVisible: true
    property bool helpOpen: false

    // ---------------------------------------------------- estado DEMO
    property bool playing: false
    property bool paused: false
    property bool recording: false
    property real playheadBar: 7.5
    property int snapIndex: 4
    property int quantizeIndex: 4
    property int historyStep: 2
    property int selectedTrackIndex: 4
    property string selectedClipId: "Melodia:0"
    property string selectedChannelId: "Melodia"
    property int selectedRackRow: 0
    property var muteMap: ({})
    property var soloMap: ({})
    property string arrangementTool: "select"
    property string automationTool: "select"
    property string pianoRollTool: "select"

    readonly property var tracks: preview.tracks
    readonly property var stats: preview.stats
    readonly property var workspaceIds: ["production", "composition", "sound", "mixing", "ai", "mastering", "custom"]
    readonly property var editorKeys: ["arrangement", "pianoRoll", "rack", "mixer", "devices", "automation", "aiProducer"]
    readonly property var editorLabels: ["Arrangement", "Piano Roll", "Channel Rack", "Mixer", "Device Rack", "Automatización", "AI Producer"]
    readonly property var editorIcons: ["layers", "piano", "layout-grid", "sliders-horizontal", "cpu", "audio-lines", "brain"]
    readonly property var bottomKeys: ["none", "pianoRoll", "devices", "instruments", "effects", "mixer", "clip", "automation"]
    readonly property var rightKeys: ["none", "inspectorTrack", "inspectorClip", "aiProducer", "activity", "jobs", "history", "mastering"]
    readonly property var variantKeys: ["A1", "A2", "A3"]
    readonly property string variantOptions: "A1 Modular Dark|A2 Modular Creative|A3 Modular Minimal"
    readonly property var masterChannel: {
        var chs = preview.mixerChannels || []
        for (var i = 0; i < chs.length; ++i) if (chs[i].id === "master") return chs[i]
        return null
    }
    readonly property var selectedClipInfo: clipById(selectedClipId) || ({})
    readonly property var selectedTrackInfo: (selectedTrackIndex >= 0 && selectedTrackIndex < tracks.length) ? tracks[selectedTrackIndex] : ({})
    readonly property string positionText: {
        var b = Math.max(1, Math.min(17, Math.floor(playheadBar)))
        var beat = Math.max(1, Math.min(4, Math.floor((playheadBar - Math.floor(playheadBar)) * 4) + 1))
        var barStr = ("000" + b).slice(-3)
        return barStr + "." + beat + ".1"
    }
    readonly property string statusFixtureText: {
        if (preview.fixtureLoaded === true) {
            return "Fixture real " + preview.stats.fixtureFile + " · " + preview.stats.fixtureTracks + " pistas · " +
                   preview.stats.fixtureClips + " clips · " + preview.stats.fixtureNotes + " notas · +2 pistas audio DEMO"
        }
        return "Fixture real no disponible: datos de respaldo DEMO · +2 pistas audio DEMO"
    }
    readonly property string devViewOptions: editorLabels.join("|")
    readonly property string devBottomOptions: "Piano Roll|Dispositivos|Instrumentos|Efectos|Mixer|Clip|Automatización"

    signal demoToastRequested(string message)

    Binding { target: PTheme; property: "variant"; value: window.variant }

    Component.onCompleted: Qt.callLater(window.bootstrap)

    // ---------------------------------------------------- funciones workspace
    function clampSize(v, lo, hi, def) {
        var n = Number(v)
        if (!isFinite(n)) return def
        return Math.max(lo, Math.min(hi, n))
    }
    function workspaceLabel(id) {
        if (id === "production") return "Production"
        if (id === "composition") return "Composition"
        if (id === "sound") return "Sound Design"
        if (id === "mixing") return "Mixing"
        if (id === "ai") return "AI Production"
        if (id === "mastering") return "Mastering"
        if (id === "custom") return "Custom"
        return id
    }
    function workspaceShort(id) {
        if (id === "sound") return "Sound Design"
        if (id === "ai") return "AI Production"
        return workspaceLabel(id)
    }
    function defaultLayoutFor(id) {
        var W = Math.max(1180, window.width)
        var H = Math.max(640, window.height)
        var leftW = Math.round(Math.max(212, Math.min(300, W * 0.135)))
        var rightW = Math.round(Math.max(244, Math.min(320, W * 0.145)))
        var prodBottom = Math.round(Math.max(170, Math.min(240, H * 0.225)))
        var compBottom = Math.round(Math.max(160, Math.min(205, H * 0.19)))
        var soundBottom = Math.round(Math.max(148, Math.min(185, H * 0.17)))
        var masterBottom = Math.round(Math.max(132, Math.min(160, H * 0.15)))
        if (id === "composition") {
            return { leftVisible: true, bottomVisible: true, rightVisible: true, leftWidth: leftW, rightWidth: rightW, bottomHeight: compBottom,
                     centerEditor: "pianoRoll", bottomMode: "instruments", rightMode: "inspectorClip" }
        }
        if (id === "sound") {
            return { leftVisible: true, bottomVisible: true, rightVisible: true, leftWidth: leftW, rightWidth: rightW, bottomHeight: soundBottom,
                     centerEditor: "devices", bottomMode: "pianoRoll", rightMode: "inspectorTrack" }
        }
        if (id === "mixing") {
            return { leftVisible: false, bottomVisible: false, rightVisible: true, leftWidth: leftW, rightWidth: rightW, bottomHeight: prodBottom,
                     centerEditor: "mixer", bottomMode: "mixer", rightMode: "inspectorTrack" }
        }
        if (id === "ai") {
            return { leftVisible: false, bottomVisible: false, rightVisible: false, leftWidth: leftW, rightWidth: rightW, bottomHeight: prodBottom,
                     centerEditor: "aiProducer", bottomMode: "clip", rightMode: "activity" }
        }
        if (id === "mastering") {
            return { leftVisible: false, bottomVisible: true, rightVisible: true, leftWidth: leftW, rightWidth: rightW, bottomHeight: masterBottom,
                     centerEditor: "devices", bottomMode: "automation", rightMode: "mastering" }
        }
        if (id === "custom") {
            return { leftVisible: true, bottomVisible: true, rightVisible: true, leftWidth: leftW, rightWidth: rightW, bottomHeight: prodBottom,
                     centerEditor: "arrangement", bottomMode: "clip", rightMode: "inspectorTrack" }
        }
        return { leftVisible: true, bottomVisible: true, rightVisible: true, leftWidth: leftW, rightWidth: rightW, bottomHeight: prodBottom,
                 centerEditor: "arrangement", bottomMode: "clip", rightMode: "inspectorTrack" }
    }
    function applyWorkspace(id, useSaved) {
        if (workspaceIds.indexOf(id) < 0) id = "production"
        applyingWorkspace = true
        var layout = null
        if (useSaved) {
            var raw = preview.loadValue("workspace." + id, "")
            if (raw !== undefined && raw !== null && String(raw).length > 2) {
                try {
                    var parsed = JSON.parse(String(raw))
                    if (parsed && typeof parsed === "object") layout = parsed
                } catch (e) { layout = null }
            }
        }
        if (!layout) layout = defaultLayoutFor(id)
        workspace = id
        centerEditor = editorKeys.indexOf(layout.centerEditor) >= 0 ? layout.centerEditor : "arrangement"
        bottomMode = bottomKeys.indexOf(layout.bottomMode) >= 0 ? layout.bottomMode : "clip"
        rightMode = rightKeys.indexOf(layout.rightMode) >= 0 ? layout.rightMode : "inspectorTrack"
        leftVisible = layout.leftVisible !== false
        bottomVisible = layout.bottomVisible !== false
        rightVisible = layout.rightVisible !== false
        bottomMaximized = false
        rightMaximized = false
        leftWidth = clampSize(layout.leftWidth, 188, Math.min(400, Math.max(210, window.width * 0.34)), 214)
        rightWidth = clampSize(layout.rightWidth, 224, Math.min(460, Math.max(240, window.width * 0.38)), 250)
        bottomHeight = clampSize(layout.bottomHeight, 130, Math.max(150, Math.min(380, window.height * 0.48)), 170)
        workspaceDirty = false
        preview.saveValue("lastWorkspace", id)
        applyingWorkspace = false
    }
    function bootstrap() {
        if (cliConfig && Object.keys(cliConfig).length > 0) return
        var lw = String(preview.loadValue("lastWorkspace", "production"))
        if (workspaceIds.indexOf(lw) < 0) lw = "production"
        var lv = String(preview.loadValue("lastVariant", "A1"))
        if (variantKeys.indexOf(lv) < 0) lv = "A1"
        variant = lv
        applyWorkspace(lw, true)
    }
    function applyCliConfig(cfg) {
        if (!cfg) return
        if (cfg.variant !== undefined && variantKeys.indexOf(String(cfg.variant)) >= 0) variant = String(cfg.variant)
        var ws = cfg.workspace !== undefined ? String(cfg.workspace) : "production"
        applyWorkspace(ws, false)
        applyingWorkspace = true
        if (cfg.view !== undefined && String(cfg.view).length > 0) {
            var v = String(cfg.view)
            if (v === "ai") {
                centerEditor = "aiProducer"
            } else if (editorKeys.indexOf(v) >= 0) {
                centerEditor = v
            }
        }
        if (cfg.bottom !== undefined) {
            var b = String(cfg.bottom)
            if (b === "none") bottomVisible = false
            else if (bottomKeys.indexOf(b) >= 0) { bottomMode = b; bottomVisible = true }
        }
        if (cfg.right !== undefined) {
            var r = String(cfg.right)
            if (r === "none") rightVisible = false
            else if (rightKeys.indexOf(r) >= 0) { rightMode = r; rightVisible = true }
        }
        workspaceDirty = false
        applyingWorkspace = false
        preview.saveValue("lastWorkspace", workspace)
        preview.saveValue("lastVariant", variant)
    }
    function markDirty() {
        if (!applyingWorkspace) workspaceDirty = true
    }
    function currentLayout() {
        return {
            leftVisible: leftVisible,
            bottomVisible: bottomVisible,
            rightVisible: rightVisible,
            leftWidth: Math.round(leftWidth),
            bottomHeight: Math.round(bottomHeight),
            rightWidth: Math.round(rightWidth),
            centerEditor: centerEditor,
            bottomMode: bottomMode,
            rightMode: rightMode
        }
    }
    function saveWorkspace() {
        preview.saveValue("workspace." + workspace, JSON.stringify(currentLayout()))
        preview.saveValue("lastWorkspace", workspace)
        preview.saveValue("lastVariant", variant)
        workspaceDirty = false
        demoToast("Workspace «" + workspaceShort(workspace) + "» guardado en preferencias locales")
    }
    function resetWorkspace() {
        preview.saveValue("workspace." + workspace, "")
        applyWorkspace(workspace, false)
        demoToast("Workspace «" + workspaceShort(workspace) + "» restablecido por defecto")
    }
    function switchWorkspace(id) {
        applyWorkspace(id, true)
    }
    function setVariant(v) {
        if (variantKeys.indexOf(v) >= 0) {
            variant = v
            preview.saveValue("lastVariant", variant)
        }
    }
    function setCenterEditor(key) {
        if (editorKeys.indexOf(key) < 0) return
        if (centerEditor === key && !bottomMaximized) return
        centerEditor = key
        bottomMaximized = false
        markDirty()
    }
    function setBottomMode(mode) {
        if (bottomKeys.indexOf(mode) < 0) return
        if (bottomMode === mode) return
        bottomMode = mode
        markDirty()
    }
    function setRightMode(mode, dirty) {
        if (rightKeys.indexOf(mode) < 0) return
        if (rightMode === mode) return
        rightMode = mode
        rightVisible = mode !== "none"
        rightMaximized = false
        if (dirty === true) markDirty()
    }
    function setLeftVisible(visible) {
        leftVisible = visible
        markDirty()
    }
    function setBottomVisible(visible) {
        bottomVisible = visible
        if (!visible) bottomMaximized = false
        markDirty()
    }
    function setRightVisible(visible) {
        rightVisible = visible
        if (!visible) rightMaximized = false
        markDirty()
    }
    function toggleBottomMaximized() {
        bottomMaximized = !bottomMaximized
        markDirty()
    }
    function toggleRightMaximized() {
        rightMaximized = !rightMaximized
        if (rightMaximized) rightVisible = true
        markDirty()
    }
    function demoToast(message) {
        toast.show(String(message))
    }

    // ---------------------------------------------------- funciones de datos
    function clipById(id) {
        var ts = preview.tracks || []
        for (var t = 0; t < ts.length; ++t) {
            var cs = ts[t].clips || []
            for (var ci = 0; ci < cs.length; ++ci) if (cs[ci].id === id) return cs[ci]
        }
        return null
    }
    function trackIndexById(id) {
        var ts = preview.tracks || []
        for (var i = 0; i < ts.length; ++i) if (ts[i].id === id) return i
        return -1
    }
    function selectTrack(index, trackId) {
        if (index >= 0 && index < tracks.length) {
            selectedTrackIndex = index
            if (trackId !== undefined && trackId.length > 0) selectedChannelId = trackId
            else selectedChannelId = tracks[index].id
        }
    }
    function toggleMute(trackId) {
        var next = {}
        for (var k in muteMap) next[k] = muteMap[k]
        next[trackId] = !(muteMap[trackId] === true)
        muteMap = next
    }
    function toggleSolo(trackId) {
        var next = {}
        for (var k in soloMap) next[k] = soloMap[k]
        next[trackId] = !(soloMap[trackId] === true)
        soloMap = next
    }
    function openDevicesForTrack(trackId) {
        var ti = trackIndexById(trackId)
        if (ti >= 0) {
            selectedTrackIndex = ti
            selectedChannelId = trackId
        }
        bottomMaximized = false
        setCenterEditor("devices")
    }
    function currentTrackNameById(id) {
        var ti = trackIndexById(id)
        return ti >= 0 ? tracks[ti].name : id
    }

    onCliConfigChanged: {
        if (cliConfig && Object.keys(cliConfig).length > 0) applyCliConfig(cliConfig)
    }
    onHelpOpenChanged: {
        if (!helpPopup) return
        if (helpOpen) helpPopup.open()
        else helpPopup.close()
    }

    // ==================================================== BARRA DEV (prototipo)
    Rectangle {
        id: devBar
        visible: window.devBarVisible
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: visible ? 26 : 1
        color: PTheme.bg0
        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }

        Row {
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6
            PBadge { anchors.verticalCenter: parent.verticalCenter; text: "PROTOTIPO 2A"; tone: "accent"; compact: true }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: "DAWAI Design Preview · dev"
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                font.weight: Font.Medium
            }
            Item { width: 2; height: 1 }
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 1; height: 14; color: PTheme.line }
            Item { width: 1; height: 1 }
            PSegmented {
                anchors.verticalCenter: parent.verticalCenter
                compact: true
                options: "A1|A2|A3"
                currentIndex: Math.max(0, window.variantKeys.indexOf(window.variant))
                onSelected: (index) => window.setVariant(window.variantKeys[index])
            }
            Item { width: 1; height: 1 }
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 1; height: 14; color: PTheme.line }
            Item { width: 1; height: 1 }
            PSelect {
                anchors.verticalCenter: parent.verticalCenter
                prefix: "Vista"
                options: window.devViewOptions
                currentIndex: Math.max(0, window.editorKeys.indexOf(window.centerEditor))
                tooltip: "Vista central del prototipo (cambia sin aplicar workspace)"
                accessibleName: "Vista central"
                onOptionSelected: (index) => window.setCenterEditor(window.editorKeys[index])
            }
            Item { width: 1; height: 1 }
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 1; height: 14; color: PTheme.line }
            Item { width: 1; height: 1 }
            PButton {
                anchors.verticalCenter: parent.verticalCenter
                compact: true
                variant: "ghost"
                iconName: "save"
                text: "Guardar workspace"
                tooltip: "Guardar layout actual en QSettings (Ctrl+Alt+S)"
                onClicked: window.saveWorkspace()
            }
            PButton {
                anchors.verticalCenter: parent.verticalCenter
                compact: true
                variant: "ghost"
                iconName: "rotate-ccw"
                text: "Restablecer"
                tooltip: "Restablecer el workspace actual a los valores por defecto (Ctrl+Alt+R)"
                onClicked: window.resetWorkspace()
            }
        }
        Row {
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: (window.workspaceDirty ? "Cambios sin guardar · " : "") + "Preferencias en QSettings · F1 ayuda · F2 ocultar barra"
                color: window.workspaceDirty ? PTheme.accent : PTheme.text3
                font.family: PTheme.fontFamily
                font.pixelSize: 9
            }
        }
    }

    // ============================================================ TOP BAR
    PTopBar {
        id: topBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: devBar.bottom
        anchors.topMargin: 0
        projectName: (window.stats && window.stats.fixtureLoaded === true) ? window.stats.projectName : "Demo Fase 2"
        projectTag: window.workspaceDirty ? "Cambios sin guardar" : "Prototipo 2A"
        workspace: window.workspace
        playing: window.playing
        paused: window.paused
        recording: window.recording
        bpm: (window.stats && window.stats.tempo) ? window.stats.tempo : 128.0
        positionText: window.positionText
        snapIndex: window.snapIndex
        quantizeIndex: window.quantizeIndex
        masterLevelDb: window.masterChannel ? window.masterChannel.meterDb : -6.0
        masterHoldDb: window.masterChannel ? window.masterChannel.holdDb : -3.0
        leftVisible: window.leftVisible
        bottomVisible: window.bottomVisible
        rightVisible: window.rightVisible
        workspaceDirty: window.workspaceDirty
        historyStep: window.historyStep
        onPlayClicked: {
            window.playing = true; window.paused = false; window.recording = false
            window.demoToast("Reproducir — DEMO sin audio (transporte real en Fase 3)")
        }
        onPauseClicked: {
            window.playing = false; window.paused = true
            window.demoToast("Pausa — DEMO (sin audio)")
        }
        onStopClicked: {
            window.playing = false; window.paused = false; window.recording = false
        }
        onRecordClicked: {
            window.recording = !window.recording
            window.demoToast(window.recording ? "Grabar — DEMO sin audio ni entrada real" : "Grabación detenida (DEMO)")
        }
        onUndoClicked: {
            if (window.historyStep > 0) window.historyStep = window.historyStep - 1
            window.demoToast("Deshacer — DEMO visual (sin cambios reales en el proyecto)")
        }
        onRedoClicked: {
            if (window.historyStep < 4) window.historyStep = window.historyStep + 1
            window.demoToast("Rehacer — DEMO visual (sin cambios reales en el proyecto)")
        }
        onToggleLeft: window.setLeftVisible(!window.leftVisible)
        onToggleBottom: window.setBottomVisible(!window.bottomVisible)
        onToggleRight: window.setRightVisible(!window.rightVisible)
        onWorkspaceSelected: (index) => window.switchWorkspace(window.workspaceIds[index])
        onSnapSelected: (index) => window.snapIndex = index
        onQuantizeSelected: (index) => window.quantizeIndex = index
        onMenuChosen: (action) => {
            if (action === "saveWorkspace") window.saveWorkspace()
            else if (action === "resetWorkspace") window.resetWorkspace()
            else if (action === "help") window.helpOpen = true
            else if (action === "undo") { if (window.historyStep > 0) window.historyStep -= 1; window.demoToast("Deshacer — DEMO visual sin cambios reales") }
            else if (action === "redo") { if (window.historyStep < 4) window.historyStep += 1; window.demoToast("Rehacer — DEMO visual sin cambios reales") }
            else if (action === "new") window.demoToast("Nuevo proyecto — acción DEMO (no se crea ningún archivo)")
            else if (action === "open") window.demoToast("Abrir proyecto — acción DEMO (no se lee ningún archivo)")
            else if (action === "save") window.demoToast("Guardar proyecto — acción DEMO (el proyecto no se modifica)")
        }
    }

    // ============================================================ CONTENT
    Item {
        id: contentArea
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: topBar.bottom
        anchors.bottom: statusBar.top
        clip: true

        // ---------------------------------------------- Navegador (izquierda)
        Item {
            id: leftHost
            visible: width > 0
            x: 0
            y: 0
            width: window.leftVisible && !window.rightMaximized ? window.leftWidth : 0
            height: parent.height
            clip: true
            PBrowserPanel {
                anchors.fill: parent
                onNotify: (message) => window.demoToast(message)
                onCloseRequested: window.setLeftVisible(false)
            }
        }
        Item {
            id: leftSplitter
            visible: leftHost.visible
            x: leftHost.width
            y: 0
            width: 4
            height: parent.height
            z: 20
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                width: 1
                color: leftDrag.pressed ? PTheme.accent : (leftDrag.containsMouse ? PTheme.lineStrong : PTheme.line)
            }
            MouseArea {
                id: leftDrag
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.SplitHCursor
                property real startX: 0
                property real startW: 0
                property bool dragging: false
                onPressed: (mouse) => {
                    startX = mapToItem(contentArea, mouse.x, mouse.y).x
                    startW = window.leftWidth
                    dragging = true
                }
                onPositionChanged: (mouse) => {
                    if (!dragging) return
                    var gx = mapToItem(contentArea, mouse.x, mouse.y).x
                    window.leftWidth = Math.max(188, Math.min(Math.min(400, contentArea.width * 0.32), startW + (gx - startX)))
                    window.markDirty()
                }
                onReleased: dragging = false
                onCanceled: dragging = false
            }
        }

        // ---------------------------------------------- Panel derecho
        Item {
            id: rightHost
            visible: width > 99
            x: window.rightMaximized ? 0 : (parent.width - width)
            y: 0
            width: window.rightVisible ? (window.rightMaximized ? contentArea.width : Math.min(window.rightWidth, contentArea.width)) : 0
            height: parent.height
            clip: true
            RightPanel {
                anchors.fill: parent
                mode: window.rightMode
                maximized: window.rightMaximized
                tracks: window.tracks
                selectedTrackIndex: window.selectedTrackIndex
                selectedClipId: window.selectedClipId
                muted: window.muteMap
                soloed: window.soloMap
                onNotify: (message) => window.demoToast(message)
                onModeRequested: (mode) => window.setRightMode(mode, true)
                onMaximizeRequested: window.toggleRightMaximized()
                onCloseRequested: window.setRightVisible(false)
                onOpenDevicesRequested: {
                    window.bottomMaximized = false
                    window.setCenterEditor("devices")
                }
                onOpenPianoRollRequested: window.setCenterEditor("pianoRoll")
                onOpenAiCenterRequested: window.setCenterEditor("aiProducer")
                onOpenMasterChainRequested: window.switchWorkspace("mastering")
                onInspectClipRequested: window.setRightMode("inspectorClip", true)
                onMuteToggled: (trackId) => window.toggleMute(trackId)
                onSoloToggled: (trackId) => window.toggleSolo(trackId)
            }
        }
        Item {
            id: rightSplitter
            visible: rightHost.visible && !window.rightMaximized
            x: rightHost.x - 4
            y: 0
            width: 4
            height: parent.height
            z: 20
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                width: 1
                color: rightDrag.pressed ? PTheme.accent : (rightDrag.containsMouse ? PTheme.lineStrong : PTheme.line)
            }
            MouseArea {
                id: rightDrag
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.SplitHCursor
                property real startX: 0
                property real startW: 0
                property bool dragging: false
                onPressed: (mouse) => {
                    startX = mapToItem(contentArea, mouse.x, mouse.y).x
                    startW = window.rightWidth
                    dragging = true
                }
                onPositionChanged: (mouse) => {
                    if (!dragging) return
                    var gx = mapToItem(contentArea, mouse.x, mouse.y).x
                    window.rightWidth = Math.max(224, Math.min(Math.min(460, contentArea.width * 0.38), startW - (gx - startX)))
                    window.markDirty()
                }
                onReleased: dragging = false
                onCanceled: dragging = false
            }
        }

        // ---------------------------------------------- Centro + panel inferior
        Item {
            id: centerShell
            visible: !window.rightMaximized && width > 0
            x: leftHost.visible ? leftHost.width + 4 : 0
            y: 0
            width: window.rightMaximized ? 0 : (rightHost.visible ? rightHost.x - 4 - x : contentArea.width - x)
            height: parent.height

            // Pestanas de editores centrales
            Rectangle {
                id: editorTabsBar
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                height: 28
                color: PTheme.bg1
                Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.line }
                Row {
                    x: 4
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 1
                    Repeater {
                        model: window.editorKeys.length
                        delegate: PButton {
                            compact: true
                            variant: "ghost"
                            iconName: window.editorIcons[index]
                            text: window.editorLabels[index]
                            selected: window.centerEditor === window.editorKeys[index]
                            tooltip: "Abrir " + window.editorLabels[index] + (window.editorLabels[index] === "AI Producer" ? " (centro de control IA)" : "")
                            onClicked: window.setCenterEditor(window.editorKeys[index])
                        }
                    }
                }
            }

            Item {
                id: centerBody
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: editorTabsBar.bottom
                anchors.bottom: parent.bottom
                clip: true

                // ------------------------------------ Vista central
                Item {
                    id: topViewHost
                    x: 0
                    y: 0
                    width: parent.width
                    height: !window.bottomVisible ? parent.height : (window.bottomMaximized ? 0 : Math.max(0, parent.height - window.bottomHeight - 4))
                    visible: height > 0
                    clip: true

                    ArrangementView {
                        anchors.fill: parent
                        visible: window.centerEditor === "arrangement"
                        tracks: window.tracks
                        regions: preview.regions
                        markers: preview.markers
                        muted: window.muteMap
                        soloed: window.soloMap
                        selectedTrackIndex: window.selectedTrackIndex
                        selectedClipId: window.selectedClipId
                        playhead: window.playheadBar
                        tool: window.arrangementTool
                        onTrackSelected: (index, trackId) => window.selectTrack(index, trackId)
                        onClipSelected: (clipId, trackIndex) => {
                            window.selectedClipId = clipId
                            if (trackIndex >= 0 && trackIndex < window.tracks.length) window.selectTrack(trackIndex, window.tracks[trackIndex].id)
                        }
                        onClipActivated: (clip, trackIndex) => {
                            window.selectedClipId = clip.id
                            if (trackIndex >= 0 && trackIndex < window.tracks.length) window.selectTrack(trackIndex, window.tracks[trackIndex].id)
                            if (clip && clip.kind === "midi") {
                                window.setCenterEditor("pianoRoll")
                                window.demoToast("Clip MIDI abierto en Piano Roll (DEMO)")
                            } else {
                                if (!window.bottomVisible) window.setBottomVisible(true)
                                window.bottomMaximized = false
                                window.setBottomMode("clip")
                                window.demoToast("Clip de audio DEMO abierto en el editor de clips")
                            }
                        }
                        onSeekRequested: (bar) => window.playheadBar = bar
                        onToolSelected: (tool) => {
                            window.arrangementTool = tool
                            if (tool !== "select") window.demoToast("Herramienta «" + tool + "» — DEMO sin edición real")
                        }
                        onMuteToggled: (trackId) => window.toggleMute(trackId)
                        onSoloToggled: (trackId) => window.toggleSolo(trackId)
                        onNotify: (message) => window.demoToast(message)
                    }

                    PianoRollView {
                        anchors.fill: parent
                        visible: window.centerEditor === "pianoRoll"
                        noteData: preview.pianoRoll
                        snapIndex: window.snapIndex
                        tool: window.pianoRollTool
                        onToolSelected: (tool) => window.pianoRollTool = tool
                        onSnapSelected: (index) => window.snapIndex = index
                        onNotify: (message) => window.demoToast(message)
                    }

                    ChannelRackView {
                        anchors.fill: parent
                        visible: window.centerEditor === "rack"
                        rows: preview.rackRows
                        muted: window.muteMap
                        soloed: window.soloMap
                        selectedRow: window.selectedRackRow
                        onChannelActivated: (trackId) => window.openDevicesForTrack(trackId)
                        onMuteToggled: (trackId) => window.toggleMute(trackId)
                        onSoloToggled: (trackId) => window.toggleSolo(trackId)
                        onNotify: (message) => window.demoToast(message)
                    }

                    MixerView {
                        anchors.fill: parent
                        visible: window.centerEditor === "mixer"
                        channels: preview.mixerChannels
                        muted: window.muteMap
                        soloed: window.soloMap
                        selectedChannelId: window.selectedChannelId
                        onChannelSelected: (channelId) => {
                            window.selectedChannelId = channelId
                            var ti = window.trackIndexById(channelId)
                            if (ti >= 0) window.selectedTrackIndex = ti
                        }
                        onChannelActivated: (channelId) => {
                            var ti = window.trackIndexById(channelId)
                            if (ti >= 0) {
                                window.selectedTrackIndex = ti
                                window.selectedChannelId = channelId
                                window.setCenterEditor("devices")
                            } else {
                                window.demoToast("Bus/Master sin editor de dispositivos en el prototipo (DEMO)")
                            }
                        }
                        onMuteToggled: (channelId) => window.toggleMute(channelId)
                        onSoloToggled: (channelId) => window.toggleSolo(channelId)
                        onNotify: (message) => window.demoToast(message)
                    }

                    DeviceRackView {
                        anchors.fill: parent
                        visible: window.centerEditor === "devices"
                        tracks: window.tracks
                        selectedTrackIndex: window.selectedTrackIndex
                        masterMode: window.workspace === "mastering" && window.centerEditor === "devices"
                        onTrackSelected: (index) => window.selectTrack(index, window.tracks[index] ? window.tracks[index].id : "")
                        onNotify: (message) => window.demoToast(message)
                    }

                    AutomationView {
                        anchors.fill: parent
                        visible: window.centerEditor === "automation"
                        playhead: window.playheadBar
                        tool: window.automationTool
                        onToolSelected: (tool) => window.automationTool = tool
                        onSeekRequested: (bar) => window.playheadBar = bar
                        onNotify: (message) => window.demoToast(message)
                    }

                    AiProducerView {
                        anchors.fill: parent
                        visible: window.centerEditor === "aiProducer"
                        onNotify: (message) => window.demoToast(message)
                    }
                }

                // ------------------------------------ divisor vertical
                Item {
                    id: bottomSplitter
                    visible: window.bottomVisible && !window.bottomMaximized
                    x: 0
                    y: topViewHost.height
                    width: parent.width
                    height: 4
                    z: 20
                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.right: parent.right
                        height: 1
                        color: bottomDrag.pressed ? PTheme.accent : (bottomDrag.containsMouse ? PTheme.lineStrong : PTheme.line)
                    }
                    MouseArea {
                        id: bottomDrag
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.SplitVCursor
                        property real startY: 0
                        property real startH: 0
                        property bool dragging: false
                        onPressed: (mouse) => {
                            startY = mapToItem(centerBody, mouse.x, mouse.y).y
                            startH = window.bottomHeight
                            dragging = true
                        }
                        onPositionChanged: (mouse) => {
                            if (!dragging) return
                            var gy = mapToItem(centerBody, mouse.x, mouse.y).y
                            var maxH = Math.max(150, centerBody.height - 260)
                            window.bottomHeight = Math.max(130, Math.min(maxH, startH - (gy - startY)))
                            window.markDirty()
                        }
                        onReleased: dragging = false
                        onCanceled: dragging = false
                    }
                }

                // ------------------------------------ Panel inferior contextual
                Item {
                    id: bottomHost
                    visible: window.bottomVisible
                    x: 0
                    y: window.bottomMaximized ? 0 : topViewHost.height + 4
                    width: parent.width
                    height: window.bottomVisible ? (window.bottomMaximized ? parent.height : Math.min(window.bottomHeight, parent.height)) : 0
                    clip: true

                    Rectangle {
                        id: bottomHeader
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        height: 26
                        color: PTheme.header
                        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.line }
                        SvgIcon { x: 8; anchors.verticalCenter: parent.verticalCenter; name: "panel-bottom"; color: PTheme.text2; width: 12; height: 12 }
                        Text {
                            x: 25
                            anchors.verticalCenter: parent.verticalCenter
                            text: "Panel inferior"
                            color: PTheme.text2
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            font.weight: Font.DemiBold
                        }
                        PSelect {
                            anchors.left: parent.left
                            anchors.leftMargin: 102
                            anchors.verticalCenter: parent.verticalCenter
                            prefix: ""
                            options: window.devBottomOptions
                            openUpward: true
                            currentIndex: Math.max(0, window.bottomKeys.indexOf(window.bottomMode) - 1)
                            tooltip: "Contenido del panel inferior contextual (DEMO)"
                            accessibleName: "Modo del panel inferior"
                            onOptionSelected: (index) => window.setBottomMode(window.bottomKeys[index + 1])
                        }
                        PIconButton {
                            id: bottomMaxBtn
                            anchors.right: bottomCloseBtn.left
                            anchors.rightMargin: 2
                            anchors.verticalCenter: parent.verticalCenter
                            iconName: window.bottomMaximized ? "minimize" : "maximize"
                            buttonSize: 22; iconSize: 12
                            variant: "ghost"
                            selected: window.bottomMaximized
                            tooltip: window.bottomMaximized ? "Restaurar panel inferior" : "Maximizar panel inferior"
                            accessibleName: tooltip
                            onClicked: window.toggleBottomMaximized()
                        }
                        PIconButton {
                            id: bottomCloseBtn
                            anchors.right: parent.right
                            anchors.rightMargin: 3
                            anchors.verticalCenter: parent.verticalCenter
                            iconName: "x"
                            buttonSize: 22; iconSize: 12
                            variant: "ghost"
                            tooltip: "Ocultar panel inferior"
                            accessibleName: "Ocultar panel inferior"
                            onClicked: window.setBottomVisible(false)
                        }
                    }

                    Item {
                        id: bottomContent
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: bottomHeader.bottom
                        anchors.bottom: parent.bottom
                        clip: true

                        PianoRollPanel {
                            anchors.fill: parent
                            visible: window.bottomMode === "pianoRoll"
                            notes: preview.pianoRoll.notes
                            colorSlot: 5
                        }
                        DeviceChainPanel {
                            anchors.fill: parent
                            visible: window.bottomMode === "devices"
                            tracks: window.tracks
                            selectedTrackIndex: window.selectedTrackIndex
                            onNotify: (message) => window.demoToast(message)
                        }
                        InstrumentsPanel {
                            anchors.fill: parent
                            visible: window.bottomMode === "instruments"
                            rows: preview.rackRows
                            selectedRow: window.selectedRackRow
                            onChannelSelected: (index) => {
                                window.selectedRackRow = index
                                var rows = preview.rackRows || []
                                if (index >= 0 && index < rows.length) {
                                    var ti = window.trackIndexById(rows[index].trackId)
                                    if (ti >= 0) window.selectTrack(ti, rows[index].trackId)
                                }
                            }
                        }
                        EffectsPanel {
                            anchors.fill: parent
                            visible: window.bottomMode === "effects"
                            tracks: window.tracks
                            selectedTrackIndex: window.selectedTrackIndex
                            onNotify: (message) => window.demoToast(message)
                            onOpenDevicesRequested: {
                                window.bottomMaximized = false
                                window.setCenterEditor("devices")
                            }
                        }
                        MixerMiniPanel {
                            anchors.fill: parent
                            visible: window.bottomMode === "mixer"
                            channels: preview.mixerChannels
                            muted: window.muteMap
                            soloed: window.soloMap
                            selectedChannelId: window.selectedChannelId
                            onChannelSelected: (channelId) => {
                                window.selectedChannelId = channelId
                                var ti = window.trackIndexById(channelId)
                                if (ti >= 0) window.selectedTrackIndex = ti
                            }
                            onMuteToggled: (channelId) => window.toggleMute(channelId)
                            onSoloToggled: (channelId) => window.toggleSolo(channelId)
                            onNotify: (message) => window.demoToast(message)
                        }
                        ClipEditorPanel {
                            anchors.fill: parent
                            visible: window.bottomMode === "clip"
                            clip: window.selectedClipInfo
                            track: window.selectedTrackInfo
                            onNotify: (message) => window.demoToast(message)
                            onOpenPianoRollRequested: window.setCenterEditor("pianoRoll")
                        }
                        AutomationMiniPanel {
                            anchors.fill: parent
                            visible: window.bottomMode === "automation"
                            points: preview.automationPoints
                            playhead: window.playheadBar
                            lineColor: PTheme.accent
                        }
                    }
                }
            }
        }
    }

    // ============================================================ STATUS BAR
    Rectangle {
        id: statusBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 22
        color: PTheme.header
        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; height: 1; color: PTheme.line }
        PBadge {
            x: 8
            anchors.verticalCenter: parent.verticalCenter
            text: "DEMO"; tone: "accent"; compact: true
        }
        Text {
            anchors.left: parent.left
            anchors.leftMargin: 52
            anchors.right: statusRight.left
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            text: window.statusFixtureText
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            elide: Text.ElideRight
            font.features: ({ "tnum": 1 })
        }
        Text {
            id: statusRight
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            text: "Prototipo Fase 2A · sin audio ni MCP/LLM reales · " + Math.round(window.width) + "×" + Math.round(window.height)
            color: PTheme.text3
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.features: ({ "tnum": 1 })
        }
    }

    // ============================================================ TOAST
    PToast {
        id: toast
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: statusBar.top
        anchors.bottomMargin: 12
        z: 300
    }

    // ============================================================ ATAJOS
    Shortcut { sequence: "F1"; onActivated: window.helpOpen = true }
    Shortcut { sequence: "F2"; onActivated: window.devBarVisible = !window.devBarVisible }
    Shortcut { sequence: "Ctrl+Alt+S"; onActivated: window.saveWorkspace() }
    Shortcut { sequence: "Ctrl+Alt+R"; onActivated: window.resetWorkspace() }
    Shortcut { sequence: "Escape"; enabled: window.helpOpen; onActivated: window.helpOpen = false }

    // ============================================================ AYUDA
    Popup {
        id: helpPopup
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 560
        height: 404
        modal: true
        padding: 0
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onOpened: helpContent.forceActiveFocus()
        onClosed: { if (window.helpOpen) window.helpOpen = false }
        background: Rectangle {
            color: PTheme.bg2
            border.color: PTheme.lineStrong
            border.width: 1
            radius: PTheme.panelRadius
        }
        Overlay.modal: Rectangle { color: "#A6000000" }
        contentItem: Item {
            id: helpContent
            focus: true
            Keys.onEscapePressed: (event) => {
                window.helpOpen = false
                event.accepted = true
            }
            Text { x: 18; y: 14; text: "Guía rápida del prototipo — Fase 2A"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 14; font.weight: Font.DemiBold }
            Text {
                x: 18; y: 38
                width: 524
                text: "Entorno aislado de prototipado con datos DEMO y lectura del fixture real. Sin audio, sin Dispatcher y sin conexión MCP/LLM real."
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: 10
                wrapMode: Text.WordWrap
            }
            Rectangle { x: 18; y: 72; width: 524; height: 1; color: PTheme.lineSoft }
            Text {
                x: 18; y: 82; width: 250
                text: "<b>Atajos y gestos</b><br/>F1 · esta ayuda<br/>F2 · mostrar/ocultar barra dev<br/>Ctrl+Alt+S · guardar workspace<br/>Ctrl+Alt+R · restablecer workspace<br/>Tab / Shift+Tab · foco y controles<br/>Arrastrar divisores · redimensionar paneles<br/>Clic derecho · menús contextuales<br/>Doble clic en clip MIDI · abrir Piano Roll<br/>Clic en la regla · mover el playhead<br/>Doble clic en knob · valor por defecto"
                color: PTheme.text
                font.family: PTheme.fontFamily
                font.pixelSize: 10
                textFormat: Text.RichText
                lineHeight: 1.25
            }
            Text {
                x: 290; y: 82; width: 252
                text: "<b>Variantes y workspaces</b><br/>A1 Modular Dark · base oscura densa<br/>A2 Modular Creative · tintes y color<br/>A3 Modular Minimal · líneas y calma<br/><br/>Production · Composition · Sound Design<br/>Mixing · AI Production · Mastering · Custom<br/><br/>Cambia variante y vista en la barra superior/dev. Los workspaces recuerdan paneles, tamaños y visibilidad; guarda con Ctrl+Alt+S o desde el menú."
                color: PTheme.text
                font.family: PTheme.fontFamily
                font.pixelSize: 10
                textFormat: Text.RichText
                lineHeight: 1.25
            }
            Text {
                x: 18; y: 322; width: 524
                text: "Prototipo visual Fase 2A: no es una vista definitiva del producto. El aprobado de una dirección visual (o fusión) corresponde al usuario antes de la Fase 3."
                color: PTheme.text3
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                wrapMode: Text.WordWrap
            }
            PButton {
                anchors.right: parent.right
                anchors.rightMargin: 18
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 14
                compact: true
                iconName: "x"
                text: "Cerrar"
                onClicked: window.helpOpen = false
            }
        }
    }
}
