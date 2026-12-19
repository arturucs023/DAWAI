# WORKSPACE_ARCHITECTURE — Distribución modular, workspaces y persistencia (Fase 2A)

- **Fecha:** 2026-12-17
- **Alcance:** arquitectura de layout del prototipo `dawai-design-preview` (`src/design_preview/qml/Main.qml` y componentes de panel), workspaces, persistencia local, comportamiento a 1280×720 / 1920×1080 / 2560×1440 y DPI, y evaluación de docking para Qt Quick.
- **Regla:** el prototipo no implementa vistas definitivas ni toca `WorkspaceState` de producto; su persistencia es aislada (`QSettings` aplicación «DAWAI Design Preview») y sirve para validar la UX de workspaces que se trasladará a Fase 3.

---

## 1. Objetivos y principios

1. **Un shell modular, no una ventana rígida:** el área de trabajo se compone de cuatro regiones alrededor del editor central: navegador izquierdo, pestañas + editor central + panel inferior contextual, panel derecho con pestañas y barra de estado. Cada panel puede ocultarse, redimensionarse o (inferior/derecho) maximizarse/restaurarse.
2. **Workspaces como presets de layout:** siete espacios (`Production`, `Composition`, `Sound Design`, `Mixing`, `AI Production`, `Mastering`, `Custom`) que cambian qué vista central, panel inferior, pestaña derecha y visibilidades/tamaños están activos.
3. **Persistencia explícita y por workspace:** el usuario puede guardar el layout actual de un workspace (`Guardar workspace actual`) y restablecerlo (`Restablecer workspace`); un punto naranja indica cambios sin guardar.
4. **Reproducibilidad para capturas/CLI:** al lanzar con argumentos (`--variant`, `--view`, `--workspace`, `--bottom`, `--right`, `--size`, `--scale`…) se aplican los defaults del workspace y los overrides, **sin** cargar layouts guardados; así las capturas y pruebas son deterministas.
5. **Sin dependencias pesadas de docking:** se evalúan alternativas y se elige un sistema propio de divisores + layout ancorado, suficiente para Fase 2A y fácil de migrar a un docking más avanzado en Fase 3/8 si se necesita.

---

## 2. Anatomía del layout (`Main.qml`)

```
ApplicationWindow (1280×720 por defecto; mínimo 1180×640)
├─ devBar (26 px; ocultable con F2)           — solo prototipo
├─ PTopBar (40/42/44 px según variante)
├─ contentArea (Item, anchors fill entre topBar y statusBar)
│   ├─ leftHost (Navegador; ancho = leftVisible && !rightMaximized ? leftWidth : 0)
│   ├─ leftSplitter (4 px; arrastre → leftWidth)
│   ├─ centerShell (x = leftHost.visible ? leftWidth+4 : 0; ancho hasta rightSplitter)
│   │   ├─ editorTabsBar (28 px; 7 pestañas de vista central)
│   │   └─ centerBody
│   │       ├─ topViewHost (alto = parent.height si bottom oculto; 0 si bottom maximizado; si no parent.height-bottomHeight-4)
│   │       │   └─ vistas: Arrangement | Piano Roll | Channel Rack | Mixer | Device Rack | Automatización | AI Producer (visible según centerEditor)
│   │       ├─ bottomSplitter (4 px; arrastre vertical → bottomHeight)
│   │       └─ bottomHost (x=0; y=...; alto = bottomMaximized ? parent.height : bottomHeight)
│   │           ├─ bottomHeader (26 px): icono, título, PSelect de modo, maximizar/restaurar, cerrar
│   │           └─ bottomContent: PianoRollPanel | DeviceChainPanel | InstrumentsPanel | EffectsPanel | MixerMiniPanel | ClipEditorPanel | AutomationMiniPanel
│   ├─ rightSplitter (4 px; x = rightHost.x-4; arrastre → rightWidth)
│   └─ rightHost (ancho = rightVisible ? (rightMaximized ? contentArea.width : rightWidth) : 0; x = rightMaximized ? 0 : parent.width-width)
│       └─ RightPanel (cabecera 28 px + riel de pestañas 26 px + contenido)
├─ statusBar (22 px)
├─ PToast (overlay inferior centrado sobre statusBar)
└─ Popup de ayuda (modal, overlay)
```

