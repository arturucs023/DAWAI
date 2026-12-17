import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Prototipo Fase 2A: vista Arrangement (DEMO). Las 6 pistas MIDI y sus notas
// proceden del fixture real tests/fixtures/phase2_demo.daw.json; las 2 pistas
// de audio adicionales y sus waveforms son datos DEMO etiquetados. Sin audio.
Item {
    id: root
    property var tracks: []
    property var regions: []
    property var markers: []
    property var muted: ({})
    property var soloed: ({})
    property int selectedTrackIndex: 0
    property string selectedClipId: ""
    property real playhead: 1.0
    property string tool: "select"
    property bool showRegions: true

    readonly property int toolbarH: 28
    readonly property int rulerH: 22
    readonly property int regionH: showRegions ? 18 : 0
    readonly property int headerW: 168
    readonly property int topStripH: rulerH + regionH
    readonly property real rowH: Math.max(26, lanesArea.height / Math.max(1, tracks.length))
    readonly property real barW: lanesArea.width / 16.0
    readonly property var regionColors: ["#5694F5", "#60CD78", "#FF8A1F", "#A370E0"]

    signal trackSelected(int index, string trackId)
    signal clipSelected(string clipId, int trackIndex)
    signal clipActivated(var clip, int trackIndex)
    signal seekRequested(real bar)
    signal toolSelected(string tool)
    signal muteToggled(string trackId)
    signal soloToggled(string trackId)
    signal notify(string message)

    function regionColor(i) {
        var c = root.regionColors[((i % root.regionColors.length) + root.regionColors.length) % root.regionColors.length]
        if (PTheme.variant === "A3") return Qt.darker(c, 1.15)
        return c
    }
    function trackColor(slot) { return PTheme.trackColor(slot) }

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
            id: toolRow
            anchors.left: parent.left
            anchors.leftMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            PIconButton {
                iconName: "move-horizontal"; buttonSize: 24; iconSize: 13; variant: "ghost"
                selected: root.tool === "select"
                tooltip: "Seleccionar / mover (DEMO)"; accessibleName: "Seleccionar o mover"
                onClicked: root.toolSelected("select")
            }
            PIconButton {
                iconName: "scissors"; buttonSize: 24; iconSize: 13; variant: "ghost"
                selected: root.tool === "split"
                tooltip: "Dividir clip (DEMO)"; accessibleName: "Dividir clip"
                onClicked: root.toolSelected("split")
            }
            PIconButton {
                iconName: "copy"; buttonSize: 24; iconSize: 13; variant: "ghost"
                selected: root.tool === "duplicate"
                tooltip: "Duplicar (DEMO)"; accessibleName: "Duplicar"
                onClicked: root.toolSelected("duplicate")
            }
            PIconButton {
                iconName: "trash"; buttonSize: 24; iconSize: 13; variant: "ghost"
                selected: root.tool === "delete"
                tooltip: "Eliminar (DEMO)"; accessibleName: "Eliminar"
                onClicked: root.toolSelected("delete")
            }
            Item { width: 5; height: 1 }
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 1; height: 16; color: PTheme.line }
            Item { width: 4; height: 1 }
            PButton {
                text: "Regiones"
                iconName: "layers"
                compact: true
                variant: "ghost"
                selected: root.showRegions
                tooltip: "Mostrar u ocultar marcadores y regiones"
                onClicked: root.showRegions = !root.showRegions
            }
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            text: root.tracks.length + " pistas · 16 compases · 4/4"
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: PTheme.fontMicro
            font.features: ({ "tnum": 1 })
        }
    }

    // ------------------------------------------------------------- editor
    Item {
        id: editorArea
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: toolbar.bottom
        anchors.bottom: parent.bottom
        clip: true

        // Columna de cabeceras de pista
        Rectangle {
            id: headerCol
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: root.headerW
            color: PTheme.bg1
            Rectangle { anchors.right: parent.right; anchors.top: parent.top; anchors.bottom: parent.bottom; width: 1; color: PTheme.line }

            Rectangle {
                id: cornerBlock
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                height: root.topStripH
                color: PTheme.bg1
                Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.line }
                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: 9
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 4
                    text: "PISTAS"
                    color: PTheme.text2
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    font.weight: Font.DemiBold
                    font.letterSpacing: PTheme.sectionUppercase ? 0.7 : 0.4
                }
                PIconButton {
                    anchors.right: parent.right
                    anchors.rightMargin: 4
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 2
                    iconName: "plus"; buttonSize: 18; iconSize: 11; variant: "ghost"
                    tooltip: "Añadir pista (DEMO)"; accessibleName: "Añadir pista"
                    onClicked: root.notify("Añadir pista — acción DEMO sin efecto real")
                }
            }
            Item {
                id: headersArea
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: cornerBlock.bottom
                anchors.bottom: parent.bottom
                clip: true
                Repeater {
                    model: root.tracks
                    delegate: Rectangle {
                        id: trackHeader
                        y: index * root.rowH
                        width: headersArea.width
                        height: root.rowH
                        readonly property bool selected: index === root.selectedTrackIndex
                        readonly property color tc: root.trackColor(modelData.colorSlot)
                        color: selected ? PTheme.bg2
                               : (PTheme.tintedTrackHeaders ? Qt.rgba(tc.r, tc.g, tc.b, 0.07) : PTheme.bg1)
                        Rectangle {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 1
                            color: PTheme.lineSoft
                        }
                        Rectangle {
                            visible: PTheme.rowAccent
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            width: 3
                            color: trackHeader.tc
                        }
                        Rectangle {
                            visible: !PTheme.rowAccent
                            x: 4
                            y: 6
                            width: 3
                            height: Math.max(8, parent.height - 12)
                            radius: 1.5
                            color: trackHeader.tc
                        }
                        Rectangle {
                            visible: !PTheme.rowAccent && trackHeader.selected
                            x: 0
                            y: 0
                            width: 2
                            height: parent.height
                            color: trackHeader.tc
                            opacity: 0.85
                        }
                        Rectangle {
                            visible: trackHeader.selected && PTheme.rowAccent
                            x: 3
                            y: 0
                            width: parent.width - 3
                            height: parent.height
                            color: Qt.rgba(trackHeader.tc.r, trackHeader.tc.g, trackHeader.tc.b, 0.06)
                        }
                        Text {
                            id: trackName
                            anchors.left: parent.left
                            anchors.leftMargin: PTheme.rowAccent ? 10 : 12
                            anchors.right: msRow.left
                            anchors.rightMargin: 6
                            anchors.top: parent.top
                            anchors.topMargin: Math.max(4, (parent.height - 30) / 2)
                            text: modelData.name
                            color: PTheme.text
                            font.family: PTheme.fontFamily
                            font.pixelSize: PTheme.fontBody
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Text {
                            anchors.left: trackName.left
                            anchors.right: trackName.right
                            anchors.top: trackName.bottom
                            anchors.topMargin: 1
                            text: modelData.instrument
                            color: PTheme.text2
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            elide: Text.ElideRight
                        }
                        Row {
                            id: msRow
                            anchors.right: parent.right
                            anchors.rightMargin: 6
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 3
                            PToggle {
                                text: "M"; compact: true; tone: "yellow"
                                checked: root.muted[modelData.id] === true
                                tooltip: "Silenciar pista (DEMO)"; Accessible.name: "Silenciar " + modelData.name
                                onClicked: root.muteToggled(modelData.id)
                            }
                            PToggle {
                                text: "S"; compact: true; tone: "blue"
                                checked: root.soloed[modelData.id] === true
                                tooltip: "Solo de pista (DEMO)"; Accessible.name: "Solo " + modelData.name
                                onClicked: root.soloToggled(modelData.id)
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.LeftButton
                            onClicked: root.trackSelected(index, modelData.id)
                        }
                    }
                }
            }
        }

        // Zona de timeline
        Item {
            id: timelineZone
            anchors.left: headerCol.right
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom

            // Regla de compases
            Item {
                id: ruler
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                height: root.rulerH
                Rectangle { anchors.fill: parent; color: PTheme.bg1 }
                Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.line }
                Canvas {
                    anchors.fill: parent
                    property string paintVariant: PTheme.variant
                    onPaintVariantChanged: requestPaint()
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                    onPaint: {
                        var ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        var bw = width / 16
                        for (var b = 0; b < 16; ++b) {
                            var x = Math.round(b * bw) + 0.5
                            ctx.strokeStyle = PTheme.lineStrong
                            ctx.globalAlpha = (b % 4 === 0) ? 0.55 : 0.28
                            ctx.lineWidth = 1
                            ctx.beginPath()
                            ctx.moveTo(x, height - 7)
                            ctx.lineTo(x, height)
                            ctx.stroke()
                            for (var q = 1; q < 4; ++q) {
                                var qx = Math.round((b + q / 4) * bw) + 0.5
                                ctx.strokeStyle = PTheme.line
                                ctx.globalAlpha = 0.9
                                ctx.beginPath()
                                ctx.moveTo(qx, height - 4)
                                ctx.lineTo(qx, height)
                                ctx.stroke()
                            }
                        }
                        ctx.globalAlpha = 1
                    }
                }
                Repeater {
                    model: 16
                    delegate: Text {
                        x: index * (ruler.width / 16) + 5
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.verticalCenterOffset: -3
                        text: index + 1
                        color: index % 4 === 0 ? PTheme.text : PTheme.text2
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        font.weight: index % 4 === 0 ? Font.DemiBold : Font.Medium
                        font.features: ({ "tnum": 1 })
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    function seekTo(x) {
                        var bar = Math.max(1, Math.min(16.99, 1 + (x / Math.max(1, ruler.width)) * 16))
                        root.seekRequested(bar)
                    }
                    onPressed: (mouse) => seekTo(mouse.x)
                    onPositionChanged: (mouse) => { if (pressed) seekTo(mouse.x) }
                }
            }

            // Marcadores / regiones
            Item {
                id: regionStrip
                visible: root.showRegions
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: ruler.bottom
                height: root.regionH
                Rectangle { anchors.fill: parent; color: PTheme.bg1 }
                Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.line }
                Repeater {
                    model: root.regions
                    delegate: Rectangle {
                        readonly property color rc: root.regionColor(index)
                        x: (modelData.startBar - 1) * (regionStrip.width / 16)
                        width: modelData.bars * (regionStrip.width / 16)
                        height: regionStrip.height
                        color: Qt.rgba(rc.r, rc.g, rc.b, PTheme.variant === "A3" ? 0.07 : 0.12)
                        Rectangle { anchors.left: parent.left; anchors.top: parent.top; anchors.bottom: parent.bottom; width: 1; color: Qt.rgba(rc.r, rc.g, rc.b, 0.55) }
                        Rectangle { anchors.right: parent.right; anchors.top: parent.top; anchors.bottom: parent.bottom; width: 1; color: PTheme.lineSoft }
                        Row {
                            anchors.left: parent.left
                            anchors.leftMargin: 6
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 4
                            Rectangle { width: 4; height: 4; radius: 1; color: rc; anchors.verticalCenter: parent.verticalCenter; rotation: 45 }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: modelData.name
                                color: rc
                                font.family: PTheme.fontFamily
                                font.pixelSize: 9
                                font.weight: Font.DemiBold
                                font.letterSpacing: 0.3
                            }
                        }
                    }
                }
            }

            // Pista (lanes) + clips
            Item {
                id: lanesArea
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: regionStrip.visible ? regionStrip.bottom : ruler.bottom
                anchors.bottom: parent.bottom
                clip: true

                Canvas {
                    id: gridCanvas
                    anchors.fill: parent
                    property string paintVariant: PTheme.variant
                    property real rowHeight: root.rowH
                    property int rowsCount: root.tracks.length
                    onPaintVariantChanged: requestPaint()
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                    onRowHeightChanged: requestPaint()
                    onRowsCountChanged: requestPaint()
                    onPaint: {
                        var ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        ctx.fillStyle = PTheme.bg0
                        ctx.fillRect(0, 0, width, height)
                        var rows = rowsCount
                        var rh = rowHeight
                        for (var r = 0; r < rows; ++r) {
                            if (r % 2 === 1) {
                                ctx.fillStyle = Qt.rgba(PTheme.text.r, PTheme.text.g, PTheme.text.b, 0.018)
                                ctx.fillRect(0, r * rh, width, rh)
                            }
                            if (r > 0) {
                                ctx.strokeStyle = PTheme.lineSoft
                                ctx.lineWidth = 1
                                ctx.beginPath()
                                ctx.moveTo(0, Math.round(r * rh) + 0.5)
                                ctx.lineTo(width, Math.round(r * rh) + 0.5)
                                ctx.stroke()
                            }
                        }
                        var bw = width / 16
                        for (var b = 1; b < 16; ++b) {
                            var x = Math.round(b * bw) + 0.5
                            var strong = (b % 4 === 0)
                            ctx.strokeStyle = strong ? PTheme.gridStrong : PTheme.grid
                            ctx.globalAlpha = strong ? 0.9 : 0.55
                            ctx.lineWidth = 1
                            ctx.beginPath()
                            ctx.moveTo(x, 0)
                            ctx.lineTo(x, Math.min(height, rows * rh))
                            ctx.stroke()
                        }
                        ctx.globalAlpha = 1
                    }
                }

                // Clips por pista
                Item {
                    anchors.fill: parent
                    Repeater {
                        model: root.tracks
                        delegate: Item {
                            id: lane
                            property int trackIndex: index
                            y: index * root.rowH
                            width: lanesArea.width
                            height: root.rowH
                            Repeater {
                                model: modelData.clips
                                delegate: Item {
                                    id: clipItem
                                    readonly property bool selected: modelData.id === root.selectedClipId
                                    readonly property bool isAudio: modelData.kind === "audio"
                                    readonly property color tc: root.trackColor(modelData.colorSlot)
                                    readonly property bool dimmed: root.muted[modelData.trackId] === true
                                    x: (modelData.startBar - 1) * root.barW + 1
                                    y: 2
                                    width: Math.max(8, modelData.lengthBars * root.barW - 2)
                                    height: Math.max(14, root.rowH - 4)
                                    opacity: dimmed ? 0.42 : 1

                                    Rectangle {
                                        id: clipBody
                                        anchors.fill: parent
                                        radius: PTheme.clipRadius
                                        color: Qt.rgba(clipItem.tc.r, clipItem.tc.g, clipItem.tc.b,
                                                       PTheme.clipFillAlpha + (clipItem.selected ? 0.10 : 0))
                                        border.width: clipItem.selected ? 2 : 1
                                        border.color: clipItem.selected ? PTheme.text
                                                      : Qt.rgba(clipItem.tc.r, clipItem.tc.g, clipItem.tc.b, PTheme.clipBorderAlpha)
                                        Rectangle {
                                            id: clipHeader
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            anchors.margins: 1
                                            height: Math.min(15, Math.max(10, parent.height * 0.36))
                                            radius: Math.max(1, PTheme.clipRadius - 1)
                                            color: Qt.rgba(clipItem.tc.r, clipItem.tc.g, clipItem.tc.b,
                                                           PTheme.clipHeaderAlpha + (clipItem.selected ? 0.12 : 0))
                                            Text {
                                                anchors.left: parent.left
                                                anchors.leftMargin: 4
                                                anchors.right: parent.right
                                                anchors.rightMargin: 3
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: modelData.name
                                                color: Qt.lighter(clipItem.tc, 1.5)
                                                font.family: PTheme.fontFamily
                                                font.pixelSize: Math.min(10, Math.max(8, clipHeader.height - 3))
                                                font.weight: Font.DemiBold
                                                elide: Text.ElideRight
                                            }
                                        }
                                        // Contenido: notas MIDI o waveform DEMO
                                        Item {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: clipHeader.bottom
                                            anchors.bottom: parent.bottom
                                            anchors.leftMargin: 3
                                            anchors.rightMargin: 3
                                            anchors.topMargin: 1
                                            anchors.bottomMargin: 2
                                            clip: true
                                            visible: parent.height > 20
                                            PNotePattern {
                                                visible: !clipItem.isAudio
                                                anchors.fill: parent
                                                notes: modelData.notes
                                                totalTicks: modelData.lengthTicks
                                                sourceTicks: modelData.sourceLengthTicks
                                                color: Qt.lighter(clipItem.tc, 1.25)
                                                opacityLevel: 0.92
                                            }
                                            PWaveform {
                                                visible: clipItem.isAudio
                                                anchors.fill: parent
                                                seed: modelData.seed || 1.0
                                                color: Qt.lighter(clipItem.tc, 1.15)
                                                fillAlpha: PTheme.waveFillAlpha
                                                showCenterLine: false
                                            }
                                        }
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: (mouse) => {
                                            root.clipSelected(modelData.id, lane.trackIndex)
                                            if (mouse.button === Qt.RightButton) {
                                                var pt = mapToItem(root, mouse.x, mouse.y)
                                                clipMenu.pendingClip = modelData
                                                clipMenu.pendingTrack = lane.trackIndex
                                                clipMenu.openAt([
                                                    { label: clipItem.isAudio ? "Abrir en editor de clips (DEMO)" : "Abrir en Piano Roll (DEMO)", icon: clipItem.isAudio ? "audio-waveform" : "piano", action: "openEditor" },
                                                    { label: "Renombrar…", icon: "info", action: "rename" },
                                                    { label: "Duplicar", icon: "copy", shortcut: "Ctrl+D", action: "duplicate" },
                                                    { label: "Dividir en el playhead", icon: "scissors", shortcut: "S", action: "split" },
                                                    { label: "Eliminar clip", icon: "trash", shortcut: "Supr", action: "delete", danger: true, separatorBefore: true }
                                                ], pt.x, pt.y)
                                            }
                                        }
                                        onDoubleClicked: root.clipActivated(modelData, lane.trackIndex)
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // Playhead (capa no interactiva sobre regla, regiones y pistas)
            Item {
                anchors.fill: parent
                z: 10
                Item {
                    x: Math.max(0, Math.min(parent.width, (root.playhead - 1) / 16 * parent.width))
                    width: 1
                    height: parent.height
                    Rectangle {
                        x: -0.75
                        y: 0
                        width: 1.5
                        height: parent.height
                        color: PTheme.playhead
                        opacity: 0.92
                    }
                    Rectangle {
                        x: -4.5
                        y: 0
                        width: 9
                        height: 7
                        radius: 1
                        color: PTheme.playhead
                    }
                }
            }
        }
    }

    PContextMenu {
        id: clipMenu
        property var pendingClip: null
        property int pendingTrack: 0
        onTriggered: (action) => {
            if (action === "openEditor") {
                if (clipMenu.pendingClip) root.clipActivated(clipMenu.pendingClip, clipMenu.pendingTrack)
            }
            else if (action === "delete") root.notify("Eliminar clip — acción DEMO sin efecto real")
            else if (action === "duplicate") root.notify("Duplicar clip — acción DEMO sin efecto real")
            else if (action === "split") root.notify("Dividir clip en el playhead — acción DEMO sin efecto real")
            else if (action === "rename") root.notify("Renombrar clip — acción DEMO sin efecto real")
        }
    }
}
