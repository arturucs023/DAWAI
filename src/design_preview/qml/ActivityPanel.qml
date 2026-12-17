import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Panel derecho: Actividad de agentes (log de ejemplo, DEMO). Diferencia
// tutor local por reglas, orquestador de ejemplo, agentes MCP/API (no
// conectados) y trabajos. Filtros locales por categoria.
Item {
    id: root
    property int filterIndex: 0
    readonly property var filters: ["Todo", "Tutor", "Agentes", "Trabajos"]
    readonly property var categories: ["all", "tutor", "agent", "job"]
    readonly property var events: [
        { time: "10:42", category: "system", tone: "neutral", icon: "info", badge: "Informativo", title: "Proveedor LLM no configurado", detail: "Model-Agnostic: la integración con modelos es opcional." },
        { time: "10:42", category: "system", tone: "outline", icon: "plug", badge: "No conectado", title: "Agentes MCP / API sin sesión", detail: "La GUI aún no comparte proyecto vivo con clientes externos (Fase 2B)." },
        { time: "10:41", category: "agent", tone: "accent", icon: "workflow", badge: "Plan DEMO", title: "Orquestador local · plan de ejemplo", detail: "Objetivo: equilibrar la mezcla · 4 pasos propuestos (sin ejecutar)." },
        { time: "10:41", category: "tutor", tone: "blue", icon: "graduation-cap", badge: "Reglas", title: "Tutor local (reglas) · respuesta de ejemplo", detail: "Motor determinista de reglas; no es un LLM ni usa proveedor externo." },
        { time: "10:40", category: "job", tone: "yellow", icon: "timer", badge: "En curso DEMO", title: "Renderizar master · progreso de ejemplo", detail: "62% · cancelable · sin render real en este prototipo." },
        { time: "10:40", category: "job", tone: "red", icon: "circle-x", badge: "Error ejemplo", title: "Exportación rechazada por permisos", detail: "PERMISSION_DENIED de ejemplo: ruta fuera de directorios permitidos." },
        { time: "10:39", category: "system", tone: "green", icon: "eye", badge: "Lectura", title: "Fixture real leído (solo lectura)", detail: "tests/fixtures/phase2_demo.daw.json · sin modificar el archivo." },
        { time: "10:39", category: "system", tone: "green", icon: "panel-right", badge: "Local", title: "Workspace AI Production activado", detail: "Preferencias de prototipo guardadas en QSettings." }
    ]
    function toneColor(tone) {
        if (tone === "green") return PTheme.green
        if (tone === "blue") return PTheme.blue
        if (tone === "yellow") return PTheme.yellow
        if (tone === "red") return PTheme.red
        if (tone === "accent") return PTheme.accent
        return PTheme.text2
    }
    function visibleEvents() {
        if (filterIndex <= 0) return events
        var cat = categories[filterIndex] || "all"
        var out = []
        for (var i = 0; i < events.length; ++i) if (events[i].category === cat) out.push(events[i])
        return out
    }

    Column {
        id: top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 10
        spacing: 6
        PSegmented {
            width: parent.width
            height: 21
            compact: true
            fullWidth: true
            options: "Todo|Tutor|Agentes|Trabajos"
            currentIndex: root.filterIndex
            onSelected: (index) => root.filterIndex = index
        }
        Text {
            width: parent.width
            text: "Log de ejemplo (DEMO) · sin agentes reales conectados"
            color: PTheme.text3
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            elide: Text.ElideRight
        }
    }

    Flickable {
        id: flick
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: top.bottom
        anchors.bottom: parent.bottom
        anchors.topMargin: 4
        clip: true
        contentWidth: width
        contentHeight: Math.max(height, listCol.height)
        ScrollBar.vertical: ScrollBar { policy: flick.contentHeight > flick.height + 1 ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff; width: 6 }

        Column {
            id: listCol
            width: flick.width
            Repeater {
                model: root.visibleEvents()
                delegate: Item {
                    width: listCol.width
                    height: 50
                    Rectangle { x: 10; anchors.verticalCenter: parent.verticalCenter; width: 3; height: 22; radius: 1.5; color: root.toneColor(modelData.tone) }
                    Rectangle {
                        x: 20; y: 9
                        width: 16; height: 16; radius: 3
                        color: PTheme.bg1
                        SvgIcon { anchors.centerIn: parent; name: modelData.icon; color: root.toneColor(modelData.tone); width: 10; height: 10 }
                    }
                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: 43
                        anchors.right: evBadge.left
                        anchors.rightMargin: 5
                        y: 7
                        text: modelData.time + " · " + modelData.title
                        color: PTheme.text
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        font.weight: Font.Medium
                        elide: Text.ElideRight
                    }
                    PBadge {
                        id: evBadge
                        anchors.right: parent.right
                        anchors.rightMargin: 10
                        y: 7
                        text: modelData.badge
                        tone: modelData.tone
                        compact: true
                    }
                    Text {
                        x: 43; y: 22
                        width: parent.width - 43 - 10
                        text: modelData.detail
                        color: PTheme.text2
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        elide: Text.ElideRight
                    }
                    Text {
                        x: 43; y: 35
                        width: parent.width - 43 - 10
                        text: modelData.category === "tutor" ? "Tutor por reglas · no LLM" : (modelData.category === "agent" ? "Agente / orquestador (ejemplo)" : (modelData.category === "job" ? "Jobs · cola local" : "Sistema"))
                        color: PTheme.text3
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        elide: Text.ElideRight
                    }
                    Rectangle { x: 10; anchors.bottom: parent.bottom; width: parent.width - 20; height: 1; color: PTheme.lineSoft }
                }
            }
        }
    }
}
