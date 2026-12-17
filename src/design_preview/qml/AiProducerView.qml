import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Prototipo Fase 2A: AI Producer — centro de control de produccion IA (DEMO).
// No es un chatbot: agrupa objetivo, plan, operaciones, cambios propuestos,
// agentes/conexiones, recursos, permisos, aprobaciones, evaluacion, actividad,
// trabajos, historial y estado de errores. No hay conexion MCP/LLM real ni
// ejecucion de comandos: el estado es ilustrativo y local al prototipo.
Item {
    id: root
    objectName: "aiProducerView"
    property int aiMode: 1 // 0 Manual | 1 Copilot | 2 Autopilot (conceptual)
    property bool jobCancelled: false
    property string approvalState: "" // "" | "approved" | "rejected"
    readonly property var stats: preview.stats
    readonly property string statsSummary: (stats.fixtureLoaded === true)
        ? (stats.fixtureTracks + " pistas · " + stats.fixtureClips + " clips · " + stats.fixtureNotes + " notas")
        : "Fixture no cargado (datos de respaldo)"
    readonly property var modeNames: ["Manual", "Copilot", "Autopilot"]
    readonly property var modeDescriptions: [
        "Solo control manual; la IA no propone ni ejecuta.",
        "Propone plan y cambios; requieren tu aprobación.",
        "Ejecutaría pasos permitidos con límites, cancelación y undo."
    ]

    readonly property var planSteps: [
        { title: "Revisar estructura, pistas y niveles", state: "Listo", tone: "green", icon: "circle-check" },
        { title: "Proponer EQ y compresión por pista", state: "Propuesto", tone: "blue", icon: "sparkles" },
        { title: "Definir cadena y objetivo de master", state: "Aprobación", tone: "yellow", icon: "shield" },
        { title: "Aplicar con undo y reevaluar", state: "Pendiente", tone: "neutral", icon: "clock" }
    ]
    readonly property var operations: [
        { name: "Analizar balance del master", detail: "Lectura · sin efectos secundarios", state: "Lista", tone: "blue" },
        { name: "Ajustar volumen de Melodía", detail: "−1.5 dB propuesto · reversible", state: "Aprobación", tone: "yellow" },
        { name: "Enviar Voz guía a Bus Reverb", detail: "−15.0 dB · usa un bus existente", state: "Aprobación", tone: "yellow" },
        { name: "Renderizar master", detail: "WAV 48 kHz · destino por confirmar", state: "En cola", tone: "neutral" }
    ]
    readonly property var changes: [
        { title: "Melodía · Volumen −4.8 → −6.3 dB", detail: "Propuesta DEMO · no aplicada" },
        { title: "Voz guía → Bus Reverb · −15.0 dB", detail: "Propuesta DEMO · no aplicada" }
    ]
    readonly property var agents: [
        { name: "Orquestador local (prototipo)", state: "Solo ejemplo", tone: "neutral", icon: "workflow" },
        { name: "Tutor local · reglas", state: "Reglas · no LLM", tone: "blue", icon: "graduation-cap" },
        { name: "Agentes MCP (externos)", state: "No conectados", tone: "outline", icon: "plug" },
        { name: "Agentes API / CLI", state: "No conectados", tone: "outline", icon: "terminal" },
        { name: "Proveedor LLM", state: "Ninguno (opcional)", tone: "outline", icon: "sparkles" }
    ]
    readonly property var permissions: [
        { name: "Lectura del proyecto", state: "Permitido", tone: "green", icon: "eye" },
        { name: "Edición (notas, mezcla)", state: "Requiere aprobación", tone: "yellow", icon: "sliders-horizontal" },
        { name: "Archivo / proyecto", state: "Solo directorios permitidos", tone: "neutral", icon: "folder" },
        { name: "Render / exportación", state: "Confirmar ruta", tone: "neutral", icon: "send" },
        { name: "Eliminar", state: "Confirmación reforzada", tone: "red", icon: "trash" }
    ]
    readonly property var activityLog: [
        { time: "10:42", text: "Aprobaciones · esperando decisión sobre 2 cambios (DEMO)", tone: "yellow" },
        { time: "10:41", text: "Orquestador · plan de mezcla propuesto (DEMO)", tone: "blue" },
        { time: "10:40", text: "Trabajos · «Renderizar master» en curso (DEMO)", tone: "accent" },
        { time: "10:39", text: "Tutor local (reglas) · respuesta de ejemplo (DEMO)", tone: "blue" },
        { time: "10:38", text: "Proveedor LLM · ninguno configurado; modo local (DEMO)", tone: "neutral" }
    ]
    readonly property var historyItems: [
        "10:38 · Lectura del fixture real (sin cambios)",
        "10:39 · Workspace AI Production activado",
        "10:41 · Plan de ejemplo generado (no ejecutado)",
        "10:42 · Aprobación pendiente de 2 cambios"
    ]

    readonly property var resourceRows: [
        { k: "Proyecto", v: (root.stats.fixtureLoaded === true ? root.stats.projectName : "Demo Fase 2") + " (fixture real)", tone: "text" },
        { k: "Contenido MIDI", v: root.statsSummary, tone: "text" },
        { k: "Instrumentos", v: "Drum Machine, Bass Synth, Poly Synth, Samplers", tone: "text2" },
        { k: "Efectos", v: "EQ, Compresor, Delay, Reverb (fixture + DEMO)", tone: "text2" },
        { k: "Plugins VST3 / CLAP", v: "No escaneados en el prototipo", tone: "text3" },
        { k: "Biblioteca / Recursos", v: "No indexada (Resource Intelligence: fuera de 2A)", tone: "text3" }
    ]

    readonly property real uiScale: Math.max(1.0, Math.min(1.8, Math.min(width / 1060, height / 620)))

    signal notify(string message)

    function toneColor(tone) {
        if (tone === "green") return PTheme.green
        if (tone === "blue") return PTheme.blue
        if (tone === "yellow") return PTheme.yellow
        if (tone === "red") return PTheme.red
        if (tone === "accent") return PTheme.accent
        return PTheme.text2
    }
    function selectMode(index) {
        root.aiMode = index
        var n = root.modeNames[index] || "Manual"
        root.notify("Modo " + n + " — conceptual, sin ejecución real en el prototipo")
    }
    function approveChanges() {
        root.approvalState = "approved"
        root.notify("Cambios aprobados (DEMO) — no se aplican realmente en el prototipo")
    }
    function rejectChanges() {
        root.approvalState = "rejected"
        root.notify("Cambios rechazados (DEMO) — no se aplica ningún cambio")
    }
    function resetDecision() {
        root.approvalState = ""
        root.notify("Decisión restablecida (DEMO)")
    }
    function cancelJob() {
        root.jobCancelled = true
        root.notify("Trabajo cancelado (DEMO) — no existía un job real en ejecución")
    }

    component SecHead: Item {
        property string title: ""
        property string badgeText: ""
        property string badgeTone: "outline"
        property string hint: ""
        width: parent ? parent.width : 0
        height: 22
        Text {
            id: headTitle
            x: 10
            anchors.verticalCenter: parent.verticalCenter
            text: parent.title
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
        }
        PBadge {
            visible: parent.badgeText.length > 0
            anchors.left: headTitle.right
            anchors.leftMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            text: parent.badgeText
            tone: parent.badgeTone
            compact: true
        }
        Text {
            visible: parent.hint.length > 0
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            text: parent.hint
            color: PTheme.text3
            font.family: PTheme.fontFamily
            font.pixelSize: 9
        }
    }

    // Escalado responsivo del centro de control en pantallas grandes para
    // mantener densidad y legibilidad (1.0 en 1280x720; hasta 1.8 en 2560x1440).
    Item {
        id: scaler
        x: 0
        y: 0
        width: Math.max(1, root.width / root.uiScale)
        height: Math.max(1, root.height / root.uiScale)
        scale: root.uiScale
        transformOrigin: Item.TopLeft

    // ------------------------------------------------------------- toolbar
    Rectangle {
        id: toolbar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: 38
        color: PTheme.bg1
        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }

        Row {
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 7
            PSegmented {
                anchors.verticalCenter: parent.verticalCenter
                compact: true
                options: "Manual|Copilot|Autopilot"
                currentIndex: root.aiMode
                onSelected: (index) => root.selectMode(index)
            }
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 1; height: 18; color: PTheme.line }
            PSelect {
                anchors.verticalCenter: parent.verticalCenter
                prefix: "Proveedor"
                options: "Ninguno (opcional)|Modelo local (no disponible)|API externa (no configurada)"
                currentIndex: 0
                tooltip: "Proveedor LLM opcional (Model-Agnostic): no configurado en este prototipo"
                accessibleName: "Proveedor de modelo"
                onOptionSelected: (index) => root.notify("Proveedor LLM — no configurado; integración opcional fuera de Fase 2A")
            }
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 1; height: 18; color: PTheme.line }
            PButton {
                anchors.verticalCenter: parent.verticalCenter
                compact: true
                variant: "ghost"
                iconName: "clipboard-list"
                text: "Nuevo objetivo"
                tooltip: "Definir un nuevo objetivo de producción (DEMO)"
                onClicked: root.notify("Nuevo objetivo — acción DEMO sin efecto real")
            }
        }
        Row {
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 8
            Text {
                anchors.verticalCenter: parent.verticalCenter
                width: 250
                horizontalAlignment: Text.AlignRight
                text: root.modeDescriptions[root.aiMode] || ""
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                elide: Text.ElideRight
            }
            PBadge {
                anchors.verticalCenter: parent.verticalCenter
                text: "SIN EJECUCIÓN REAL"
                tone: "yellow"
                compact: true
            }
        }
    }

    // ------------------------------------------------------------- consola
    Flickable {
        id: flick
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: toolbar.bottom
        anchors.bottom: parent.bottom
        contentWidth: Math.max(width, 1000)
        contentHeight: Math.max(height, 560)
        flickableDirection: Flickable.HorizontalAndVerticalFlick
        interactive: contentWidth > width || contentHeight > height
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.horizontal: ScrollBar {
            policy: flick.contentWidth > flick.width + 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            height: 6
        }
        ScrollBar.vertical: ScrollBar {
            policy: flick.contentHeight > flick.height + 1 ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff
            width: 6
        }

        Item {
            id: content
            width: flick.contentWidth
            height: flick.height
            readonly property real pad: 8
            readonly property real gap: 8
            readonly property real colW: (width - pad * 2 - gap * 2) / 3
            readonly property real panelH: height - pad * 2

            // ================================================= COLUMNA 1
            Rectangle {
                id: col1
                x: content.pad
                y: content.pad
                width: content.colW
                height: content.panelH
                color: PTheme.bg1
                radius: PTheme.panelRadius
                border.width: 1
                border.color: PTheme.lineSoft
                enabled: true

                // --- Objetivo
                Item {
                    id: objSec
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: (col1.height - 3) * 0.17
                    SecHead { title: "OBJETIVO"; badgeText: "DEMO"; hint: "Editable en Fase 7" }
                    Rectangle {
                        id: objBox
                        x: 10
                        y: 23
                        width: parent.width - 20
                        height: 40
                        radius: 3
                        color: PTheme.inset
                        border.width: 1
                        border.color: PTheme.line
                        TextEdit {
                            anchors.fill: parent
                            anchors.margins: 5
                            text: "Equilibrar la mezcla de Demo Fase 2: claridad en medios, control de picos y dinámica."
                            color: PTheme.text
                            selectionColor: PTheme.accent
                            selectedTextColor: PTheme.accentOn
                            font.family: PTheme.fontFamily
                            font.pixelSize: 10
                            wrapMode: TextEdit.Wrap
                            selectByMouse: true
                            clip: true
                            Accessible.name: "Objetivo de producción (DEMO)"
                        }
                    }
                    Row {
                        x: 10
                        y: objBox.y + objBox.height + 4
                        spacing: 4
                        PBadge { text: "Solo cambios locales"; tone: "outline"; compact: true }
                        PBadge { text: "Aprobar antes de aplicar"; tone: "outline"; compact: true }
                        PBadge { text: "Undo"; tone: "outline"; compact: true }
                    }
                }
                Rectangle { anchors.top: objSec.bottom; width: parent.width; height: 1; color: PTheme.lineSoft }

                // --- Plan
                Item {
                    id: planSec
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: objSec.bottom
                    anchors.topMargin: 1
                    height: (col1.height - 3) * 0.27
                    SecHead { title: "PLAN PROPUESTO"; badgeText: "4 pasos"; hint: "Sin ejecutar" }
                    Column {
                        id: planCol
                        x: 10
                        y: 25
                        width: parent.width - 20
                        spacing: 2
                        Repeater {
                            model: root.planSteps
                            delegate: Item {
                                width: planCol.width
                                height: 23
                                SvgIcon {
                                    anchors.left: parent.left
                                    anchors.verticalCenter: parent.verticalCenter
                                    name: modelData.icon
                                    color: root.toneColor(modelData.tone)
                                    width: 12
                                    height: 12
                                }
                                Text {
                                    anchors.left: parent.left
                                    anchors.leftMargin: 18
                                    anchors.right: stateBadge.left
                                    anchors.rightMargin: 6
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.title
                                    color: PTheme.text
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 10
                                    elide: Text.ElideRight
                                }
                                PBadge {
                                    id: stateBadge
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.state
                                    tone: modelData.tone
                                    compact: true
                                }
                            }
                        }
                    }
                    Text {
                        x: 10
                        y: planCol.y + planCol.height + 3
                        width: parent.width - 20
                        text: "Ejemplo de plan para la UX; el orquestador real llegará con Fase 2B / 7."
                        color: PTheme.text3
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        elide: Text.ElideRight
                    }
                }
                Rectangle { anchors.top: planSec.bottom; width: parent.width; height: 1; color: PTheme.lineSoft }

                // --- Operaciones
                Item {
                    id: opsSec
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: planSec.bottom
                    anchors.topMargin: 1
                    height: (col1.height - 3) * 0.27
                    SecHead { title: "OPERACIONES"; badgeText: "COLA DEMO"; hint: "Cancelables + undo" }
                    Column {
                        id: opsCol
                        x: 10
                        y: 24
                        width: parent.width - 20
                        spacing: 1
                        Repeater {
                            model: root.operations
                            delegate: Item {
                                width: opsCol.width
                                height: 24
                                Rectangle { anchors.fill: parent; anchors.bottomMargin: 1; color: "transparent"; Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft; opacity: 0.55 } }
                                Text {
                                    x: 0; y: 0
                                    width: parent.width - 70
                                    text: modelData.name
                                    color: PTheme.text
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 10
                                    font.weight: Font.Medium
                                    elide: Text.ElideRight
                                }
                                Text {
                                    x: 0; y: 11
                                    width: parent.width - 70
                                    text: modelData.detail
                                    color: PTheme.text2
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 9
                                    elide: Text.ElideRight
                                }
                                Text {
                                    anchors.right: parent.right
                                    anchors.rightMargin: 2
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.state
                                    color: root.toneColor(modelData.tone)
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 9
                                    font.weight: Font.Medium
                                }
                            }
                        }
                    }
                    Text {
                        x: 10
                        y: opsCol.y + opsCol.height + 4
                        width: parent.width - 20
                        text: "Cada operación mostrará comando, parámetros, estado y deshacer."
                        color: PTheme.text3
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        elide: Text.ElideRight
                    }
                }
                Rectangle { anchors.top: opsSec.bottom; width: parent.width; height: 1; color: PTheme.lineSoft }

                // --- Cambios propuestos
                Item {
                    id: changesSec
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: opsSec.bottom
                    anchors.topMargin: 1
                    height: (col1.height - 3) * 0.29
                    SecHead { title: "CAMBIOS PROPUESTOS"; badgeText: root.approvalState === "" ? "2 pendientes" : "Decisión tomada"; badgeTone: root.approvalState === "" ? "yellow" : "neutral"; hint: "Antes → después" }
                    Column {
                        id: changesCol
                        x: 10
                        y: 25
                        width: parent.width - 20
                        spacing: 5
                        Repeater {
                            model: root.changes
                            delegate: Rectangle {
                                width: changesCol.width
                                height: 36
                                radius: 3
                                color: PTheme.inset
                                border.width: 1
                                border.color: PTheme.lineSoft
                                Rectangle { x: 0; y: 0; width: 2; height: parent.height; color: PTheme.accent; radius: 1 }
                                Text {
                                    x: 8; y: 5
                                    width: parent.width - 16
                                    text: modelData.title
                                    color: PTheme.text
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 10
                                    font.weight: Font.Medium
                                    elide: Text.ElideRight
                                }
                                Text {
                                    x: 8; y: 19
                                    width: parent.width - 16
                                    text: modelData.detail + (root.approvalState === "approved" ? " · aprobada (DEMO)" : (root.approvalState === "rejected" ? " · rechazada (DEMO)" : ""))
                                    color: root.approvalState === "rejected" ? PTheme.text3 : PTheme.text2
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 9
                                    elide: Text.ElideRight
                                }
                            }
                        }
                        Text {
                            width: changesCol.width
                            text: "Diff conceptual; aplicar solo con aprobación y undo disponible."
                            color: PTheme.text3
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            elide: Text.ElideRight
                        }
                    }
                }
            }

            // ================================================= COLUMNA 2
            Rectangle {
                id: col2
                x: content.pad + content.colW + content.gap
                y: content.pad
                width: content.colW
                height: content.panelH
                color: PTheme.bg1
                radius: PTheme.panelRadius
                border.width: 1
                border.color: PTheme.lineSoft

                // --- Agentes y conexiones
                Item {
                    id: agentsSec
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: (col2.height - 3) * 0.27
                    SecHead { title: "AGENTES Y CONEXIONES"; badgeText: "SIN MCP REAL"; badgeTone: "outline" }
                    Column {
                        id: agentsCol
                        x: 10
                        y: 23
                        width: parent.width - 20
                        spacing: 1
                        Repeater {
                            model: root.agents
                            delegate: Item {
                                width: agentsCol.width
                                height: 16.5
                                SvgIcon {
                                    anchors.left: parent.left
                                    anchors.verticalCenter: parent.verticalCenter
                                    name: modelData.icon
                                    color: PTheme.text2
                                    width: 11
                                    height: 11
                                }
                                Text {
                                    anchors.left: parent.left
                                    anchors.leftMargin: 16
                                    anchors.right: agentBadge.left
                                    anchors.rightMargin: 4
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.name
                                    color: PTheme.text
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 9
                                    elide: Text.ElideRight
                                }
                                PBadge {
                                    id: agentBadge
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.state
                                    tone: modelData.tone
                                    compact: true
                                }
                            }
                        }
                    }
                    Text {
                        x: 10
                        y: agentsCol.y + agentsCol.height + 3
                        width: parent.width - 20
                        text: "El tutor local usa reglas (no es un LLM). MCP/API serán ciudadanos de primera clase con el daemon local (Fase 2B); hoy no comparten proyecto vivo con la GUI."
                        color: PTheme.text3
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        wrapMode: Text.WordWrap
                        lineHeight: 1.05
                        maximumLineCount: 3
                        elide: Text.ElideRight
                    }
                }
                Rectangle { anchors.top: agentsSec.bottom; width: parent.width; height: 1; color: PTheme.lineSoft }

                // --- Recursos
                Item {
                    id: resourcesSec
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: agentsSec.bottom
                    anchors.topMargin: 1
                    height: (col2.height - 3) * 0.27
                    SecHead { title: "RECURSOS"; badgeText: "FIXTURE REAL + DEMO"; badgeTone: "blue"; hint: "Sin Resource Intelligence" }
                    Column {
                        id: resCol
                        x: 10
                        y: 23
                        width: parent.width - 20
                        spacing: 1
                        Repeater {
                            model: root.resourceRows
                            delegate: Item {
                                width: resCol.width
                                height: 16.5
                                Text {
                                    x: 0
                                    width: 104
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.k
                                    color: PTheme.text3
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 9
                                    elide: Text.ElideRight
                                }
                                Text {
                                    x: 108
                                    width: parent.width - 108
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.v
                                    color: modelData.tone === "text" ? PTheme.text : (modelData.tone === "text2" ? PTheme.text2 : PTheme.text3)
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 9
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }
                }
                Rectangle { anchors.top: resourcesSec.bottom; width: parent.width; height: 1; color: PTheme.lineSoft }

                // --- Permisos
                Item {
                    id: permsSec
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: resourcesSec.bottom
                    anchors.topMargin: 1
                    height: (col2.height - 3) * 0.23
                    SecHead { title: "PERMISOS"; badgeText: "POLÍTICA DEMO"; badgeTone: "outline" }
                    Column {
                        id: permsCol
                        x: 10
                        y: 23
                        width: parent.width - 20
                        spacing: 1
                        Repeater {
                            model: root.permissions
                            delegate: Item {
                                width: permsCol.width
                                height: 16.5
                                SvgIcon {
                                    anchors.left: parent.left
                                    anchors.verticalCenter: parent.verticalCenter
                                    name: modelData.icon
                                    color: root.toneColor(modelData.tone) === PTheme.text2 ? PTheme.text2 : PTheme.text2
                                    width: 11
                                    height: 11
                                }
                                Text {
                                    anchors.left: parent.left
                                    anchors.leftMargin: 16
                                    anchors.right: permState.left
                                    anchors.rightMargin: 6
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.name
                                    color: PTheme.text
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 9
                                    elide: Text.ElideRight
                                }
                                Text {
                                    id: permState
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.state
                                    color: root.toneColor(modelData.tone)
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 9
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }
                    Text {
                        x: 10
                        y: permsCol.y + permsCol.height + 4
                        width: parent.width - 20
                        text: "Se aplicarán con la PermissionPolicy real del Dispatcher (Fase 3+)."
                        color: PTheme.text3
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        elide: Text.ElideRight
                    }
                }
                Rectangle { anchors.top: permsSec.bottom; width: parent.width; height: 1; color: PTheme.lineSoft }

                // --- Aprobaciones
                Item {
                    id: approvalSec
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: permsSec.bottom
                    anchors.topMargin: 1
                    height: (col2.height - 3) * 0.23
                    SecHead {
                        title: "APROBACIONES"
                        badgeText: root.approvalState === "" ? "1 pendiente" : (root.approvalState === "approved" ? "Aprobada" : "Rechazada")
                        badgeTone: root.approvalState === "" ? "yellow" : (root.approvalState === "approved" ? "green" : "neutral")
                        hint: "Humano en el bucle"
                    }
                    Rectangle {
                        id: approvalBox
                        x: 10
                        y: 24
                        width: parent.width - 20
                        height: 40
                        radius: 3
                        color: PTheme.inset
                        border.width: 1
                        border.color: PTheme.lineSoft
                        Text {
                            x: 8; y: 5
                            text: root.approvalState === "" ? "Aplicar 2 cambios propuestos a la mezcla"
                                  : (root.approvalState === "approved" ? "Aprobado (DEMO)" : "Rechazado (DEMO)")
                            color: root.approvalState === "approved" ? PTheme.green : PTheme.text
                            font.family: PTheme.fontFamily
                            font.pixelSize: 10
                            font.weight: Font.Medium
                        }
                        Text {
                            x: 8; y: 19
                            width: parent.width - 16
                            text: root.approvalState === ""
                                  ? "Volumen Melodía · Envío Voz guía · sin cambios reales"
                                  : (root.approvalState === "approved" ? "El prototipo no aplica cambios reales." : "No se aplicará ningún cambio.")
                            color: PTheme.text2
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            elide: Text.ElideRight
                        }
                    }
                    Row {
                        id: approvalButtons
                        x: 10
                        y: approvalBox.y + approvalBox.height + 5
                        width: parent.width - 20
                        spacing: 6
                        visible: root.approvalState === ""
                        PButton {
                            objectName: "aiApproveButton"
                            width: (approvalButtons.width - 6) / 2
                            compact: true
                            variant: "accent"
                            iconName: "check"
                            text: "Aprobar"
                            tooltip: "Aprobar cambios propuestos (DEMO sin efecto real)"
                            onClicked: root.approveChanges()
                        }
                        PButton {
                            objectName: "aiRejectButton"
                            width: (approvalButtons.width - 6) / 2
                            compact: true
                            variant: "ghost"
                            iconName: "x"
                            text: "Rechazar"
                            tooltip: "Rechazar cambios propuestos (DEMO)"
                            onClicked: root.rejectChanges()
                        }
                    }
                    PButton {
                        objectName: "aiResetDecisionButton"
                        x: 10
                        y: approvalBox.y + approvalBox.height + 5
                        width: parent.width - 20
                        visible: root.approvalState !== ""
                        compact: true
                        variant: "ghost"
                        iconName: "rotate-ccw"
                        text: "Restablecer decisión"
                        tooltip: "Volver al estado pendiente (DEMO)"
                        onClicked: root.resetDecision()
                    }
                }
            }

            // ================================================= COLUMNA 3
            Rectangle {
                id: col3
                x: content.pad + (content.colW + content.gap) * 2
                y: content.pad
                width: content.colW
                height: content.panelH
                color: PTheme.bg1
                radius: PTheme.panelRadius
                border.width: 1
                border.color: PTheme.lineSoft

                // --- Evaluacion / metricas
                Item {
                    id: evalSec
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: (col3.height - 4) * 0.17
                    SecHead { title: "EVALUACIÓN"; badgeText: "MÉTRICAS DEMO"; badgeTone: "outline"; hint: "music.evaluate futuro" }
                    Item {
                        id: metric1
                        x: 10; y: 24; width: parent.width - 20; height: 17
                        Text { id: m1Label; anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; width: 96; text: "Balance tonal"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight }
                        Text { id: m1Value; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; width: 42; horizontalAlignment: Text.AlignRight; text: "0.78"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9; font.features: ({ "tnum": 1 }) }
                        PProgress { anchors.left: m1Label.right; anchors.leftMargin: 6; anchors.right: m1Value.left; anchors.rightMargin: 8; anchors.verticalCenter: parent.verticalCenter; height: 4; value: 0.78; color: PTheme.accent; accessibleName: "Balance tonal" }
                    }
                    Item {
                        id: metric2
                        x: 10; y: 41; width: parent.width - 20; height: 17
                        Text { id: m2Label; anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; width: 96; text: "Rango dinámico"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight }
                        Text { id: m2Value; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; width: 42; horizontalAlignment: Text.AlignRight; text: "7.4 dB"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9; font.features: ({ "tnum": 1 }) }
                        PProgress { anchors.left: m2Label.right; anchors.leftMargin: 6; anchors.right: m2Value.left; anchors.rightMargin: 8; anchors.verticalCenter: parent.verticalCenter; height: 4; value: 0.64; color: PTheme.green; accessibleName: "Rango dinámico" }
                    }
                    Item {
                        id: metric3
                        x: 10; y: 58; width: parent.width - 20; height: 17
                        Text { id: m3Label; anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; width: 96; text: "Cohesión rítmica"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight }
                        Text { id: m3Value; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; width: 42; horizontalAlignment: Text.AlignRight; text: "0.82"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9; font.features: ({ "tnum": 1 }) }
                        PProgress { anchors.left: m3Label.right; anchors.leftMargin: 6; anchors.right: m3Value.left; anchors.rightMargin: 8; anchors.verticalCenter: parent.verticalCenter; height: 4; value: 0.82; color: PTheme.blue; accessibleName: "Cohesión rítmica" }
                    }
                    Text {
                        x: 10; y: 77; width: parent.width - 20
                        text: "Métricas ilustrativas; evaluador real y music.evaluate en Fase 7."
                        color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight
                    }
                }
                Rectangle { anchors.top: evalSec.bottom; width: parent.width; height: 1; color: PTheme.lineSoft }

                // --- Actividad
                Item {
                    id: actSec
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: evalSec.bottom
                    anchors.topMargin: 1
                    height: (col3.height - 4) * 0.27
                    SecHead { title: "ACTIVIDAD"; badgeText: "LOG DE EJEMPLO"; badgeTone: "outline"; hint: "Tiempo real en Fase 2B/7" }
                    Column {
                        id: actCol
                        x: 10
                        y: 23
                        width: parent.width - 20
                        spacing: 2
                        Repeater {
                            model: root.activityLog
                            delegate: Item {
                                width: actCol.width
                                height: 17
                                Text { anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; width: 30; text: modelData.time; color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9; font.features: ({ "tnum": 1 }) }
                                Rectangle { x: 34; anchors.verticalCenter: parent.verticalCenter; width: 5; height: 5; radius: 2.5; color: root.toneColor(modelData.tone) }
                                Text { anchors.left: parent.left; anchors.leftMargin: 44; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; text: modelData.text; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight }
                            }
                        }
                    }
                    Row {
                        x: 10
                        y: actCol.y + actCol.height + 4
                        width: parent.width - 20
                        spacing: 6
                        PButton {
                            width: (parent.width - 6) / 2
                            compact: true
                            variant: "ghost"
                            iconName: "undo-2"
                            text: "Deshacer último"
                            enabled: false
                            tooltip: "No hay cambios aplicados en el prototipo (sin cambios reales que deshacer)"
                        }
                        PButton {
                            width: (parent.width - 6) / 2
                            compact: true
                            variant: "ghost"
                            iconName: "x"
                            text: root.jobCancelled ? "Lote cancelado" : "Cancelar lote"
                            enabled: !root.jobCancelled
                            tooltip: "Cancelar el lote de operaciones de ejemplo (DEMO)"
                            onClicked: root.cancelJob()
                        }
                    }
                }
                Rectangle { anchors.top: actSec.bottom; width: parent.width; height: 1; color: PTheme.lineSoft }

                // --- Trabajos
                Item {
                    id: jobsSec
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: actSec.bottom
                    anchors.topMargin: 1
                    height: (col3.height - 4) * 0.22
                    SecHead { title: "TRABAJOS"; badgeText: "DEMO"; hint: "Cancelables" }
                    Item {
                        id: job1
                        x: 10; y: 23; width: parent.width - 20; height: 25
                        Text { anchors.left: parent.left; anchors.top: parent.top; width: parent.width - 126; text: "Renderizar master"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 10; elide: Text.ElideRight }
                        Text { anchors.right: parent.right; anchors.rightMargin: 24; anchors.top: parent.top; text: root.jobCancelled ? "Cancelado (DEMO)" : "En curso · 62%"; color: root.jobCancelled ? PTheme.text3 : PTheme.accent; font.family: PTheme.fontFamily; font.pixelSize: 9; font.features: ({ "tnum": 1 }) }
                        PIconButton { anchors.right: parent.right; anchors.top: parent.top; anchors.topMargin: -3; buttonSize: 20; iconSize: 11; variant: "ghost"; iconName: "x"; enabled: !root.jobCancelled; tooltip: "Cancelar trabajo (DEMO)"; accessibleName: "Cancelar trabajo"; onClicked: root.cancelJob() }
                        PProgress { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 4; value: 0.62; color: root.jobCancelled ? PTheme.text3 : PTheme.accent; accessibleName: "Progreso de Renderizar master" }
                    }
                    Item {
                        id: job2
                        x: 10; y: 50; width: parent.width - 20; height: 22
                        Text { anchors.left: parent.left; anchors.top: parent.top; width: parent.width - 90; text: "Analizar muestras"; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 10; elide: Text.ElideRight }
                        Text { anchors.right: parent.right; anchors.top: parent.top; text: "En cola · 0%"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; font.features: ({ "tnum": 1 }) }
                        PProgress { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 4; value: 0; color: PTheme.text3; accessibleName: "Progreso de Analizar muestras" }
                    }
                    Item {
                        id: job3
                        x: 10; y: 75; width: parent.width - 20; height: 22
                        Text { anchors.left: parent.left; anchors.top: parent.top; width: parent.width - 112; text: "Exportar stems"; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 10; elide: Text.ElideRight }
                        Text { anchors.right: parent.right; anchors.top: parent.top; text: "Completado (DEMO)"; color: PTheme.green; font.family: PTheme.fontFamily; font.pixelSize: 9 }
                        PProgress { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 4; value: 1.0; color: PTheme.green; accessibleName: "Progreso de Exportar stems" }
                    }
                }
                Rectangle { anchors.top: jobsSec.bottom; width: parent.width; height: 1; color: PTheme.lineSoft }

                // --- Historial
                Item {
                    id: historySec
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: jobsSec.bottom
                    anchors.topMargin: 1
                    height: (col3.height - 4) * 0.21
                    SecHead { title: "HISTORIAL"; badgeText: "DEMO LOCAL"; hint: "Dispatcher en Fase 3+" }
                    Column {
                        id: histCol
                        x: 10
                        y: 24
                        width: parent.width - 20
                        spacing: 2
                        Repeater {
                            model: root.historyItems
                            delegate: Item {
                                width: histCol.width
                                height: 17
                                SvgIcon { anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; name: index === 0 ? "eye" : (index === 3 ? "clock" : "undo-2"); color: PTheme.text3; width: 10; height: 10 }
                                Text { anchors.left: parent.left; anchors.leftMargin: 15; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; text: modelData; color: index === 3 ? PTheme.text2 : PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight }
                            }
                        }
                    }
                    Text {
                        x: 10; y: histCol.y + histCol.height + 5; width: parent.width - 20
                        text: "Historial local del prototipo; sin comandos reales ni undo de proyecto."
                        color: PTheme.text3; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight
                    }
                }
                Rectangle { anchors.top: historySec.bottom; width: parent.width; height: 1; color: PTheme.lineSoft }

                // --- Errores / avisos
                Item {
                    id: errorsSec
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: historySec.bottom
                    anchors.topMargin: 1
                    height: (col3.height - 4) * 0.13
                    SvgIcon { x: 10; y: 10; name: "shield-check"; color: PTheme.green; width: 13; height: 13 }
                    Text {
                        x: 29; y: 9
                        text: "SIN ERRORES ACTIVOS"
                        color: PTheme.green
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        font.weight: Font.DemiBold
                        font.letterSpacing: 0.5
                    }
                    Text {
                        x: 10; y: 26; width: parent.width - 20
                        text: "Aviso: sin audio real, sin MCP conectado y sin proveedor LLM en este prototipo (DEMO). Los errores reales mostrarán código y origen."
                        color: PTheme.text2
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        wrapMode: Text.WordWrap
                        lineHeight: 1.05
                        maximumLineCount: 3
                        elide: Text.ElideRight
                    }
                }
            }
        }
    }
    }

}
