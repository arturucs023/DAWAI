# LEARNING_GUIDE_PHASE_2A — Guía sencilla para entender el prototipo DAWAI (Qt 6 + QML)

- **Fecha:** 2026-12-17
- **Para quién es esta guía:** para ti, aunque no hayas programado nunca en QML ni en C++ Qt. Explica con palabras sencillas **qué se ha construido en la Fase 2A**, **cómo está organizado el código**, **por qué se tomaron ciertas decisiones** y **cómo hacer pequeños experimentos** sin romper nada.
- **Qué NO es esta guía:** no es un manual completo de Qt ni de C++. Cuando aparece un término técnico se explica en lenguaje llano y se añade al glosario final.

---

## 1. Qué hemos construido (en una frase)

Hemos creado un **entorno de prototipado visual aislado** llamado `dawai-design-preview`: un programa de escritorio real, hecho con Qt 6 y QML, que muestra cómo podría verse y comportarse la interfaz de DAWAI Studio en tres estilos visuales (**A1 Modular Dark**, **A2 Modular Creative** y **A3 Modular Minimal**), con datos de ejemplo etiquetados como **DEMO** y lectura del fixture real de Fase 2.

Cosas importantes que debes saber:

- **No es el producto final.** Es como una maqueta interactiva hecha con tecnología real. Las vistas definitivas se harán en Fase 3, solo después de que tú apruebes una dirección visual.
- **No reproduce audio, no guarda proyectos, no conecta con IA/MCP.** Todo lo que no es real se muestra con etiquetas `DEMO`, «sin audio real», «sin efecto real», «No conectado», etc.
- **No toca el núcleo de DAWAI.** El motor C++ (audio, plugins, MCP, API, CLI, SDK) y la interfaz Win32 antigua quedan intactos.
- **Comparte recursos con Fase 2:** la fuente Inter, los iconos Lucide y el objeto visual `SvgIcon` del módulo `Dawai.Studio`.

---

## 2. Cómo abrirlo y explorarlo

### 2.1 Abrir la ventana

Compila (si no lo está ya) y ejecuta:

```powershell
cmake --preset windows-qt-release
cmake --build --preset qt-release --target dawai-design-preview --parallel 8
$env:PATH = "C:\Qt\6.12.1\msvc2022_64\bin;$env:PATH"
.\build\qt-release\Release\dawai-design-preview.exe
```

Sin argumentos, el programa abre la ventana a 1280×720 y **recuerda** la última variante/workspace y el layout guardado en `QSettings` (preferencias locales del prototipo, separadas de las del producto).

### 2.2 Cambiar de variante y de vista

- Arriba del todo hay una **barra fina de desarrollo** (26 px, solo prototipo; se oculta con `F2`):
  - `A1 | A2 | A3` cambia la variante visual (colores, radios, tintes…).
  - `Vista` cambia el editor central (Arrangement, Piano Roll, Channel Rack, Mixer, Device Rack, Automatización, AI Producer).
  - `Guardar workspace` y `Restablecer` guardan o restauran el layout actual.
- El selector de **workspace** está a la derecha de la barra superior normal: `Production`, `Composition`, `Sound Design`, `Mixing`, `AI Production`, `Mastering`, `Custom`. Cada uno coloca los paneles y elige una vista inicial.
- En la barra de pestañas del centro puedes cambiar de editor directamente.
- En la cabecera del panel inferior hay un desplegable para cambiar su contenido (Piano Roll, Dispositivos, Instrumentos, Efectos, Mixer, Clip, Automatización).
- El panel derecho tiene un riel de iconos: Inspector, AI Producer, Actividad, Trabajos, Historial, Masterización.

### 2.3 Por línea de comandos (útil para capturas)

```powershell
# Abrir A2 en el workspace Mixing a 1920x1080
.\build\qt-release\Release\dawai-design-preview.exe --variant A2 --workspace mixing --size 1920x1080

# Capturar una vista concreta a PNG y salir
.\build\qt-release\Release\dawai-design-preview.exe --variant A1 --view devices --size 1280x720 --screenshot salida.png

# Simular escalado DPI 150 %
.\build\qt-release\Release\dawai-design-preview.exe --variant A1 --view arrangement --size 1280x720 --scale 1.5 --screenshot salida-150.png
```

`--help` muestra todas las opciones. Con argumentos, el programa **no carga layouts guardados**: usa los valores por defecto del workspace y los cambios que le pases, para que las capturas sean siempre iguales.

### 2.4 Atajos y gestos

- `F1`: abre la ayuda del prototipo (se cierra con `Escape` o clic fuera).
- `F2`: muestra/oculta la barra de desarrollo.
- `Ctrl+Alt+S`: guarda el workspace actual.
- `Ctrl+Alt+R`: restablece el workspace actual.
- `Tab` / `Shift+Tab`: mueven el foco entre controles (verás un borde naranja/ámbar de 2 px).
- En knobs, faders y sliders: arrastra, usa la rueda, flechas, `Home`/`End`, y **doble clic** para volver al valor por defecto.
- Clic derecho en clips, notas, líneas de automatización o botones «Añadir dispositivo»: menú contextual.
- Arrastra los divisores finos entre paneles para redimensionarlos.

---

## 3. ¿Qué es QML? Leyendo los archivos sin miedo

QML es un lenguaje **declarativo** para describir interfaces: en lugar de decir «crea un botón y luego píntalo», describes **qué es** cada elemento y **cómo se conecta** con los datos. Los archivos `.qml` se parecen a una lista de propiedades indentadas.

### 3.1 Un componente sencillo real: `PBadge.qml`

Abre `src/design_preview/qml/PBadge.qml` y verás algo así (simplificado):

