pragma Singleton
// Tokens del sistema de diseño DAWAI Studio (Fase 2).
// Colores con contraste medido (ver docs/qt6-migration/PHASE_2_REPORT.md):
// texto principal >= 12.9:1, secundario >= 5.2:1, bordes interactivos
// (lineStrong) >= 3.2:1 sobre panel2; un unico acento naranja y 8 colores
// de pista fijos. El tema claro no se habilita hasta validarlo (Fase 8).
import QtQuick

QtObject {
    // Superficies
    readonly property color bg0: "#18191E"
    readonly property color bg1: "#1E2026"
    readonly property color panel: "#23242C"
    readonly property color panel2: "#2B2D37"
    readonly property color panel3: "#343746"
    readonly property color line: "#3A3D4A"          // separadores decorativos
    readonly property color lineStrong: "#737A90"    // bordes de controles interactivos (>= 3:1)
    readonly property color grid: "#2E3140"
    readonly property color overlay: "#99000000"

    // Texto
    readonly property color text: "#E9EBF1"
    readonly property color textSecondary: "#9AA0B2"
    readonly property color textDisabled: "#6A6F80"

    // Semanticos
    readonly property color accent: "#FF8F2B"
    readonly property color accentHover: "#FFB246"
    readonly property color accentMuted: "#3A2A1C"
    readonly property color green: "#58CD82"
    readonly property color blue: "#52A2F0"
    readonly property color red: "#FF6B6B"
    readonly property color redFill: "#F05656"
    readonly property color yellow: "#EEC64E"

    // Identidad de pista (8 colores fijos, nunca aleatorios)
    readonly property var trackColors: [
        "#FF8F2B", "#3EC4C4", "#A370E0", "#60CD78",
        "#5694F5", "#EB78A5", "#EEC64E", "#6EDCCD"
    ]
    function trackColor(index) {
        var n = trackColors.length
        return trackColors[((index % n) + n) % n]
    }

    // Tipografia Inter (paquetes de letra en assets/fonts, OFL 1.1)
    readonly property string fontFamily: "Inter"
    readonly property int fontSizeDisplay: 24
    readonly property int fontSizeTitle: 13
    readonly property int fontSizeBody: 13
    readonly property int fontSizeCaption: 11
    readonly property int fontSizeMicro: 10
    readonly property int fontSizeNumeric: 11

    // Espaciado (rejilla de 4 px), radios y alturas
    readonly property int space1: 4
    readonly property int space2: 8
    readonly property int space3: 12
    readonly property int space4: 16
    readonly property int space6: 24
    readonly property int radiusControl: 4
    readonly property int radiusCard: 6
    readonly property int radiusPill: 8
    readonly property int controlHeight: 26
    readonly property int controlHeightSmall: 22
    readonly property int topBarHeight: 44
    readonly property int statusBarHeight: 24

    // Movimiento discreto
    readonly property int motionHover: 90
    readonly property int motionView: 120
    readonly property int motionToast: 150
    readonly property int toastDuration: 2500
    readonly property int meterDecayDbPerSecond: 12
    readonly property int meterHoldMs: 800

    function severityColor(severity) {
        if (severity === "success") return green
        if (severity === "error") return red
        if (severity === "warning") return accent
        return blue
    }
}
