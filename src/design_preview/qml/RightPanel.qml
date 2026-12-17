import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Panel derecho del prototipo: cabecera con titulo + maximizar/cerrar, riel de
// pestanas contextuales (Inspector, AI Producer, Actividad, Trabajos,
// Historial, Masterizacion) y contenido segun el modo activo.
Rectangle {
    id: root
    property string mode: "inspectorTrack"
    property bool maximized: false
    property var tracks: preview.tracks
    property int selectedTrackIndex: 4
    property string selectedClipId: "Melodia:0"
    property var muted: ({})
    property var soloed: ({})
    readonly property bool isInspector: mode === "inspectorTrack" || mode === "inspectorClip"
    readonly property string titleText: {
        if (mode === "inspectorClip") return "Inspector de clip"
        if (mode === "inspectorTrack") return "Inspector de pista"
        if (mode === "aiProducer") return "AI Producer"
        if (mode === "activity") return "Actividad de agentes"
        if (mode === "jobs") return "Trabajos"
        if (mode === "history") return "Historial"
        if (mode === "mastering") return "Masterización"
        return "Panel"
    }

    signal notify(string message)
    signal modeRequested(string mode)
    signal maximizeRequested()
    signal closeRequested()
    signal openDevicesRequested()
    signal openPianoRollRequested()
    signal openAiCenterRequested()
    signal openMasterChainRequested()
    signal inspectClipRequested()
    signal muteToggled(string trackId)
    signal soloToggled(string trackId)

    color: PTheme.bg1

    Rectangle {
        id: header
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: 28
        color: PTheme.header
        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }
        Text {
            x: 10
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - 62
            text: root.titleText
            color: PTheme.text
            font.family: PTheme.fontFamily
            font.pixelSize: PTheme.fontCaption
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }
        PIconButton {
            id: maxBtn
            anchors.right: closeBtn.left
            anchors.rightMargin: 1
            anchors.verticalCenter: parent.verticalCenter
            iconName: root.maximized ? "minimize" : "maximize"
            buttonSize: 22; iconSize: 12
            variant: "ghost"
            selected: root.maximized
            tooltip: root.maximized ? "Restaurar panel derecho" : "Maximizar panel derecho"
            accessibleName: root.maximized ? "Restaurar panel derecho" : "Maximizar panel derecho"
            onClicked: root.maximizeRequested()
        }
        PIconButton {
            id: closeBtn
            anchors.right: parent.right
            anchors.rightMargin: 3
            anchors.verticalCenter: parent.verticalCenter
            iconName: "panel-right-close"
            buttonSize: 22; iconSize: 12
            variant: "ghost"
            tooltip: "Ocultar panel derecho"
            accessibleName: "Ocultar panel derecho"
            onClicked: root.closeRequested()
        }
    }

    Rectangle {
        id: rail
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: header.bottom
        height: 26
        color: PTheme.bg1
        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }
        Row {
            x: 6
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            PIconButton {
                iconName: "sliders-horizontal"; buttonSize: 23; iconSize: 13; variant: "ghost"
                selected: root.isInspector
                tooltip: "Inspector de pista / clip"; accessibleName: "Inspector"
                onClicked: root.modeRequested("inspectorTrack")
            }
            PIconButton {
                iconName: "brain"; buttonSize: 23; iconSize: 13; variant: "ghost"
                selected: root.mode === "aiProducer"
                tooltip: "AI Producer (resumen)"; accessibleName: "AI Producer"
                onClicked: root.modeRequested("aiProducer")
            }
            PIconButton {
                iconName: "activity"; buttonSize: 23; iconSize: 13; variant: "ghost"
                selected: root.mode === "activity"
                tooltip: "Actividad de agentes"; accessibleName: "Actividad de agentes"
                onClicked: root.modeRequested("activity")
            }
            PIconButton {
                iconName: "clipboard-list"; buttonSize: 23; iconSize: 13; variant: "ghost"
                selected: root.mode === "jobs"
                tooltip: "Trabajos"; accessibleName: "Trabajos"
                onClicked: root.modeRequested("jobs")
            }
            PIconButton {
                iconName: "clock"; buttonSize: 23; iconSize: 13; variant: "ghost"
                selected: root.mode === "history"
                tooltip: "Historial"; accessibleName: "Historial"
                onClicked: root.modeRequested("history")
            }
            PIconButton {
                iconName: "gauge"; buttonSize: 23; iconSize: 13; variant: "ghost"
                selected: root.mode === "mastering"
                tooltip: "Masterización"; accessibleName: "Masterización"
                onClicked: root.modeRequested("mastering")
            }
        }
    }

    Item {
        id: body
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: rail.bottom
        anchors.bottom: parent.bottom

        InspectorPanel {
            anchors.fill: parent
            visible: root.isInspector
            inspectorMode: root.mode === "inspectorClip" ? "clip" : "track"
            tracks: root.tracks
            selectedTrackIndex: root.selectedTrackIndex
            selectedClipId: root.selectedClipId
            muted: root.muted
            soloed: root.soloed
            onNotify: (message) => root.notify(message)
            onOpenDevicesRequested: root.openDevicesRequested()
            onOpenPianoRollRequested: root.openPianoRollRequested()
            onInspectClipRequested: root.inspectClipRequested()
            onMuteToggled: (trackId) => root.muteToggled(trackId)
            onSoloToggled: (trackId) => root.soloToggled(trackId)
        }
        AiSummaryPanel {
            anchors.fill: parent
            visible: root.mode === "aiProducer"
            onNotify: (message) => root.notify(message)
            onOpenAiCenterRequested: root.openAiCenterRequested()
            onActivityRequested: root.modeRequested("activity")
        }
        ActivityPanel {
            anchors.fill: parent
            visible: root.mode === "activity"
        }
        JobsPanel {
            anchors.fill: parent
            visible: root.mode === "jobs"
            onNotify: (message) => root.notify(message)
        }
        HistoryPanel {
            anchors.fill: parent
            visible: root.mode === "history"
            onNotify: (message) => root.notify(message)
        }
        MasteringPanel {
            anchors.fill: parent
            visible: root.mode === "mastering"
            onNotify: (message) => root.notify(message)
            onOpenMasterChainRequested: root.openMasterChainRequested()
        }
    }
}
