import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Barra superior modular del prototipo: menu, proyecto, undo/redo, transporte,
// BPM, posicion musical, snap/cuantizacion, master, toggles de paneles y
// selector de workspace. Todo es visual/DEMO (sin audio ni dispatcher).
// Se usa posicionamiento por anchors (sin QtQuick.Layouts) para control preciso
// de la densidad a 1280x720, 1920x1080 y 2560x1440.
Rectangle {
    id: root
    property string projectName: "Demo Fase 2"
    property string projectTag: "Prototipo 2A"
    property string workspace: "production"
    property bool playing: false
    property bool paused: false
    property bool recording: false
    property real bpm: 128.0
    property string positionText: "007.1.1"
    property int snapIndex: 4
    property int quantizeIndex: 4
    property real masterLevelDb: -4.8
    property real masterHoldDb: -1.8
    property bool leftVisible: true
    property bool bottomVisible: true
    property bool rightVisible: true
    property bool workspaceDirty: false
    property int historyStep: 2

    readonly property var workspaceValues: ["production", "composition", "sound", "mixing", "ai", "mastering", "custom"]
    readonly property int workspaceIndex: Math.max(0, workspaceValues.indexOf(workspace))
    readonly property var menuModel: [
        { group: "Proyecto", label: "Nuevo proyecto", shortcut: "Ctrl+N", icon: "plus", action: "new" },
        { group: "Proyecto", label: "Abrir…", shortcut: "Ctrl+O", icon: "folder-open", action: "open" },
        { group: "Proyecto", label: "Guardar", shortcut: "Ctrl+S", icon: "save", action: "save" },
        { group: "Edición", label: "Deshacer", shortcut: "Ctrl+Z", icon: "undo-2", action: "undo" },
        { group: "Edición", label: "Rehacer", shortcut: "Ctrl+Shift+Z", icon: "redo-2", action: "redo" },
        { group: "Workspace", label: "Guardar workspace actual", shortcut: "", icon: "save", action: "saveWorkspace" },
        { group: "Workspace", label: "Restablecer workspace", shortcut: "", icon: "rotate-ccw", action: "resetWorkspace" },
        { group: "Ayuda", label: "Atajos del prototipo", shortcut: "?", icon: "graduation-cap", action: "help" }
    ]

    signal playClicked()
    signal pauseClicked()
    signal stopClicked()
    signal recordClicked()
    signal undoClicked()
    signal redoClicked()
    signal toggleLeft()
    signal toggleBottom()
    signal toggleRight()
    signal workspaceSelected(int index)
    signal snapSelected(int index)
    signal quantizeSelected(int index)
    signal menuChosen(string action)

    implicitHeight: PTheme.topBarH
    color: PTheme.header

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 1
        color: PTheme.panelBorderWidth > 0 ? PTheme.line : PTheme.lineSoft
    }

    component VSep: Item {
        width: 1
        height: 28
        Rectangle {
            anchors.centerIn: parent
            width: 1
            height: 18
            color: PTheme.line
        }
    }

    // ------------------------------------------------------------ menu + marca
    PIconButton {
        id: menuBtn
        anchors.left: parent.left
        anchors.leftMargin: 6
        anchors.verticalCenter: parent.verticalCenter
        iconName: "menu"
        buttonSize: 28
        iconSize: 15
        variant: "ghost"
        selected: mainMenu.visible
        tooltip: "Menú principal (DEMO)"
        accessibleName: "Abrir menú principal"
        onClicked: mainMenu.visible ? mainMenu.close() : mainMenu.open()
    }
    Item {
        id: logoWrap
        anchors.left: menuBtn.right
        anchors.leftMargin: 5
        anchors.verticalCenter: parent.verticalCenter
        width: 22
        height: 22
        Rectangle {
            anchors.fill: parent
            radius: PTheme.controlRadius
            color: PTheme.accent
            Text {
                anchors.centerIn: parent
                text: "D"
                color: PTheme.accentOn
                font.family: PTheme.fontFamily
                font.pixelSize: 13
                font.weight: Font.Bold
            }
        }
    }
    Text {
        id: brandText
        anchors.left: logoWrap.right
        anchors.leftMargin: 6
        anchors.verticalCenter: parent.verticalCenter
        text: "DAWAI"
        color: PTheme.text
        font.family: PTheme.fontFamily
        font.pixelSize: 12
        font.weight: Font.Bold
        font.letterSpacing: 0.8
    }

    VSep { id: sepBrand; anchors.left: brandText.right; anchors.leftMargin: 8; anchors.verticalCenter: parent.verticalCenter }

    // ------------------------------------------------------- proyecto + estado
    Item {
        id: projectBlock
        anchors.left: sepBrand.right
        anchors.leftMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        width: Math.min(168, Math.max(108, root.width * 100 / 1280))
        height: 32
        Column {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width
            spacing: 1
            Text {
                width: parent.width
                text: root.projectName
                color: PTheme.text
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontBody
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Item {
                width: parent.width
                height: 13
                PBadge {
                    id: demoBadge
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    text: "DEMO"
                    tone: "accent"
                    compact: true
                }
                Text {
                    anchors.left: demoBadge.right
                    anchors.leftMargin: 5
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.projectTag
                    color: PTheme.text2
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    elide: Text.ElideRight
                }
            }
        }
    }

    VSep { id: sepProject; anchors.left: projectBlock.right; anchors.leftMargin: 7; anchors.verticalCenter: parent.verticalCenter }

    // --------------------------------------------------------------- undo/redo
    Item {
        id: undoCluster
        anchors.left: sepProject.right
        anchors.leftMargin: 5
        anchors.verticalCenter: parent.verticalCenter
        width: undoRow.implicitWidth
        height: 28
        Row {
            id: undoRow
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            PIconButton {
                iconName: "undo-2"; buttonSize: 27; iconSize: 14; variant: "ghost"
                enabled: root.historyStep > 0
                tooltip: "Deshacer (DEMO)"; accessibleName: "Deshacer"
                onClicked: root.undoClicked()
            }
            PIconButton {
                iconName: "redo-2"; buttonSize: 27; iconSize: 14; variant: "ghost"
                enabled: root.historyStep < 4
                tooltip: "Rehacer (DEMO)"; accessibleName: "Rehacer"
                onClicked: root.redoClicked()
            }
        }
    }

    VSep { id: sepUndo; anchors.left: undoCluster.right; anchors.leftMargin: 7; anchors.verticalCenter: parent.verticalCenter }

    // ---------------------------------------------------------------- transporte
    Item {
        id: transportCluster
        anchors.left: sepUndo.right
        anchors.leftMargin: 6
        anchors.verticalCenter: parent.verticalCenter
        width: transportRow.implicitWidth
        height: 28
        Row {
            id: transportRow
            anchors.verticalCenter: parent.verticalCenter
            spacing: 3
            PIconButton {
                iconName: "play"
                buttonSize: 28
                iconSize: 14
                variant: root.playing ? "accent" : "surface"
                tooltip: "Reproducir (DEMO)"
                accessibleName: "Reproducir"
                onClicked: root.playClicked()
            }
            PIconButton {
                iconName: "pause"
                buttonSize: 28
                iconSize: 14
                variant: "ghost"
                selected: root.paused
                tooltip: "Pausa (DEMO)"
                accessibleName: "Pausa"
                onClicked: root.pauseClicked()
            }
            PIconButton {
                iconName: "square"
                buttonSize: 28
                iconSize: 12
                variant: "ghost"
                tooltip: "Detener (DEMO)"
                accessibleName: "Detener"
                onClicked: root.stopClicked()
            }
            PIconButton {
                iconName: "circle"
                buttonSize: 28
                iconSize: 13
                variant: root.recording ? "danger" : "ghost"
                iconColorOverride: root.recording ? PTheme.accentOn : PTheme.red
                tooltip: "Grabar (DEMO)"
                accessibleName: "Grabar"
                onClicked: root.recordClicked()
            }
        }
    }

    VSep { id: sepTransport; anchors.left: transportCluster.right; anchors.leftMargin: 7; anchors.verticalCenter: parent.verticalCenter }

    // ---------------------------------------------------------------- BPM + POS
    Item {
        id: bpmPosBlock
        anchors.left: sepTransport.right
        anchors.leftMargin: 7
        anchors.verticalCenter: parent.verticalCenter
        width: 164
        height: 28

        Text {
            id: bpmCaption
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            text: "BPM"
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.4
        }
        Text {
            id: bpmValue
            anchors.left: bpmCaption.right
            anchors.leftMargin: 5
            anchors.verticalCenter: parent.verticalCenter
            text: root.bpm.toFixed(1)
            color: PTheme.text
            font.family: PTheme.fontFamily
            font.pixelSize: 13
            font.weight: Font.DemiBold
            font.features: ({ "tnum": 1 })
        }
        Rectangle {
            id: bpmDivider
            anchors.left: bpmValue.right
            anchors.leftMargin: 7
            anchors.verticalCenter: parent.verticalCenter
            width: 1
            height: 14
            color: PTheme.line
        }
        Text {
            id: posCaption
            anchors.left: bpmDivider.right
            anchors.leftMargin: 7
            anchors.verticalCenter: parent.verticalCenter
            text: "POS"
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.4
        }
        Text {
            id: posValue
            anchors.left: posCaption.right
            anchors.leftMargin: 5
            anchors.verticalCenter: parent.verticalCenter
            text: root.positionText
            color: PTheme.text
            font.family: PTheme.fontFamily
            font.pixelSize: 13
            font.weight: Font.DemiBold
            font.features: ({ "tnum": 1 })
        }
    }

    VSep { id: sepBpm; anchors.left: bpmPosBlock.right; anchors.leftMargin: 7; anchors.verticalCenter: parent.verticalCenter }

    // ------------------------------------------------------------- snap/cuant.
    Item {
        id: snapBlock
        anchors.left: sepBpm.right
        anchors.leftMargin: 6
        anchors.verticalCenter: parent.verticalCenter
        width: snapRow.implicitWidth
        height: 28
        Row {
            id: snapRow
            anchors.verticalCenter: parent.verticalCenter
            spacing: 4
            PSelect {
                prefix: "Snap"
                options: "1/1|1/2|1/4|1/8|1/16|1/32"
                currentIndex: root.snapIndex
                tooltip: "Rejilla de ajuste (DEMO)"
                accessibleName: "Snap"
                onOptionSelected: (index) => root.snapSelected(index)
            }
            PSelect {
                prefix: "Cuant."
                options: "1/1|1/2|1/4|1/8|1/16|1/32"
                currentIndex: root.quantizeIndex
                tooltip: "Cuantización MIDI (DEMO)"
                accessibleName: "Cuantización"
                onOptionSelected: (index) => root.quantizeSelected(index)
            }
        }
    }

    // ------------------------------------------------------- master (derecha)
    Item {
        id: masterBlock
        anchors.right: sepMasterLeft.left
        anchors.rightMargin: 7
        anchors.verticalCenter: parent.verticalCenter
        width: 104
        height: 28
        Item {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: 13
            Text {
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                text: "MASTER"
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                font.weight: Font.DemiBold
                font.letterSpacing: 0.6
            }
            Text {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                text: root.masterLevelDb.toFixed(1) + " dB"
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                font.features: ({ "tnum": 1 })
            }
        }
        PMeter {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.topMargin: 16
            height: 8
            orientation: Qt.Horizontal
            segments: 20
            levelDb: root.masterLevelDb
            holdDb: root.masterHoldDb
            accessibleName: "Medidor master (DEMO)"
        }
    }
    VSep { id: sepMasterLeft; anchors.right: togglesWrap.left; anchors.rightMargin: 7; anchors.verticalCenter: parent.verticalCenter }

    // ---------------------------------------------------------- toggles paneles
    Item {
        id: togglesWrap
        anchors.right: workspaceBlock.left
        anchors.rightMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        width: toggleRow.implicitWidth
        height: 28
        Row {
            id: toggleRow
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            PIconButton {
                iconName: "panel-left"; buttonSize: 24; iconSize: 13; variant: "ghost"
                selected: root.leftVisible
                tooltip: "Mostrar/ocultar navegador (DEMO)"
                accessibleName: "Alternar navegador"
                onClicked: root.toggleLeft()
            }
            PIconButton {
                iconName: "panel-bottom"; buttonSize: 24; iconSize: 13; variant: "ghost"
                selected: root.bottomVisible
                tooltip: "Mostrar/ocultar panel inferior (DEMO)"
                accessibleName: "Alternar panel inferior"
                onClicked: root.toggleBottom()
            }
            PIconButton {
                iconName: "panel-right"; buttonSize: 24; iconSize: 13; variant: "ghost"
                selected: root.rightVisible
                tooltip: "Mostrar/ocultar panel derecho (DEMO)"
                accessibleName: "Alternar panel derecho"
                onClicked: root.toggleRight()
            }
        }
    }

    // --------------------------------------------------------------- workspace
    Item {
        id: workspaceBlock
        anchors.right: parent.right
        anchors.rightMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        width: 12 + workspaceSelect.implicitWidth
        height: 28
        Rectangle {
            id: dirtyDot
            visible: root.workspaceDirty
            anchors.left: parent.left
            anchors.leftMargin: 1
            anchors.verticalCenter: parent.verticalCenter
            width: 5
            height: 5
            radius: 2.5
            color: PTheme.accent
        }
        PSelect {
            id: workspaceSelect
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            options: "Production|Composition|Sound Design|Mixing|AI Production|Mastering|Custom"
            currentIndex: root.workspaceIndex
            accentValue: root.workspaceDirty
            tooltip: "Espacio de trabajo (guardado por workspace) — DEMO"
            accessibleName: "Workspace"
            onOptionSelected: (index) => root.workspaceSelected(index)
        }
    }

    // ------------------------------------------------------- menu principal
    Popup {
        id: mainMenu
        parent: root
        x: 6
        y: root.height + 2
        width: 252
        padding: 0
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        background: Rectangle {
            color: PTheme.bg2
            border.color: PTheme.lineStrong
            border.width: 1
            radius: PTheme.panelRadius
        }
        contentItem: Column {
            width: mainMenu.width - 2
            Repeater {
                model: root.menuModel
                delegate: Column {
                    width: parent.width
                    Rectangle {
                        visible: index === 0 || root.menuModel[index - 1].group !== modelData.group
                        width: parent.width
                        height: visible ? 1 : 0
                        color: PTheme.line
                        opacity: index === 0 ? 0 : 1
                    }
                    Text {
                        visible: index === 0 || root.menuModel[index - 1].group !== modelData.group
                        height: visible ? 22 : 0
                        x: 10
                        verticalAlignment: Text.AlignBottom
                        bottomPadding: 4
                        text: modelData.group
                        color: PTheme.text2
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        font.weight: Font.DemiBold
                        font.letterSpacing: 0.5
                    }
                    Rectangle {
                        width: parent.width
                        height: 27
                        radius: 2
                        color: itemMouse.containsMouse ? PTheme.hover : "transparent"
                        SvgIcon {
                            anchors.left: parent.left
                            anchors.leftMargin: 10
                            anchors.verticalCenter: parent.verticalCenter
                            name: modelData.icon
                            color: PTheme.text2
                            width: 13
                            height: 13
                        }
                        Text {
                            anchors.left: parent.left
                            anchors.leftMargin: 31
                            anchors.right: shortcutLabel.left
                            anchors.rightMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData.label
                            color: PTheme.text
                            font.family: PTheme.fontFamily
                            font.pixelSize: PTheme.fontCaption
                            elide: Text.ElideRight
                        }
                        Text {
                            id: shortcutLabel
                            anchors.right: parent.right
                            anchors.rightMargin: 10
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData.shortcut
                            color: PTheme.text2
                            font.family: PTheme.fontFamily
                            font.pixelSize: PTheme.fontMicro
                        }
                        MouseArea {
                            id: itemMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                mainMenu.close()
                                root.menuChosen(modelData.action)
                            }
                        }
                    }
                }
            }
            Item { width: 1; height: 4 }
        }
    }
}
