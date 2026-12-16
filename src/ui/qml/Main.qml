// DAWAI Studio - andamiaje visual de Fase 1 (integracion Qt 6 + CMake).
// No es una vista definitiva ni contiene controles de producto: las vistas se
// diseñan en la Fase 2A y se implementan desde la Fase 3 sobre el dispatcher.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: window
    objectName: "phaseOneScaffold"
    visible: true
    width: 1120
    height: 700
    minimumWidth: 960
    minimumHeight: 620
    title: "DAWAI Studio"
    color: "#18191E"

    property string appName: "DAWAI Studio"
    property string appVersion: "0.1.0"
    property string qtVersion: ""
    property string buildQtVersion: ""
    property string buildArch: ""

    Rectangle {
        anchors.fill: parent
        color: "#18191E"

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: 3
            color: "#FF8F2B"
        }

        RowLayout {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 24
            spacing: 12

            Rectangle {
                width: 28
                height: 28
                radius: 6
                color: "#FF8F2B"
                Text {
                    anchors.centerIn: parent
                    text: "D"
                    color: "#18191E"
                    font.family: "Segoe UI"
                    font.pixelSize: 17
                    font.weight: Font.Bold
                }
            }
            Column {
                spacing: 1
                Text {
                    text: "DAWAI"
                    color: "#E9EBF1"
                    font.family: "Segoe UI"
                    font.pixelSize: 20
                    font.weight: Font.Bold
                    font.letterSpacing: 1.2
                }
                Text {
                    text: "STUDIO  ·  AI-NATIVE DAW"
                    color: "#9196A5"
                    font.family: "Segoe UI"
                    font.pixelSize: 10
                    font.weight: Font.DemiBold
                    font.letterSpacing: 1.4
                }
            }
            Item { Layout.fillWidth: true }
            Rectangle {
                radius: 4
                color: "#1E2026"
                border.color: "#3A3D4A"
                border.width: 1
                implicitWidth: phaseLabel.implicitWidth + 20
                implicitHeight: 26
                Text {
                    id: phaseLabel
                    anchors.centerIn: parent
                    text: "FASE 1  ·  INTEGRACIÓN QT 6 + CMAKE"
                    color: "#FF8F2B"
                    font.family: "Segoe UI"
                    font.pixelSize: 10
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.8
                }
            }
        }

        ColumnLayout {
            anchors.centerIn: parent
            width: Math.min(parent.width - 96, 720)
            spacing: 0

            Text {
                Layout.fillWidth: true
                text: "Base técnica lista"
                color: "#E9EBF1"
                font.family: "Segoe UI"
                font.pixelSize: 34
                font.weight: Font.Bold
                horizontalAlignment: Text.AlignHCenter
            }
            Text {
                Layout.fillWidth: true
                Layout.topMargin: 10
                text: "Interfaz Qt 6 / Qt Quick compilada con CMake, módulo QML propio y despliegue reproducible. Aún no es una vista de producto: el diseño visual se define en la Fase 2A y las vistas funcionales comienzan en la Fase 3."
                color: "#9196A5"
                font.family: "Segoe UI"
                font.pixelSize: 14
                lineHeight: 1.35
                wrapMode: Text.WordWrap
                horizontalAlignment: Text.AlignHCenter
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: 34
                implicitHeight: infoGrid.implicitHeight + 32
                radius: 8
                color: "#1E2026"
                border.color: "#3A3D4A"
                border.width: 1

                GridLayout {
                    id: infoGrid
                    anchors.fill: parent
                    anchors.margins: 16
                    columns: 4
                    columnSpacing: 24
                    rowSpacing: 14

                    Text { text: "EJECUTABLE"; color: "#9196A5"; font.family: "Segoe UI"; font.pixelSize: 10; font.weight: Font.DemiBold; font.letterSpacing: 1.0 }
                    Text { text: "dawai-studio.exe"; color: "#E9EBF1"; font.family: "Consolas"; font.pixelSize: 12 }
                    Text { text: "VERSIÓN"; color: "#9196A5"; font.family: "Segoe UI"; font.pixelSize: 10; font.weight: Font.DemiBold; font.letterSpacing: 1.0 }
                    Text { text: window.appVersion; color: "#E9EBF1"; font.family: "Consolas"; font.pixelSize: 12 }

                    Text { text: "QT EN EJECUCIÓN"; color: "#9196A5"; font.family: "Segoe UI"; font.pixelSize: 10; font.weight: Font.DemiBold; font.letterSpacing: 1.0 }
                    Text { text: window.qtVersion.length ? window.qtVersion : "—"; color: "#58CD82"; font.family: "Consolas"; font.pixelSize: 12 }
                    Text { text: "QT DE COMPILACIÓN"; color: "#9196A5"; font.family: "Segoe UI"; font.pixelSize: 10; font.weight: Font.DemiBold; font.letterSpacing: 1.0 }
                    Text { text: window.buildQtVersion.length ? window.buildQtVersion : "—"; color: "#E9EBF1"; font.family: "Consolas"; font.pixelSize: 12 }

                    Text { text: "MÓDULO QML"; color: "#9196A5"; font.family: "Segoe UI"; font.pixelSize: 10; font.weight: Font.DemiBold; font.letterSpacing: 1.0 }
                    Text { text: "Dawai.Studio 1.0"; color: "#E9EBF1"; font.family: "Consolas"; font.pixelSize: 12 }
                    Text { text: "HERRAMIENTA"; color: "#9196A5"; font.family: "Segoe UI"; font.pixelSize: 10; font.weight: Font.DemiBold; font.letterSpacing: 1.0 }
                    Text { text: window.buildArch.length ? window.buildArch : "—"; color: "#E9EBF1"; font.family: "Consolas"; font.pixelSize: 12 }
                }
            }

            Text {
                Layout.fillWidth: true
                Layout.topMargin: 22
                text: "Licencia Qt: LGPLv3 con enlace dinámico · Nucleo C++20 sin modificaciones · GUI Win32 legacy conservada"
                color: "#6F7485"
                font.family: "Segoe UI"
                font.pixelSize: 11
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
            }
        }

        Text {
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            anchors.margins: 20
            text: "Sin controles de producto en esta fase"
            color: "#5E6374"
            font.family: "Consolas"
            font.pixelSize: 10
        }
        Text {
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 20
            text: "docs/qt6-migration"
            color: "#5E6374"
            font.family: "Consolas"
            font.pixelSize: 10
        }
    }
}