```qml
import QtQuick

Rectangle {
    id: root
    property string text: ""
    property string tone: "neutral" // neutral | accent | green | blue | yellow | red | outline

    readonly property color toneColor: {
        if (tone === "accent") return PTheme.accent
        if (tone === "green") return PTheme.green
        if (tone === "blue") return PTheme.blue
        if (tone === "yellow") return PTheme.yellow
        if (tone === "red") return PTheme.red
        return PTheme.text2
    }
    implicitWidth: label.implicitWidth + 12
    implicitHeight: 16
    radius: 2
    color: tone === "outline" ? "transparent" : PTheme.alpha(toneColor, 0.15)
    border.color: PTheme.line
    border.width: 1

    Text {
        id: label
        anchors.centerIn: parent
        text: root.text
        color: root.toneColor
        font.family: PTheme.fontFamily
        font.pixelSize: 9
    }
}
```

Traducción a lenguaje llano:

- `Rectangle { ... }` es la **raíz** del componente: una etiqueta rectangular.
- `id: root` es un nombre interno para referirnos a este componente desde dentro.
- `property string text` crea una propiedad configurable: cuando en otra vista escribes `PBadge { text: "DEMO" }`, ese texto llega aquí.
- `readonly property color toneColor` es una propiedad **calculada** (un *binding*): su valor depende de `tone`. Si `tone` cambia, `toneColor` se recalcula sola.
- `PTheme.accent` accede a un **token** de color definido una sola vez en el tema (lo veremos en §4).
- `implicitWidth`/`implicitHeight` dicen «mi tamaño natural es el del texto + margen»; el contenedor puede colocarme usando ese tamaño.
- El bloque `Text { ... }` es el texto visible: se centra en el padre (`anchors.centerIn: parent`), usa el color calculado, la fuente Inter y tamaño 9.
- `Accessible.name: text` (presente en el archivo real) ayuda a lectores de pantalla.

### 3.2 Propiedades, bindings, señales y funciones

- **Binding:** cuando escribes `color: root.selected ? PTheme.accent : PTheme.bg1`, QML recalcula el color automáticamente cada vez que `root.selected` cambie. Es como una fórmula de hoja de cálculo conectada a la interfaz.
- **Señales:** un componente puede «avisar» de que algo ocurrió. Por ejemplo, un botón emite `clicked`. En `Main.qml` conectamos acciones así:

```qml
PIconButton {
    iconName: "play"
    onClicked: root.playClicked()      // al pulsar, avisa hacia arriba
}
```

Y más arriba, el componente `PTopBar` declara `signal playClicked()` y `Main.qml` conecta ese aviso con una función:

```qml
PTopBar {
    onPlayClicked: {
        window.playing = true
        window.paused = false
        window.demoToast("Reproducir — DEMO sin audio (transporte real en Fase 3)")
    }
}
```

- **Funciones:** dentro de cualquier objeto QML puedes escribir `function nombre(parametros) { ... }`. Se usan para calcular posiciones, filtrar listas, gestionar el workspace, etc. Ejemplo real en `Main.qml`: `defaultLayoutFor(id)`, `saveWorkspace()`, `demoToast(message)`.

---

## 4. El sistema de diseño en código: `PTheme.qml`

En `src/design_preview/qml/PTheme.qml` está el **tema** de las tres variantes. Es un *singleton*: hay una sola instancia compartida por toda la interfaz; cualquier archivo puede leer `PTheme.accent` o `PTheme.bg1` sin crearlo.

### 4.1 Tokens: colores con nombre

En vez de escribir `#FF8A1F` por todas partes, escribimos `PTheme.accent`. Así, si mañana se cambia el acento, se cambia en un solo sitio. `PTheme` guarda tres juegos de tokens:

```qml
property string variant: "A1"
readonly property var t: tokensFor(variant)

function tokensFor(v) {
    if (v === "A2") {
        return { bg0: "#15131A", bg1: "#1C1924", ..., accent: "#FF7A3D", ... }
    }
    if (v === "A3") {
        return { bg0: "#14161A", bg1: "#191C21", ..., accent: "#F28C3A", ... }
    }
    // A1 por defecto
    return { bg0: "#131418", bg1: "#191B20", ..., accent: "#FF8A1F", ... }
}

readonly property color accent: t.accent
readonly property color bg0: t.bg0
// ...
```

- `variant` guarda `"A1"`, `"A2"` o `"A3"`.
- `t` es un objeto JavaScript con todos los valores de la variante activa.
- Las propiedades `readonly property color accent: t.accent`, etc., son *bindings*: cuando `variant` cambia, `t` se recalcula y todos los colores de la interfaz se actualizan automáticamente. Por eso el botón `A1|A2|A3` de la barra de desarrollo cambia toda la ventana al instante.
- En `Main.qml` hay una línea que conecta la variante de la ventana con el tema:

```qml
Binding { target: PTheme; property: "variant"; value: window.variant }
```

También existen *flags* de estilo (`sectionUppercase`, `tintedTrackHeaders`, `panelBorderWidth`, `clipFillAlpha`…) que permiten que A1/A2/A3 compartan componentes pero cambien pequeños detalles visuales sin duplicar código.

### 4.2 Por qué hay tres variantes y no tres aplicaciones

Toda la interfaz (Arrangement, Piano Roll, Mixer, AI Producer, workspaces, etc.) es la misma. Cambiar de A1 a A3 solo cambia tokens y banderas de estilo. Esto ahorra muchísimo trabajo, evita que las propuestas se desincronicen y permite comparar la misma experiencia en los tres estilos.

### 4.3 Contraste: por qué importan los números

