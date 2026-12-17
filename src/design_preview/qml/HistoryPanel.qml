import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Panel derecho: Historial local de ejemplo (DEMO). El historial real de
// comandos y undo/redo pertenece al Dispatcher (Fase 3+).
Item {
    id: root
    property bool cleared: false
    readonly property var stats: preview.stats
    readonly property string fixtureDetail: (stats.fixtureLoaded === true)
        ? ("phase2_demo.daw.json · " + stats.fixtureTracks + " pistas · " + stats.fixtureNotes + " notas (solo lectura)")
        : "Fixture de respaldo · sin archivo real cargado"
    readonly property var entries: [
        { time: "10:42", title: "Aprobación pendiente", detail: "2 cambios propuestos · sin aplicar", badge: "Pendiente", tone: "yellow", icon: "shield" },
        { time: "10:41", title: "Plan de ejemplo generado", detail: "4 pasos · orquestador local (prototipo)", badge: "DEMO", tone: "accent", icon: "workflow" },
        { time: "10:39", title: "Workspace AI Production activado", detail: "Preferencias locales del prototipo (QSettings)", badge: "Local", tone: "neutral", icon: "panel-right" },
        { time: "10:38", title: "Fixture real leído", detail: fixtureDetail, badge: "Lectura", tone: "green", icon: "eye" },
        { time: "10:30", title: "Prototipo abierto", detail: "Sin modificar proyectos del usuario", badge: "Local", tone: "neutral", icon: "folder-open" }
    ]

    signal notify(string message)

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
                    text: "Historial local de ejemplo (DEMO). El historial real de comandos y undo/redo vive en el Dispatcher (Fase 3+)."
                    color: PTheme.text3
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    wrapMode: Text.WordWrap
                    lineHeight: 1.1
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Lista de entradas
            Item {
                width: parent.width
                height: root.cleared ? 0 : 5 * 48
                visible: !root.cleared
                Repeater {
                    model: root.entries
                    delegate: Item {
                        y: index * 48
                        width: parent.width
                        height: 48
                        Rectangle { x: 19; y: 0; width: 1; height: parent.height; color: PTheme.lineSoft; visible: index > 0 }
                        Rectangle {
                            x: 12; y: 10
                            width: 15; height: 15; radius: 3
                            color: PTheme.bg2
                            SvgIcon { anchors.centerIn: parent; name: modelData.icon; color: PTheme.text2; width: 9; height: 9 }
                        }
                        Text { anchors.left: parent.left; anchors.leftMargin: 34; anchors.right: histBadge.left; anchors.rightMargin: 5; y: 7; text: modelData.title; color: PTheme.text; font.family: PTheme.fontFamily; font.pixelSize: 10; font.weight: Font.Medium; elide: Text.ElideRight }
                        PBadge { id: histBadge; anchors.right: parent.right; anchors.rightMargin: 10; y: 7; text: modelData.badge; tone: modelData.tone; compact: true }
                        Text { x: 34; y: 22; width: parent.width - 44; text: modelData.time + " · " + modelData.detail; color: PTheme.text2; font.family: PTheme.fontFamily; font.pixelSize: 9; elide: Text.ElideRight }
                    }
                }
            }

            // Estado vacio del historial (demuestra estado vacio)
            Item {
                width: parent.width
                height: root.cleared ? 190 : 0
                visible: root.cleared
                PEmptyState {
                    anchors.centerIn: parent
                    width: parent.width - 28
                    iconName: "clock"
                    title: "Sin historial"
                    description: "Las acciones del prototipo no generan historial persistente; pulsa «Restaurar ejemplo» para volver a la lista DEMO."
                }
            }

            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            Item {
                width: parent.width
                height: 76
                PButton {
                    x: 12; y: 8
                    width: parent.width - 24
                    compact: true
                    variant: "ghost"
                    iconName: "undo-2"
                    text: "Deshacer (DEMO)"
                    enabled: false
                    tooltip: "No hay cambios aplicados en el prototipo que deshacer"
                }
                PButton {
                    x: 12; y: 34
                    width: parent.width - 24
                    compact: true
                    variant: root.cleared ? "default" : "ghost"
                    iconName: root.cleared ? "rotate-ccw" : "trash"
                    text: root.cleared ? "Restaurar ejemplo" : "Limpiar historial (DEMO)"
                    tooltip: root.cleared ? "Volver a mostrar las entradas DEMO" : "Vaciar la lista local de ejemplo"
                    onClicked: {
                        root.cleared = !root.cleared
                        root.notify(root.cleared ? "Historial local vaciado (DEMO)" : "Historial de ejemplo restaurado (DEMO)")
                    }
                }
                Text {
                    x: 12; y: 62
                    width: parent.width - 24
                    text: "Rehacer: sin acciones pendientes en el prototipo."
                    color: PTheme.text3
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    elide: Text.ElideRight
                }
            }
        }
    }
}
