import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Prototipo Fase 2A: Channel Rack / step sequencer (DEMO). Las filas y sus
// pasos activos derivan de las notas reales del fixture de Fase 2; la
// reproduccion visual de pasos es solo una ayuda de prototipo (sin audio).
Item {
    id: root
    property var rows: preview.rackRows
    property var muted: ({})
    property var soloed: ({})
    property int selectedRow: 0
    property bool demoPlaying: false
    property int currentStep: 0
    property int clearGeneration: 0
    property real swing: 0.12

    readonly property int toolbarH: 30
    readonly property int headerH: 22
    readonly property int nameX: 10
    readonly property int nameW: 130
    readonly property int msX: 144
    readonly property int msW: 40
    readonly property int volX: 192
    readonly property int panX: 224
    readonly property int knobSize: 28
    readonly property int gridX: 262
    readonly property int gridRightMargin: 10
    readonly property real gridWidth: Math.max(200, width - gridX - gridRightMargin)
    readonly property real stepGap: 1
    readonly property real groupGap: 4
    readonly property real stepW: Math.max(5, (gridWidth - 7 * groupGap - 24 * stepGap) / 32.0)
    readonly property real rowH: Math.max(30, (rowsArea.height - 30) / Math.max(1, rows.length))

    signal notify(string message)
    signal muteToggled(string trackId)
    signal soloToggled(string trackId)
    signal channelActivated(string trackId)

    function stepX(i) {
        var g = Math.floor(i / 4)
        var k = i % 4
        return gridX + g * (4 * stepW + 3 * stepGap + groupGap) + k * (stepW + stepGap)
    }
    function dbLabel(v) { return (v >= 0 ? "+" : "") + v.toFixed(1) }
    function panLabel(v) {
        if (Math.abs(v) < 0.005) return "C"
        return v < 0 ? "L" + Math.round(-v * 100) : "R" + Math.round(v * 100)
    }

    Timer {
        interval: 110
        repeat: true
        running: root.demoPlaying
        onTriggered: root.currentStep = (root.currentStep + 1) % 32
    }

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
            anchors.left: parent.left
            anchors.leftMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            spacing: 4
            PButton {
                compact: true
                text: root.demoPlaying ? "Pausar" : "Reproducir"
                iconName: root.demoPlaying ? "pause" : "play"
                variant: root.demoPlaying ? "accent" : "default"
                tooltip: "Recorrido visual de pasos (DEMO, sin audio)"
                onClicked: root.demoPlaying = !root.demoPlaying
            }
            PButton {
                compact: true
                text: "Limpiar"
                iconName: "trash"
                variant: "ghost"
                tooltip: "Desactivar todos los pasos en el prototipo"
                onClicked: {
                    root.clearGeneration = root.clearGeneration + 1
                    root.demoPlaying = false
                    root.notify("Patrón vaciado — estado local DEMO (no modifica el proyecto)")
                }
            }
            Item { width: 4; height: 1 }
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 1; height: 16; color: PTheme.line }
            Item { width: 4; height: 1 }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: "Patrón de 2 compases · 32 pasos (1/16)"
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontMicro
            }
        }
        Row {
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: "Swing"
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontMicro
            }
            PSlider {
                anchors.verticalCenter: parent.verticalCenter
                width: 74
                height: 18
                minimumValue: 0
                maximumValue: 0.6
                stepSize: 0.01
                value: root.swing
                accessibleName: "Swing (DEMO)"
                onMoved: (v) => root.swing = v
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                width: 30
                text: Math.round(root.swing * 100) + "%"
                color: PTheme.text
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontMicro
                font.features: ({ "tnum": 1 })
            }
        }
    }

    // ------------------------------------------------------- cabecera columnas
    Rectangle {
        id: headerStrip
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: toolbar.bottom
        height: root.headerH
        color: PTheme.bg1
        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.line }
        Text {
            x: root.nameX; anchors.verticalCenter: parent.verticalCenter
            text: "CANAL"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6
        }
        Text {
            x: root.msX; width: root.msW; horizontalAlignment: Text.AlignHCenter; anchors.verticalCenter: parent.verticalCenter
            text: "M / S"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.5
        }
        Text {
            x: root.volX; width: root.knobSize; horizontalAlignment: Text.AlignHCenter; anchors.verticalCenter: parent.verticalCenter
            text: "VOL"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.5
        }
        Text {
            x: root.panX; width: root.knobSize; horizontalAlignment: Text.AlignHCenter; anchors.verticalCenter: parent.verticalCenter
            text: "PAN"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.5
        }
        Text {
            x: root.gridX; anchors.verticalCenter: parent.verticalCenter
            text: "PASOS · SEMICORCHEAS"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6
        }
    }

    // ------------------------------------------------------------- filas
    Item {
        id: rowsArea
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: headerStrip.bottom
        anchors.bottom: parent.bottom
        clip: true

        // Fondo de rejilla de pasos
        Rectangle {
            x: root.gridX - 4
            y: 0
            width: rowsArea.width - x - 2
            height: Math.min(rowsArea.height, root.rows.length * root.rowH)
            color: "transparent"
        }

        Repeater {
            model: root.rows
            delegate: Item {
                id: laneRow
                property var rowData: modelData
                property int rowIndex: index
                readonly property color tc: PTheme.trackColor(modelData.colorSlot)
                readonly property bool selected: index === root.selectedRow
                y: index * root.rowH
                width: rowsArea.width
                height: root.rowH

                Rectangle {
                    anchors.fill: parent
                    color: laneRow.selected ? PTheme.bg2 : (laneRow.rowIndex % 2 === 0 ? PTheme.bg1 : PTheme.bg0)
                }
                Rectangle {
                    visible: laneRow.selected
                    anchors.fill: parent
                    color: Qt.rgba(laneRow.tc.r, laneRow.tc.g, laneRow.tc.b, 0.06)
                }
                Rectangle {
                    anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
                    height: 1; color: PTheme.lineSoft
                }
                Rectangle {
                    visible: PTheme.rowAccent
                    anchors.left: parent.left; anchors.top: parent.top; anchors.bottom: parent.bottom
                    width: 3; color: laneRow.tc
                }
                Rectangle {
                    visible: !PTheme.rowAccent
                    x: 4; y: 7; width: 3; height: Math.max(8, parent.height - 14); radius: 1.5; color: laneRow.tc
                }
                Rectangle {
                    visible: !PTheme.rowAccent && laneRow.selected
                    x: 0; y: 0; width: 2; height: parent.height; color: laneRow.tc
                }
                // fondo seleccionado de toda la fila
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton
                    hoverEnabled: true
                    onClicked: root.selectedRow = laneRow.rowIndex
                    onDoubleClicked: root.channelActivated(laneRow.rowData.trackId)
                }
                // Nombre + instrumento
                Item {
                    x: root.nameX
                    y: 0
                    width: root.nameW
                    height: parent.height
                    Text {
                        id: rowName
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.topMargin: Math.max(4, (parent.height - 29) / 2)
                        text: laneRow.rowData.name
                        color: PTheme.text
                        font.family: PTheme.fontFamily
                        font.pixelSize: PTheme.fontBody
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Text {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: rowName.bottom
                        anchors.topMargin: 1
                        text: laneRow.rowData.instrument
                        color: PTheme.text2
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        elide: Text.ElideRight
                    }
                }
                // M / S
                Row {
                    x: root.msX
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 3
                    PToggle {
                        text: "M"; compact: true; tone: "yellow"
                        checked: root.muted[laneRow.rowData.trackId] === true
                        tooltip: "Silenciar " + laneRow.rowData.name + " (DEMO)"
                        onClicked: root.muteToggled(laneRow.rowData.trackId)
                    }
                    PToggle {
                        text: "S"; compact: true; tone: "blue"
                        checked: root.soloed[laneRow.rowData.trackId] === true
                        tooltip: "Solo " + laneRow.rowData.name + " (DEMO)"
                        onClicked: root.soloToggled(laneRow.rowData.trackId)
                    }
                }
                // Volumen y pan
                Item {
                    x: root.volX
                    y: 0
                    width: root.knobSize
                    height: parent.height
                    PKnob {
                        id: volKnob
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: parent.height >= 42 ? Math.max(2, Math.round((parent.height - (root.knobSize + 14)) / 2)) : Math.round((parent.height - height) / 2)
                        width: root.knobSize
                        height: root.knobSize
                        compact: true
                        minimumValue: -30
                        maximumValue: 6
                        defaultValue: -3
                        stepSize: 0.5
                        value: laneRow.rowData.volumeDb
                        color: laneRow.tc
                        accessibleName: "Volumen " + laneRow.rowData.name
                    }
                    Text {
                        visible: parent.height >= 42
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.top: volKnob.bottom
                        anchors.topMargin: 1
                        text: root.dbLabel(volKnob.value)
                        color: PTheme.text2
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        font.features: ({ "tnum": 1 })
                    }
                }
                Item {
                    x: root.panX
                    y: 0
                    width: root.knobSize
                    height: parent.height
                    PKnob {
                        id: panKnob
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: parent.height >= 42 ? Math.max(2, Math.round((parent.height - (root.knobSize + 14)) / 2)) : Math.round((parent.height - height) / 2)
                        width: root.knobSize
                        height: root.knobSize
                        compact: true
                        centered: true
                        minimumValue: -1
                        maximumValue: 1
                        defaultValue: 0
                        stepSize: 0.01
                        value: laneRow.rowData.pan
                        color: laneRow.tc
                        accessibleName: "Pan " + laneRow.rowData.name
                    }
                    Text {
                        visible: parent.height >= 42
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.top: panKnob.bottom
                        anchors.topMargin: 1
                        text: root.panLabel(panKnob.value)
                        color: PTheme.text2
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        font.features: ({ "tnum": 1 })
                    }
                }
                // Rejilla de 32 pasos
                Repeater {
                    model: 32
                    delegate: Rectangle {
                        id: stepCell
                        property int stepIndex: index
                        property int velocity: (laneRow.rowData.steps && laneRow.rowData.steps[stepIndex]) ? laneRow.rowData.steps[stepIndex] : 0
                        property int clearGeneration: root.clearGeneration
                        readonly property bool active: velocity > 0
                        readonly property color tc: laneRow.tc
                        readonly property real cellH: Math.max(16, Math.min(52, root.rowH * 0.68))
                        x: root.stepX(stepIndex)
                        width: root.stepW
                        height: cellH
                        y: Math.round((parent.height - cellH) / 2)
                        radius: 2
                        color: active
                               ? Qt.rgba(tc.r, tc.g, tc.b, 0.38 + 0.58 * Math.max(0, Math.min(1, velocity / 127)))
                               : PTheme.inset
                        border.width: (root.demoPlaying && stepIndex === root.currentStep) ? 2 : 1
                        border.color: (root.demoPlaying && stepIndex === root.currentStep)
                                      ? PTheme.focus
                                      : (active ? Qt.lighter(tc, 1.2) : PTheme.lineSoft)
                        Rectangle {
                            visible: stepCell.active
                            anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
                            anchors.margins: 2
                            height: 1
                            color: Qt.rgba(1, 1, 1, 0.26)
                        }
                        onClearGenerationChanged: velocity = 0
                        MouseArea {
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                root.selectedRow = laneRow.rowIndex
                                stepCell.velocity = stepCell.active ? 0 : 96
                            }
                        }
                    }
                }
            }
        }

        // Pie / accion anadir canal
        Item {
            y: root.rows.length * root.rowH
            width: parent.width
            height: 30
            visible: y + height <= rowsArea.height + 1
            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }
            PButton {
                anchors.left: parent.left
                anchors.leftMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                compact: true
                variant: "ghost"
                text: "Añadir canal"
                iconName: "plus"
                tooltip: "Añadir canal (DEMO)"
                onClicked: root.notify("Añadir canal — acción DEMO sin efecto real")
            }
            Text {
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                text: "Clic en un paso para activarlo · doble clic en un canal abre Device Rack"
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontMicro
            }
        }
    }
}