Notas de implementación:

- **Layout por anchors + `x/y/width/height` explícitos.** No se usa `QtQuick.Layouts` en `Main.qml` ni en las vistas principales. Motivo: en la versión Qt 6.12.1 del entorno se reprodujo un fallo de layouts anidados (`ColumnLayout` con `RowLayout` cuyos hijos no declaraban `Layout.*`) que descolocaba el shell; además, un shell de DAW necesita control pixel-perfect de divisores y paneles. Los componentes pequeños usan `Row`/`Column` (positioners) y anchors.
- **Divisores propios:** cada divisor es un `Item` de 4 px con una línea de 1 px centrada (`line`; hover `lineStrong`; arrastre `accent`) y un `MouseArea` con `cursorShape` `SplitHCursor`/`SplitVCursor`. El arrastre usa coordenadas mapeadas a `contentArea`/`centerBody` (`startX/startW` + delta) para evitar saltos cuando el divisor se mueve.
- **Límites de tamaño:**
  - `leftWidth`: 188 px mínimo; máximo `min(400, max(210, 0.34 × ancho ventana))`; por defecto ~13,5 % del ancho (mín. 212, máx. 300).
  - `rightWidth`: 224 px mínimo; máximo `min(460, max(240, 0.38 × ancho ventana))`; por defecto ~14,5 % del ancho (mín. 244, máx. 320).
  - `bottomHeight`: mínimo 130 px; máximo al arrastrar `max(150, alto de centerBody − 260)` para conservar usable el editor central; por defecto según workspace (170–240 px según altura).
  - Al ocultar un panel, su ancho/alto efectivo es 0 y el centro ocupa el espacio.
- **Maximizar/restaurar:**
  - Panel inferior maximizado: `topViewHost.height = 0`, `bottomHost.height = parent.height`, `y = 0`; el divisor y el editor central quedan ocultos; la cabecera del panel muestra `minimize` (restaurar). El botón de pestañas del centro sigue visible y, al pulsar una vista, `setCenterEditor` restaura `bottomMaximized = false`.
  - Panel derecho maximizado: `rightHost` ocupa todo `contentArea` (`x=0`, `width=contentArea.width`, `height=parent.height`); `centerShell` se oculta; el botón `minimize` de su cabecera restaura.
  - Ambos maximizados se desactivan al ocultar el panel correspondiente o al aplicar un workspace.
- **Visibilidad por defecto:** toggles de la top bar (izquierdo, inferior, derecho) con estado `selected`; botones de cierre en las cabeceras de navegador y panel derecho; el panel inferior se cierra con `x` y se vuelve a mostrar con el toggle de la top bar recordando `bottomMode`.
- **Barra dev (solo prototipo):** 26 px en la parte superior; contiene badge `PROTOTIPO 2A`, identificación `DAWAI Design Preview · dev`, segmentado `A1|A2|A3`, selector `Vista`, botones `Guardar workspace`/`Restablecer`, y texto de ayuda de preferencias. Se oculta con `F2`. No viaja al producto.

---

## 3. Workspaces: defaults y racional

Los valores por defecto se calculan en `defaultLayoutFor(id)` a partir del tamaño lógico de la ventana (`W = max(1180, width)`, `H = max(640, height)`):

```
leftW  = round(max(212, min(300, W × 0.135)))
rightW = round(max(244, min(320, W × 0.145)))
prodBottom   = round(max(170, min(240, H × 0.225)))
compBottom   = round(max(160, min(205, H × 0.19)))
soundBottom  = round(max(148, min(185, H × 0.17)))
masterBottom = round(max(132, min(160, H × 0.15)))
```

