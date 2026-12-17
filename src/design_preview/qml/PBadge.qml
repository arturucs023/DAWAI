import QtQuick

// Etiqueta compacta de estado/contexto (DEMO, MIDI, AUDIO, OK, etc.).
Rectangle {
    id: root
    property string text: ""
    property string tone: "neutral" // neutral | accent | green | blue | yellow | red | outline
    property bool compact: false
    readonly property color toneColor: {
        if (tone === "accent") return PTheme.accent
        if (tone === "green") return PTheme.green
        if (tone === "blue") return PTheme.blue
        if (tone === "yellow") return PTheme.yellow
        if (tone === "red") return PTheme.red
        if (tone === "outline") return PTheme.text2
        return PTheme.text2
    }
    implicitWidth: label.implicitWidth + (compact ? 8 : 12)
    implicitHeight: compact ? 13 : 16
    radius: 2
    color: tone === "outline" ? "transparent" : (tone === "neutral" ? PTheme.bg2 : PTheme.alpha(toneColor, 0.15))
    border.color: tone === "outline" ? PTheme.line : (tone === "neutral" ? PTheme.line : PTheme.alpha(toneColor, 0.40))
    border.width: 1

    Text {
        id: label
        anchors.centerIn: parent
        text: root.text
        color: root.toneColor
        font.family: PTheme.fontFamily
        font.pixelSize: root.compact ? 9 : 10
        font.weight: Font.DemiBold
        font.letterSpacing: 0.5
        font.features: ({ "tnum": 1 })
    }
    Accessible.role: Accessible.StaticText
    Accessible.name: text
}
