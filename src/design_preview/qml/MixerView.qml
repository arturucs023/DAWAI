import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Prototipo Fase 2A: Mixer (DEMO). 8 tiras de pista + 2 buses + Master con
// inserts, envios, pan, M/S, fader, medidor dBFS con peak-hold y lectura de
// nivel. Valores y niveles son datos DEMO; los faders/knobs responden en local.
Item {
    id: root
    property var channels: preview.mixerChannels
    property var muted: ({})
    property var soloed: ({})
    property string selectedChannelId: ""
    property bool showInserts: true
    property bool showSends: true

    readonly property int toolbarH: 28
    readonly property int stripGap: 2
    readonly property int stripCount: Math.max(1, channels.length)
    readonly property real availableW: Math.max(stripsFlick.width - 12,
                                                stripCount * 72 + (stripCount - 1) * stripGap)
    readonly property real stripW: Math.max(72, (availableW - (stripCount - 1) * stripGap) / stripCount)
    readonly property real rowW: stripCount * stripW + (stripCount - 1) * stripGap

    signal notify(string message)
    signal channelSelected(string channelId)
    signal channelActivated(string channelId)
    signal muteToggled(string channelId)
    signal soloToggled(string channelId)

    function dbText(v) {
        if (v <= -59.9) return "-∞"
        return (v >= 0 ? "+" : "") + v.toFixed(1)
    }
    function panText(v) {
        if (Math.abs(v) < 0.005) return "C"
        return v < 0 ? "L" + Math.round(-v * 100) : "R" + Math.round(v * 100)
    }

    Rectangle {
        id: toolbar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: root.toolbarH
        color: PTheme.bg1
        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }
        Row {
            anchors.left: parent.left
            anchors.leftMargin: 9
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: "Mezclador"
                color: PTheme.text
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontCaption
                font.weight: Font.DemiBold
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: "8 pistas · 2 buses · Master · niveles DEMO (dBFS)"
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontMicro
            }
        }
        Row {
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 4
            PButton {
                compact: true
                text: "Inserts"
                iconName: "sliders-horizontal"
                variant: "ghost"
                selected: root.showInserts
                tooltip: "Mostrar u ocultar la sección de inserts"
                onClicked: root.showInserts = !root.showInserts
            }
            PButton {
                compact: true
                text: "Envíos"
                iconName: "send"
                variant: "ghost"
                selected: root.showSends
                tooltip: "Mostrar u ocultar la sección de envíos"
                onClicked: root.showSends = !root.showSends
            }
        }
    }

    Flickable {
        id: stripsFlick
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: toolbar.bottom
        anchors.bottom: parent.bottom
        contentWidth: Math.max(width, root.rowW + 12)
        contentHeight: height
        flickableDirection: Flickable.HorizontalFlick
        interactive: contentWidth > width
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.horizontal: ScrollBar {
            policy: stripsFlick.contentWidth > stripsFlick.width + 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            height: 6
        }

        Row {
            id: stripsRow
            x: 6
            y: 2
            spacing: root.stripGap
            Repeater {
                model: root.channels
                delegate: Item {
                    id: strip
                    property var stripChannel: modelData
                    property string channelId: modelData.id
                    readonly property color tc: PTheme.trackColor(modelData.colorSlot)
                    readonly property bool selected: modelData.id === root.selectedChannelId
                    readonly property bool isMaster: modelData.kind === "master"
                    readonly property bool isBus: modelData.kind === "bus"
                    readonly property bool showScale: strip.width >= 106 || isMaster
                    width: root.stripW
                    height: stripsFlick.height - 4

                    Rectangle {
                        anchors.fill: parent
                        radius: 3
                        color: strip.selected ? PTheme.bg2 : (strip.isMaster ? PTheme.header : PTheme.bg1)
                        border.width: 1
                        border.color: strip.selected ? PTheme.lineStrong : PTheme.lineSoft
                    }
                    Rectangle {
                        x: 1; y: 1; width: parent.width - 2; height: 3
                        radius: 1
                        color: strip.tc
                        opacity: strip.isMaster ? 1.0 : 0.85
                    }
                    Rectangle {
                        visible: strip.isMaster
                        anchors.fill: parent
                        anchors.margins: 1
                        radius: 2
                        color: "transparent"
                        border.color: PTheme.line
                        border.width: 1
                    }

                    // Cabecera: nombre + instrumento
                    Item {
                        id: headerBlock
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.topMargin: 4
                        height: 38
                        Text {
                            anchors.left: parent.left; anchors.right: parent.right; anchors.leftMargin: 4; anchors.rightMargin: 4
                            anchors.top: parent.top; anchors.topMargin: 3
                            horizontalAlignment: Text.AlignHCenter
                            text: strip.stripChannel.name
                            color: PTheme.text
                            font.family: PTheme.fontFamily
                            font.pixelSize: strip.isMaster ? PTheme.fontTitle : 12
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Text {
                            anchors.left: parent.left; anchors.right: parent.right; anchors.leftMargin: 4; anchors.rightMargin: 4
                            anchors.top: parent.top; anchors.topMargin: 20
                            horizontalAlignment: Text.AlignHCenter
                            text: strip.stripChannel.sub
                            color: PTheme.text2
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            elide: Text.ElideRight
                        }
                        MouseArea {
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.channelSelected(strip.channelId)
                            onDoubleClicked: root.channelActivated(strip.channelId)
                        }
                    }

                    // Inserts (3 slots fijos para alinear todas las tiras)
                    Item {
                        id: insertsBlock
                        visible: root.showInserts
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: headerBlock.bottom
                        height: 62
                        Text {
                            x: 7; y: 1
                            text: "INSERTS"
                            color: PTheme.text2
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            font.weight: Font.DemiBold
                            font.letterSpacing: 0.5
                        }
                        Repeater {
                            model: 3
                            delegate: Rectangle {
                                id: insertSlot
                                readonly property var insList: strip.stripChannel.inserts || []
                                readonly property bool filled: index < insList.length
                                readonly property string insName: filled ? insList[index] : ""
                                x: 6
                                y: 14 + index * 16
                                width: insertsBlock.width - 12
                                height: 14
                                radius: 2
                                color: filled ? PTheme.inset : "transparent"
                                border.width: 1
                                border.color: filled ? PTheme.line : PTheme.lineSoft
                                opacity: filled ? 1 : 0.55
                                Rectangle {
                                    visible: insertSlot.filled
                                    x: 4; anchors.verticalCenter: parent.verticalCenter
                                    width: 3; height: 3; radius: 1.5
                                    color: strip.tc
                                }
                                Text {
                                    visible: insertSlot.filled
                                    anchors.left: parent.left; anchors.leftMargin: 10
                                    anchors.right: parent.right; anchors.rightMargin: 3
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: insertSlot.insName
                                    color: PTheme.text
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 9
                                    elide: Text.ElideRight
                                }
                                Text {
                                    visible: !insertSlot.filled
                                    anchors.centerIn: parent
                                    text: "—"
                                    color: PTheme.text3
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 9
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    enabled: insertSlot.filled
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onDoubleClicked: root.notify("Abrir editor de " + insertSlot.insName + " (" + strip.stripChannel.name + ") — DEMO")
                                }
                            }
                        }
                    }

                    // Envios (2 slots)
                    Item {
                        id: sendsBlock
                        visible: root.showSends
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: insertsBlock.visible ? insertsBlock.bottom : headerBlock.bottom
                        height: 40
                        Text {
                            x: 7; y: 1
                            text: "ENVÍOS"
                            color: PTheme.text2
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            font.weight: Font.DemiBold
                            font.letterSpacing: 0.5
                        }
                        Repeater {
                            model: 2
                            delegate: Item {
                                id: sendRow
                                readonly property var sendsList: strip.stripChannel.sends || []
                                readonly property var sendData: index < sendsList.length ? sendsList[index] : null
                                x: 6
                                y: 13 + index * 13
                                width: sendsBlock.width - 12
                                height: 12
                                visible: index === 0 || sendData !== null
                                Rectangle {
                                    anchors.fill: parent
                                    visible: sendData !== null
                                    radius: 2
                                    color: PTheme.inset
                                    opacity: 0.8
                                }
                                Text {
                                    visible: sendData !== null
                                    anchors.left: parent.left; anchors.leftMargin: 3
                                    anchors.right: sendDb.left; anchors.rightMargin: 2
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: sendData ? sendData.target : ""
                                    color: PTheme.text
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 9
                                    elide: Text.ElideRight
                                }
                                Text {
                                    id: sendDb
                                    visible: sendData !== null
                                    anchors.right: parent.right; anchors.rightMargin: 3
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: sendData ? sendData.db.toFixed(0) + " dB" : ""
                                    color: PTheme.text2
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 9
                                    font.features: ({ "tnum": 1 })
                                }
                                Text {
                                    visible: index === 0 && sendData === null
                                    anchors.left: parent.left; anchors.leftMargin: 2
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: "Sin envíos"
                                    color: PTheme.text3
                                    font.family: PTheme.fontFamily
                                    font.pixelSize: 9
                                }
                            }
                        }
                    }

                    // Pan
                    Item {
                        id: panBlock
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: sendsBlock.visible ? sendsBlock.bottom : (insertsBlock.visible ? insertsBlock.bottom : headerBlock.bottom)
                        height: 42
                        Text {
                            x: 7; y: 1
                            text: "PAN"
                            color: PTheme.text2
                            font.family: PTheme.fontFamily
                            font.pixelSize: 9
                            font.weight: Font.DemiBold
                            font.letterSpacing: 0.5
                        }
                        Item {
                            anchors.horizontalCenter: parent.horizontalCenter
                            y: 11
                            width: 58
                            height: 28
                            PKnob {
                                id: panKnob
                                x: 0
                                y: 0
                                width: 28
                                height: 28
                                compact: true
                                centered: true
                                minimumValue: -1
                                maximumValue: 1
                                defaultValue: 0
                                stepSize: 0.01
                                value: strip.stripChannel.pan
                                color: strip.tc
                                accessibleName: "Pan " + strip.stripChannel.name
                            }
                            Text {
                                x: 31
                                anchors.verticalCenter: parent.verticalCenter
                                text: root.panText(panKnob.value)
                                color: PTheme.text2
                                font.family: PTheme.fontFamily
                                font.pixelSize: 9
                                font.features: ({ "tnum": 1 })
                            }
                        }
                    }

                    // M / S
                    Item {
                        id: msBlock
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: panBlock.bottom
                        height: 24
                        Row {
                            x: 6
                            y: 2
                            spacing: 4
                            PToggle {
                                width: (msBlock.width - 16) / 2
                                height: 20
                                text: "M"
                                tone: "yellow"
                                checked: root.muted[strip.channelId] === true
                                tooltip: "Silenciar " + strip.stripChannel.name + " (DEMO)"
                                onClicked: root.muteToggled(strip.channelId)
                            }
                            PToggle {
                                width: (msBlock.width - 16) / 2
                                height: 20
                                text: "S"
                                tone: "blue"
                                checked: root.soloed[strip.channelId] === true
                                tooltip: "Solo " + strip.stripChannel.name + " (DEMO)"
                                onClicked: root.soloToggled(strip.channelId)
                            }
                        }
                    }

                    // Fader + medidor
                    Rectangle {
                        id: faderWell
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: msBlock.bottom
                        anchors.bottom: readout.top
                        anchors.leftMargin: 5
                        anchors.rightMargin: 5
                        anchors.topMargin: 3
                        radius: 3
                        color: PTheme.inset
                        border.width: 1
                        border.color: PTheme.lineSoft

                        Item {
                            id: faderGroup
                            anchors.centerIn: parent
                            width: fader.width + 6 + meter.width
                            height: parent.height - 12
                            PFader {
                                id: fader
                                x: 0
                                y: 0
                                width: 34
                                height: parent.height
                                minimumValue: -60
                                maximumValue: 6
                                defaultValue: 0
                                stepSize: 0.1
                                value: strip.stripChannel.volumeDb
                                color: strip.tc
                                accessibleName: "Fader " + strip.stripChannel.name
                            }
                            PMeter {
                                id: meter
                                x: fader.width + 6
                                y: 3
                                width: strip.showScale ? 29 : 10
                                height: parent.height - 6
                                showScale: strip.showScale
                                compact: strip.width < 126
                                segments: 24
                                minDb: -60
                                maxDb: 0
                                levelDb: strip.stripChannel.meterDb
                                holdDb: strip.stripChannel.holdDb
                                accessibleName: "Medidor " + strip.stripChannel.name + " (DEMO)"
                            }
                        }
                    }

                    // Lectura de volumen
                    Item {
                        id: readout
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        height: 20
                        Text {
                            anchors.centerIn: parent
                            text: root.dbText(fader.value) + " dB"
                            color: PTheme.text
                            font.family: PTheme.fontFamily
                            font.pixelSize: 10
                            font.weight: Font.Medium
                            font.features: ({ "tnum": 1 })
                        }
                    }
                }
            }
        }
    }
}
