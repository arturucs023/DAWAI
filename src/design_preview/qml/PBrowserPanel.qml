import QtQuick
import QtQuick.Controls
import Dawai.Studio

// Panel izquierdo: Navegador (DEMO). Categorías, búsqueda, filtros, lista de
// resultados y preescucha. Catálogo de ejemplo sin indexación real (Resource
// Intelligence no forma parte de Fase 2A); los Plugins VST3/CLAP se muestran
// como "no escaneados" para no simular un escaneo inexistente.
Item {
    id: root
    property int activeCategory: 0
    property int filterIndex: 0
    property string searchText: ""
    property string selectedItemId: "s-1"
    property bool previewPlaying: false
    property int catalogRevision: 0
    readonly property real categoryH: Math.max(21, Math.min(28, Math.round(height * 0.026)))
    readonly property real itemH: Math.max(36, Math.min(54, Math.round(height * 0.044)))
    readonly property real previewH: Math.max(94, Math.min(150, Math.round(height * 0.11)))
    readonly property real previewWaveH: Math.max(22, Math.min(36, Math.round(previewH * 0.26)))
    readonly property real previewWaveY: previewH - 24 - previewWaveH

    readonly property var categories: [
        { key: "samples", name: "Samples", icon: "audio-waveform" },
        { key: "loops", name: "Loops", icon: "audio-lines" },
        { key: "instruments", name: "Instrumentos", icon: "piano" },
        { key: "vst3", name: "Plugins VST3", icon: "plug" },
        { key: "clap", name: "Plugins CLAP", icon: "cpu" },
        { key: "presets", name: "Presets", icon: "sparkles" },
        { key: "effects", name: "Efectos", icon: "sliders-horizontal" },
        { key: "midi", name: "Recursos MIDI", icon: "list-music" },
        { key: "favorites", name: "Favoritos", icon: "star" }
    ]
    readonly property var catalog: [
        { id: "s-1", cat: "samples", name: "Kick_909_Tight.wav", sub: "WAV · 48 kHz · 24 bit · 0.4 s", favorite: true, recent: true, previewType: "wave", seed: 1.1 },
        { id: "s-2", cat: "samples", name: "Snare_Clap_Layer.wav", sub: "WAV · 44.1 kHz · 16 bit · 0.6 s", favorite: false, recent: false, previewType: "wave", seed: 2.2 },
        { id: "s-3", cat: "samples", name: "Vinyl_Noise_Loop.wav", sub: "WAV · 48 kHz · 3.2 s · estéreo", favorite: false, recent: true, previewType: "wave", seed: 3.3 },
        { id: "s-4", cat: "samples", name: "Impact_Sub_Cine.wav", sub: "WAV · 48 kHz · 24 bit · 1.8 s", favorite: false, recent: false, previewType: "wave", seed: 4.4 },
        { id: "s-5", cat: "samples", name: "Field_Room_Tone.wav", sub: "WAV · 48 kHz · 5.4 s · estéreo", favorite: false, recent: false, previewType: "wave", seed: 5.5 },
        { id: "s-6", cat: "samples", name: "Texture_Wind_Soft.wav", sub: "WAV · 48 kHz · 4.0 s · estéreo", favorite: true, recent: false, previewType: "wave", seed: 6.6 },
        { id: "l-1", cat: "loops", name: "Pulse_Hat_120.wav", sub: "Loop · 120 BPM · 2 compases · 4/4", favorite: false, recent: true, previewType: "wave", seed: 7.7 },
        { id: "l-2", cat: "loops", name: "Broken_Perc_100.wav", sub: "Loop · 100 BPM · 2 compases · 4/4", favorite: false, recent: false, previewType: "wave", seed: 8.8 },
        { id: "l-3", cat: "loops", name: "Room_Shaker_96.wav", sub: "Loop · 96 BPM · 4 compases · 4/4", favorite: false, recent: false, previewType: "wave", seed: 9.9 },
        { id: "l-4", cat: "loops", name: "Analog_Pad_110.wav", sub: "Loop · 110 BPM · 4 compases · 4/4", favorite: false, recent: false, previewType: "wave", seed: 10.1 },
        { id: "i-1", cat: "instruments", name: "Drum Machine", sub: "Instrumento nativo · pads · DEMO", favorite: true, recent: false, previewType: "none", seed: 1 },
        { id: "i-2", cat: "instruments", name: "Bass Synth", sub: "Instrumento nativo · mono · DEMO", favorite: false, recent: false, previewType: "none", seed: 1 },
        { id: "i-3", cat: "instruments", name: "Poly Synth", sub: "Instrumento nativo · 8 voces · DEMO", favorite: false, recent: false, previewType: "none", seed: 1 },
        { id: "i-4", cat: "instruments", name: "Sampler · One-shots", sub: "Instrumento nativo · slots · DEMO", favorite: false, recent: false, previewType: "none", seed: 1 },
        { id: "v-1", cat: "vst3", name: "Sin plugins VST3 escaneados", sub: "El prototipo no escanea plugins; se listarán tras plugin.scan (Fase 4)", favorite: false, recent: false, previewType: "none", seed: 1, placeholder: true },
        { id: "c-1", cat: "clap", name: "Sin plugins CLAP escaneados", sub: "El prototipo no escanea plugins; se listarán tras plugin.scan (Fase 4)", favorite: false, recent: false, previewType: "none", seed: 1, placeholder: true },
        { id: "p-1", cat: "presets", name: "Poly Synth · Inicial", sub: "Preset de dispositivo nativo · DEMO", favorite: false, recent: false, previewType: "none", seed: 1 },
        { id: "p-2", cat: "presets", name: "Poly Synth · Cálido", sub: "Preset de dispositivo nativo · DEMO", favorite: false, recent: false, previewType: "none", seed: 1 },
        { id: "p-3", cat: "presets", name: "Bass Synth · Sub redondo", sub: "Preset de dispositivo nativo · DEMO", favorite: false, recent: false, previewType: "none", seed: 1 },
        { id: "p-4", cat: "presets", name: "Drum Machine · Kit básico", sub: "Preset de dispositivo nativo · DEMO", favorite: false, recent: false, previewType: "none", seed: 1 },
        { id: "p-5", cat: "presets", name: "Sampler · One-shot seco", sub: "Preset de dispositivo nativo · DEMO", favorite: false, recent: false, previewType: "none", seed: 1 },
        { id: "e-1", cat: "effects", name: "EQ de canal", sub: "Ecualizador · 4 bandas (DEMO)", favorite: false, recent: false, previewType: "none", seed: 1 },
        { id: "e-2", cat: "effects", name: "Compresor", sub: "Dinámica · umbral/ratio (DEMO)", favorite: false, recent: false, previewType: "none", seed: 1 },
        { id: "e-3", cat: "effects", name: "Delay", sub: "Retardo temporal (DEMO)", favorite: false, recent: false, previewType: "none", seed: 1 },
        { id: "e-4", cat: "effects", name: "Reverb", sub: "Reverb algorítmica (DEMO)", favorite: false, recent: false, previewType: "none", seed: 1 },
        { id: "e-5", cat: "effects", name: "Limitador", sub: "True peak (DEMO)", favorite: false, recent: false, previewType: "none", seed: 1 },
        { id: "m-1", cat: "midi", name: "Beat principal · Batería", sub: "MIDI · 48 notas · 2 compases · fixture real", favorite: false, recent: false, previewType: "wave", seed: 11.2, fixture: true },
        { id: "m-2", cat: "midi", name: "Clave · Percusión", sub: "MIDI · 6 notas · 1 compás · fixture real", favorite: false, recent: false, previewType: "wave", seed: 12.3, fixture: true },
        { id: "m-3", cat: "midi", name: "Bajo 01 · Bajo", sub: "MIDI · 12 notas · 2 compases · fixture real", favorite: false, recent: false, previewType: "wave", seed: 13.4, fixture: true },
        { id: "m-4", cat: "midi", name: "Acordes · Armonía", sub: "MIDI · 24 notas · 2 compases · fixture real", favorite: false, recent: false, previewType: "wave", seed: 14.5, fixture: true },
        { id: "m-5", cat: "midi", name: "Lead · Melodía", sub: "MIDI · 16 notas · 2 compases · fixture real", favorite: true, recent: false, previewType: "wave", seed: 15.6, fixture: true }
    ]

    readonly property var counts: computeCounts()
    readonly property var visibleItems: computeVisible()
    readonly property var selectedItem: findItem(selectedItemId)

    signal notify(string message)
    signal closeRequested()

    function findItem(id) {
        var list = root.catalog
        for (var i = 0; i < list.length; ++i) if (list[i].id === id) return list[i]
        return list.length > 0 ? list[0] : null
    }
    function computeCounts() {
        var _rev = root.catalogRevision
        var out = {}
        for (var c = 0; c < root.categories.length; ++c) {
            var key = root.categories[c].key
            var n = 0
            for (var i = 0; i < root.catalog.length; ++i) {
                var it = root.catalog[i]
                if (key === "favorites") { if (it.favorite === true) n += 1 }
                else if (it.cat === key) n += 1
            }
            out[key] = n
        }
        return out
    }
    function computeVisible() {
        var _rev = root.catalogRevision
        var q = root.searchText.trim().toLowerCase()
        var catKey = root.categories[Math.max(0, Math.min(root.categories.length - 1, root.activeCategory))].key
        var out = []
        for (var i = 0; i < root.catalog.length; ++i) {
            var it = root.catalog[i]
            if (q.length > 0) {
                if (it.name.toLowerCase().indexOf(q) < 0 && it.sub.toLowerCase().indexOf(q) < 0) continue
            } else {
                if (catKey === "favorites") { if (it.favorite !== true) continue }
                else if (it.cat !== catKey) continue
            }
            if (root.filterIndex === 1 && it.favorite !== true) continue
            if (root.filterIndex === 2 && it.recent !== true) continue
            out.push(it)
        }
        return out
    }
    function categoryIcon(cat) {
        for (var i = 0; i < root.categories.length; ++i) if (root.categories[i].key === cat) return root.categories[i].icon
        return "folder"
    }
    function toggleFavorite(id) {
        for (var i = 0; i < root.catalog.length; ++i) {
            if (root.catalog[i].id === id) {
                root.catalog[i].favorite = !(root.catalog[i].favorite === true)
            }
        }
        root.catalogRevision = root.catalogRevision + 1
    }
    function selectItem(item) {
        root.selectedItemId = item.id
        root.previewPlaying = false
    }
    function resultsTitle() {
        if (root.searchText.trim().length > 0) return "Búsqueda · " + root.visibleItems.length + " resultados"
        var cat = root.categories[Math.max(0, Math.min(root.categories.length - 1, root.activeCategory))]
        return cat.name.toUpperCase() + " · " + root.visibleItems.length
    }

    Rectangle {
        anchors.fill: parent
        color: PTheme.bg1

        // Cabecera
        Rectangle {
            id: header
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: 30
            color: PTheme.header
            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }
            Text {
                x: 10
                anchors.verticalCenter: parent.verticalCenter
                text: "Navegador"
                color: PTheme.text
                font.family: PTheme.fontFamily
                font.pixelSize: PTheme.fontCaption
                font.weight: Font.DemiBold
            }
            PBadge { x: 76; anchors.verticalCenter: parent.verticalCenter; text: "DEMO"; tone: "accent"; compact: true }
            PIconButton {
                anchors.right: parent.right
                anchors.rightMargin: 4
                anchors.verticalCenter: parent.verticalCenter
                iconName: "panel-left-close"; buttonSize: 22; iconSize: 12; variant: "ghost"
                tooltip: "Ocultar navegador"; accessibleName: "Ocultar navegador"
                onClicked: root.closeRequested()
            }
        }

        // Busqueda
        Item {
            id: searchBlock
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: header.bottom
            height: 34
            PSearchField {
                id: searchField
                x: 8; y: 6
                width: parent.width - 16
                height: 22
                placeholder: "Buscar en el catálogo DEMO…"
                onTextChanged: root.searchText = text
                onCleared: root.searchText = ""
            }
        }

        // Filtros
        Item {
            id: filtersBlock
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: searchBlock.bottom
            height: 28
            PSegmented {
                x: 8; y: 2
                width: parent.width - 16
                height: 22
                compact: true
                fullWidth: true
                options: "Todo|Favoritos|Recientes"
                currentIndex: root.filterIndex
                onSelected: (index) => root.filterIndex = index
            }
        }

        // Categorias
        Item {
            id: categoriesBlock
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: filtersBlock.bottom
            height: 9 * root.categoryH + 1
            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; height: 1; color: PTheme.lineSoft }
            Repeater {
                model: root.categories
                delegate: Rectangle {
                    id: catRow
                    readonly property bool selected: index === root.activeCategory
                    x: 0
                    y: 1 + index * root.categoryH
                    width: categoriesBlock.width
                    height: root.categoryH
                    color: selected ? PTheme.accentSoft : (catMouse.containsMouse ? PTheme.hover : "transparent")
                    Rectangle { visible: catRow.selected; x: 0; y: 0; width: 2; height: parent.height; color: PTheme.accent }
                    SvgIcon {
                        x: 11; anchors.verticalCenter: parent.verticalCenter
                        name: modelData.icon
                        color: catRow.selected ? PTheme.accent : PTheme.text2
                        width: 12; height: 12
                    }
                    Text {
                        x: 29
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.name
                        color: catRow.selected ? PTheme.accent : PTheme.text
                        font.family: PTheme.fontFamily
                        font.pixelSize: 10
                        font.weight: catRow.selected ? Font.DemiBold : Font.Normal
                    }
                    Text {
                        anchors.right: parent.right
                        anchors.rightMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.counts[modelData.key] !== undefined ? String(root.counts[modelData.key]) : "0"
                        color: catRow.selected ? PTheme.accent : PTheme.text3
                        font.family: PTheme.fontFamily
                        font.pixelSize: 9
                        font.features: ({ "tnum": 1 })
                    }
                    MouseArea {
                        id: catMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            root.activeCategory = index
                            root.searchText = ""
                            searchField.text = ""
                        }
                    }
                }
            }
            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }
        }

        // Cabecera de resultados
        Item {
            id: resultsHeader
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: categoriesBlock.bottom
            height: 20
            Text {
                x: 10
                anchors.verticalCenter: parent.verticalCenter
                text: root.resultsTitle()
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                font.weight: Font.DemiBold
                font.letterSpacing: 0.5
            }
            Text {
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                text: "sin índice real"
                color: PTheme.text3
                font.family: PTheme.fontFamily
                font.pixelSize: 9
            }
        }

        // Resultados
        ListView {
            id: resultsList
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: resultsHeader.bottom
            anchors.bottom: previewBlock.top
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.visibleItems
            spacing: 0
            delegate: Item {
                id: itemRow
                property var item: modelData
                width: resultsList.width
                height: root.itemH
                Rectangle { anchors.fill: parent; color: rowMouse.containsMouse ? PTheme.hover : (item.id === root.selectedItemId ? PTheme.bg2 : "transparent") }
                Rectangle { x: 0; y: 0; width: 2; height: parent.height; color: PTheme.accent; visible: item.id === root.selectedItemId }
                SvgIcon {
                    x: 10; anchors.verticalCenter: parent.verticalCenter
                    name: root.categoryIcon(item.cat)
                    color: item.id === root.selectedItemId ? PTheme.accent : PTheme.text2
                    width: 12; height: 12
                }
                Text {
                    x: 29; y: Math.round((itemRow.height - 27) / 2)
                    width: parent.width - 29 - 34
                    text: item.name
                    color: item.id === root.selectedItemId ? PTheme.text : PTheme.text
                    font.family: PTheme.fontFamily
                    font.pixelSize: 10
                    font.weight: item.id === root.selectedItemId ? Font.DemiBold : Font.Medium
                    elide: Text.ElideRight
                }
                Text {
                    x: 29; y: Math.round((itemRow.height - 27) / 2) + 14
                    width: parent.width - 29 - 34
                    text: item.sub
                    color: PTheme.text2
                    font.family: PTheme.fontFamily
                    font.pixelSize: 9
                    elide: Text.ElideRight
                }
                PIconButton {
                    anchors.right: parent.right
                    anchors.rightMargin: 4
                    y: Math.round((itemRow.height - 22) / 2)
                    buttonSize: 22; iconSize: 11
                    variant: "ghost"
                    iconName: "star"
                    iconColorOverride: item.favorite === true ? PTheme.accent : PTheme.text3
                    tooltip: item.favorite === true ? "Quitar de favoritos" : "Añadir a favoritos"
                    accessibleName: tooltip
                    onClicked: root.toggleFavorite(item.id)
                }
                Rectangle { anchors.left: parent.left; anchors.leftMargin: 10; anchors.right: parent.right; anchors.rightMargin: 10; anchors.bottom: parent.bottom; height: 1; color: PTheme.lineSoft }
                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    anchors.rightMargin: 28
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.selectItem(itemRow.item)
                    onDoubleClicked: root.notify("Cargar «" + itemRow.item.name + "» — acción DEMO sin efecto real")
                }
            }
            PEmptyState {
                visible: root.visibleItems.length === 0
                anchors.centerIn: parent
                width: Math.min(parent.width - 24, 240)
                iconName: "search"
                title: "Sin resultados"
                description: "No hay elementos para esta búsqueda o filtros. Prueba con otro término o selecciona otra categoría."
            }
        }

        // Preescucha (preview)
        Rectangle {
            id: previewBlock
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: root.previewH
            color: PTheme.bg0
            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; height: 1; color: PTheme.line }
            SvgIcon {
                x: 10; y: 11
                name: root.selectedItem ? root.categoryIcon(root.selectedItem.cat) : "audio-waveform"
                color: PTheme.accent
                width: 13; height: 13
            }
            Text {
                x: 29; y: 7
                width: parent.width - 29 - 38
                text: root.selectedItem ? root.selectedItem.name : "Sin selección"
                color: PTheme.text
                font.family: PTheme.fontFamily
                font.pixelSize: 10
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            PBadge { anchors.right: parent.right; anchors.rightMargin: 8; y: 8; text: "DEMO"; tone: "accent"; compact: true }
            Text {
                x: 29; y: 21
                width: parent.width - 29 - 12
                text: root.selectedItem ? root.selectedItem.sub : ""
                color: PTheme.text2
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                elide: Text.ElideRight
            }
            PIconButton {
                id: previewPlayBtn
                x: 8
                y: root.previewWaveY + Math.round(root.previewWaveH / 2) - 12
                buttonSize: 24; iconSize: 12
                variant: "surface"
                iconName: root.previewPlaying ? "pause" : "play"
                tooltip: "Preescucha (DEMO sin audio)"
                accessibleName: "Preescucha"
                onClicked: {
                    root.previewPlaying = !root.previewPlaying
                    root.notify(root.previewPlaying ? "Preescucha DEMO activada: " + (root.selectedItem ? root.selectedItem.name : "") + " (sin audio real)" : "Preescucha DEMO detenida")
                }
            }
            PWaveform {
                visible: root.selectedItem !== null && root.selectedItem.previewType === "wave"
                x: 38; y: root.previewWaveY
                width: parent.width - 46
                height: root.previewWaveH
                seed: root.selectedItem ? (root.selectedItem.seed || 1.0) : 1.0
                color: PTheme.accent
                fillAlpha: 0.62
                showCenterLine: false
            }
            Text {
                visible: !root.selectedItem || root.selectedItem.previewType !== "wave"
                x: 38; y: root.previewWaveY + 4
                width: parent.width - 46
                text: root.selectedItem && root.selectedItem.placeholder === true ? "No escaneado en el prototipo" : "Sin previsualización de audio en el prototipo"
                color: PTheme.text3
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                elide: Text.ElideRight
            }
            Text {
                x: 8; y: root.previewH - 19
                width: parent.width - 16
                text: (root.previewPlaying ? "Preescucha DEMO activada (sin audio real)" : "Preescucha DEMO (sin audio real)")
                      + (root.selectedItem && root.selectedItem.fixture === true ? " · metadatos del fixture real" : "")
                color: PTheme.text3
                font.family: PTheme.fontFamily
                font.pixelSize: 9
                elide: Text.ElideRight
            }
        }
    }
}
