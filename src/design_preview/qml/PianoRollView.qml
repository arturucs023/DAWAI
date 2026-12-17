import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Prototipo Fase 2A: Piano Roll (DEMO). Las notas iniciales son las reales
// del clip "Lead" (pista Melodía) del fixture de Fase 2. Editar (dibujar,
// borrar, duplicar) solo cambia el estado local del prototipo.
Item {
    id: root
    property var noteData: preview.pianoRoll
    property int snapIndex: 4
    property string tool: "select" // select | draw | erase
    property int zoomIndex: 0
    property var notes: []
    property int selectedNote: -1

    readonly property int highPitch: 87
    readonly property int lowPitch: 64
    readonly property int rowCount: 24
    readonly property int toolbarH: 28
    readonly property int rulerH: 22
    readonly property int velocityH: 52
    readonly property int keyboardW: 56
    readonly property real totalTicks: 7680
    readonly property real zoomScale: zoomIndex === 1 ? 1.25 : (zoomIndex === 2 ? 1.5 : 1.0)
    readonly property string zoomLabel: zoomIndex === 1 ? "125%" : (zoomIndex === 2 ? "150%" : "100%")
    readonly property int colorSlot: 5
    readonly property color noteColor: PTheme.trackColor(colorSlot)
    readonly property string clipTitle: (noteData.trackName || "Melodía") + " › " + (noteData.clipName || "Lead")
    readonly property real noteRowH: notesArea.height / rowCount

    signal notify(string message)
    signal toolSelected(string tool)
    signal snapSelected(int index)

    function copyNotes(source) {
        var out = []
        if (!source) return out
        for (var i = 0; i < source.length; ++i) {
            out.push({
                pitch: source[i].pitch,
                startTick: source[i].startTick,
                lengthTicks: source[i].lengthTicks,
                velocity: source[i].velocity
            })
        }
        return out
    }
    function resetNotes() {
        notes = copyNotes(noteData ? noteData.notes : [])
        selectedNote = -1
    }
    function addNote(pitch, tick) {
        var next = notes.slice()
        next.push({ pitch: pitch, startTick: Math.max(0, Math.min(totalTicks - 240, tick)), lengthTicks: 480, velocity: 96 })
        notes = next
        selectedNote = notes.length - 1
    }
    function eraseNote(i) {
        if (i < 0 || i >= notes.length) return
        var next = notes.slice()
        next.splice(i, 1)
        notes = next
        selectedNote = -1
    }
    function duplicateSelected() {
        if (selectedNote < 0 || selectedNote >= notes.length) return
        var n = notes[selectedNote]
        var next = notes.slice()
        next.push({
            pitch: n.pitch,
            startTick: Math.min(totalTicks - 240, n.startTick + 240),
            lengthTicks: n.lengthTicks,
            velocity: n.velocity
        })
        notes = next
        selectedNote = notes.length - 1
        notify("Nota duplicada — estado local DEMO (no modifica el proyecto)")
    }
    Component.onCompleted: resetNotes()
    onNoteDataChanged: resetNotes()

    Rectangle {
        id: toolbar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: root.toolbarH
        color: PTheme.bg1
        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }

        Row {
            id: toolsRow
            anchors.left: parent.left
            anchors.leftMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            PIconButton {
                iconName: "move-horizontal"; buttonSize: 24; iconSize: 13; variant: "ghost"
                selected: root.tool === "select"
                tooltip: "Seleccionar notas (DEMO)"; accessibleName: "Seleccionar notas"
                onClicked: root.toolSelected("select")
            }
            PIconButton {
                iconName: "plus"; buttonSize: 24; iconSize: 13; variant: "ghost"
                selected: root.tool === "draw"
                tooltip: "Dibujar nota (clic en la cuadrícula, DEMO)"; accessibleName: "Dibujar nota"
                onClicked: root.toolSelected("draw")
            }
            PIconButton {
                iconName: "trash"; buttonSize: 24; iconSize: 13; variant: "ghost"
                selected: root.tool === "erase"
                tooltip: "Borrar nota (clic sobre una nota, DEMO)"; accessibleName: "Borrar nota"
                onClicked: root.toolSelected("erase")
            }
            Item { width: 4; height: 1 }
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 1; height: 16; color: PTheme.line }
            Item { width: 4; height: 1 }
            PSelect {
                prefix: "Snap"
                options: "1/1|1/2|1/4|1/8|1/16|1/32"
                currentIndex: root.snapIndex
                tooltip: "Rejilla / cuantización (DEMO)"; accessibleName: "Snap"
                onOptionSelected: (index) => root.snapSelected(index)
            }
            Item { width: 4; height: 1 }
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 1; height: 16; color: PTheme.line }
            Item { width: 3; height: 1 }
            PIconButton {
                iconName: "zoom-out"; buttonSize: 24; iconSize: 13; variant: "ghost"
                enabled: root.zoomIndex > 0
                tooltip: "Reducir zoom"; accessibleName: "Reducir zoom"
                onClicked: root.zoomIndex = Math.max(0, root.zoomIndex - 1)
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                width: 38
                text: root.zoomLabel
                color: PTheme.text
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontMicro
                font.features: ({ "tnum": 1 })
                horizontalAlignment: Text.AlignHCenter
            }
            PIconButton {
                iconName: "zoom-in"; buttonSize: 24; iconSize: 13; variant: "ghost"
                enabled: root.zoomIndex < 2
                tooltip: "Ampliar zoom"; accessibleName: "Ampliar zoom"
                onClicked: root.zoomIndex = Math.min(2, root.zoomIndex + 1)
            }
        }
        Row {
            anchors.right: parent.right
            anchors.rightMargin: 9
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6
            PBadge { text: "MIDI"; tone: "blue"; compact: true; anchors.verticalCenter: parent.verticalCenter }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.clipTitle + "  ·  2 compases  ·  " + root.notes.length + " notas"
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontMicro
                font.features: ({ "tnum": 1 })
            }
        }
    }

    Item {
        id: workArea
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: toolbar.bottom
        anchors.bottom: parent.bottom

        // Esquina superior izquierda (sobre el teclado)
        Rectangle {
            id: cornerTop
            x: 0
            y: 0
            width: root.keyboardW
            height: root.rulerH
            color: PTheme.bg1
            Rectangle { anchors.right: parent.right; anchors.top: parent.top; anchors.bottom: parent.bottom; width: 1; color: PTheme.line }
            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.line }
            SvgIcon { anchors.centerIn: parent; name: "piano"; color: PTheme.text2; width: 13; height: 13 }
        }

        // Teclado vertical
        Rectangle {
            id: keyboardCol
            x: 0
            y: root.rulerH
            width: root.keyboardW
            height: workArea.height - root.rulerH - root.velocityH
            color: PTheme.pianoWhite
            Rectangle { anchors.right: parent.right; anchors.top: parent.top; anchors.bottom: parent.bottom; width: 1; color: PTheme.line }
            Canvas {
                id: keyboardCanvas
                anchors.fill: parent
                property int selectedPitch: root.selectedNote >= 0 && root.selectedNote < root.notes.length ? root.notes[root.selectedNote].pitch : -1
                property string paintVariant: PTheme.variant
                onPaintVariantChanged: requestPaint()
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                onSelectedPitchChanged: requestPaint()
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    var rh = height / root.rowCount
                    for (var r = 0; r < root.rowCount; ++r) {
                        var pitch = root.highPitch - r
                        var pc = ((pitch % 12) + 12) % 12
                        var isBlack = (pc === 1 || pc === 3 || pc === 6 || pc === 8 || pc === 10)
                        var y = r * rh
                        ctx.fillStyle = isBlack ? PTheme.pianoBlack : PTheme.pianoWhite
                        ctx.fillRect(0, y, width, rh + 0.5)
                        ctx.strokeStyle = isBlack ? PTheme.lineSoft : Qt.rgba(PTheme.pianoText.r, PTheme.pianoText.g, PTheme.pianoText.b, 0.28)
                        ctx.lineWidth = 1
                        ctx.beginPath()
                        ctx.moveTo(0, Math.round(y) + 0.5)
                        ctx.lineTo(width, Math.round(y) + 0.5)
                        ctx.stroke()
                        if (pc === 0) {
                            ctx.fillStyle = PTheme.pianoText
                            ctx.font = "600 8px Inter"
                            ctx.textBaseline = "middle"
                            ctx.fillText("C" + (Math.floor(pitch / 12) - 1), 6, y + rh / 2 + 0.5)
                        }
                        if (pitch === selectedPitch) {
                            ctx.fillStyle = PTheme.accent
                            ctx.fillRect(width - 4, y + 1, 4, Math.max(1, rh - 1))
                        }
                    }
                }
            }
        }

        // Esquina inferior izquierda (velocidad)
        Rectangle {
            id: cornerBottom
            x: 0
            y: workArea.height - root.velocityH
            width: root.keyboardW
            height: root.velocityH
            color: PTheme.bg1
            Rectangle { anchors.right: parent.right; anchors.top: parent.top; anchors.bottom: parent.bottom; width: 1; color: PTheme.line }
            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; height: 1; color: PTheme.line }
            Text {
                anchors.centerIn: parent
                text: "VEL."
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                font.weight: Font.DemiBold
                font.letterSpacing: 0.5
            }
        }

        // Contenido desplazable: regla + cuadricula + velocidades
        Flickable {
            id: flick
            x: root.keyboardW
            y: 0
            width: workArea.width - root.keyboardW
            height: workArea.height
            contentWidth: Math.max(width, Math.round(width * root.zoomScale))
            contentHeight: height
            flickableDirection: Flickable.HorizontalFlick
            boundsBehavior: Flickable.StopAtBounds
            interactive: contentWidth > width
            clip: true
            ScrollBar.horizontal: ScrollBar {
                policy: flick.contentWidth > flick.width + 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                height: 6
            }

            Item {
                id: content
                width: flick.contentWidth
                height: flick.height

                // Regla de compases del clip (2 compases: 9 y 10)
                Item {
                    id: ruler
                    x: 0
                    y: 0
                    width: content.width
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
                            // 8 tiempos (4 por compas), subdivisiones de semicorchea
                            for (var s = 0; s <= 32; ++s) {
                                var x = Math.round(s / 32 * width) + 0.5
                                var isBar = (s === 0 || s === 16)
                                var isBeat = (s % 4 === 0)
                                ctx.strokeStyle = isBar ? PTheme.lineStrong : (isBeat ? PTheme.text2 : PTheme.line)
                                ctx.globalAlpha = isBar ? 0.9 : (isBeat ? 0.65 : 0.55)
                                ctx.lineWidth = 1
                                ctx.beginPath()
                                ctx.moveTo(x, isBar ? height - 11 : (isBeat ? height - 8 : height - 4))
                                ctx.lineTo(x, height)
                                ctx.stroke()
                            }
                            ctx.globalAlpha = 1
                        }
                    }
                    Text {
                        x: 6
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.verticalCenterOffset: -2
                        text: "Compás " + (root.clipStartBar)
                        color: PTheme.text
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        font.weight: Font.DemiBold
                        font.features: ({ "tnum": 1 })
                    }
                    Text {
                        x: ruler.width / 2 + 6
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.verticalCenterOffset: -2
                        text: "Compás " + (root.clipStartBar + 1)
                        color: PTheme.text
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        font.weight: Font.DemiBold
                        font.features: ({ "tnum": 1 })
                    }
                }

                // Cuadricula + notas
                Item {
                    id: notesArea
                    x: 0
                    y: ruler.height
                    width: content.width
                    height: content.height - ruler.height - root.velocityH
                    Rectangle { anchors.fill: parent; color: PTheme.bg0 }

                    Canvas {
                        id: gridCanvas
                        anchors.fill: parent
                        property string paintVariant: PTheme.variant
                        onPaintVariantChanged: requestPaint()
                        onWidthChanged: requestPaint()
                        onHeightChanged: requestPaint()
                        onPaint: {
                            var ctx = getContext("2d")
                            ctx.clearRect(0, 0, width, height)
                            ctx.fillStyle = PTheme.bg0
                            ctx.fillRect(0, 0, width, height)
                            var rh = height / root.rowCount
                            // Filas de teclas negras ligeramente mas oscuras
                            for (var r = 0; r < root.rowCount; ++r) {
                                var pitch = root.highPitch - r
                                var pc = ((pitch % 12) + 12) % 12
                                var isBlack = (pc === 1 || pc === 3 || pc === 6 || pc === 8 || pc === 10)
                                if (isBlack) {
                                    ctx.fillStyle = Qt.rgba(0, 0, 0, 0.16)
                                    ctx.fillRect(0, r * rh, width, rh)
                                }
                                ctx.strokeStyle = (pc === 0) ? PTheme.line : PTheme.lineSoft
                                ctx.globalAlpha = (pc === 0) ? 0.95 : 0.65
                                ctx.lineWidth = 1
                                ctx.beginPath()
                                ctx.moveTo(0, Math.round(r * rh) + 0.5)
                                ctx.lineTo(width, Math.round(r * rh) + 0.5)
                                ctx.stroke()
                            }
                            ctx.globalAlpha = 1
                            // Lineas verticales de semicorcheas (32 columnas)
                            for (var s = 0; s <= 32; ++s) {
                                var x = Math.round(s / 32 * width) + 0.5
                                var isBar = (s === 0 || s === 16)
                                var isBeat = (s % 4 === 0)
                                ctx.strokeStyle = isBar ? PTheme.gridStrong : (isBeat ? PTheme.gridStrong : PTheme.grid)
                                ctx.globalAlpha = isBar ? 1 : (isBeat ? 0.75 : 0.4)
                                ctx.lineWidth = 1
                                ctx.beginPath()
                                ctx.moveTo(x, 0)
                                ctx.lineTo(x, height)
                                ctx.stroke()
                            }
                            ctx.globalAlpha = 1
                        }
                    }

                    MouseArea {
                        id: gridMouse
                        anchors.fill: parent
                        acceptedButtons: Qt.LeftButton
                        hoverEnabled: true
                        cursorShape: root.tool === "draw" ? Qt.CrossCursor : Qt.ArrowCursor
                        onClicked: (mouse) => {
                            var row = Math.floor(mouse.y / Math.max(1, notesArea.height / root.rowCount))
                            var pitch = Math.max(root.lowPitch, Math.min(root.highPitch, root.highPitch - row))
                            if (root.tool === "draw") {
                                var rawTick = mouse.x / Math.max(1, notesArea.width) * root.totalTicks
                                var tick = Math.floor(rawTick / 240) * 240
                                root.addNote(pitch, tick)
                            } else {
                                root.selectedNote = -1
                            }
                        }
                    }

                    Repeater {
                        model: root.notes
                        delegate: Rectangle {
                            id: noteRect
                            readonly property bool selected: index === root.selectedNote
                            readonly property color tc: root.noteColor
                            x: modelData.startTick / root.totalTicks * notesArea.width
                            y: (root.highPitch - modelData.pitch) * root.noteRowH
                            width: Math.max(4, modelData.lengthTicks / root.totalTicks * notesArea.width - 1)
                            height: Math.max(3, root.noteRowH - 1)
                            radius: 2
                            color: tc
                            opacity: 0.58 + 0.42 * Math.min(1, Math.max(0, (modelData.velocity || 96) / 127))
                            border.width: selected ? 2 : 1
                            border.color: selected ? PTheme.text : Qt.lighter(tc, 1.3)
                            Rectangle {
                                visible: noteRect.selected
                                anchors.right: parent.right
                                anchors.rightMargin: 1
                                anchors.verticalCenter: parent.verticalCenter
                                width: 2
                                height: Math.max(1, parent.height - 4)
                                color: PTheme.text
                                opacity: 0.85
                            }
                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: (mouse) => {
                                    if (mouse.button === Qt.RightButton) {
                                        root.selectedNote = index
                                        var pt = mapToItem(root, mouse.x, mouse.y)
                                        noteMenu.openAt([
                                            { label: "Duplicar nota", icon: "copy", action: "duplicate" },
                                            { label: "Eliminar nota", icon: "trash", action: "delete", danger: true, separatorBefore: true }
                                        ], pt.x, pt.y)
                                    } else if (root.tool === "erase") {
                                        root.eraseNote(index)
                                    } else {
                                        root.selectedNote = index
                                    }
                                }
                            }
                        }
                    }
                }

                // Carril de velocidades
                Item {
                    id: velocityLane
                    x: 0
                    y: ruler.height + notesArea.height
                    width: content.width
                    height: root.velocityH
                    Rectangle { anchors.fill: parent; color: PTheme.bg1 }
                    Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; height: 1; color: PTheme.line }
                    Canvas {
                        anchors.fill: parent
                        property string paintVariant: PTheme.variant
                        onPaintVariantChanged: requestPaint()
                        onWidthChanged: requestPaint()
                        onHeightChanged: requestPaint()
                        onPaint: {
                            var ctx = getContext("2d")
                            ctx.clearRect(0, 0, width, height)
                            var levels = [0.25, 0.5, 0.75, 1.0]
                            for (var i = 0; i < levels.length; ++i) {
                                var y = Math.round(2 + (1 - levels[i]) * (height - 8)) + 0.5
                                ctx.strokeStyle = PTheme.grid
                                ctx.globalAlpha = 0.6
                                ctx.lineWidth = 1
                                ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                            }
                            ctx.globalAlpha = 1
                        }
                    }
                    Repeater {
                        model: root.notes
                        delegate: Rectangle {
                            id: velBar
                            readonly property bool selected: index === root.selectedNote
                            x: modelData.startTick / root.totalTicks * velocityLane.width + 0.5
                            width: Math.max(2, modelData.lengthTicks / root.totalTicks * velocityLane.width - 1)
                            height: Math.max(2, Math.min(1, (modelData.velocity || 0) / 127) * (velocityLane.height - 8))
                            y: velocityLane.height - 2 - height
                            radius: 1
                            color: selected ? PTheme.text : root.noteColor
                            opacity: selected ? 0.95 : 0.78
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.selectedNote = index
                            }
                        }
                    }
                }
            }
        }
    }

    // Compas inicial del clip (9 en el fixture de Fase 2)
    readonly property int clipStartBar: 9

    PContextMenu {
        id: noteMenu
        onTriggered: (action) => {
            if (action === "delete") {
                root.eraseNote(root.selectedNote)
                root.notify("Nota eliminada — estado local DEMO (no modifica el proyecto)")
            } else if (action === "duplicate") {
                root.duplicateSelected()
            }
        }
    }
}