En `DESIGN_SYSTEM.md §3` hay una tabla de ratios de contraste (WCAG). La idea es sencilla: el texto principal debe leerse muy bien sobre el fondo (buscamos ≥ 4,5:1 para texto normal; en la práctica el principal supera 13:1), los bordes de controles deben distinguirse (≥ 3:1) y el foco debe ser muy visible. En la revisión final se aclaró el color `text3` (texto auxiliar) porque en las tres variantes se quedaba cerca de 3,3:1 y ahora supera 4,5:1 sobre el panel más claro.

---

## 5. Componentes reutilizables: piezas de LEGO

En `src/design_preview/qml/` hay componentes con prefijo `P` (`PButton`, `PIconButton`, `PToggle`, `PSelect`, `PSegmented`, `PFader`, `PKnob`, `PMeter`, `PSlider`, `PProgress`, `PBadge`, `PToast`, `PContextMenu`, `PEmptyState`, `PNotePattern`, `PWaveform`…). La idea es la misma que con los componentes de Fase 2 (`DButton`, `DFader`…): **se escriben una vez y se usan en todas las vistas**.

### 5.1 Ejemplo: cómo se usa un `PButton`

```qml
PButton {
    compact: true               // altura pequeña (21 px) frente al modo normal (24–26 px)
    variant: "ghost"            // default | ghost | accent | danger | quiet
    iconName: "save"            // nombre de un icono Lucide (save.svg)
    text: "Guardar workspace"
    tooltip: "Guardar layout actual en QSettings (Ctrl+Alt+S)"
    onClicked: window.saveWorkspace()
}
```

El componente `PButton.qml` decide el color de fondo según `hovered`, `pressed`, `selected`, `variant` y `activeFocus`, coloca el icono Lucide con `SvgIcon` y muestra un `ToolTip` si hay texto en `tooltip`.

### 5.2 Ejemplo: un fader profesional (`PFader.qml`)

Un fader no es un slider normal: tiene riel empotrado, marca de 0 dB, relleno de nivel, cap con línea central, arrastre vertical, rueda, teclado, `Home`/`End` y doble clic para volver a 0 dB. Todo eso está encapsulado en `PFader.qml`. En el Mixer se usa así:

```qml
PFader {
    width: 34
    height: parent.height
    minimumValue: -60
    maximumValue: 6
    defaultValue: 0
    stepSize: 0.1
    value: stripChannel.volumeDb
    color: strip.tc
    accessibleName: "Fader " + stripChannel.name
}
```

`PFader` calcula su posición interna a partir de `value` (`normalized`) y emite `moved(value)`/`committed(value)` cuando el usuario interactúa. El Mixer muestra debajo el texto `root.dbText(fader.value) + " dB"`; como `fader.value` cambia, el texto se actualiza solo.

### 5.3 Señales propias

Además de `clicked`, los componentes pueden declarar sus propias señales:

```qml
// dentro de PFader.qml
signal moved(real value)
signal committed(real value)
```

Y quien lo usa puede escucharlas:

```qml
onCommitted: (v) => root.notify("Volumen " + root.dbText(v) + " (DEMO, sin audio)")
```

La flecha `(v) => ...` es una función anónima que recibe el valor emitido.

---

## 6. Layouts: cómo se colocan los paneles (y por qué no usamos `QtQuick.Layouts` en el shell)

### 6.1 Anchors: la idea

En QML, la forma más directa de colocar un elemento es con **anchors** (anclas):

```qml
Item {
    id: contentArea
    anchors.left: parent.left
    anchors.right: parent.right
    anchors.top: topBar.bottom
    anchors.bottom: statusBar.top
}
```

Esto significa: «mi borde izquierdo toca el izquierdo del padre, el derecho con el derecho, el superior queda justo debajo de la barra superior y el inferior justo encima de la barra de estado». Si la ventana cambia de tamaño, el área se ajusta sola.

También se usan posiciones explícitas `x`, `y`, `width`, `height` y los *positioners* `Row` y `Column` para grupos pequeños (iconos, textos, botones).

### 6.2 Divisores arrastrables hechos a mano

Entre el navegador y el centro hay un `Item` de 4 px de ancho (`leftSplitter`). Dentro tiene una línea de 1 px y un `MouseArea`:

```qml
Item {
    id: leftSplitter
    x: leftHost.width
    width: 4
    height: parent.height
    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.SplitHCursor
        property real startX: 0
        property real startW: 0
        property bool dragging: false
        onPressed: (mouse) => {
            startX = mapToItem(contentArea, mouse.x, mouse.y).x
            startW = window.leftWidth
            dragging = true
        }
        onPositionChanged: (mouse) => {
            if (!dragging) return
            var gx = mapToItem(contentArea, mouse.x, mouse.y).x
            window.leftWidth = Math.max(188, Math.min(tope, startW + (gx - startX)))
            window.markDirty()
        }
        onReleased: dragging = false
    }
}
```

Cuando el usuario arrastra, se calcula cuánto se ha movido el ratón respecto al punto inicial (`gx - startX`) y se actualiza `window.leftWidth`. El ancho del panel izquierdo (`leftHost.width`) está ligado a `window.leftWidth`, así que todo se recoloca solo: el divisor, el panel central y el divisor derecho.

### 6.3 ¿Por qué no `ColumnLayout`/`RowLayout` para el shell?

Qt ofrece `ColumnLayout` y `RowLayout` (del módulo `QtQuick.Layouts`), pero en la versión Qt 6.12.1 de este entorno se detectó un comportamiento extraño: un `ColumnLayout` que contenía un `RowLayout` cuyos hijos no declaraban propiedades `Layout.*` descolocaba los elementos (los colocaba a alturas arbitrarias). Además, para un shell de DAW con divisores que se ocultan, se maximizan y se restauran, los anchors con posiciones explícitas dan un control más predecible. Por eso en el prototipo se usó **anchors + divisores propios**. Los componentes pequeños sí usan `Row`/`Column` para alinear sus hijos.

