import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Prototipo Fase 2A: Device Rack (DEMO). Cadena de dispositivos de la pista
// seleccionada (o cadena Master en el workspace Mastering) con faceplates
// interactivos: sintetizador, pads, EQ, dinamica y efectos temporales.
// Los valores de parametros se guardan solo en memoria del prototipo.
Item {
    id: root
    property var tracks: preview.tracks
    property int selectedTrackIndex: 4
    property bool masterMode: false
    property var paramStore: ({})
    property var chain: []
    property string selectedDeviceId: ""
    property int addCounter: 0
    property int presetIndex: 0
    property real macroBright: 0.55
    property real macroSpace: 0.42
    property real macroMotion: 0.34
    property real macroChar: 0.62

    readonly property int toolbarH: 30
    readonly property int chainH: 82
    readonly property string trackNames: {
        var out = []
        for (var i = 0; i < tracks.length; ++i) out.push(tracks[i].name)
        return out.join("|")
    }
    readonly property var currentTrack: (selectedTrackIndex >= 0 && selectedTrackIndex < tracks.length) ? tracks[selectedTrackIndex] : null
    readonly property int trackColorSlot: currentTrack ? currentTrack.colorSlot : 0
    readonly property real cardW: Math.max(124, Math.min(236,
        (chainStrip.width - 16 - 98 - Math.max(1, chain.length) * 6) / Math.max(1, chain.length)))
    readonly property real paramsAvail: paramsArea.height - devHeader.height - 27
    readonly property bool showAux: paramsAvail >= 400
    readonly property real faceH: showAux ? Math.min(360, Math.max(240, Math.round(paramsAvail * 0.46)))
                                      : Math.max(150, paramsArea.height - devHeader.height - 18)
    readonly property real auxKnobSize: auxH >= 520 ? 54 : (auxH >= 430 ? 46 : (auxH >= 300 ? 38 : 30))
    readonly property real auxH: showAux ? Math.max(190, paramsArea.height - devHeader.height - 9 - 8 - 10 - faceH) : 0

    signal notify(string message)
    signal trackSelected(int index)

    function kindIcon(kind) {
        if (kind === "polySynth") return "piano"
        if (kind === "bassSynth") return "audio-lines"
        if (kind === "drumMachine") return "layout-grid"
        if (kind === "sampler") return "audio-waveform"
        if (kind === "eq" || kind === "masterEq") return "sliders-horizontal"
        if (kind === "comp" || kind === "masterComp") return "activity"
        if (kind === "limiter") return "shield"
        if (kind === "delay") return "timer"
        if (kind === "reverb") return "sparkles"
        return "cpu"
    }
    function kindLabel(kind) {
        if (kind === "polySynth") return "Sintetizador polifónico"
        if (kind === "bassSynth") return "Sintetizador de bajos"
        if (kind === "drumMachine") return "Máquina de ritmos"
        if (kind === "sampler") return "Sampler"
        if (kind === "eq") return "Ecualizador"
        if (kind === "masterEq") return "Ecualizador maestro"
        if (kind === "comp") return "Compresor"
        if (kind === "masterComp") return "Compresor multibanda"
        if (kind === "limiter") return "Limitador true-peak"
        if (kind === "delay") return "Retardo"
        if (kind === "reverb") return "Reverb"
        return "Dispositivo"
    }
    function deviceColor(dev) {
        if (!dev) return PTheme.accent
        var k = dev.kind
        if (k === "polySynth" || k === "bassSynth" || k === "drumMachine" || k === "sampler")
            return PTheme.trackColor(root.trackColorSlot)
        if (k === "eq" || k === "masterEq") return PTheme.green
        if (k === "comp" || k === "masterComp") return PTheme.yellow
        if (k === "limiter") return PTheme.accent
        if (k === "delay") return PTheme.blue
        if (k === "reverb") return PTheme.trackColor(2)
        return PTheme.accent
    }
    function typeLabel(dev) {
        if (!dev) return ""
        if (dev.type === "instrument") return "Instrumento"
        if (dev.type === "master") return "Masterización"
        return "Efecto"
    }
    function deviceSubtitle(dev) {
        if (!dev) return ""
        return typeLabel(dev) + " · " + kindLabel(dev.kind) + " · estado local DEMO"
    }
    function insertsForTrack(trackId) {
        var chs = preview.mixerChannels || []
        for (var i = 0; i < chs.length; ++i) {
            if (chs[i].id === trackId) return chs[i].inserts || []
        }
        return []
    }
    function buildChain() {
        if (masterMode) {
            return [
                { id: "master-eq", name: "EQ maestro", kind: "masterEq", type: "master", bypass: false },
                { id: "master-comp", name: "Compresor multibanda", kind: "masterComp", type: "master", bypass: false },
                { id: "master-limiter", name: "Limitador", kind: "limiter", type: "master", bypass: false }
            ]
        }
        var tr = currentTrack
        if (!tr) return []
        var list = []
        var tid = tr.id
        if (tid === "Bateria") list.push({ id: tid + "-inst", name: "Drum Machine", kind: "drumMachine", type: "instrument", bypass: false })
        else if (tid === "Bajo") list.push({ id: tid + "-inst", name: "Bass Synth", kind: "bassSynth", type: "instrument", bypass: false })
        else if (tid === "Percusion") list.push({ id: tid + "-inst", name: "Sampler · One-shots", kind: "sampler", type: "instrument", bypass: false })
        else if (tid === "Voz guia") list.push({ id: tid + "-inst", name: "Sampler · Voz", kind: "sampler", type: "instrument", bypass: false })
        else if (tid === "Armonia" || tid === "Melodia") list.push({ id: tid + "-inst", name: "Poly Synth", kind: "polySynth", type: "instrument", bypass: false })
        else if (tr.kind === "audio") list.push({ id: tid + "-inst", name: "Reproductor de audio", kind: "sampler", type: "instrument", bypass: false })
        else list.push({ id: tid + "-inst", name: tr.instrument || "Instrumento", kind: "polySynth", type: "instrument", bypass: false })
        var ins = insertsForTrack(tid)
        for (var i = 0; i < ins.length; ++i) {
            var raw = ins[i]
            var nm = raw
            var kd = "eq"
            if (raw === "EQ") { nm = "EQ de canal"; kd = "eq" }
            else if (raw === "Compresor") { nm = "Compresor"; kd = "comp" }
            else if (raw === "Delay") { nm = "Delay"; kd = "delay" }
            else if (raw === "Reverb") { nm = "Reverb"; kd = "reverb" }
            else if (raw === "Limiter") { nm = "Limitador"; kd = "limiter" }
            list.push({ id: tid + "-fx" + i, name: nm, kind: kd, type: "efecto", bypass: false })
        }
        return list
    }
    function findDevice(id) {
        for (var i = 0; i < chain.length; ++i) if (chain[i].id === id) return chain[i]
        return null
    }
    function deviceIndex(id) {
        for (var i = 0; i < chain.length; ++i) if (chain[i].id === id) return i
        return -1
    }
    function faceUrlFor(dev) {
        if (!dev) return ""
        var k = dev.kind
        if (k === "polySynth" || k === "bassSynth") return Qt.resolvedUrl("DeviceFaceSynth.qml")
        if (k === "drumMachine" || k === "sampler") return Qt.resolvedUrl("DeviceFaceDrums.qml")
        if (k === "eq" || k === "masterEq") return Qt.resolvedUrl("DeviceFaceEQ.qml")
        if (k === "comp" || k === "masterComp" || k === "limiter") return Qt.resolvedUrl("DeviceFaceDynamics.qml")
        if (k === "delay" || k === "reverb") return Qt.resolvedUrl("DeviceFaceTime.qml")
        return ""
    }
    function loadFace() {
        var dev = findDevice(selectedDeviceId)
        if (!dev) {
            faceLoader.setSource("")
            return
        }
        var faceKind = dev.kind
        if (dev.kind === "delay" || dev.kind === "reverb") faceKind = dev.kind
        else if (dev.kind === "eq" || dev.kind === "masterEq") faceKind = dev.kind === "masterEq" ? "masterEq" : "eq"
        else if (dev.kind === "comp" || dev.kind === "masterComp" || dev.kind === "limiter") faceKind = dev.kind === "comp" ? "comp" : dev.kind
        else if (dev.kind === "polySynth" || dev.kind === "bassSynth") faceKind = dev.kind
        else if (dev.kind === "drumMachine" || dev.kind === "sampler") faceKind = dev.kind
        faceLoader.setSource(faceUrlFor(dev), {
            store: root.paramStore,
            deviceId: dev.id,
            accent: root.deviceColor(dev),
            bypass: dev.bypass === true,
            faceKind: faceKind
        })
    }
    function rebuildChain() {
        chain = buildChain()
        selectedDeviceId = chain.length > 0 ? chain[0].id : ""
        loadFace()
    }
    function selectDevice(id) {
        if (selectedDeviceId === id) return
        selectedDeviceId = id
        loadFace()
    }
    function toggleBypassSelected() {
        var idx = deviceIndex(selectedDeviceId)
        if (idx < 0) return
        var next = chain.slice()
        var d = next[idx]
        next[idx] = { id: d.id, name: d.name, kind: d.kind, type: d.type, bypass: !(d.bypass === true) }
        chain = next
        loadFace()
        root.notify((next[idx].bypass ? "Bypass activado: " : "Dispositivo activo: ") + d.name + " (DEMO)")
    }
    function moveSelected(delta) {
        var idx = deviceIndex(selectedDeviceId)
        if (idx < 1) return
        var to = idx + delta
        if (to < 1 || to >= chain.length) return
        var next = chain.slice()
        var tmp = next[idx]
        next[idx] = next[to]
        next[to] = tmp
        chain = next
        loadFace()
    }
    function removeSelected() {
        var idx = deviceIndex(selectedDeviceId)
        if (idx < 1) return
        var removed = chain[idx]
        var next = chain.slice()
        next.splice(idx, 1)
        chain = next
        selectedDeviceId = next[Math.min(idx, next.length - 1)].id
        loadFace()
        root.notify("Dispositivo eliminado: " + removed.name + " — estado local DEMO")
    }
    function addDevice(kind) {
        var names = { eq: "EQ de canal", comp: "Compresor", delay: "Delay", reverb: "Reverb", limiter: "Limitador" }
        root.addCounter = root.addCounter + 1
        var d = { id: "dev-" + root.addCounter + "-" + kind, name: names[kind] || kind, kind: kind, type: "efecto", bypass: false }
        var next = chain.slice()
        next.push(d)
        chain = next
        selectedDeviceId = d.id
        loadFace()
        root.notify("Dispositivo añadido: " + d.name + " — estado local DEMO")
    }
    function openAddMenu(anchorItem) {
        var pt = anchorItem.mapToItem(root, 0, anchorItem.height + 3)
        addMenu.openAt([
            { label: "EQ de canal", icon: "sliders-horizontal", action: "eq" },
            { label: "Compresor", icon: "activity", action: "comp" },
            { label: "Delay", icon: "timer", action: "delay" },
            { label: "Reverb", icon: "sparkles", action: "reverb" },
            { label: "Limitador", icon: "shield", action: "limiter", separatorBefore: true }
        ], pt.x, pt.y)
    }
    Component.onCompleted: rebuildChain()
    onSelectedTrackIndexChanged: rebuildChain()
    onMasterModeChanged: rebuildChain()

    // ------------------------------------------------------------- toolbar
    Rectangle {
        id: toolbar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: root.toolbarH
        color: PTheme.bg1
        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }

        Row {
            id: trackToolsRow
            visible: !root.masterMode
            anchors.left: parent.left
            anchors.leftMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            spacing: 5
            PSelect {
                prefix: "Pista"
                options: root.trackNames
                currentIndex: root.selectedTrackIndex
                tooltip: "Pista cuya cadena de dispositivos se muestra"
                accessibleName: "Pista"
                onOptionSelected: (index) => root.trackSelected(index)
            }
            PButton {
                id: addBtnTrack
                compact: true
                variant: "ghost"
                iconName: "plus"
                text: "Añadir dispositivo"
                tooltip: "Añadir efecto al final de la cadena (estado local DEMO)"
                onClicked: root.openAddMenu(addBtnTrack)
            }
        }
        Row {
            id: masterToolsRow
            visible: root.masterMode
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 7
            PBadge { text: "MASTERING"; tone: "accent"; compact: true; anchors.verticalCenter: parent.verticalCenter }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: "Cadena de masterización (DEMO)"
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontMicro
            }
            PButton {
                id: addBtnMaster
                compact: true
                variant: "ghost"
                iconName: "plus"
                text: "Añadir dispositivo"
                tooltip: "Añadir efecto al final de la cadena master (estado local DEMO)"
                onClicked: root.openAddMenu(addBtnMaster)
            }
        }
        Row {
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 5
            PSelect {
                prefix: "Preset"
                options: "Inicial|Cálido|Amplio|Brillante"
                currentIndex: root.presetIndex
                tooltip: "Preset del dispositivo (cambio visual DEMO)"
                accessibleName: "Preset"
                onOptionSelected: (index) => {
                    root.presetIndex = index
                    root.notify("Preset cambiado (DEMO, sin audio) — estado local")
                }
            }
        }
    }

    // ------------------------------------------------------- cadena de devices
    Rectangle {
        id: chainStrip
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: toolbar.bottom
        height: root.chainH
        color: PTheme.bg0
        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.line }
        Rectangle { x: 14; y: 41; width: parent.width - 28; height: 1; color: PTheme.lineSoft }
        Text {
            x: 14; y: 47
            visible: cardsRow.x > 96
            text: "ENTRADA DE PISTA"
            color: PTheme.text3
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.5
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: 14
            y: 47
            visible: cardsRow.x > 96
            text: "SALIDA · MASTER"
            color: PTheme.text3
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.5
        }

        Row {
            id: cardsRow
            x: Math.max(8, Math.round((chainStrip.width - implicitWidth) / 2))
            y: 9
            spacing: 6
            Repeater {
                model: root.chain
                delegate: Rectangle {
                    id: card
                    property var dev: modelData
                    property int devIndex: index
                    readonly property color dc: root.deviceColor(modelData)
                    readonly property bool selected: modelData.id === root.selectedDeviceId
                    width: root.cardW
                    height: 64
                    radius: 4
                    color: selected ? PTheme.bg2 : PTheme.bg1
                    border.width: selected ? 2 : 1
                    border.color: selected ? dc : PTheme.lineSoft
                    opacity: modelData.bypass === true ? 0.58 : 1
                    Rectangle {
                        x: 1; y: 1
                        width: 3; height: parent.height - 2
                        radius: 1.5
                        color: card.dc
                    }
                    Rectangle {
                        x: 10; y: 8
                        width: 20; height: 20
                        radius: 3
                        color: Qt.rgba(card.dc.r, card.dc.g, card.dc.b, 0.16)
                        SvgIcon {
                            anchors.centerIn: parent
                            name: root.kindIcon(card.dev.kind)
                            color: card.dc
                            width: 12; height: 12
                        }
                    }
                    Text {
                        x: 36; y: 8
                        width: parent.width - 48
                        text: card.dev.name
                        color: PTheme.text
                        font.family: PTheme.fontFamily
                        font.pixelSize: PTheme.fontCaption
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Text {
                        x: 36; y: 25
                        width: parent.width - 44
                        text: root.typeLabel(card.dev)
                        color: PTheme.text2
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        elide: Text.ElideRight
                    }
                    Text {
                        x: 36; y: 39
                        width: parent.width - 44
                        text: card.dev.bypass === true ? "Bypass" : root.kindLabel(card.dev.kind)
                        color: card.dev.bypass === true ? PTheme.yellow : PTheme.text3
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        elide: Text.ElideRight
                    }
                    Rectangle {
                        anchors.right: parent.right
                        anchors.rightMargin: 8
                        y: 9
                        width: 6; height: 6
                        radius: 3
                        color: card.dev.bypass === true ? PTheme.text3 : card.dc
                    }
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.selectDevice(card.dev.id)
                    }
                }
            }
            // Slot para anadir
            Rectangle {
                id: addSlot
                width: 98
                height: 64
                radius: 4
                color: PTheme.bg0
                border.color: PTheme.line
                border.width: 1
                SvgIcon {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 16
                    name: "plus"
                    color: PTheme.text2
                    width: 14; height: 14
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 36
                    text: "Añadir"
                    color: PTheme.text2
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                }
                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.openAddMenu(addSlot)
                }
            }
        }
    }

    // ------------------------------------------------------- faceplate params
    Item {
        id: paramsArea
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: chainStrip.bottom
        anchors.bottom: parent.bottom
        Rectangle { anchors.fill: parent; color: PTheme.bg0 }

        Rectangle {
            id: devHeader
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: 34
            color: PTheme.bg1
            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }

            readonly property var dev: root.findDevice(root.selectedDeviceId)
            readonly property color dc: root.deviceColor(dev)

            Rectangle {
                x: 10; y: 6
                width: 22; height: 22; radius: 3
                color: Qt.rgba(devHeader.dc.r, devHeader.dc.g, devHeader.dc.b, 0.16)
                SvgIcon {
                    anchors.centerIn: parent
                    name: devHeader.dev ? root.kindIcon(devHeader.dev.kind) : "cpu"
                    color: devHeader.dc
                    width: 13; height: 13
                }
            }
            Text {
                id: devTitle
                x: 40; y: 3
                text: devHeader.dev ? devHeader.dev.name : "Sin dispositivo"
                color: PTheme.text
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontTitle
                font.weight: Font.DemiBold
            }
            PBadge {
                anchors.left: devTitle.right
                anchors.leftMargin: 7
                anchors.verticalCenter: devTitle.verticalCenter
                text: "DEMO"; tone: "accent"; compact: true
            }
            Text {
                x: 40; y: 19
                width: parent.width - 260
                text: devHeader.dev ? root.deviceSubtitle(devHeader.dev) : "Selecciona un dispositivo de la cadena"
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                elide: Text.ElideRight
            }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                spacing: 3
                PButton {
                    id: bypassBtn
                    compact: true
                    variant: "ghost"
                    iconName: "power"
                    text: devHeader.dev && devHeader.dev.bypass === true ? "Bypass" : "Activo"
                    selected: devHeader.dev && devHeader.dev.bypass !== true
                    tooltip: "Activar o poner en bypass el dispositivo (DEMO)"
                    enabled: devHeader.dev !== null
                    onClicked: root.toggleBypassSelected()
                }
                PIconButton {
                    iconName: "chevron-left"; buttonSize: 24; iconSize: 13; variant: "ghost"
                    enabled: root.deviceIndex(root.selectedDeviceId) > 1
                    tooltip: "Mover dispositivo a la izquierda (DEMO)"; accessibleName: "Mover a la izquierda"
                    onClicked: root.moveSelected(-1)
                }
                PIconButton {
                    iconName: "chevron-right"; buttonSize: 24; iconSize: 13; variant: "ghost"
                    enabled: root.deviceIndex(root.selectedDeviceId) >= 1 && root.deviceIndex(root.selectedDeviceId) < root.chain.length - 1
                    tooltip: "Mover dispositivo a la derecha (DEMO)"; accessibleName: "Mover a la derecha"
                    onClicked: root.moveSelected(1)
                }
                PIconButton {
                    iconName: "trash"; buttonSize: 24; iconSize: 13; variant: "ghost"
                    enabled: root.deviceIndex(root.selectedDeviceId) > 0
                    tooltip: "Eliminar dispositivo (DEMO)"; accessibleName: "Eliminar dispositivo"
                    onClicked: root.removeSelected()
                }
            }
        }

        Loader {
            id: faceLoader
            x: 12
            y: devHeader.height + 9
            width: paramsArea.width - 24
            height: root.faceH
        }

        // Monitor de senal + macros de interpretacion (visible en pantallas
        // altas; a 1280x720 el faceplate ocupa todo el espacio disponible).
        Rectangle {
            id: auxPanel
            visible: root.showAux
            x: 12
            y: faceLoader.y + faceLoader.height + 8
            width: paramsArea.width - 24
            height: root.auxH
            radius: 3
            color: PTheme.bg1
            border.width: 1
            border.color: PTheme.lineSoft
            clip: true

            readonly property var dev: root.findDevice(root.selectedDeviceId)
            readonly property color dc: root.deviceColor(dev)
            readonly property real salt: {
                if (!dev) return 1.0
                var k = String(dev.kind)
                return k.length + k.charCodeAt(0) * 0.13 + k.charCodeAt(k.length - 1) * 0.07
            }

            Text {
                x: 10; y: 8
                text: "MONITOR DE SEÑAL · DEMO"
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                font.weight: Font.DemiBold
                font.letterSpacing: 0.5
            }
            Text {
                anchors.right: parent.right
                anchors.rightMargin: 10
                y: 8
                text: "Espectro y curvas ilustrativos · sin audio real"
                color: PTheme.text3
                font.family: PTheme.fontFamily
                font.pixelSize: 9
            }

            Rectangle {
                id: auxGraphBox
                x: 10
                y: 28
                width: Math.round((parent.width - 30) * 0.58)
                height: parent.height - 52
                radius: 3
                color: PTheme.inset
                border.width: 1
                border.color: PTheme.lineSoft
                Canvas {
                    id: auxSpectrum
                    anchors.fill: parent
                    property real bright: root.macroBright
                    property real space: root.macroSpace
                    property real motion: root.macroMotion
                    property real charac: root.macroChar
                    property real salt: auxPanel.salt
                    property color ink: auxPanel.dc
                    property string paintVariant: PTheme.variant
                    onPaintVariantChanged: requestPaint()
                    onBrightChanged: requestPaint()
                    onSpaceChanged: requestPaint()
                    onMotionChanged: requestPaint()
                    onCharacChanged: requestPaint()
                    onSaltChanged: requestPaint()
                    onInkChanged: requestPaint()
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                    onPaint: {
                        var ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        if (width <= 12 || height <= 12) return
                        var padX = 10, padY = 10
                        var w = width - padX * 2, h = height - padY * 2
                        // Rejilla
                        for (var g = 0; g <= 4; ++g) {
                            var gy = Math.round(padY + g / 4 * h) + 0.5
                            ctx.strokeStyle = g === 4 ? PTheme.gridStrong : PTheme.grid
                            ctx.globalAlpha = g === 4 ? 0.8 : 0.45
                            ctx.lineWidth = 1
                            ctx.beginPath(); ctx.moveTo(padX, gy); ctx.lineTo(width - padX, gy); ctx.stroke()
                        }
                        for (var v = 1; v < 8; ++v) {
                            var gx = Math.round(padX + v / 8 * w) + 0.5
                            ctx.strokeStyle = PTheme.grid
                            ctx.globalAlpha = 0.35
                            ctx.beginPath(); ctx.moveTo(gx, padY); ctx.lineTo(gx, height - padY); ctx.stroke()
                        }
                        ctx.globalAlpha = 1
                        var bars = 46
                        var slot = w / bars
                        var barW = Math.max(1.5, slot - Math.min(5, slot * 0.36))
                        var baseY = height - padY
                        var topPts = []
                        for (var i = 0; i < bars; ++i) {
                            var t = i / (bars - 1)
                            var base = 0.26 + 0.42 * Math.abs(Math.sin(i * 0.57 + salt * 1.7 + motion * 3.4)) * (0.62 + 0.38 * Math.abs(Math.sin(i * 0.21 + salt * 3.1)))
                            if (space > 0.5) base += (space - 0.5) * 0.5 * (1 - t) * (0.6 + 0.4 * Math.sin(i * 0.31 + salt))
                            else base += (space - 0.5) * 0.35 * (1 - t)
                            base += (bright - 0.5) * 0.75 * (t - 0.35)
                            base += (charac - 0.5) * 0.16 * Math.sin(i * 1.17 + salt * 2.0)
                            var level = Math.max(0.05, Math.min(1, base * (0.72 + 0.5 * bright)))
                            var bh = level * (h - 4)
                            var bx = padX + i * slot + (slot - barW) / 2
                            ctx.fillStyle = ink
                            ctx.globalAlpha = 0.24 + 0.58 * level
                            ctx.fillRect(bx, baseY - bh, barW, bh)
                            topPts.push([padX + i * slot + slot / 2, baseY - bh])
                        }
                        // Curva de salida
                        ctx.beginPath()
                        for (var p = 0; p < topPts.length; ++p) {
                            if (p === 0) ctx.moveTo(topPts[p][0], topPts[p][1]); else ctx.lineTo(topPts[p][0], topPts[p][1])
                        }
                        ctx.strokeStyle = ink
                        ctx.globalAlpha = 0.95
                        ctx.lineWidth = 1.8
                        ctx.lineJoin = "round"
                        ctx.stroke()
                        ctx.globalAlpha = 1
                    }
                }
            }

            Rectangle {
                x: auxGraphBox.x + auxGraphBox.width + 12
                y: 14
                width: 1
                height: parent.height - 28
                color: PTheme.lineSoft
            }

            Item {
                id: auxControls
                x: auxGraphBox.x + auxGraphBox.width + 24
                y: 0
                width: auxPanel.width - x - 10
                height: auxPanel.height

                Text {
                    x: 0; y: 8
                    text: "MACROS DE INTERPRETACIÓN"
                    color: PTheme.text2
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.5
                }
                Item {
                    id: macroArea
                    x: 0; y: 24
                    width: parent.width
                    height: parent.height - 40
                    Column {
                        id: macroCol
                        anchors.centerIn: parent
                        spacing: root.auxKnobSize >= 46 ? 16 : (root.auxKnobSize >= 38 ? 12 : 8)
                        Row {
                            spacing: root.auxKnobSize >= 46 ? 46 : (root.auxKnobSize >= 38 ? 34 : 22)
                            PParamKnob {
                                id: macroBrightK
                                label: "BRILLO"; width: 70
                                knobSize: root.auxKnobSize
                                value: root.macroBright; defaultValue: 0.55
                                valueText: Math.round(macroBrightK.value * 100) + "%"
                                color: auxPanel.dc
                                onMoved: (v) => root.macroBright = v
                            }
                            PParamKnob {
                                id: macroSpaceK
                                label: "ESPACIO"; width: 70
                                knobSize: root.auxKnobSize
                                value: root.macroSpace; defaultValue: 0.42
                                valueText: Math.round(macroSpaceK.value * 100) + "%"
                                color: auxPanel.dc
                                onMoved: (v) => root.macroSpace = v
                            }
                        }
                        Row {
                            spacing: root.auxKnobSize >= 46 ? 46 : (root.auxKnobSize >= 38 ? 34 : 22)
                            PParamKnob {
                                id: macroMotionK
                                label: "MOVIMIENTO"; width: 76
                                knobSize: root.auxKnobSize
                                value: root.macroMotion; defaultValue: 0.34
                                valueText: Math.round(macroMotionK.value * 100) + "%"
                                color: auxPanel.dc
                                onMoved: (v) => root.macroMotion = v
                            }
                            PParamKnob {
                                id: macroCharK
                                label: "CARÁCTER"; width: 70
                                knobSize: root.auxKnobSize
                                value: root.macroChar; defaultValue: 0.62
                                valueText: Math.round(macroCharK.value * 100) + "%"
                                color: auxPanel.dc
                                onMoved: (v) => root.macroChar = v
                            }
                        }
                    }
                }
                Text {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 4
                    text: "Los macros solo modifican la visualización (DEMO, sin audio)."
                    color: PTheme.text3
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    elide: Text.ElideRight
                }
            }

            Text {
                x: 10
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 6
                text: "Analizador determinista de ejemplo: mueve los macros para ver cambios."
                color: PTheme.text3
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                elide: Text.ElideRight
                width: auxGraphBox.width
            }
        }
    }

    PContextMenu {
        id: addMenu
        onTriggered: (action) => root.addDevice(action)
    }
}
