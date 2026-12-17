import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Panel derecho: resumen compacto de AI Producer (DEMO). No es un chatbot;
// muestra estado del agente/proveedor, objetivo, plan, aprobaciones, actividad
// y trabajo en curso. La consola completa vive en AiProducerView.
Item {
    id: root
    property int aiMode: 1
    readonly property var modeNames: ["Manual", "Copilot", "Autopilot"]
    readonly property var modeDescriptions: [
        "Control manual; la IA no propone ni ejecuta.",
        "Propone plan y cambios; requieren tu aprobación.",
        "Ejecutaría pasos permitidos con límites, cancelación y undo."
    ]
    readonly property var planStates: ["Listo", "Propuesto", "Aprobación", "Pendiente"]
    readonly property var planTones: [PTheme.green, PTheme.blue, PTheme.yellow, PTheme.text3]

    signal notify(string message)
    signal openAiCenterRequested()
    signal activityRequested()

    function selectMode(index) {
        root.aiMode = index
        root.notify("Modo " + (root.modeNames[index] || "Manual") + " — conceptual, sin ejecución real")
    }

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

            // Estado del modo + conexiones
            Item {
                width: parent.width
                height: 132
                PBadge { x: 12; y: 8; text: "SIN CONEXIÓN REAL"; tone: "yellow"; compact: true }
                Text { x: 12; y: 26; text: "Modo de producción"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                PSegmented {
                    x: 12; y: 42
                    width: parent.width - 24
                    height: 21
                    compact: true
                    fullWidth: true
                    options: "Manual|Copilot|Autopilot"
                    currentIndex: root.aiMode
                    onSelected: (index) => root.selectMode(index)
                }
                Text {
                    x: 12; y: 68
                    width: parent.width - 24
                    text: root.modeDescriptions[root.aiMode] || ""
                    color: PTheme.text2
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    elide: Text.ElideRight
                }
                Rectangle { x: 12; y: 84; width: parent.width - 24; height: 1; color: PTheme.lineSoft }
                Text { x: 12; y: 91; text: "Proveedor LLM"; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                Text { anchors.right: parent.right; anchors.rightMargin: 12; y: 91; text: "Ninguno (opcional)"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                Text { x: 12; y: 106; text: "Agentes MCP / API"; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                Text { anchors.right: parent.right; anchors.rightMargin: 12; y: 106; text: "No conectados (Fase 2B)"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                Text { x: 12; y: 121; text: "Tutor local"; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                Text { anchors.right: parent.right; anchors.rightMargin: 12; y: 121; text: "Reglas · no es un LLM"; color: PTheme.blue; font.family: PTheme.fontFamily; font.pixelSize: 9 }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Objetivo
            Item {
                width: parent.width
                height: 72
                Text { x: 12; y: 8; text: "OBJETIVO"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                Rectangle {
                    x: 12; y: 24
                    width: parent.width - 24
                    height: 40
                    radius: 3
                    color: PTheme.inset
                    border.width: 1
                    border.color: PTheme.lineSoft
                    Text {
                        anchors.fill: parent
                        anchors.margins: 5
                        text: "Equilibrar la mezcla de Demo Fase 2: medios, picos del master y dinámica."
                        color: PTheme.text
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        wrapMode: Text.WordWrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                    }
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Plan
            Item {
                width: parent.width
                height: 86
                Text { x: 12; y: 8; text: "PLAN PROPUESTO"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                Text { anchors.right: parent.right; anchors.rightMargin: 12; y: 8; text: "4 pasos · sin ejecutar"; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                Repeater {
                    model: [
                        "Revisar estructura y niveles",
                        "Proponer EQ y compresión",
                        "Definir cadena de master",
                        "Aplicar con undo y reevaluar"
                    ]
                    delegate: Item {
                        x: 12
                        y: 24 + index * 15
                        width: col.width - 24
                        height: 14
                        Rectangle { anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; width: 5; height: 5; radius: 2.5; color: root.planTones[index] }
                        Text { anchors.left: parent.left; anchors.leftMargin: 11; anchors.right: stateTxt.left; anchors.rightMargin: 4; anchors.verticalCenter: parent.verticalCenter; text: modelData; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight }
                        Text { id: stateTxt; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; text: root.planStates[index]; color: root.planTones[index]; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                    }
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Aprobaciones
            Item {
                width: parent.width
                height: 76
                Text { x: 12; y: 8; text: "APROBACIONES"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                Text { anchors.right: parent.right; anchors.rightMargin: 12; y: 8; text: "1 pendiente"; color: PTheme.yellow; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                Text { x: 12; y: 24; text: "Aplicar 2 cambios propuestos a la mezcla"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.Medium; elide: Text.ElideRight; width: parent.width - 24 }
                Text { x: 12; y: 38; text: "Volumen Melodía · Envío Voz guía"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                Row {
                    x: 12; y: 51
                    width: parent.width - 24
                    spacing: 5
                    PButton {
                        width: (parent.width - 5) / 2
                        compact: true
                        variant: "ghost"
                        iconName: "check"
                        text: "Aprobar"
                        tooltip: "Aprobar cambios propuestos (DEMO)"
                        onClicked: root.notify("Cambios aprobados (DEMO) — no se aplican realmente en el prototipo")
                    }
                    PButton {
                        width: (parent.width - 5) / 2
                        compact: true
                        variant: "ghost"
                        iconName: "x"
                        text: "Rechazar"
                        tooltip: "Rechazar cambios propuestos (DEMO)"
                        onClicked: root.notify("Cambios rechazados (DEMO) — no se aplica ningún cambio")
                    }
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Actividad reciente
            Item {
                width: parent.width
                height: 90
                Text { x: 12; y: 8; text: "ACTIVIDAD RECIENTE"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                Repeater {
                    model: [
                        { t: "10:42", text: "Aprobación pendiente de 2 cambios (DEMO)", c: PTheme.yellow },
                        { t: "10:41", text: "Plan de mezcla propuesto (DEMO)", c: PTheme.blue },
                        { t: "10:39", text: "Tutor local (reglas) · respuesta de ejemplo", c: PTheme.blue }
                    ]
                    delegate: Item {
                        x: 12
                        y: 23 + index * 15
                        width: col.width - 24
                        height: 14
                        Text { anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; width: 28; text: modelData.t; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9; font.features: ({ "tnum": 1 }) }
                        Rectangle { x: 32; anchors.verticalCenter: parent.verticalCenter; width: 4; height: 4; radius: 2; color: modelData.c }
                        Text { anchors.left: parent.left; anchors.leftMargin: 40; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; text: modelData.text; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight }
                    }
                }
                PButton {
                    x: 12; y: 69
                    compact: true
                    variant: "ghost"
                    iconName: "activity"
                    text: "Ver toda la actividad"
                    onClicked: root.activityRequested()
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Trabajo en curso
            Item {
                width: parent.width
                height: 56
                Text { x: 12; y: 8; text: "TRABAJO EN CURSO"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 0.6 }
                Text { x: 12; y: 23; text: "Renderizar master"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                Text { anchors.right: parent.right; anchors.rightMargin: 12; y: 23; text: "62% (DEMO)"; color: PTheme.accent; font.family: PTheme.fontFamily; font.pixelSize: 9; font.features: ({ "tnum": 1 }) }
                PProgress { x: 12; y: 38; width: parent.width - 24; height: 4; value: 0.62; accessibleName: "Progreso de Renderizar master (DEMO)" }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Acciones
            Item {
                width: parent.width
                height: 64
                PButton {
                    x: 12; y: 8
                    width: parent.width - 24
                    compact: true
                    iconName: "brain"
                    text: "Abrir consola AI Producer"
                    tooltip: "Mostrar el prototipo completo de AI Producer en el área central"
                    onClicked: root.openAiCenterRequested()
                }
                PButton {
                    x: 12; y: 34
                    width: parent.width - 24
                    compact: true
                    variant: "ghost"
                    iconName: "x"
                    text: "Cancelar lote (DEMO)"
                    tooltip: "Cancelar el lote de operaciones de ejemplo (DEMO, sin efecto real)"
                    onClicked: root.notify("Lote cancelado (DEMO) — no existían operaciones reales en ejecución")
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }
            Item {
                width: parent.width
                height: 40
                Text {
                    x: 12; y: 8
                    width: parent.width - 24
                    text: "Prototipo sin ejecución real: MCP/LLM no conectados; el tutor local usa reglas. La consola completa está en la vista AI Producer."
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