*(En el código de Fase 2 sí se usó `QtQuick.Layouts` en algunos componentes; aquí se documenta la decisión del prototipo para que no sorprenda ver anchors por todas partes.)*

### 6.4 Cómo se maximiza y restaura el panel inferior

En `Main.qml`, el área central se divide en dos zonas: el editor superior (`topViewHost`) y el panel inferior (`bottomHost`). Sus alturas dependen de variables:

```qml
Item {
    id: topViewHost
    height: !window.bottomVisible ? parent.height
            : (window.bottomMaximized ? 0 : Math.max(0, parent.height - window.bottomHeight - 4))
}
Item {
    id: bottomHost
    y: window.bottomMaximized ? 0 : topViewHost.height + 4
    height: window.bottomVisible ? (window.bottomMaximized ? parent.height : window.bottomHeight) : 0
}
```

Cuando `bottomMaximized` es `true`, el editor superior mide 0 y el panel inferior ocupa todo el alto. Cuando se pulsa el botón `minimize`, vuelve a `false` y cada uno recupera su tamaño guardado.

---

## 7. Los datos: fixture real + datos DEMO en C++ (`PreviewController`)

### 7.1 ¿De dónde salen los datos?

- **Fixture real:** `tests/fixtures/phase2_demo.daw.json`, el archivo de proyecto creado en Fase 2 (6 pistas MIDI, 6 clips, 109 notas, 128 BPM, 4/4, 48 kHz). Se lee **en solo lectura** al arrancar.
- **Datos DEMO:** el controlador añade 2 pistas de audio de ejemplo («Textura aérea» e «Impactos FX») con waveforms sintéticos, marcas/regiones, curva de automatización de ejemplo, inserts/envíos de mezcla, filas de rack derivadas de las notas, etc. Todo se marca como DEMO en la interfaz.
- **Catálogo del navegador, AI Producer, trabajos, historial:** son datos de ejemplo definidos en QML (listas/objetos JavaScript) claramente etiquetados como DEMO.

### 7.2 `PreviewController` en sencillo

`src/design_preview/PreviewController.hpp/.cpp` es una clase C++ normal de Qt (`QObject`). Al construirse:

1. Decide la ruta del fixture (`--fixture` o la ruta compilada por defecto).
2. Abre el archivo JSON, lo parsea con el parser del propio proyecto (`daw::json::parse`) y recorre `project.tracks → midiClips → notes`.
3. Guarda esas notas en un mapa temporal asociado al nombre de la pista (`"Bateria"`, `"Melodia"`, etc.) y cuenta pistas/clips/notas.
4. Llama a `buildArrangement()`, `buildPianoRoll()`, `buildRack()` y `buildMixer()` para construir listas de mapas (`QVariantList`/`QVariantMap`) que QML puede leer fácilmente.
5. Si no encuentra el fixture, usa `makeFallbackSources()` con notas generadas para que el prototipo siga funcionando (y lo indica en `stats`).

Fragmento real simplificado de la lectura del fixture:

```cpp
for (const auto& t : tracks->asArray()) {
    const QString trackName = sOf(t.find("name"), QStringLiteral("Pista"));
    const daw::json::Value* midiClips = t.find("midiClips");
    if (!midiClips || !midiClips->isArray()) continue;
    for (const auto& c : midiClips->asArray()) {
        ++m_fixtureClipCount;
        SourceClip sc;
        sc.name = sOf(c.find("name"), QStringLiteral("Clip"));
        sc.lengthTicks = iOf(c.find("lengthTicks"), kBarTicks);
        const daw::json::Value* notes = c.find("notes");
        for (const auto& n : notes->asArray()) {
            Note note;
            note.pitch = static_cast<int>(iOf(n.find("pitch"), 60));
            note.startTick = iOf(n.find("startTick"), 0);
            note.lengthTicks = iOf(n.find("lengthTicks"), 240);
            note.velocity = static_cast<int>(iOf(n.find("velocity"), 100));
            sc.notes.push_back(note);
            ++m_fixtureNoteCount;
        }
        m_sources.insert(trackName, sc);
    }
}
```

### 7.3 Cómo ve QML esos datos

`PreviewController` declara propiedades con `Q_PROPERTY`, por ejemplo:

```cpp
Q_PROPERTY(QVariantList tracks READ tracks CONSTANT)
Q_PROPERTY(QVariantMap pianoRoll READ pianoRoll CONSTANT)
Q_PROPERTY(QVariantMap stats READ stats CONSTANT)
```

En `main.cpp` se crea el controlador y se pone a disposición de QML con un nombre, `preview`:

```cpp
PreviewController controller(fixtureArg);
QQmlApplicationEngine engine;
engine.rootContext()->setContextProperty(QStringLiteral("preview"), &controller);
engine.loadFromModule("Dawai.DesignPreview", "Main");
```

A partir de ahí, cualquier archivo QML puede escribir `preview.tracks`, `preview.pianoRoll.notes`, `preview.stats.fixtureNotes`, etc. Por ejemplo, en `Main.qml`:

```qml
readonly property var tracks: preview.tracks
```

Y en `ArrangementView.qml`, un `Repeater` recorre esa lista para dibujar una cabecera y una fila de pista por cada elemento:

```qml
Repeater {
    model: root.tracks
    delegate: Rectangle {
        // modelData es el mapa de la pista actual: name, instrument, clips, colorSlot...
        Text { text: modelData.name }
    }
}
```

`Repeater` es como un «bucle para dibujar»: crea una copia del bloque `delegate` por cada elemento de la lista. `modelData` es el elemento actual y `index` su posición (0, 1, 2…).

### 7.4 Por qué el prototipo no habla con el Dispatcher