| Workspace | Centro (`centerEditor`) | Panel inferior (`bottomMode`) | Panel derecho (`rightMode`) | Izquierdo | Inferior | Derecho | Racional |
|---|---|---|---|---|---|---|
| **Production** | `arrangement` | `clip` (170–240 px) | `inspectorTrack` | Visible | Visible | Visible | Flujo principal de producción: timeline protagonista, editor de clip contextual y navegador para recursos; inspector de pista para mezcla/enrutamiento rápido |
| **Composition** | `pianoRoll` | `instruments` (~160–205 px) | `inspectorClip` | Visible | Visible | Visible | Composición MIDI: Piano Roll grande, mini Channel Rack/Instrumentos debajo para alternar patrones y navegador de loops/MIDI; inspector de clip |
| **Sound Design** | `devices` | `pianoRoll` (~148–185 px) | `inspectorTrack` | Visible | Visible | Visible | Diseño sonoro: Device Rack con faceplates + monitor/macros; Piano Roll compacto para audición/edición de notas del clip; inspector de pista |
| **Mixing** | `mixer` | `mixer` (oculto) | `inspectorTrack` | Oculto | Oculto | Visible | Mezcla: máximo ancho/alto para tiras; inspector de canal a la derecha; inserciones/envíos controlables desde el propio Mixer; si se muestra el panel inferior, aparece el puente de medidores compacto |
| **AI Production** | `aiProducer` | `clip` (oculto) | `activity` (oculta por defecto) | Oculto | Oculto | Oculto por defecto | Consola AI Producer a pantalla completa del centro (tres columnas, escala responsiva 1.0–1.8); los paneles laterales pueden mostrarse desde la top bar (p. ej. actividad) sin perder funcionalidad; foco en la consola |
| **Mastering** | `devices` (modo Master) | `automation` (~132–160 px) | `mastering` | Oculto | Visible | Visible | Cadena Master (EQ maestro, compresor multibanda, limitador) + automatización de volumen Master + panel de objetivo de sonoridad/métricas/acciones |
| **Custom** | `arrangement` | `clip` | `inspectorTrack` | Visible | Visible | Visible | Punto de partida libre para que el usuario guarde su propio layout en `workspace.custom`; por defecto parte de Production |

- **Cambio de workspace:** el selector de la top bar (`PSelect` de 7 opciones) llama a `switchWorkspace(id)` → `applyWorkspace(id, useSaved=true)`: si existe un layout guardado válido para ese id en `QSettings`, lo aplica; si no, calcula los defaults para el tamaño actual. Persiste `lastWorkspace`.
- **Cambios sin guardar:** cualquier cambio interactivo de visibilidad, tamaño, vista central, modo inferior, pestaña derecha, maximización o modo de panel llama a `markDirty()` y activa `workspaceDirty` (punto naranja junto al selector de workspace y texto «Cambios sin guardar» en projectTag/barra dev). `applyingWorkspace` evita marcar sucio durante la aplicación programática.
- **Guardar:** `saveWorkspace()` serializa `currentLayout()` a JSON y lo guarda en `QSettings` (`DesignPreview/workspace.<id>`), guarda `lastWorkspace`/`lastVariant`, limpia `workspaceDirty` y muestra toast. Se invoca desde barra dev, menú principal (`Guardar workspace actual`), `Ctrl+Alt+S` o `saveWorkspace()`.
- **Restablecer:** `resetWorkspace()` guarda cadena vacía para `workspace.<id>`, aplica defaults del workspace y avisa. Se invoca desde barra dev, menú (`Restablecer workspace`) o `Ctrl+Alt+R`.
- **Cambio de workspace con cambios sin guardar:** en el prototipo se descartan al aplicar el otro workspace (no hay diálogo de confirmación); es una limitación documentada para Fase 3 (se propone confirmación si `workspaceDirty`).
- **Al maximizar/restaurar** se marca `workspaceDirty`, pero el estado maximizado no se persiste en el JSON de layout (se restaura siempre no maximizado al cargar un workspace).

---

## 4. Persistencia (`QSettings`) en el prototipo

- **Implementación:** `PreviewController` (C++) expone `Q_INVOKABLE loadValue(key, default)` y `saveValue(key, value)`; usa `QSettings(QSettings::IniFormat, QSettings::UserScope, "DAWAI", "DAWAI Design Preview")` y prefija las claves con `DesignPreview/`.
- **Claves:**
  - `DesignPreview/lastVariant` → `"A1" | "A2" | "A3"`.
  - `DesignPreview/lastWorkspace` → id de workspace (`production`, `composition`, `sound`, `mixing`, `ai`, `mastering`, `custom`).
  - `DesignPreview/workspace.<id>` → cadena JSON con el layout guardado:

```json
{
  "leftVisible": true,
  "bottomVisible": true,
  "rightVisible": true,
  "leftWidth": 214,
  "bottomHeight": 170,
  "rightWidth": 244,
  "centerEditor": "arrangement",
  "bottomMode": "clip",
  "rightMode": "inspectorTrack"
}
```

