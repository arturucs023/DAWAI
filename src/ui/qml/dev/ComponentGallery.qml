// Galería de componentes del sistema de diseño (SOLO DESARROLLO, --dev-gallery).
// No forma parte del flujo de producto ni muestra funcionalidades simuladas:
// los valores de faders/knobs/medidores son datos DEMO etiquetados como tales.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: gallery
    objectName: "componentGallery"
    visible: true
    width: 1280
    height: 860
    minimumWidth: 980
    minimumHeight: 640
    title: "DAWAI Studio — Galería de componentes (dev)"
    color: Theme.bg0

    property real demoFader: 12.5
    property real demoKnob: -0.25
    property string demoDialogResult: "sin interacción"
    property var demoIcons: [
        "play", "pause", "square", "circle", "skip-back", "volume-2", "audio-lines", "audio-waveform",
        "sliders-horizontal", "headphones", "mic", "piano", "list-music", "library", "layers", "folder",
        "folder-open", "save", "search", "plus", "minus", "x", "check", "info", "undo-2", "redo-2",
        "rotate-ccw", "panel-left", "panel-right", "panel-top", "layout-grid", "move-horizontal", "copy",
        "scissors", "zoom-in", "zoom-out", "maximize-2", "trash", "settings", "sparkles", "graduation-cap",
        "bot", "chevron-left", "chevron-right", "chevron-down", "loader-circle", "circle-check", "octagon-x"
    ]

    component GalleryCard: Rectangle {
        id: card
        property string title: ""
        default property alias content: body.data
        width: galleryContent.width
        height: cardColumn.implicitHeight + 28
        color: Theme.panel
        radius: Theme.radiusCard
        border.color: Theme.line
        border.width: 1
        ColumnLayout {
            id: cardColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 14
            spacing: 10
            DSectionHeader { text: card.title }
            Item {
                id: body
                Layout.fillWidth: true
                implicitHeight: childrenRect.height
                implicitWidth: 100
            }
        }
    }

    Rectangle {
        id: galleryTop
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: 48
        color: Theme.panel
        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: Theme.line }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 14
            anchors.rightMargin: 14
            spacing: 10
            Rectangle {
                width: 26; height: 26; radius: 5; color: Theme.accent
                Text { anchors.centerIn: parent; text: "D"; color: Theme.bg0; font.family: Theme.fontFamily; font.pixelSize: 16; font.weight: Font.Bold }
            }
            Text { text: "DAWAI"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: 16; font.weight: Font.Bold; font.letterSpacing: 1.1 }
            Text { text: "Sistema de diseño · Fase 2"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption }
            Item { Layout.fillWidth: true }
            Rectangle {
                radius: Theme.radiusControl
                color: Theme.accentMuted
                border.color: Theme.accent
                border.width: 1
                implicitWidth: 188
                implicitHeight: 22
                Text { anchors.centerIn: parent; text: "GALERÍA DEV · DATOS DEMO"; color: Theme.accent; font.family: Theme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
            }
        }
    }

    ScrollView {
        id: scroll
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: galleryTop.bottom
        anchors.bottom: galleryStatus.top
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        Column {
            id: galleryContent
            x: 24
            y: 18
            width: Math.max(860, scroll.availableWidth - 48)
            spacing: 16

            // --- Identidad / tipografía / paleta ---
            GalleryCard {
                title: "Identidad tipográfica y paleta (Inter · tokens)"
                RowLayout {
                    width: parent.width
                    spacing: 24
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Text { text: "DAWAI Studio"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeDisplay; font.weight: Font.DemiBold }
                        Text { text: "Título de vista — Inter SemiBold 13"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeTitle; font.weight: Font.DemiBold }
                        Text { text: "Cuerpo — Inter Regular 13, alta densidad sin saturación."; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeBody }
                        Text { text: "Caption / metadato — Inter Regular 11"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption }
                        Text { text: "1234.5 dB · 128.00 BPM · 004812 ticks"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeNumeric; font.weight: Font.Medium; font.features: ({ "tnum": 1 }) }
                    }
                    Flow {
                        Layout.preferredWidth: 420
                        spacing: 8
                        Repeater {
                            model: [
                                { n: "bg0", c: Theme.bg0 }, { n: "bg1", c: Theme.bg1 }, { n: "panel", c: Theme.panel },
                                { n: "panel2", c: Theme.panel2 }, { n: "line", c: Theme.line }, { n: "lineStrong", c: Theme.lineStrong },
                                { n: "text", c: Theme.text }, { n: "textSecondary", c: Theme.textSecondary }, { n: "accent", c: Theme.accent },
                                { n: "accentHover", c: Theme.accentHover }, { n: "green", c: Theme.green }, { n: "blue", c: Theme.blue }, { n: "red", c: Theme.red }
                            ]
                            delegate: Column {
                                spacing: 3
                                Rectangle { width: 52; height: 26; radius: 4; color: modelData.c; border.color: Theme.lineStrong; border.width: 1 }
                                Text { text: modelData.n; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: 9 }
                            }
                        }
                        Repeater {
                            model: 8
                            delegate: Rectangle {
                                width: 30; height: 10; radius: 2; color: Theme.trackColor(index)
                            }
                        }
                    }
                }
            }

            // --- Botones, tabs e iconos Lucide ---
            GalleryCard {
                title: "Controles compactos e iconografía Lucide"
                ColumnLayout {
                    width: parent.width
                    spacing: 12
                    RowLayout {
                        spacing: 8
                        DButton { text: "Primario"; variant: "primary"; iconName: "play" }
                        DButton { text: "Secundario"; variant: "secondary"; iconName: "save" }
                        DButton { text: "Fantasma"; variant: "ghost"; iconName: "search" }
                        DButton { text: "Peligro"; variant: "danger"; iconName: "trash" }
                        DButton { text: "Toggle"; variant: "toggle"; selected: true; iconName: "check" }
                        DButton { text: "Toggle"; variant: "toggle"; selected: false }
                        DButton { text: "Deshabilitado"; variant: "secondary"; enabled: false; tooltip: "Estado deshabilitado con motivo visible" }
                        DButton { text: "Compacto"; variant: "secondary"; compact: true; iconName: "plus" }
                    }
                    RowLayout {
                        spacing: 8
                        DIconButton { iconName: "play"; variant: "primary"; tooltip: "Play (demo)"; accessibleName: "Play demo" }
                        DIconButton { iconName: "pause"; variant: "secondary"; tooltip: "Pausa (demo)"; accessibleName: "Pausa demo" }
                        DIconButton { iconName: "square"; variant: "ghost"; tooltip: "Stop (demo)"; accessibleName: "Stop demo" }
                        DIconButton { iconName: "trash"; variant: "danger"; tooltip: "Eliminar (demo)"; accessibleName: "Eliminar demo" }
                        DIconButton { iconName: "sliders-horizontal"; variant: "ghost"; selected: true; tooltip: "Seleccionado (demo)"; accessibleName: "Ajustes demo" }
                        DIconButton { iconName: "settings"; variant: "ghost"; enabled: false; tooltip: "Deshabilitado"; accessibleName: "Ajustes deshabilitados" }
                        Rectangle { width: 1; height: 24; color: Theme.line; Layout.leftMargin: 6; Layout.rightMargin: 6 }
                        DTab { text: "Arrangement"; iconName: "layers"; selected: true }
                        DTab { text: "Mixer"; meta: "12" }
                        DTab { text: "Learn"; iconName: "graduation-cap" }
                    }
                    Flow {
                        width: parent.width
                        spacing: 6
                        Repeater {
                            model: gallery.demoIcons
                            delegate: Rectangle {
                                width: 30; height: 30; radius: 4; color: iconMouse.containsMouse ? Theme.panel2 : "transparent"
                                SvgIcon { anchors.centerIn: parent; name: modelData; color: iconMouse.containsMouse ? Theme.text : Theme.textSecondary; width: 16; height: 16 }
                                MouseArea { id: iconMouse; anchors.fill: parent; hoverEnabled: true }
                                ToolTip.visible: iconMouse.containsMouse
                                ToolTip.text: modelData
                                ToolTip.delay: 300
                            }
                        }
                    }
                }
            }

            // --- Controles de producción (DEMO) ---
            GalleryCard {
                title: "Controles de producción — valores DEMO etiquetados (sin audio ni proyecto reales)"
                RowLayout {
                    width: parent.width
                    spacing: 28

                    RowLayout {
                        spacing: 10
                        DFader {
                            implicitHeight: 172
                            value: gallery.demoFader
                            onMoved: (v) => gallery.demoFader = v
                            onCommitted: (v) => gallery.demoFader = v
                            accessibleName: "Fader demo"
                        }
                        ColumnLayout {
                            spacing: 4
                            DSectionHeader { text: "DFader" }
                            Text { text: (gallery.demoFader >= 0 ? "+" : "") + gallery.demoFader.toFixed(1) + " dB (demo)"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeNumeric; font.weight: Font.DemiBold; font.features: ({ "tnum": 1 }) }
                            Text { text: "Arrastra, rueda, flechas,\nShift = x10, doble clic = 0.\nRango -60..+24 dB"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; lineHeight: 1.2 }
                        }
                    }

                    RowLayout {
                        spacing: 10
                        DKnob {
                            implicitWidth: 46
                            implicitHeight: 46
                            value: gallery.demoKnob
                            onMoved: (v) => gallery.demoKnob = v
                            onCommitted: (v) => gallery.demoKnob = v
                            accessibleName: "Pan demo"
                        }
                        ColumnLayout {
                            spacing: 4
                            DSectionHeader { text: "DKnob" }
                            Text { text: (gallery.demoKnob >= 0 ? "+" : "") + gallery.demoKnob.toFixed(2) + " pan (demo)"; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeNumeric; font.weight: Font.DemiBold; font.features: ({ "tnum": 1 }) }
                            Text { text: "Arrastra vertical, rueda,\nflechas y doble clic = 0."; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; lineHeight: 1.2 }
                        }
                    }

                    ColumnLayout {
                        spacing: 6
                        DSectionHeader { text: "DMeter (DEMO)" }
                        RowLayout {
                            spacing: 10
                            DMeter { implicitWidth: 12; implicitHeight: 96; levelDb: -9.5; holdDb: -4.0; accessibleName: "Medidor demo 1" }
                            DMeter { implicitWidth: 12; implicitHeight: 96; levelDb: -26.0; holdDb: -18.0; accessibleName: "Medidor demo 2" }
                            DMeter { implicitWidth: 12; implicitHeight: 96; levelDb: -0.1; holdDb: 0.0; accessibleName: "Medidor demo clipping" }
                            ColumnLayout {
                                spacing: 6
                                DMeter { implicitWidth: 150; implicitHeight: 9; levelDb: -9.5; holdDb: -4.0; accessibleName: "Medidor horizontal demo" }
                                Text { text: "verde < -15 dB\nacento -15..-5 dB\nrojo > -5 dB\npeak-hold 800 ms"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; lineHeight: 1.25 }
                            }
                        }
                    }

                    ColumnLayout {
                        spacing: 6
                        DSectionHeader { text: "DPanel" }
                        DPanel {
                            Layout.preferredWidth: 200
                            Layout.preferredHeight: 112
                            title: "Panel"
                            subtitle: "DEMO"
                            padding: 10
                            Item {
                                anchors.fill: parent
                                Text { anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; text: "Superficie panel\nborde line, radio 6"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; lineHeight: 1.25 }
                            }
                        }
                    }
                }
            }

            // --- Entradas, diálogos, toasts y estados ---
            GalleryCard {
                title: "Búsqueda, diálogos, notificaciones y estados"
                ColumnLayout {
                    width: parent.width
                    spacing: 12
                    RowLayout {
                        spacing: 16
                        DSearchField {
                            id: demoSearch
                            Layout.preferredWidth: 260
                            placeholder: "Buscar sample (demo)"
                            onAccepted: gallery.demoDialogResult = "búsqueda demo: " + text
                        }
                        DButton {
                            text: "Abrir diálogo demo"
                            variant: "secondary"
                            iconName: "info"
                            onClicked: demoDialog.open()
                        }
                        Text { text: "Resultado: " + gallery.demoDialogResult; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeCaption }
                    }
                    RowLayout {
                        spacing: 14
                        DToast { Layout.preferredWidth: 330; message: "Proyecto guardado (demo)"; severity: "success"; code: "OK" }
                        DToast { Layout.preferredWidth: 330; message: "No se pudo cargar el archivo (demo)"; severity: "error"; code: "IO_ERROR" }
                        DToast { Layout.preferredWidth: 330; message: "Solicitud sustituida por otra más reciente (demo)"; severity: "info"; code: "INFO" }
                    }
                    RowLayout {
                        spacing: 14
                        Rectangle {
                            width: 320; height: 132; color: Theme.bg1; radius: Theme.radiusCard; border.color: Theme.line; border.width: 1
                            DEmptyState {
                                anchors.centerIn: parent
                                width: 260
                                iconName: "layers"
                                title: "Estado vacío honesto"
                                description: "Explica por qué no hay contenido y la acción real disponible."
                                actionText: "Acción real"
                                actionIcon: "plus"
                                onActionClicked: gallery.demoDialogResult = "acción demo pulsada"
                            }
                        }
                        DSplitView {
                            width: 320; height: 132
                            orientation: Qt.Horizontal
                            Rectangle { SplitView.preferredWidth: 140; SplitView.minimumWidth: 70; color: Theme.panel2; radius: 4; Text { anchors.centerIn: parent; text: "Panel A\n(redimensionable)"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; horizontalAlignment: Text.AlignHCenter } }
                            Rectangle { SplitView.fillWidth: true; SplitView.minimumWidth: 70; color: Theme.panel; radius: 4; Text { anchors.centerIn: parent; text: "Panel B\n(redimensionable)"; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; horizontalAlignment: Text.AlignHCenter } }
                        }
                        ColumnLayout {
                            spacing: 6
                            DButton { text: "Botón con tooltip"; variant: "secondary"; compact: true; tooltip: "Tooltip estilizado (DButton/DIconButton/DTooltip)"; iconName: "info" }
                            Text { text: "Foco visible con Tab, estados hover/pressed/\ndisabled/selected, tooltips y contraste AA."; color: Theme.textSecondary; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSizeMicro; lineHeight: 1.25 }
                        }
                    }
                }
            }
        }
    }

    DStatusBar {
        id: galleryStatus
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        leftText: "Galería de componentes · solo desarrollo (--dev-gallery) · datos DEMO etiquetados"
        rightText: "DAWAI Studio · Fase 2 · vistas de producto pendientes de Fase 2A"
    }

    DDialog {
        id: demoDialog
        title: "Diálogo de ejemplo (DEMO)"
        message: "Así se presentan los diálogos del sistema: superficie panel, borde lineStrong y acciones primaria/secundaria. No ejecuta ninguna operación real."
        acceptText: "Aceptar demo"
        cancelText: "Cancelar"
        onAccepted: gallery.demoDialogResult = "diálogo aceptado (demo)"
        onRejected: gallery.demoDialogResult = "diálogo cancelado (demo)"
    }
}