En Fase 2 se construyó `DispatcherClient` + `ControlWorker` para que la interfaz de producto envíe comandos reales al núcleo (`track.list`, `midi.update_note`, etc.) en un hilo aparte. El prototipo de Fase 2A **no usa ese puente**: no hay que arrancar motor de audio ni modificar proyectos. Solo lee un archivo JSON y guarda preferencias de presentación. Esto permite enseñar y discutir el diseño sin riesgo y sin mezclar el prototipado con la lógica musical real.

---

## 8. Persistencia de preferencias: `QSettings` y workspaces

`PreviewController` expone dos funciones invocables desde QML:

```cpp
QVariant PreviewController::loadValue(const QString& key, const QVariant& defaultValue) {
    return m_settings.value(QStringLiteral("DesignPreview/") + key, defaultValue);
}
void PreviewController::saveValue(const QString& key, const QVariant& value) {
    m_settings.setValue(QStringLiteral("DesignPreview/") + key, value);
    m_settings.sync();
}
```

`QSettings` es el mecanismo estándar de Qt para guardar preferencias pequeñas del usuario (no proyectos). En el prototipo se usa una aplicación separada, `DAWAI Design Preview`, para no mezclar sus datos con los del producto.

### 8.1 Defaults de un workspace en código

En `Main.qml`, `defaultLayoutFor(id)` decide qué vista y qué paneles activa cada workspace. Por ejemplo (simplificado):

```qml
if (id === "composition") {
    return { leftVisible: true, bottomVisible: true, rightVisible: true,
             leftWidth: leftW, rightWidth: rightW, bottomHeight: compBottom,
             centerEditor: "pianoRoll", bottomMode: "instruments", rightMode: "inspectorClip" }
}
if (id === "mixing") {
    return { leftVisible: false, bottomVisible: false, rightVisible: true, ...,
             centerEditor: "mixer", bottomMode: "mixer", rightMode: "inspectorTrack" }
}
```

`applyWorkspace(id, useSaved)` aplica esos valores (o el layout guardado en `QSettings` si existe y `useSaved` es `true`) y pone `workspaceDirty = false`.

### 8.2 Guardar y restablecer

```qml
function currentLayout() {
    return {
        leftVisible: leftVisible,
        bottomVisible: bottomVisible,
        rightVisible: rightVisible,
        leftWidth: Math.round(leftWidth),
        bottomHeight: Math.round(bottomHeight),
        rightWidth: Math.round(rightWidth),
        centerEditor: centerEditor,
        bottomMode: bottomMode,
        rightMode: rightMode
    }
}

function saveWorkspace() {
    preview.saveValue("workspace." + workspace, JSON.stringify(currentLayout()))
    preview.saveValue("lastWorkspace", workspace)
    preview.saveValue("lastVariant", variant)
    workspaceDirty = false
    demoToast("Workspace «" + workspaceShort(workspace) + "» guardado en preferencias locales")
}
```

- `JSON.stringify` convierte el objeto del layout en texto para guardarlo; al cargarlo se hace `JSON.parse`.
- `markDirty()` se llama cuando el usuario cambia paneles/tamaños/vistas y activa el punto naranja de «cambios sin guardar».
- `resetWorkspace()` guarda una cadena vacía para ese workspace y vuelve a aplicar los defaults.
- En las pruebas (`tst_design_preview_ui`) se redirige `QSettings` a una carpeta temporal para no ensuciar las preferencias reales.

---

## 9. `Canvas`, `SvgIcon` y el Scene Graph (en sencillo)

### 9.1 `Canvas`: dibujar a mano dentro de QML

Un elemento `Canvas` es como un papel de dibujo con pinceles. Tiene un evento `onPaint` donde usas JavaScript para dibujar líneas, curvas, rectángulos y texto. En el prototipo se usa para:

- Curvas de filtro/EQ, envolvente ADSR, ecos/reverb, mezcla de osciladores, espectro (`DeviceFace*.qml`, `DeviceRackView.qml`).
- Notas y waveforms dentro de clips (`PNotePattern.qml`, `PWaveform.qml`).
- Piano Roll compacto (`PianoRollPanel.qml`), automatización compacta (`AutomationMiniPanel.qml`).
- Knobs, medidores, fader/meter internos (`PKnob.qml`, `PMeter.qml`).

Ejemplo muy simplificado de cómo se dibuja una línea en un Canvas:

```qml
Canvas {
    anchors.fill: parent
    onPaint: {
        var ctx = getContext("2d")
        ctx.clearRect(0, 0, width, height)
        ctx.strokeStyle = PTheme.accent
        ctx.lineWidth = 2
        ctx.beginPath()
        ctx.moveTo(0, height)
        for (var i = 0; i <= 60; ++i) {
            var x = i / 60 * width
            var y = height * (0.2 + 0.6 * Math.sin(i * 0.3))
            ctx.lineTo(x, y)
        }
        ctx.stroke()
    }
}
```

Cada vez que cambia una propiedad que afecta al dibujo (por ejemplo, el valor de un knob), hay que pedir que se repinte: `onValueChanged: canvas.requestPaint()`. En los faceplates, las propiedades del Canvas están ligadas a los knobs (`property real cutoff: cutoffK.value`) y sus manejadores `onCutoffChanged: requestPaint()` hacen que la curva siga al knob en tiempo real.

**Ventaja:** pocas líneas de código y control total del aspecto. **Límite:** si hay miles de elementos (por ejemplo, 20 000 notas), dibujar todo en un Canvas o crear miles de `Rectangle` puede ser lento. Por eso, en las vistas definitivas de producto (Fase 4+) se usarán **items Scene Graph** optimizados, como ya se hizo con `SvgIcon` en Fase 2.

### 9.2 `SvgIcon`: un icono Lucide con Scene Graph

