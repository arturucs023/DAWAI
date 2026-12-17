import QtQuick
import Dawai.Studio

// Faceplate de instrumento de pads (Drum Machine / Sampler) para Device Rack.
Item {
    id: root
    property var store: ({})
    property string deviceId: ""
    property color accent: PTheme.accent
    property bool bypass: false
    property string faceKind: "drumMachine"
    property int selectedPad: 0
    opacity: bypass ? 0.45 : 1

    function pv(name, def) {
        if (!store) return def
        var k = deviceId + ":" + name
        return (k in store) ? store[k] : def
    }
    function ps(name, v) { if (store) store[deviceId + ":" + name] = v }
    function pctText(v) { return Math.round(Math.max(0, Math.min(1, v)) * 100) + "%" }
    function dbText(v) { return (v >= 0 ? "+" : "") + v.toFixed(1) + " dB" }
    function padName(i) {
        if (root.faceKind === "sampler") {
            var slots = ["Slot 1", "Slot 2", "Slot 3", "Slot 4", "Slot 5", "Slot 6", "Slot 7", "Slot 8"]
            return slots[i]
        }
        var names = ["Kick", "Snare", "Clap", "Hat cer.", "Hat ab.", "Tom", "Ride", "Crash"]
        return names[i]
    }

    // ------------------------------------------------------------- PADS
    Item {
        id: padsSec
        x: 0
        y: 0
        width: Math.round(root.width * 0.58)
        height: root.height
        Text {
            x: 2; y: 0
            text: root.faceKind === "sampler" ? "SLOTS DE MUESTRA" : "PADS · KIT"
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
        }
        Grid {
            id: padGrid
            x: 2
            y: 18
            width: parent.width - 4
            height: parent.height - 22
            columns: 4
            spacing: 6
            Repeater {
                model: 8
                delegate: Rectangle {
                    id: pad
                    readonly property bool selected: index === root.selectedPad
                    readonly property bool accentPad: index % 4 === 0
                    width: (padGrid.width - padGrid.spacing * 3) / 4
                    height: (padGrid.height - padGrid.spacing) / 2
                    radius: 4
                    color: selected
                           ? Qt.rgba(root.accent.r, root.accent.g, root.accent.b, 0.28)
                           : (accentPad ? PTheme.bg2 : PTheme.bg1)
                    border.width: selected ? 2 : 1
                    border.color: selected ? root.accent : PTheme.line
                    Rectangle {
                        x: 6; y: 6
                        width: 5; height: 5; radius: 2.5
                        color: selected || pad.accentPad ? root.accent : PTheme.text3
                        opacity: selected ? 1 : 0.7
                    }
                    Text {
                        anchors.left: parent.left; anchors.leftMargin: 6
                        anchors.bottom: parent.bottom; anchors.bottomMargin: 5
                        text: root.padName(index)
                        color: selected ? PTheme.text : PTheme.text2
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        font.weight: selected ? Font.DemiBold : Font.Medium
                    }
                    Text {
                        anchors.right: parent.right; anchors.rightMargin: 6
                        anchors.top: parent.top; anchors.topMargin: 4
                        text: "P" + (index + 1)
                        color: PTheme.text3
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                    }
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.selectedPad = index
                    }
                }
            }
        }
    }
    Rectangle { x: padsSec.width + 2; y: 2; width: 1; height: parent.height - 4; color: PTheme.lineSoft }

    // ------------------------------------------------------- PARAMETROS
    Item {
        id: paramsSec
        x: padsSec.width + 6
        y: 0
        width: root.width - x
        height: root.height
        Text {
            x: 2; y: 0
            text: "VOZ · " + root.padName(root.selectedPad).toUpperCase()
            color: PTheme.text2
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
        }
        Row {
            id: row1
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(22, Math.round((root.height - 106) / 2))
            spacing: 10
            PParamKnob {
                id: tuneK
                label: "TUNE"; width: 50
                value: root.pv("tune", 0.5); defaultValue: 0.5
                valueText: Math.round((tuneK.value - 0.5) * 24) + " st"; color: root.accent
                onMoved: (v) => root.ps("tune", v)
            }
            PParamKnob {
                id: decayK
                label: "DECAY"; width: 50
                value: root.pv("decay", 0.42); defaultValue: 0.42
                valueText: root.pctText(decayK.value); color: root.accent
                onMoved: (v) => root.ps("decay", v)
            }
            PParamKnob {
                id: toneK
                label: "TONO"; width: 50
                value: root.pv("tone", 0.58); defaultValue: 0.58
                valueText: root.pctText(toneK.value); color: root.accent
                onMoved: (v) => root.ps("tone", v)
            }
            PParamKnob {
                id: levelK
                label: "NIVEL"; width: 50
                value: root.pv("level", 0.74); defaultValue: 0.74
                valueText: root.dbText((levelK.value - 0.74) * 24); color: root.accent
                onMoved: (v) => root.ps("level", v)
            }
        }
        Rectangle {
            x: 4
            y: row1.y + row1.height + 10
            width: parent.width - 8
            height: 1
            color: PTheme.lineSoft
        }
        Row {
            id: row2
            anchors.horizontalCenter: parent.horizontalCenter
            y: row1.y + row1.height + 20
            spacing: 10
            PParamKnob {
                id: panK
                label: "PAN"; width: 50
                value: root.pv("pan", 0.5); defaultValue: 0.5
                valueText: panK.value < 0.02 ? "L" + Math.round((0.5 - panK.value) * 200) : (panK.value > 0.98 ? "R" + Math.round((panK.value - 0.5) * 200) : "C")
                color: root.accent
                onMoved: (v) => root.ps("pan", v)
            }
            PParamKnob {
                id: sendK
                label: "ENVÍO"; width: 50
                value: root.pv("send", 0.22); defaultValue: 0.22
                valueText: root.pctText(sendK.value); color: root.accent
                onMoved: (v) => root.ps("send", v)
            }
            PParamKnob {
                id: driveK
                label: "SATURACIÓN"; width: 56
                value: root.pv("drive", 0.16); defaultValue: 0.16
                valueText: root.pctText(driveK.value); color: root.accent
                onMoved: (v) => root.ps("drive", v)
            }
        }
        Text {
            x: 4
            y: Math.min(parent.height - 22, row2.y + row2.height + 12)
            width: parent.width - 8
            text: "Clic en un pad para seleccionarlo (sin audio en el prototipo)."
            color: PTheme.text3
            font.family: PTheme.fontFamily
            font.pixelSize: 9
            elide: Text.ElideRight
        }
    }
}
