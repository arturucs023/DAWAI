import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Panel derecho: Masterizacion (DEMO). Objetivo de sonoridad generico
// (sin sesgo de genero), metricas de ejemplo, cadena master y acciones.
Item {
    id: root
    property int targetIndex: 0
    readonly property var targets: ["-14 LUFS (streaming)", "-16 LUFS (podcast)", "-23 LUFS (broadcast)", "Personalizado"]

    signal notify(string message)
    signal openMasterChainRequested()

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: Math.max(height, col.height)
        ScrollBar.vertical: ScrollBar { policy: flick.contentHeight > flick.height + 1 ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff; width: 6 }

        Column {
            id: col
            width: flick.width

            Item {
                width: parent.width
                height: 40
                Text {
                    x: 12; y: 8
                    width: parent.width - 24
                    text: "Masterización DEMO: mediciones y render ilustrativos; sin audio real ni archivos escritos."
                    color: PTheme.text3
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    wrapMode: Text.WordWrap
                    lineHeight: 1.1
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Objetivo de sonoridad
            Item {
                width: parent.width
                height: 68
                Text { x: 12; y: 8; text: "OBJETIVO DE SONORIDAD"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                PSelect {
                    x: 12; y: 26
                    width: parent.width - 24
                    options: "-14 LUFS (streaming)|-16 LUFS (podcast)|-23 LUFS (broadcast)|Personalizado"
                    currentIndex: root.targetIndex
                    tooltip: "Objetivo de sonoridad de entrega (sin sesgo de género) — DEMO"
                    accessibleName: "Objetivo de sonoridad"
                    onOptionSelected: (index) => {
                        root.targetIndex = index
                        root.notify("Objetivo de sonoridad: " + root.targets[index] + " (DEMO)")
                    }
                }
                Text { x: 12; y: 54; text: "Contexto de entrega configurable por el usuario, no por género musical."; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight; width: parent.width - 24 }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Metricas
            Item {
                width: parent.width
                height: 150
                Text { x: 12; y: 8; text: "SONORIDAD MEDIDA (DEMO)"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                Item {
                    x: 12; y: 26; width: parent.width - 24; height: 36
                    Text { anchors.left: parent.left; text: "Integrada"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                    Text { anchors.right: parent.right; text: "-14.2 LUFS"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 12; font.weight: Font.DemiBold; font.features: ({ "tnum": 1 }) }
                    PProgress { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 4; value: 0.72; color: PTheme.accent; accessibleName: "Sonoridad integrada (DEMO)" }
                }
                Item {
                    x: 12; y: 66; width: parent.width - 24; height: 36
                    Text { anchors.left: parent.left; text: "True Peak"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                    Text { anchors.right: parent.right; text: "-1.0 dBTP"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 12; font.weight: Font.DemiBold; font.features: ({ "tnum": 1 }) }
                    PProgress { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 4; value: 0.86; color: PTheme.green; accessibleName: "True Peak (DEMO)" }
                }
                Item {
                    x: 12; y: 106; width: parent.width - 24; height: 36
                    Text { anchors.left: parent.left; text: "Rango (LRA)"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                    Text { anchors.right: parent.right; text: "6.4 LU"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 12; font.weight: Font.DemiBold; font.features: ({ "tnum": 1 }) }
                    PProgress { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 4; value: 0.48; color: PTheme.blue; accessibleName: "Rango de sonoridad (DEMO)" }
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Cadena master
            Item {
                width: parent.width
                height: 152
                Text { x: 12; y: 8; text: "CADENA MASTER"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                Repeater {
                    model: [
                        { name: "EQ maestro", sub: "4 bandas · curva maestra", icon: "sliders-horizontal", c: PTheme.green },
                        { name: "Compresor multibanda", sub: "3 bandas · pegamento suave", icon: "activity", c: PTheme.yellow },
                        { name: "Limitador", sub: "True peak · techo −1.0 dB", icon: "shield", c: PTheme.accent }
                    ]
                    delegate: Item {
                        x: 12
                        y: 25 + index * 29
                        width: col.width - 24
                        height: 27
                        Rectangle { x: 0; y: 1; width: 16; height: 16; radius: 3; color: PTheme.bg2; SvgIcon { anchors.centerIn: parent; name: modelData.icon; color: modelData.c; width: 10; height: 10 } }
                        Text { x: 23; y: 0; width: parent.width - 23; text: modelData.name; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 10; font.weight: Font.Medium; elide: Text.ElideRight }
                        Text { x: 23; y: 13; width: parent.width - 23; text: modelData.sub; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight }
                    }
                }
                PButton {
                    x: 12; y: 122
                    compact: true
                    variant: "ghost"
                    iconName: "cpu"
                    text: "Abrir cadena Master en Device Rack"
                    tooltip: "Abrir el workspace Mastering con la cadena master en el área central"
                    onClicked: root.openMasterChainRequested()
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Acciones
            Item {
                width: parent.width
                height: 80
                PButton {
                    x: 12; y: 8
                    width: parent.width - 24
                    compact: true
                    iconName: "gauge"
                    text: "Analizar sonoridad (DEMO)"
                    tooltip: "Análisis de ejemplo; sin audio real en el prototipo"
                    onClicked: root.notify("Analizar sonoridad — acción DEMO sin audio real")
                }
                PButton {
                    x: 12; y: 34
                    width: parent.width - 24
                    compact: true
                    variant: "accent"
                    iconName: "audio-lines"
                    text: "Renderizar master (DEMO)"
                    tooltip: "Render de ejemplo; no se escriben archivos (render.master real en Fase 5+)"
                    onClicked: root.notify("Renderizar master — DEMO sin audio; el render real usará render.master en Fase 5+")
                }
                Text {
                    x: 12; y: 62
                    width: parent.width - 24
                    text: "La exportación real pedirá ruta permitida y confirmación."
                    color: PTheme.text3
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    elide: Text.ElideRight
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }
            Item {
                width: parent.width
                height: 42
                Text {
                    x: 12; y: 8
                    width: parent.width - 24
                    text: "Medición real (LUFS/True Peak/LRA) y render offline llegarán con las fases de audio/masterización; aquí solo se prototipa la UX."
                    color: PTheme.text3
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    wrapMode: Text.WordWrap
                    lineHeight: 1.08
                }
            }
        }
    }
}