El archivo `src/ui/items/SvgIconItem.cpp` implementa el tipo `SvgIcon` que usan todos los componentes del prototipo para mostrar iconos Lucide (los SVG están en `src/ui/assets/icons/lucide/`). Internamente es un `QQuickItem` que:

1. En `updatePaintNode` (el método del Scene Graph que crea/actualiza el nodo gráfico) busca el SVG por nombre y lo carga con `QSvgRenderer`, sustituyendo `currentColor` por el color pedido.
2. Lo dibuja en una imagen `QImage` con el tamaño lógico y el factor de escala de pantalla (`devicePixelRatio`).
3. Sube esa imagen como textura a la GPU (`window()->createTextureFromImage`) y devuelve un `QSGSimpleTextureNode` (un nodo de textura simple).

En QML se usa así:

```qml
SvgIcon {
    anchors.centerIn: parent
    name: "piano"
    color: PTheme.text2
    width: 13
    height: 13
}
```

El Scene Graph es el árbol de dibujo acelerado por GPU de Qt Quick. La ventaja de `SvgIcon` frente a un `Image` es que el color se aplica al vuelo (no hace falta un SVG distinto por color) y se integra limpiamente en el árbol de render de Qt Quick. Los iconos nuevos de Fase 2A (42 SVG adicionales, 90 en total) se añadieron a la misma carpeta y se empaquetan automáticamente por CMake en el módulo `Dawai.Studio`.

---

## 10. El AI Producer explicado sin jerga

`AiProducerView.qml` es la pantalla grande de control de IA. No es un chat: es un **cuadro de mando** con tres columnas que responde a preguntas como:

- ¿Qué queremos conseguir? → **Objetivo**.
- ¿Cómo piensa la IA conseguirlo? → **Plan propuesto** (4 pasos con estado).
- ¿Qué operaciones concretas hay? → **Operaciones** (analizar, ajustar volumen, enviar a reverb, renderizar…).
- ¿Qué va a cambiar en el proyecto? → **Cambios propuestos** (con diff antes → después).
- ¿Quién está conectado? → **Agentes y conexiones** (orquestador local de ejemplo, tutor por reglas, MCP/API no conectados, proveedor LLM ninguno).
- ¿Con qué contamos? → **Recursos** (proyecto/fixture, instrumentos, efectos, plugins no escaneados, biblioteca no indexada).
- ¿Qué puede hacer la IA? → **Permisos** (lectura permitida, edición con aprobación, archivo solo directorios permitidos, render con confirmación, eliminar con confirmación reforzada).
- ¿Quién decide? → **Aprobaciones** (botones Aprobar/Rechazar y estado).
- ¿Está mejorando la mezcla? → **Evaluación** (métricas de ejemplo).
- ¿Qué ha pasado? → **Actividad**, **Historial**, **Errores**.
- ¿Qué procesos largos hay? → **Trabajos** (en curso, en cola, completado, error).

El modo (`Manual | Copilot | Autopilot`) se cambia en la barra superior de la vista. En el prototipo los tres modos son conceptuales: no ejecutan nada. Los botones de aprobar/rechazar/cancelar solo cambian el estado local de la pantalla y muestran un aviso; no tocan ningún proyecto.

La consola se adapta al tamaño de la ventana con una escala interna (`uiScale`) para que en 1920×1080 y 2560×1440 siga siendo legible y no quede medio vacía. En el panel derecho también hay una versión resumida (`AiSummaryPanel.qml`) y un registro de actividad de ejemplo (`ActivityPanel.qml`).

Todo el detalle está en `AI_PRODUCER_UX.md`.

---

## 11. Decisiones tomadas (y por qué)

| Decisión | Motivo |
|---|---|
| Una sola aplicación con tres variantes (`PTheme.variant`) | Menos trabajo, coherencia total y comparación justa; no tres apps duplicadas. |
| Prototipo aislado (`dawai-design-preview`, módulo `Dawai.DesignPreview`) | Probar el diseño sin tocar el producto, sin arrancar el motor de audio ni modificar proyectos; no se despliega. |
| Leer el fixture real `phase2_demo.daw.json` + añadir DEMO etiquetado | Se trabaja con datos reales del proyecto de Fase 2 (pistas, notas, BPM) y se cubren huecos (audio, automatización) marcándolos como DEMO. |
| Shell con anchors y divisores propios en vez de `QtQuick.Layouts` | Evitar el problema observado con layouts anidados en Qt 6.12.1 y tener control exacto de paneles que se ocultan/maximizan. |
| `PTheme` con tokens en vez de colores sueltos | Cambiar variante o corregir un contraste se hace en un sitio; los componentes no saben «de qué color» son. |
| Inter + Lucide compartidos con Fase 2 | Identidad coherente y reutilización de recursos ya licenciados (OFL/ISC-MIT). |
| Al menos 9 px para texto y `text3` ≥ 4,5:1 | Evitar texto diminuto/ilegible o de bajo contraste; se revisó en capturas reales. |
| Sin tarjetas web, sombras, gradientes ni radios grandes | La interfaz debe parecer una herramienta profesional de música, no un panel administrativo. |
| Naranja solo para actividad/selección/foco | El contenido musical manda; el color de pista identifica, el acento guía la interacción. |
| Sin simular audio, MCP, LLM ni render | Es un prototipo de diseño honesto: todo estado no real se etiqueta DEMO o se muestra como no conectado/deshabilitado con motivo. |
| Navegador con Plugins VST3/CLAP «sin escanear» | No se inventan plugins ni un índice de recursos que no existe todavía (Resource Intelligence es fase futura). |
| AI Producer como consola de control, no chat | El producto es una infraestructura de producción operable por agentes; la UX debe mostrar plan, operaciones, permisos, aprobaciones, trabajos, actividad… |
| Workspaces con `QSettings` y JSON + barra dev con `cliConfig` | Guardar/restaurar layouts por workspace es útil y reproducible; con argumentos CLI se ignoran los layouts guardados para capturas deterministas. |
| `--screenshot` con `QT_QPA_PLATFORM=offscreen` en el script de capturas | Capturas reproducibles a tamaño exacto, sin ventanas robando foco; el render es el real de Qt Quick. |
| Escalado responsivo de AI Producer y monitores extra en Device Rack | En 1920×1080 y 2560×1440 las vistas no deben quedar medio vacías ni con texto diminuto; se añadió contenido/estructura que se adapta. |
| Test de `tst_bridge` corregido (puntero colgante tras destruir el cliente) | En Debug el test de Fase 2 usaba `workerThread` después de destruir `client`; en Release pasaba por casualidad. Se movió la comprobación dentro del ámbito; no cambia el producto. |