- **Validación al cargar:** si el JSON no se puede parsear o el id no es válido se usan los defaults; `centerEditor`, `bottomMode` y `rightMode` se validan contra sus listas (`editorKeys`, `bottomKeys`, `rightKeys`); los tamaños se limitan con `clampSize`. `bottomMaximized`/`rightMaximized` se fuerzan a `false`.
- **Arranque:**
  - **Sin argumentos (interactivo):** `Component.onCompleted` programa `bootstrap()` con `Qt.callLater`; `bootstrap()` lee `lastVariant` y `lastWorkspace`, aplica el layout guardado del workspace si existe (si no, defaults) y variante.
  - **Con argumentos (CLI/capturas):** `main.cpp` construye un `QVariantMap cliConfig` (`variant`, `workspace`, `view?`, `bottom?`, `right?`), lo asigna a la propiedad `cliConfig` de la raíz QML y `applyCliConfig` aplica variante + defaults del workspace + overrides de vista/panel (sin leer layouts guardados), guarda `lastWorkspace`/`lastVariant` y deja `workspaceDirty = false`. La ventana se redimensiona antes de aplicar el layout para que los defaults se calculen con el tamaño final.
- **Aislamiento:** las pruebas `tst_design_preview_controller` y `tst_design_preview_ui` redirigen `QSettings::setPath(IniFormat, UserScope, <temp>)` a un directorio temporal para no tocar preferencias reales.
- **Relación con producto (Fase 3):** en producto, la persistencia de presentación vivirá en `WorkspaceState` (QSettings/estructura equivalente) con las mismas ideas (layout por workspace, última vista/variante/tema/dispositivo), pero **sin** reutilizar la aplicación «DAWAI Design Preview» ni claves de prototipo; los valores por defecto definitivos se ajustarán a las vistas reales.

---

## 5. Modos del panel inferior y del panel derecho

### 5.1 Panel inferior contextual (`bottomKeys`)

| Modo | Componente | Contenido | Notas |
|---|---|---|---|
| `pianoRoll` | `PianoRollPanel` | Piano Roll compacto (Canvas): teclado, rejilla, notas, velocidades | Solo lectura; 2 compases del clip Lead |
| `devices` | `DeviceChainPanel` | Tiles horizontales de la cadena de la pista seleccionada, con conector, tipo, estado y pista de apertura | Tiles de 138×88 px centrados; doble clic DEMO |
| `instruments` | `InstrumentsPanel` | Mini Channel Rack 4×2 con nombre, instrumento y tira de 32 pasos | Selección sincroniza canal/pista |
| `effects` | `EffectsPanel` | Lista de inserts de la pista (nombre, descripción, bypass local) + Abrir Device Rack | Bypass local en prototipo |
| `mixer` | `MixerMiniPanel` | Puente de medidores/controles por canal (nombre, medidor, dB, slider volumen, M/S) | Flickable horizontal si no cabe |
| `clip` | `ClipEditorPanel` | Editor de clip seleccionado: propiedades, origen, preview MIDI/waveform, acciones | Estado vacío si no hay clip |
| `automation` | `AutomationMiniPanel` | Curva Master · Volumen con rejilla dB/compases y playhead | Solo lectura |

El modo se cambia desde el `PSelect` de la cabecera del panel (`openUpward: true` para abrir hacia arriba) o por CLI `--bottom`; `--bottom none` oculta el panel. La cabecera tiene botones maximizar/restaurar (`maximize`/`minimize`) y cerrar (`x`).

### 5.2 Panel derecho (`rightKeys`)

