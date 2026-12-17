import QtQuick

// Parametro de dispositivo: etiqueta + knob + lectura formateada. El valor
// puede persistirse en un store externo (objeto JS plano) mediante onMoved.
Item {
    id: root
    property string label: ""
    property real value: 0
    property real defaultValue: 0
    property real minimumValue: 0
    property real maximumValue: 1
    property real stepSize: 0.01
    property string valueText: ""
    property color color: PTheme.accent
    property int knobSize: 28
    signal moved(real value)
    signal committed(real value)

    implicitWidth: Math.max(compactLabel.implicitWidth, compactValue.implicitWidth) + 8
    implicitHeight: compactLabel.implicitHeight + 4 + knobSize + 2 + compactValue.implicitHeight

    Text {
        id: compactLabel
        anchors.top: parent.top
        anchors.horizontalCenter: parent.horizontalCenter
        text: root.label
        color: PTheme.text2
        font.family: PTheme.fontFamily
        font.pixelSize: 9
        font.weight: Font.DemiBold
        font.letterSpacing: 0.4
    }
    PKnob {
        id: knob
        anchors.top: compactLabel.bottom
        anchors.topMargin: 4
        anchors.horizontalCenter: parent.horizontalCenter
        width: root.knobSize
        height: root.knobSize
        compact: true
        value: root.value
        minimumValue: root.minimumValue
        maximumValue: root.maximumValue
        defaultValue: root.defaultValue
        stepSize: root.stepSize
        color: root.color
        enabled: root.enabled
        accessibleName: root.label
        onMoved: (v) => {
            root.value = v
            root.moved(v)
        }
        onCommitted: (v) => root.committed(v)
    }
    Text {
        id: compactValue
        anchors.top: knob.bottom
        anchors.topMargin: 2
        anchors.horizontalCenter: parent.horizontalCenter
        text: root.valueText
        color: PTheme.text
        font.family: PTheme.fontFamily
        font.pixelSize: 9
        font.features: ({ "tnum": 1 })
    }
}