---

## 12. Ejercicios pequeños para practicar

Antes de tocar nada, haz una copia o trabaja en una rama nueva. Para ver tus cambios, recompila el target del prototipo:

```powershell
cmake --build --preset qt-release --target dawai-design-preview --parallel 8
.\build\qt-release\Release\dawai-design-preview.exe
```

### Ejercicio 1 — Cambiar un color y comprobar contraste

1. Abre `src/design_preview/qml/PTheme.qml`.
2. En la variante A1 (bloque final `return { ... }`), cambia `accent: "#FF8A1F"` por otro color, por ejemplo `"#5CC8FF"`.
3. Recompila y ejecuta con `--variant A1 --view arrangement`. Observa cómo cambian selección, playhead, botones primarios e badges, sin tocar ningún componente.
4. Calcula el contraste del nuevo color sobre `bg0` (`#131418`) con una herramienta WCAG online o un script; comprueba que sigue siendo ≥ 3:1 para elementos gráficos y ≥ 4,5:1 si se usa como texto.
5. Vuelve a poner `#FF8A1F`.

*Objetivo:* entender que los tokens gobiernan toda la interfaz y que el contraste se valida con números, no a ojo.

### Ejercicio 2 — Añadir un elemento al catálogo del navegador

1. Abre `src/design_preview/qml/PBrowserPanel.qml`.
2. Localiza la lista `catalog` (empieza con `readonly property var catalog: [`).
3. Añade una línea nueva al final, por ejemplo:

```qml
{ id: "s-7", cat: "samples", name: "Clap_Layered.wav", sub: "WAV · 48 kHz · 24 bit · 0.5 s", favorite: false, recent: false, previewType: "wave", seed: 7.7 }
```

4. Recompila y abre el navegador en Samples. Deberías ver el nuevo elemento, el contador de Samples en 7 y, si haces clic, su preescucha con waveform.
5. Prueba a marcarlo como favorito con la estrella y verifica que el contador de Favoritos sube.

*Objetivo:* entender listas de datos, `Repeater`/`ListView` y contadores calculados.

### Ejercicio 3 — Cambiar el tamaño por defecto del workspace Production

1. Abre `src/design_preview/qml/Main.qml`.
2. Busca `prodBottom = Math.round(max(170, min(240, H * 0.225)))` dentro de `defaultLayoutFor`.
3. Cambia `170` por `200` y `240` por `260`.
4. Recompila y ejecuta con `--variant A1 --view arrangement --size 1280x720`. El panel inferior (Clip) debería empezar más alto y el Arrangement tener algo menos de altura para las pistas.
5. Prueba a arrastrar el divisor para comprobar que los límites siguen funcionando.

*Objetivo:* entender los valores por defecto y cómo el layout se recalcula a partir de ellos.

### Ejercicio 4 — Añadir una cuarta línea de automatización (¡reto!)

1. Abre `src/design_preview/qml/AutomationView.qml`.
2. En `property var lanes: [ ... ]` hay tres líneas (Master, Melodía, Bajo). Copia una de ellas y cámbiale el nombre, el parámetro, los colores y dos o tres puntos.
3. Recompila y ejecuta `--variant A2 --view automation --workspace composition`.
4. Observa cómo la cabecera y la gráfica se reparten el alto automáticamente entre las cuatro líneas (`laneH = lanesArea.height / lanes.length`).

*Objetivo:* entender cómo una vista basada en datos se adapta sola al número de elementos.

### Ejercicio 5 — Leer el fixture y mostrar el número de notas en la barra de estado

1. El controlador ya expone `preview.stats.fixtureNotes` (109 con el fixture real).
2. Abre `src/design_preview/qml/Main.qml` y busca el texto `statusFixtureText`.
3. Cambia el texto para que incluya, por ejemplo, `"· " + preview.stats.fixtureNotes + " notas"` (ya lo incluye; prueba a añadir el número de compases `preview.stats.timelineBars`).
4. Alternativamente, ejecuta el prototipo con un `--fixture` inexistente para ver el texto de respaldo («Fixture real no disponible…»).

*Objetivo:* ver la conexión C++ (`Q_PROPERTY`) → QML (`preview.stats...`).

### Ejercicio 6 — Practicar con el modo interactivo y QSettings

1. Ejecuta el prototipo sin argumentos.
2. Cambia a `A2`, selecciona el workspace `Mixing`, oculta el panel derecho y arrastra el divisor del navegador (o cámbialo de workspace).
3. Pulsa `Ctrl+Alt+S` (o `Guardar workspace`). Verás un toast y desaparecerá el punto naranja de cambios sin guardar.
4. Cierra el programa y vuelve a abrirlo sin argumentos: debería restaurar lo último que guardaste.
5. Pulsa `Ctrl+Alt+R` para restablecer el workspace actual a los valores por defecto de `Mixing`.