| Modo | Componente | Contenido | Notas |
|---|---|---|---|
| `inspectorTrack` | `InspectorPanel` (track) | Identidad de pista, mezcla (volumen/pan/M-S), instrumento/cadena, enrutamiento, clip seleccionado, acción Inspeccionar clip | Sliders y M/S locales + estado global M/S |
| `inspectorClip` | `InspectorPanel` (clip) | Identidad de clip, tiempo/estructura, contenido con preview, acciones | `Abrir en Piano Roll`, Duplicar (aviso) |
| `aiProducer` | `AiSummaryPanel` | Resumen compacto AI Producer: modo, conexiones, objetivo, plan, aprobaciones, actividad reciente, job en curso, acciones | Abre consola en el centro / cambia a actividad |
| `activity` | `ActivityPanel` | Log de ejemplo filtrable por Todo/Tutor/Agentes/Trabajos | Eventos de sistema bajo Todo |
| `jobs` | `JobsPanel` | Trabajos de ejemplo: en curso cancelable, en cola, completado, error con código | Sin jobs reales |
| `history` | `HistoryPanel` | Historial de ejemplo, limpiar/restaurar con estado vacío | Sin historial real de Dispatcher |
| `mastering` | `MasteringPanel` | Objetivo de sonoridad, métricas LUFS/TP/LRA ejemplo, cadena Master, acciones | Abre workspace Mastering en Device Rack |

- Cambio de modo: riel de pestañas de iconos en la cabecera del `RightPanel` (Inspector, AI, Actividad, Trabajos, Historial, Masterización) o CLI `--right`; `--right none` lo oculta. `setRightMode` marca `workspaceDirty` cuando corresponde y desactiva `rightMaximized`.
- La cabecera del panel derecho (28 px) muestra el título del modo, botón maximizar/restaurar y botón ocultar (`panel-right-close`).

---

## 6. Comportamiento por resolución y DPI

| Resolución lógica | Efecto en el layout de prototipo | Evidencia |
|---|---|---|
| **1280×720** | Layout base validado: barra dev 26 + top bar 40 + status 22 = 88; centro con pestañas 28; Production deja ~798 px de centro; Mixing deja ~1032 px para 11 tiras (~91 px/tira); AI Producer oculta paneles laterales y usa 3 columnas de ~414 px (escala 1.0). | `captures/<variante>/<vista>/1280x720.png`, `states/` |
| **1920×1080** | Defaults calculan paneles algo más anchos/altos (left 259, right 278, bottom 240/205/185); Arrangement y Channel Rack reparten el alto entre filas; Mixer muestra escala dB en todas las tiras; Device Rack muestra faceplate + Monitor/Macros; AI Producer escala su consola ~1,55 (3 columnas ~400 px lógicas). | `captures/<variante>/<vista>/1920x1080.png` |
| **2560×1440** | Defaults llegan a topes (left 300, right 320, bottom 240/205/185); las vistas llenan el espacio (Arrangement con pistas altas, Channel Rack con pads grandes, Mixer con tiras ~200 px, Device Rack con monitor/macros de 320 px y faceplate de 360 px, AI Producer escala 1,8 con 3 columnas ~462 px lógicas). | `captures/<variante>/<vista>/2560x1440.png` |
| **DPI 100 / 125 / 150 / 200 %** | `--scale S` fija `QT_SCALE_FACTOR` antes de crear la aplicación; el layout lógico se mantiene (1280×720) y Qt escala fuentes, iconos, controles y Canvas. Capturas físicas resultantes: 1280×720, 1600×900, 1920×1080 y 2560×1440 para Arrangement A1; extras de Devices A1 150 % y AI A1 200 %. | `dpi/<vista>-<variante>/scale-<pct>.png` |

Ajustes responsivos implementados en Fase 2A para evitar vacíos o desbordes en pantallas grandes/pequeñas:

- **Arrangement:** altura de fila = alto disponible / nº de pistas (mín. 26 px), sin tope superior; en 1920/2560 las pistas llenan el lienzo y las mini-notas/waveforms escalan.
- **Channel Rack:** altura de fila = (alto disponible − 30 del pie) / nº filas (mín. 30 px); altura de celda de paso = clamp(16, 52, 0.68 × rowH); knobs centrados verticalmente.
- **Mixer:** ancho de tira fluido = (ancho disponible − gaps) / nº tiras (mín. 72 px, scroll horizontal si no cabe); secciones de altura fija alineadas; pozo de fader ocupa el resto; escala dB visible si tira ≥ 106 px (siempre en Master).
- **Navegador:** altura de fila de categoría (21–28 px), de resultado (36–54 px) y de preview (94–150 px) proporcionales al alto del panel; anchos de columna fijos legibles.
- **Device Rack:** cadena centrada con línea de señal; en pantallas con `paramsAvail ≥ 400 px` aparece el panel Monitor de señal + Macros y el faceplate se limita a ~240–360 px; sin él, el faceplate ocupa todo el alto. Gráficas de Synth/EQ/Dinámica/Time se adaptan al alto del faceplate; los knobs se centran verticalmente.
- **AI Producer:** la consola interna se escala con `uiScale = max(1.0, min(1.8, min(width/1060, height/620)))` y usa un `Item` con `scale` y origen superior izquierdo; el `Flickable` interno mantiene scroll horizontal si el ancho lógico baja de 1000 px y vertical si el alto baja de 560 px. En workspace AI los paneles laterales están ocultos por defecto (consola a pantalla completa del centro); el riel derecho/actividad puede mostrarse desde la top bar.
- **Panel inferior/derecho:** secciones con scroll vertical (`Flickable` + `ScrollBar` fina) cuando el alto no alcanza, para evitar solapes en ventanas pequeñas.

