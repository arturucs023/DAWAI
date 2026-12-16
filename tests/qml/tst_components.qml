import QtQuick
import QtQuick.Controls
import QtTest
import Dawai.Studio

TestCase {
    id: testCase
    name: "ComponentsQml"
    visible: true
    when: windowShown
    width: 900
    height: 700

    DButton {
        id: primaryButton
        x: 16; y: 16; width: 130
        text: "Reproducir"
        variant: "primary"
        iconName: "play"
    }
    DButton {
        id: toggleButton
        x: 160; y: 16; width: 110
        text: "Toggle"
        variant: "toggle"
        selected: true
    }
    DIconButton {
        id: iconButton
        x: 16; y: 60
        iconName: "square"
        tooltip: "Detener"
        accessibleName: "Detener prueba"
    }
    DTab {
        id: tab
        x: 60; y: 60
        text: "Arrangement"
        meta: "3"
        selected: true
    }
    DSearchField {
        id: searchField
        x: 220; y: 60
        width: 220
        placeholder: "Buscar"
    }
    DFader {
        id: fader
        x: 16; y: 120
        width: 34; height: 160
        minimumValue: -60; maximumValue: 24; stepSize: 1; value: 0; defaultValue: 0
        accessibleName: "Fader de prueba"
    }
    DKnob {
        id: knob
        x: 80; y: 120
        minimumValue: -1; maximumValue: 1; stepSize: 0.1; value: 0; defaultValue: 0
        accessibleName: "Pan de prueba"
    }
    DMeter {
        id: meter
        x: 140; y: 120
        implicitWidth: 12; implicitHeight: 96
        levelDb: -6.0; holdDb: -3.0
    }
    DToast {
        id: toast
        x: 180; y: 120
        message: "Error de prueba"
        severity: "error"
        code: "IO_ERROR"
    }
    DEmptyState {
        id: emptyState
        x: 16; y: 300
        width: 260
        iconName: "layers"
        title: "Vacío"
        description: "Sin contenido"
        actionText: "Acción"
    }
    DStatusBar {
        id: statusBar
        x: 0; y: 400
        width: 600
        leftText: "Izquierda"
        rightText: "Derecha"
    }
    DPanel {
        id: panel
        x: 560; y: 16
        width: 260; height: 120
        title: "Panel de prueba"
        subtitle: "DEMO"
        Item {
            anchors.fill: parent
            Text { anchors.centerIn: parent; text: "contenido"; color: Theme.text }
        }
    }
    DDialog {
        id: dialog
        title: "Diálogo de prueba"
        message: "Mensaje"
        acceptText: "Aceptar"
    }

    SignalSpy { id: buttonClickSpy; target: primaryButton; signalName: "clicked" }
    SignalSpy { id: iconClickSpy; target: iconButton; signalName: "clicked" }
    SignalSpy { id: tabClickSpy; target: tab; signalName: "clicked" }
    SignalSpy { id: faderMovedSpy; target: fader; signalName: "moved" }
    SignalSpy { id: faderCommittedSpy; target: fader; signalName: "committed" }
    SignalSpy { id: knobCommittedSpy; target: knob; signalName: "committed" }
    SignalSpy { id: searchAcceptedSpy; target: searchField; signalName: "accepted" }

    function test_themeTokens() {
        compare(Theme.fontFamily, "Inter")
        compare(Theme.accent.toString(), "#ff8f2b")
        compare(Theme.trackColor(8), Theme.trackColors[0])
        compare(Theme.severityColor("error"), Theme.red)
        compare(Theme.severityColor("success"), Theme.green)
        verify(Theme.lineStrong !== Theme.line)
    }

    function test_buttonClicksAndStates() {
        compare(primaryButton.text, "Reproducir")
        compare(primaryButton.variant, "primary")
        compare(primaryButton.Accessible.name, "Reproducir")
        mouseClick(primaryButton)
        tryCompare(buttonClickSpy, "count", 1)

        compare(toggleButton.selected, true)
        compare(toggleButton.isToggleSelected, true)
        mouseClick(iconButton)
        tryCompare(iconClickSpy, "count", 1)
        compare(iconButton.Accessible.name, "Detener prueba")
        mouseClick(tab)
        tryCompare(tabClickSpy, "count", 1)
        compare(tab.meta, "3")

        primaryButton.enabled = false
        mouseClick(primaryButton)
        wait(20)
        compare(buttonClickSpy.count, 1)
        primaryButton.enabled = true
    }

    function test_searchFieldClear() {
        searchField.text = "reggaeton"
        compare(searchField.text, "reggaeton")
        searchField.accepted()
        tryCompare(searchAcceptedSpy, "count", 1)
        searchField.text = ""
        compare(searchField.length, 0)
    }

    function test_faderKeyboardAndWheel() {
        compare(fader.value, 0)
        var commitsBefore = faderCommittedSpy.count
        fader.forceActiveFocus()
        keyClick(Qt.Key_Up)
        compare(fader.value, 1)
        keyClick(Qt.Key_Down)
        compare(fader.value, 0)
        keyClick(Qt.Key_End)
        compare(fader.value, 24)
        keyClick(Qt.Key_Home)
        compare(fader.value, -60)
        tryCompare(faderCommittedSpy, "count", commitsBefore + 4)
        verify(faderMovedSpy.count >= 4)
        verify(fader.Accessible.role === Accessible.Slider)
        fader.value = 0
    }

    function test_faderDragAndDoubleClick() {
        fader.value = 0
        var before = faderMovedSpy.count
        mousePress(fader, 17, 80)
        mouseMove(fader, 17, 40)
        mouseRelease(fader, 17, 40)
        verify(faderMovedSpy.count > before)
        verify(fader.value > 0)
        verify(faderCommittedSpy.count >= 1)
        mouseDoubleClickSequence(fader, 17, 80)
        compare(fader.value, 0)
    }

    function test_knobKeyboardAndMeterProps() {
        knob.forceActiveFocus()
        keyClick(Qt.Key_Right)
        compare(knob.value.toFixed(1), "0.1")
        tryCompare(knobCommittedSpy, "count", 1)
        keyClick("a")
        compare(knob.value.toFixed(1), "0.1")
        knob.value = 0
        compare(meter.levelDb, -6.0)
        compare(meter.holdDb, -3.0)
        verify(meter.levelNorm > 0.8 && meter.levelNorm < 1.0)
        verify(!meter.clipping)
        meter.levelDb = 0.0
        verify(meter.clipping)
        meter.levelDb = -60.0
        compare(meter.levelNorm, 0.0)
    }

    function test_toastEmptyPanelStatusDialog() {
        compare(toast.severity, "error")
        compare(toast.code, "IO_ERROR")
        compare(emptyState.title, "Vacío")
        compare(emptyState.actionText, "Acción")
        compare(statusBar.leftText, "Izquierda")
        compare(panel.title, "Panel de prueba")
        compare(panel.subtitle, "DEMO")
        compare(dialog.title, "Diálogo de prueba")
        dialog.open()
        tryCompare(dialog, "opened", true)
        dialog.rejected()
        dialog.close()
        tryCompare(dialog, "opened", false)
    }
}
