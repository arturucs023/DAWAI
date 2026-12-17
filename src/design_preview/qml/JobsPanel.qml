import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Panel derecho: Trabajos (jobs DEMO). Muestra estados en curso, en cola,
// completado y error de ejemplo. No hay jobs reales en el prototipo.
Item {
    id: root
    property bool renderCancelled: false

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
                height: 42
                Text {
                    x: 12; y: 8
                    width: parent.width - 24
                    text: "Trabajos de ejemplo (DEMO): el prototipo no ejecuta render ni jobs reales. Los estados muestran la UX prevista para jobs.* cancelables."
                    color: PTheme.text3
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    wrapMode: Text.WordWrap
                    lineHeight: 1.1
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Job 1: render en curso / cancelado
            Item {
                width: parent.width
                height: 82
                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: 12
                    anchors.right: job1Badge.left
                    anchors.rightMargin: 6
                    y: 8
                    text: "Renderizar master"
                    color: PTheme.text
                    font.family: PTheme.fontFamily
                    font.pixelSize: 10
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                }
                PBadge {
                    id: job1Badge
                    anchors.right: parent.right
                    anchors.rightMargin: 12
                    y: 6
                    text: root.renderCancelled ? "Cancelado (DEMO)" : "En curso (DEMO)"
                    tone: root.renderCancelled ? "neutral" : "yellow"
                    compact: true
                }
                Text {
                    x: 12; y: 28
                    width: parent.width - 24
                    text: "WAV 48 kHz · destino por confirmar · render.master futuro"
                    color: PTheme.text2
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    elide: Text.ElideRight
                }
                PProgress {
                    x: 12; y: 44
                    width: parent.width - 24
                    height: 4
                    value: 0.62
                    color: root.renderCancelled ? PTheme.text3 : PTheme.accent
                    accessibleName: "Progreso de Renderizar master (DEMO)"
                }
                Text {
                    x: 12; y: 54
                    width: parent.width - 24 - 92
                    text: root.renderCancelled ? "Cancelado por el usuario (DEMO)" : "62% · cancelable"
                    color: PTheme.text2
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    font.features: ({ "tnum": 1 })
                    elide: Text.ElideRight
                }
                PButton {
                    anchors.right: parent.right
                    anchors.rightMargin: 12
                    y: 48
                    compact: true
                    variant: "ghost"
                    iconName: "x"
                    text: root.renderCancelled ? "Cancelado" : "Cancelar"
                    enabled: !root.renderCancelled
                    tooltip: "Cancelar el trabajo de ejemplo (DEMO, sin job real)"
                    onClicked: {
                        root.renderCancelled = true
                        root.notify("Trabajo cancelado (DEMO) — no existía un job real en ejecución")
                    }
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Job 2: en cola
            Item {
                width: parent.width
                height: 76
                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: 12
                    anchors.right: job2Badge.left
                    anchors.rightMargin: 6
                    y: 8
                    text: "Analizar muestras"
                    color: PTheme.text
                    font.family: PTheme.fontFamily
                    font.pixelSize: 10
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                }
                PBadge {
                    id: job2Badge
                    anchors.right: parent.right
                    anchors.rightMargin: 12
                    y: 6
                    text: "En cola (DEMO)"
                    tone: "outline"
                    compact: true
                }
                Text {
                    x: 12; y: 28
                    width: parent.width - 24
                    text: "sound.analyze_samples futuro · sin archivos reales"
                    color: PTheme.text2
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    elide: Text.ElideRight
                }
                PProgress {
                    x: 12; y: 44
                    width: parent.width - 24
                    height: 4
                    value: 0
                    color: PTheme.text3
                    accessibleName: "Progreso de Analizar muestras (DEMO)"
                }
                Text {
                    x: 12; y: 52
                    text: "0% · esperando turno"
                    color: PTheme.text3
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Job 3: completado
            Item {
                width: parent.width
                height: 76
                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: 12
                    anchors.right: job3Badge.left
                    anchors.rightMargin: 6
                    y: 8
                    text: "Exportar stems"
                    color: PTheme.text2
                    font.family: PTheme.fontFamily
                    font.pixelSize: 10
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                }
                PBadge {
                    id: job3Badge
                    anchors.right: parent.right
                    anchors.rightMargin: 12
                    y: 6
                    text: "Completado (DEMO)"
                    tone: "green"
                    compact: true
                }
                Text {
                    x: 12; y: 28
                    width: parent.width - 24
                    text: "WAV por pista · salida de ejemplo, no se escribió ningún archivo"
                    color: PTheme.text2
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    elide: Text.ElideRight
                }
                PProgress {
                    x: 12; y: 44
                    width: parent.width - 24
                    height: 4
                    value: 1.0
                    color: PTheme.green
                    accessibleName: "Progreso de Exportar stems (DEMO)"
                }
                Text {
                    x: 12; y: 52
                    text: "100% · ejemplo de estado completado"
                    color: PTheme.text3
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            // Job 4: error de ejemplo
            Item {
                width: parent.width
                height: 112
                Rectangle { x: 10; y: 10; width: 3; height: parent.height - 20; radius: 1.5; color: PTheme.red }
                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: 22
                    anchors.right: errBadge.left
                    anchors.rightMargin: 6
                    y: 8
                    text: "Importar stems (ejemplo)"
                    color: PTheme.text
                    font.family: PTheme.fontFamily
                    font.pixelSize: 10
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                }
                PBadge {
                    id: errBadge
                    anchors.right: parent.right
                    anchors.rightMargin: 12
                    y: 6
                    text: "Error (ejemplo)"
                    tone: "red"
                    compact: true
                }
                Text {
                    x: 22; y: 28
                    width: parent.width - 34
                    text: "PERMISSION_DENIED · la ruta está fuera de los directorios permitidos. El prototipo no ejecuta la importación; se muestra el estado de error para diseño."
                    color: PTheme.text2
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    wrapMode: Text.WordWrap
                    lineHeight: 1.1
                }
                Text {
                    x: 22; y: 70
                    width: parent.width - 34
                    text: "Código y origen visibles; reintento con nueva ruta."
                    color: PTheme.text3
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    elide: Text.ElideRight
                }
                PButton {
                    x: 22; y: 85
                    compact: true
                    variant: "ghost"
                    iconName: "refresh-cw"
                    text: "Reintentar (DEMO)"
                    tooltip: "Reintentar con una ruta permitida — acción DEMO sin archivo real"
                    onClicked: root.notify("Reintentar importación — DEMO sin archivo real")
                }
            }
            Rectangle { width: parent.width; height: 1; color: PTheme.lineSoft }

            Item {
                width: parent.width
                height: 48
                Text {
                    x: 12; y: 8
                    width: parent.width - 24
                    text: "En la app final, los jobs reales usarán jobs.start/status/cancel vía DispatcherClient con progreso y cancelación cooperativa."
                    color: PTheme.text3
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    wrapMode: Text.WordWrap
                    lineHeight: 1.1
                }
            }
        }
    }
}
