pragma Singleton
// Tokens de las tres variantes modulares de Fase 2A (prototipo visual).
// A1 Modular Dark, A2 Modular Creative, A3 Modular Minimal comparten la misma
// arquitectura de componentes; solo cambian tokens y pequenos flags de estilo.
// Valores y contrastes justificados en DESIGN_SYSTEM.md / VISUAL_DESIGN_PROPOSALS.md.
import QtQuick

QtObject {
    property string variant: "A1"
    readonly property var t: tokensFor(variant)

    function tokensFor(v) {
        if (v === "A2") {
            return {
                bg0: "#15131A", bg1: "#1C1924", bg2: "#25212F", inset: "#100E15", header: "#191621", hover: "#2B2637",
                line: "#363045", lineSoft: "#282334", lineStrong: "#766D92", grid: "#2B2639", gridStrong: "#413A55",
                text: "#F1EDF7", text2: "#ADA4BD", text3: "#8D869C",
                accent: "#FF7A3D", accentHover: "#FF9C6B", accentSoft: "#40261F", accentOn: "#170D08",
                focus: "#FFB38A", green: "#5BD6A0", blue: "#6EA8FF", yellow: "#F4C95D", red: "#FF6F7D",
                trackColors: ["#FF8B3D", "#2ED3C6", "#A57BFF", "#5FE08B", "#5B9BFF", "#FF6FB5", "#FFD04A", "#4FE3D0"],
                fontBody: 12, fontTitle: 13, fontHeading: 15, fontCaption: 11, fontMicro: 10, fontNumeric: 11, fontDisplay: 20,
            pianoWhite: "#B4BAC7", pianoBlack: "#1B1E25", pianoText: "#14161B",
                pianoWhite: "#AAB1BF", pianoBlack: "#1D2029", pianoText: "#15171C",
                controlH: 25, controlHSmall: 21, topBarH: 42, statusH: 22, devBarH: 24, panelPad: 9,
                panelRadius: 5, controlRadius: 4, clipRadius: 4, sectionUppercase: false, panelBorderWidth: 1,
                tintedTrackHeaders: true, clipFillAlpha: 0.32, clipBorderAlpha: 0.95, clipHeaderAlpha: 0.58, waveFillAlpha: 0.72,
                headerLetterSpacing: 0.2, rowAccent: true
            };
        }
        if (v === "A3") {
            return {
                bg0: "#14161A", bg1: "#191C21", bg2: "#1F232A", inset: "#111317", header: "#171A1F", hover: "#242933",
                line: "#262B33", lineSoft: "#1E2229", lineStrong: "#667182", grid: "#1F242C", gridStrong: "#2C323D",
                text: "#E8ECF2", text2: "#98A1B0", text3: "#848A97",
                accent: "#F28C3A", accentHover: "#FFB077", accentSoft: "#2E241D", accentOn: "#15110D",
                focus: "#FFB680", green: "#6ACB9A", blue: "#7DA9E8", yellow: "#DDBF6A", red: "#F07878",
                trackColors: ["#E59A5B", "#5FB8B8", "#9E86D9", "#6FBF8A", "#6E9EDB", "#D984AC", "#D4B765", "#6CC4BA"],
                fontBody: 13, fontTitle: 13, fontHeading: 15, fontCaption: 11, fontMicro: 10, fontNumeric: 11, fontDisplay: 20,
                pianoWhite: "#9FA6B3", pianoBlack: "#1D2026", pianoText: "#121418",
                controlH: 26, controlHSmall: 21, topBarH: 44, statusH: 22, devBarH: 24, panelPad: 10,
                panelRadius: 4, controlRadius: 4, clipRadius: 3, sectionUppercase: false, panelBorderWidth: 0,
                tintedTrackHeaders: false, clipFillAlpha: 0.13, clipBorderAlpha: 0.55, clipHeaderAlpha: 0.20, waveFillAlpha: 0.45,
                headerLetterSpacing: 0.1, rowAccent: false
            };
        }
        // A1 - Modular Dark (por defecto)
        return {
            bg0: "#131418", bg1: "#191B20", bg2: "#202329", inset: "#0F1013", header: "#17191E", hover: "#232732",
            line: "#2B2F38", lineSoft: "#22252D", lineStrong: "#6C7588", grid: "#242832", gridStrong: "#343A47",
            text: "#E7EAF0", text2: "#9AA2B3", text3: "#838A99",
            accent: "#FF8A1F", accentHover: "#FFA84A", accentSoft: "#382516", accentOn: "#14100B",
            focus: "#FFB454", green: "#58D08A", blue: "#5AA7F5", yellow: "#F0C24E", red: "#FF6B6B",
            trackColors: ["#FF8A1F", "#3EC4C4", "#A370E0", "#60CD78", "#5694F5", "#EB78A5", "#EEC64E", "#6EDCCD"],
            fontBody: 12, fontTitle: 13, fontHeading: 15, fontCaption: 11, fontMicro: 10, fontNumeric: 11, fontDisplay: 20,
                pianoWhite: "#AAB1BF", pianoBlack: "#1D2029", pianoText: "#15171C",
            controlH: 24, controlHSmall: 20, topBarH: 40, statusH: 22, devBarH: 24, panelPad: 8,
            panelRadius: 4, controlRadius: 3, clipRadius: 3, sectionUppercase: true, panelBorderWidth: 1,
            tintedTrackHeaders: false, clipFillAlpha: 0.20, clipBorderAlpha: 0.78, clipHeaderAlpha: 0.34, waveFillAlpha: 0.55,
            headerLetterSpacing: 0.7, rowAccent: true
        };
    }

    // Superficies
    readonly property color bg0: t.bg0
    readonly property color bg1: t.bg1
    readonly property color bg2: t.bg2
    readonly property color inset: t.inset
    readonly property color header: t.header
    readonly property color hover: t.hover
    readonly property color line: t.line
    readonly property color lineSoft: t.lineSoft
    readonly property color lineStrong: t.lineStrong
    readonly property color grid: t.grid
    readonly property color gridStrong: t.gridStrong
    // Texto
    readonly property color text: t.text
    readonly property color text2: t.text2
    readonly property color text3: t.text3
    // Semanticos
    readonly property color accent: t.accent
    readonly property color accentHover: t.accentHover
    readonly property color accentSoft: t.accentSoft
    readonly property color accentOn: t.accentOn
    readonly property color focus: t.focus
    readonly property color green: t.green
    readonly property color blue: t.blue
    readonly property color yellow: t.yellow
    readonly property color red: t.red
    readonly property color playhead: t.accent
    // Pistas
    readonly property var trackColors: t.trackColors
    function trackColor(index) {
        var pal = trackColors
        var n = pal.length
        var i = ((index % n) + n) % n
        return pal[i]
    }
    function alpha(c, a) { return Qt.rgba(c.r, c.g, c.b, a) }
    // Tipografia
    readonly property string fontFamily: "Inter"
    readonly property int fontBody: t.fontBody
    readonly property int fontTitle: t.fontTitle
    readonly property int fontHeading: t.fontHeading
    readonly property int fontCaption: t.fontCaption
    readonly property int fontMicro: t.fontMicro
    readonly property int fontNumeric: t.fontNumeric
    readonly property int fontDisplay: t.fontDisplay
    // Metricas
    readonly property int controlH: t.controlH
    readonly property int controlHSmall: t.controlHSmall
    readonly property int topBarH: t.topBarH
    readonly property int statusH: t.statusH
    readonly property int devBarH: t.devBarH
    readonly property int panelPad: t.panelPad
    readonly property int panelRadius: t.panelRadius
    readonly property int controlRadius: t.controlRadius
    readonly property int clipRadius: t.clipRadius
    readonly property bool sectionUppercase: t.sectionUppercase
    readonly property int panelBorderWidth: t.panelBorderWidth
    readonly property bool tintedTrackHeaders: t.tintedTrackHeaders
    readonly property real clipFillAlpha: t.clipFillAlpha
    readonly property real clipBorderAlpha: t.clipBorderAlpha
    readonly property real clipHeaderAlpha: t.clipHeaderAlpha
    readonly property real waveFillAlpha: t.waveFillAlpha
    readonly property real headerLetterSpacing: t.headerLetterSpacing
    readonly property bool rowAccent: t.rowAccent
    readonly property color pianoWhite: t.pianoWhite
    readonly property color pianoBlack: t.pianoBlack
    readonly property color pianoText: t.pianoText
    readonly property string variantLabel: variant === "A2" ? "A2 · Modular Creative" : (variant === "A3" ? "A3 · Modular Minimal" : "A1 · Modular Dark")
}