---

## 7. Matriz de interacciones de paneles

| Acción | Cómo | Resultado | Persistencia |
|---|---|---|---|
| Ocultar/mostrar navegador | Toggle `panel-left` en top bar; botón cerrar del navegador | Izquierda ancho 0 ↔ `leftWidth`; el centro se expande | Se guarda si se guarda workspace |
| Redimensionar navegador | Arrastrar divisor izquierdo | `leftWidth` entre 188 y tope | Igual |
| Ocultar/mostrar panel inferior | Toggle `panel-bottom`; botón `x` de cabecera | Oculta/restaura con el último `bottomMode` | Igual |
| Cambiar modo inferior | `PSelect` de cabecera (abre hacia arriba) | Cambia el componente contextual | Igual |
| Redimensionar panel inferior | Arrastrar divisor horizontal | `bottomHeight` entre 130 y `centerBody.height − 260` | Igual |
| Maximizar/restaurar inferior | Botón `maximize`/`minimize` de cabecera | `bottomMaximized` alterna; editor central oculto/restaurado | No se persiste maximizado |
| Ocultar/mostrar panel derecho | Toggle `panel-right`; botón `panel-right-close` | Oculta/restaura `rightMode` | Igual |
| Cambiar pestaña derecha | Riel de iconos de cabecera | Cambia `rightMode` y contenido | Igual |
| Redimensionar panel derecho | Arrastrar divisor derecho | `rightWidth` entre 224 y tope | Igual |
| Maximizar/restaurar derecho | Botón `maximize`/`minimize` de cabecera | `rightMaximized` alterna; panel a ancho completo | No se persiste maximizado |
| Cambiar vista central | Pestañas del centro o selector `Vista` dev | Cambia `centerEditor`; restaura `bottomMaximized` si estaba activo | Igual |
| Cambiar workspace | Selector de top bar | Aplica layout guardado o defaults; actualiza visibilidades/modos/vista | Guarda `lastWorkspace` |
| Guardar workspace | Botón barra dev / menú / Ctrl+Alt+S / función | Escribe JSON en QSettings; limpia punto de cambios | `workspace.<id>` |
| Restablecer workspace | Botón barra dev / menú / Ctrl+Alt+R / función | Borra layout guardado; aplica defaults | `workspace.<id> = ""` |
| Cambiar variante | Segmentado A1/A2/A3 en barra dev (o `--variant`) | Cambia tokens PTheme reactivamente; guarda `lastVariant` | `lastVariant` |

---

## 8. Evaluación de docking para Qt Quick

### 8.1 Opciones consideradas