*Objetivo:* entender persistencia y la diferencia entre «guardar workspace» (preferencias de presentación) y «guardar proyecto» (no implementado en el prototipo).

### Ejercicio 7 — Leer una prueba automática

1. Abre `tests/qt/tst_design_preview_controller.cpp`.
2. Localiza `loadsRealPhase2Fixture()` y `buildsPianoRollFromFixture()`.
3. Cambia temporalmente una comprobación (por ejemplo, `QCOMPARE(notes.size(), 16)` por `17`) y ejecuta la prueba para ver cómo falla:

```powershell
cmake --build --preset qt-debug --target tst_design_preview_controller --parallel 8
$env:PATH = "C:\Qt\6.12.1\msvc2022_64\bin;$env:PATH"
$env:QT_QPA_PLATFORM="offscreen"
.\build\qt-debug\Debug\tst_design_preview_controller.exe
```

4. Deshaz el cambio y vuelve a ejecutarla para verla pasar.

*Objetivo:* perder el miedo a los tests: son código normal que comprueba expectativas.

### Ejercicios opcionales (cuando domines los anteriores)

- **Nuevo workspace:** añade un id `"podcast"` a `workspaceIds`/defaults y a las opciones del selector de `PTopBar` (implica tocar también las etiquetas de workspace).
- **Nuevo faceplate:** copia `DeviceFaceTime.qml` y crea un dispositivo visual nuevo para un efecto de ejemplo; añádelo al menú `addMenu` de `DeviceRackView`.
- **Tooltips/accesibilidad:** revisa un componente (`PToggle.qml`, `PIconButton.qml`) y añade `Accessible.description` más descriptiva.
- **Captura propia:** ejecuta `python scripts/capture_phase2a.py --exe build/qt-release/Release/dawai-design-preview.exe --only views --variants A1 --views devices --resolutions 1280x720 --out C:\temp\mis-capturas` y abre el PNG generado.

---

## 13. Glosario sencillo

| Término | Qué significa en esta guía |
|---|---|
| **QML** | Lenguaje declarativo de Qt para describir interfaces; archivos `.qml`. |
| **Qt Quick** | Tecnología de Qt que dibuja y anima interfaces QML, acelerada por GPU. |
| **Qt 6.12.1** | Versión de Qt usada en el proyecto. |
| **Módulo QML** | Carpeta/paquete de componentes QML con un nombre, p. ej. `Dawai.Studio` o `Dawai.DesignPreview`. |
| **Componente** | Bloque reutilizable de interfaz, normalmente un archivo `.qml` (p. ej. `PFader.qml`). |
| **Token** | Valor con nombre del sistema de diseño (color, tamaño, radio, etc.). |
| **Binding** | Fórmula que conecta una propiedad con otra y se recalcula automáticamente. |
| **Señal / slot** | Aviso que emite un objeto / función que responde a ese aviso. |
| **`Q_PROPERTY`** | Propiedad C++ expuesta a QML para leer desde la interfaz. |
| **`Q_INVOKABLE`** | Función C++ que QML puede llamar directamente (`loadValue`, `saveValue`). |
| **`QSettings`** | Mecanismo de Qt para guardar preferencias del usuario (no proyectos). |
| **Fixture** | Archivo de proyecto de ejemplo versionado (`tests/fixtures/phase2_demo.daw.json`). |
| **DEMO** | Dato o estado de ejemplo del prototipo; no es un dato real del proyecto ni una acción real. |
| **Canvas** | Elemento QML para dibujar a mano con JavaScript (`onPaint`). |
| **Scene Graph** | Árbol de nodos acelerado por GPU que usa Qt Quick para renderizar. |
| **`SvgIcon`** | Nuestro item Scene Graph que pinta iconos Lucide SVG con el color indicado. |
| **Layout / anchors** | Forma de colocar y redimensionar elementos dentro de su padre. |
| **Splitter / divisor** | Franja arrastrable que separa dos paneles para cambiar su tamaño. |
| **Workspace** | Conjunto guardado/cargable de paneles, tamaños y vistas (Production, Mixing…). |
| **DPI / `--scale`** | Densidad de píxeles de la pantalla; `--scale` simula escalados 125/150/200 %. |
| **`grabWindow()`** | Función de Qt que captura la ventana renderizada a una imagen. |
| **Alfa / opacidad** | Transparencia de un color o elemento (0 = invisible, 1 = opaco). |
| **`Flickable`** | Elemento QML que permite desplazar contenido con arrastre/scroll. |
| **`Repeater`** | Elemento que repite un bloque (`delegate`) por cada elemento de una lista. |

---

## 14. Para seguir aprendiendo

- **Documentación oficial de Qt 6:** secciones «QML Applications», «Qt Quick», «Qt Quick Controls» y «Qt Quick Scene Graph».
- **En este repositorio:** `DESIGN_SYSTEM.md` (tokens/componentes), `VISUAL_DESIGN_PROPOSALS.md` (variantes), `WORKSPACE_ARCHITECTURE.md` (layout/persistencia), `UX_WORKFLOWS.md` (flujos/atajos), `AI_PRODUCER_UX.md` (consola IA), `PHASE_2A_REPORT.md` (informe y evidencia) y la guía de Fase 2 (`PHASE_2_REPORT.md`) para ver cómo se conecta el puente real C++/QML que se usará en Fase 3.
- **Código para leer en este orden:** `PBadge.qml` → `PTheme.qml` → `PIconButton.qml` → `PFader.qml` → `PTopBar.qml` → `Main.qml` → `ArrangementView.qml` → `PreviewController.cpp` → `main.cpp` → `DeviceRackView.qml` → `AiProducerView.qml`.

¡La mejor forma de aprender es cambiar algo pequeño, recompilar, mirar la captura y repetir!