| Opción | Ventajas | Inconvenientes | Decisión Fase 2A |
|---|---|---|---|
| **Divisores propios + layout ancorado + presets de workspace** | Cero dependencias nuevas; control total de densidad y foco; fácil de probar; funciona en Qt Quick puro; persistencia JSON simple | Sin drag&drop de pestañas entre docks ni undocking a ventanas flotantes (se puede añadir después) | **Elegida** para Fase 2A y base recomendada para Fase 3 |
| `QtQuick.Layouts` + `SplitView` estándar | Nativos de Qt Quick | El anidamiento de layouts mostró problemas en Qt 6.12.1; `SplitView` complica ocultar/restaurar con bindings y maximizar; menos control de límites | Descartada para el shell (se usó anchors + divisores) |
| Docking con Qt Widgets (`QMainWindow::dockWidgets` + `QQuickWidget`) | Maduro, undocking nativo | Mezcla dos stacks de renderizado; `QQuickWidget` añade overhead/limitaciones Scene Graph; rompe la apuesta Qt Quick pura de la migración | Descartada |
| Librerías de docking (KDDockWidgets, Qt Advanced Docking System, etc.) | Undocking/floating/tabs avanzados | Dependencias adicionales y licencias a revisar; integración QML no trivial; sobredimensionado para las vistas de producto y Fase 2A | No adoptada; se reevaluará en Fase 3 si el producto exige undocking/multiventana |
| Multiventana con `Window` independientes | Sensación pro (p. ej., mixer en segunda pantalla) | Complejidad de foco/estado/OS; no necesaria para validar la dirección visual | Aplazada |

### 8.2 Conclusión y camino a producto

- Para DAWAI Studio, el patrón de **workspaces + paneles acoplados con divisores y pestañas por zona** cubre los flujos de producción, composición, diseño sonoro, mezcla, IA y mastering sin dependencias externas y encaja con la filosofía Headless-First (la UI es un cliente de presentación ligero).
- En Fase 3 se migrará el layout a `WorkspaceState` de producto (claves equivalentes, persistencia real por usuario) y se añadirán los atajos de vista/transporte. Si más adelante se requiere desacoplar paneles a ventanas flotantes (p. ej., Mixer en segundo monitor), se evaluará una librería de docking o ventanas `Window` propias con su plan de licencias/pruebas; no se introduce ahora «por si acaso».
- Las vistas centrales definitivas usarán Scene Graph para elementos masivos (notas, clips, waveforms, curvas) según `MIGRATION_PLAN.md`; el prototipo usa Canvas/delegados ligeros para validar la dirección visual y la interacción.

---

## 9. Límites conocidos del prototipo

1. El layout no tiene drag&drop de pestañas entre zonas ni undocking a ventanas flotantes; solo divisores, ocultar/mostrar, maximizar/restaurar y presets por workspace.
2. Ventana mínima 1180×640 px; la validación de diseño se hizo a partir de 1280×720. Por debajo de 1280 puede haber solapes en la barra superior (no es un tamaño soportado).
3. Cambiar de workspace con cambios sin guardar descarta esos cambios sin diálogo de confirmación (se propone confirmación en Fase 3).
4. El estado maximizado no se persiste; al aplicar un workspace se vuelve a layout normal.
5. Los layouts guardados con tamaños de una resolución grande se reclampan si se abren en una ventana más pequeña.
6. La barra de estado muestra el tamaño lógico de ventana; no muestra el DPI físico (las capturas `--screenshot` imprimen escala y tamaño físico en consola).
7. El workspace `Custom` no tiene un botón dedicado «guardar como Custom»: el usuario selecciona `Custom` en el selector, ajusta el layout y usa `Guardar workspace actual` (se guarda bajo `workspace.custom`). Es una simplificación de prototipo; en Fase 3 se puede ofrecer «Guardar como…» con nombre.


---

## Actualizacion 2B.3 - Persistencia de Live Follow en el shell de validacion

El prototipo `dawai-design-preview` (secciones anteriores) conserva su persistencia aislada de Fase 2A. En el shell de validacion de producto (`dawai-studio`, `WorkspaceState` real), la Fase 2B.3 anade claves de **preferencias visuales** en el mismo `QSettings` de `WorkspaceState` (sin tocar el proyecto `.daw.json` v7 ni el daemon):

| Clave (`WorkspaceState`) | Valores | Defecto | Uso |
|---|---|---|---|
| `follow/mode` | `live_follow` / `overview` / `free_navigation` | `live_follow` | Modo de seguimiento |
| `follow/surface` | `main_editor` / `context_panel` / `highlights_only` / `activity_only` | `main_editor` | Donde se refleja el seguimiento |
| `follow/animations` | bool | `true` | Animaciones de highlights/color |
| `follow/reduceMotion` | bool | `false` | Reduce movimiento (accesibilidad) |
| `follow/selectedClient` | `actor` (`client:cli_...`) o vacio | auto | Cliente externo seguido preferido; se valida contra `session.clients` y se limpia si ya no existe en la sesion |
| `follow/activeEditor` | clave de `EditorTarget` disponible | `arrangement` | Ultimo editor de contexto usado |

- `AgentActivityController` lee estas claves al construirse y en `resetForSession`, y las escribe al cambiar modo/superficie/animaciones/cliente/editor. No persiste actividad, highlights ni seleccion de entidades (son estado de presentacion en memoria; la seleccion se revalida por ids tras snapshot).
- El layout de producto (paneles acoplables/workspaces de Fase 3) sigue siendo futuro; 2B.3 solo usa las preferencias de seguimiento y mantiene la distribucion de shell de validacion (pistas / Live Follow / actividad+diagnostico) sin introducir un sistema de docking definitivo. La arquitectura de paneles contextuales simultaneos (panel principal + panel contextual + highlights + actividad) queda preparada via `followSurface` y el contrato `followContext`.

---

## Actualizacion 2B.4 - Registro de workspace futuro `Vocal Production`

- **2B.4 no modifica la UI, `WorkspaceState` ni el prototipo `dawai-design-preview`.** No existe todavía un editor de grafos ni nuevos workspaces implementados.
- Se registra como **workspace de producto futuro (NO implementado)** `Vocal Production`, descrito en `VOCAL_PRODUCTION_ARCHITECTURE.md`: pista vocal/tomas, editor de comping/alineacion, cadena vocal (EQ/dinamica/de-esser/saturacion/reverb/delay), panel de Vocal Intelligence, mezcla/masterizacion y exportacion. Requiere aprobacion y fases futuras (UI definitiva Fase 3-8, Vocal Intelligence Fase 9, Vocal Tune/Native Plugin Suite Fase 10). No se anaden claves `QSettings`, controles ni captures de este workspace en 2B.4.
- La base futura de workspaces sigue siendo la de paneles acoplables con divisores/pestanas descrita en este documento; los editores modulares de grafos (Routing/FX/Sound Grid) se incorporaran en 2B.5-2B.7/Fase 3, no en 2B.4.

## Actualizacion 2B.5 (Routing Grid y base de canvas modular)

- El shell Qt de validacion (`src/ui/qml/Main.qml` + `FollowValidationSurface.qml`) incorpora el editor `Routing Grid` como cuarto destino modular junto a Arrangement/Piano Roll/Channel Rack/Device Rack/Mixer/Automation. La superficie `RoutingGridSurface.qml` tiene toolbar compacta, canvas central y un inspector lateral ocultable/adaptativo (232-310 px logicos segun ancho); se toman capturas reales a 1280x720 (sin inspector), 1920x1080 y 2560x1440 (con inspector) y DPI 150 % (ventana logica 1280x720 -> 1920x1080 fisica).
- `GraphCanvas.qml` + `GraphCanvasItem` (Scene Graph, un `QSGGeometryNode`) se disenan como **base reutilizable** para futuros FX Grid (2B.6) y Sound Grid (2B.7): el dibujo de rejilla/cables/tarjetas/puertos/medidores/marquee es independiente del dominio y se conecta via `RoutingController` como adaptador actual.
- Requisito tecnico: el canvas no se dibuja con el renderer software de Qt; en escritorio Windows se usa RHI OpenGL (`QSG_RHI_BACKEND=opengl`, fijado por defecto en `main.cpp` si no hay backend explicito). En el prototipo `dawai-design-preview` no se cambia ningun workspace ni layout; el diseno final de workspaces/docking sigue siendo Fase 3.

---

## Actualizacion Fase 2B.6 (2026-12-19)

- La superficie `FxGridSurface.qml` se integra en el shell de validacion como editor modular junto a Routing Grid, reutilizando `GraphCanvasItem`/`GraphCanvas.qml` mediante un proxy generico de controlador (`RoutingController` y `FxGridController`). Incluye barra superior, selector de instancias, biblioteca de 80 modulos reales, canvas, inspector con parametros/telemetria/macros, guardado/carga de presets y Live Follow `EditorTarget::FxGrid`; Device Rack expone tarjeta FX Grid para abrir/crear dispositivos.
- El diseno final de workspaces acoplables/docking sigue siendo Fase 3; esta superficie es shell de validacion 2B.6. Evidencia: `FX_GRID_UX.md`, `PHASE_2B6_REPORT.md` y `phase2b6/`.
