# Arquitectura del Routing Grid (Qt 6 / QML — Fase 2B.5)

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Controlador C++:** `src/ui/app/RoutingController.hpp/.cpp`
- **Canvas Scene Graph:** `src/ui/items/GraphCanvasItem.hpp/.cpp`
- **Componente QML reutilizable:** `src/ui/qml/components/GraphCanvas.qml`
- **Superficie Routing Grid:** `src/ui/qml/RoutingGridSurface.qml`
- **Integración shell/Live Follow:** `src/ui/qml/Main.qml`, `FollowValidationSurface.qml`, `AgentActivityController`, `SemanticNavigation`, `AppController`, `src/ui/main.cpp`

## 1. Principios

1. **Sin lógica musical en QML.** Toda mutación pasa por `RoutingController` → `DispatcherClient` → comando del `Dispatcher` (`routing.*`/`mixer.*`). La UI no modifica `Project` ni archivos.
2. **Una sola fuente:** el modelo de la UI se reconstruye desde `routing.describe`/ChangeSets/snapshot; no mantiene estado editable paralelo.
3. **Sin objetos QML por cable/nodo dibujado.** `GraphCanvasItem` es un único `QQuickItem` con un `QSGGeometryNode` (triángulos con color por vértice, `QSGVertexColorMaterial`). Los textos se superponen en QML solo para nodos visibles (culling) para tipografía Inter nítida; no interceptan ratón.
4. **Base reutilizable:** `GraphCanvasItem` + `GraphCanvas.qml` exponen una API de nodos/aristas/selección/vista/contexto independiente del dominio. En 2B.5 consumen `RoutingController`; en 2B.6/2B.7 podrán recibir un modelo/adaptador de FX Grid/Sound Grid sin reescribir el canvas.
5. **Sin animación falsa:** los medidores y el grosor/brillo de actividad de cables dependen de niveles RMS reales (`routing.get_levels`) o se muestran como no disponibles; no hay partículas ni pulsos inventados.
6. **Datos reales de telemetría:** `RoutingController` refresca niveles cada 125 ms solo con vista activa y reproducción; `routing.get_latency`/`routing.inspect` para PDC/plan y métricas del motor; errores estructurados con `details` se muestran en toast/línea de estado.

## 2. Componentes C++

### 2.1 `RoutingController`

`QObject` propiedad de `AppController`, expuesto a QML como `app.routing`.

**Responsabilidades:**
- Escucha `DispatcherClient` (snapshot aplicado, ChangeSet aplicado, cambio de estado de sesión, `playingChanged`, `audioStatusChanged`).
- Pide `routing.describe` paginado y mantiene `RawNode`/`RawEdge`; enriquece con `levelForNode`, highlights de `AgentActivityController`, delays PDC (`routing.get_latency`) y estado del motor (`routing.inspect`/`routingEngineInfo`).
- Expone `Q_PROPERTY`: `nodes`, `connections`, `nodeCount`, `connectionCount`, `valid`, `validationText`, `revision`, `outputLatencySamples`, `outputLatencyMs`, `engineSummary`, `engineInfo`, `levelsRevision`, `levelsAvailable`, `selectedNodeId`, `selectedConnectionId`, `selectedNodeIds`, `selectedNodeInfo`, `selectedConnectionInfo`, `highlightRevision`.
- API `Q_INVOKABLE` de mutación: `connectNodes`, `disconnectConnection`, `setConnectionGain`, `setConnectionEnabled`, `setSendMode`, `moveNode` (metadata visual con debounce/agrupación), `setNodeColor`, `createBus`, `createReturn`, `setTrackGain`, `setTrackPan`, `toggleTrackMute`, `toggleTrackSolo`, `setMasterGain`, `undo`, `redo`.
- `compatibility(source, target, kind)`: validación local orientativa (mismas reglas de dominio) para preview de arrastre; la autoridad final es el `Dispatcher`.
- `refreshLevels`: timer de 125 ms activo solo si `viewActive && playing`; si no hay motor devuelve `available:false` y la UI lo indica honestamente.
- Selección local (`selectNode`, `selectConnection`, `selectNodes`, `additive`, `clearSelection`, `toggleNodeSelection`) sin mutar el proyecto; `rich` info para inspector.

**Actualización incremental:** al recibir ChangeSet con cambios `routing`, aplica los cambios de nodos/conexiones y programa `routing.describe`/latencia/engine info de forma coalescida; el snapshot completo (resync/reconnect) reconstruye todo. `reset()` limpia estado para nueva sesión.

### 2.2 `GraphCanvasItem`

`QQuickItem` con propiedad `controller` (`RoutingController*`), colores del tema A1, estado de vista (`zoom`, `pan`, `panMode`, `viewRevision`, `visibleNodeCount`), búsqueda (`searchText`, `searchMatchCount`), selección/hover/preview/contexto.

**Dibujo (`updatePaintNode`):**
- Un `QSGGeometryNode` con geometría dinámica (`TriBuilder` de triángulos) y material de color por vértice; un solo nodo de escena para todo el grafo.
- Rejilla de 40 px con líneas mayores cada 4; fondo del canvas; culling por rectángulo visible ampliado (`-60..w+60`).
- **Cables:** curvas Bézier cúbicas; estilo por tipo:
  - `direct`: línea continua gris-azulada con flecha;
  - `send`: discontinua azul con flecha; modo `pre_fader` con doble marca transversal (no depende solo del color);
  - `sidechain`: punteada amarilla con flecha y rombo;
  - deshabilitada: más tenue, discontinua y cruz roja;
  - seleccionada: halo naranja + mayor grosor; highlight de agente: halo/color semántico (creado verde, modificado naranja, eliminado/conflicto rojo, seleccionado azul);
  - actividad real: si `routing.get_levels` reporta RMS > 0.0005, el cable se aclara/engrosa suavemente según actividad (sin animación simulada).
- **Nodos (tarjetas):** rectángulo redondeado con borde de acento si seleccionado, borde hover, línea de color del nodo (metadata o color por tipo), medidores L/R reales (barras verticales) cuando el nivel está disponible y señales de mute/solo, cadenas/efectos compresores representados en la tarjeta; badge de highlight; atenuado si no coincide con la búsqueda. Los nodos `master` tienen tratamiento diferenciado. El tamaño base es ~190×80 unidades de mundo y escala con zoom (texto superpuesto en QML ajusta tamaño 0.55–1.5×).
- **Puertos:** salida a la derecha (`out`), entrada izquierda (`in` para bus/return/master) y entrada inferior `sidechain` para nodos no master; hit-test de puertos para arrastrar conexiones.
- **Preview:** cable provisional durante arrastre con mensaje de compatibilidad/error; rectángulo marquee; búsqueda atenúa nodos no coincidentes.
- **Visibilidad diferida:** `visibleChanged` fuerza repintado porque el item oculto puede no recibir `updatePaintNode` al mostrarse el editor.

**Interacción:**
- Clic en nodo selecciona (Ctrl/Shift añade a selección múltiple); arrastre mueve nodos seleccionados (overrides visuales durante el arrastre; al soltar emite `moveNode` que persiste metadata visual vía `routing.update_node_metadata`, sin recomponer DSP).
- Clic en cable selecciona; `Delete`/`Backspace` elimina el cable seleccionado (pide confirmación visual en QML si aplica); nodos no se eliminan desde el grid (mensaje honesto: representan pistas/recurso musical).
- Arrastrar desde puerto `out` a `in`/`sidechain` de otro nodo: preview + compatibilidad (`direct`/`send` según modificador Shift, `sidechain` a puerto inferior de pista con compresor); `commitConnection` crea la conexión con `replaceDirect` para `direct`; si es inválida, muestra error estructurado.
- Fondo: clic limpia selección; arrastre = marquee (Ctrl añade); pan con Alt+arrastre, botón central o Espacio+arrastre; rueda hace zoom centrado en el cursor; doble clic sobre nodo hace fit/centra; clic derecho emite `contextRequested(x,y,kind,id)`.
- Teclado: `F`/`Home` fit, `+`/`-` zoom, flechas desplazan pan, `Space` pan temporal, `Escape` cancela arrastre/limpia selección, `Ctrl+A` selecciona todos, `Tab`/`Shift+Tab` siguiente/anterior nodo y centra, `Delete` desconecta.
- API de vista invocable: `fitAll`, `fitSelection`, `zoomBy`, `resetView`, `centerOnNode`, `focusRoutingEntity(entityType,id)`, `focusSearch(text)`, `nodeScreenX/Y/Width/Height`, `isNodeVisible`, `visibleNodeIds`, `selectionRect`, `isSearchMatch`.
- Colores configurables desde QML (`Theme.bg0`, `panel`, `panel2`, `line`, `grid`, `text`, `textSecondary`, `accent`, `green`, `blue`, `red`, `yellow`), manteniendo la identidad A1 Modular Dark.

### 2.3 `GraphCanvas.qml`

- Envoltorio reutilizable `Item` con `property var controller`, `searchText`, alias `graph: canvas`, señal `contextRequested`.
- Contiene el `GraphCanvasItem` (`objectName: "routingGraphCanvas"`) y un `Repeater` de etiquetas para `visibleNodeIds()` con nombre + línea de tipo (`MASTER`, `BUS`, `RETURN`, `MIDI`/`AUDIO`, ganancia dB, `M`/`S`, instrumento), en fuente Inter.
- Accesibilidad: `Accessible.role: Pane`, nombre/descripción del grafo.
- Para futuros FX/Sound Grid: mismo patrón (controller adaptado + etiquetas específicas del dominio) sin tocar el motor de dibujo.

## 3. `RoutingGridSurface.qml`

Superficie de validación/editor real del Routing Grid dentro de `Main.qml` (pestaña/contexto `RoutingGrid`), etiquetada como shell de validación 2B.5 (no UI final de producto). Estructura:

1. **Toolbar superior:**
   - búsqueda `DSearchField` (`Ctrl+F`) con contador de coincidencias;
   - zoom `-`/`+`, `Pan` (toggle), ajustar `F`;
   - crear `+ Bus` y `+ Return` (diálogo con nombre, `GainDb`, `Pan`; comandos `routing.create_bus`/`routing.create_return`);
   - deshacer/rehacer (`Ctrl+Z`, `Ctrl+Y`/`Ctrl+Shift+Z`);
   - pausar/reanudar Live Follow (solo presentación), refrescar, mostrar/ocultar inspector.
2. **Barra de estado:** número de nodos/conexiones/revisión, badge `Routing válido`/errores, latencia PDC (muestras y ms), estado de medidores (`Medidores en vivo`/`en pausa`), dispositivo/estado del motor/topología/transiciones/parámetros, mensaje follow; tooltips honestos.
3. **Canvas** (`GraphCanvas` + leyenda de tipos de cable/selección + overlay de mensajes follow/búsqueda + estado vacío/guía de atajos).
4. **Inspector lateral** (ocultable, ancho adaptativo 232–310 px según ancho de ventana):
   - sin selección: ayuda, latencia/PDC por nodo seleccionado/lista, atajos;
   - nodo seleccionado: nombre, tipo, id, pista, ganancia/pan editables y sliders (comandos `mixer.set_gain_db`/`mixer.set_pan`), mute/solo, master gain (si master), instrumento y cadena de efectos con compresores que admiten sidechain, chips de color (metadata visual), botón ajustar selección;
   - conexión seleccionada: tipo, origen→destino, ganancia dB editable, modo pre/post-fader (chip destacado para pre-fader), enabled/desactivar, origen/destino/retardo PDC, copiar configuración y eliminar conexión;
   - acciones con confirmación para borrar cable (destructivo no aplica a routing porque `routing.disconnect` es `edit`, no destructivo) y validación de errores.
5. **Diálogo crear Bus/Return** modal (`GraphDialog`/campos + Crear/Cancelar).
6. **Menú contextual** (`Menu`): sobre nodo (seleccionar, centrar/ajustar, mute, solo), sobre cable (seleccionar, copiar configuración, eliminar), sobre canvas (ajustar, pegar configuración de conexión, crear Bus/Return).
7. **Integración Live Follow:** `applyFollowFocus` consume `followContext` (`target === "routing_grid"`, `routingEntityType`, `routingId`), verifica que el nodo/conexión exista (reintenta con timer si aún no llegó el ChangeSet), selecciona y enfoca; `pendingFollowKey` evita repetir; si el seguimiento está pausado (`suspended`) o en `free_navigation`/otra superficie no navega; muestra mensaje `Live Follow: nodo ...`/`Live Follow: conexion ...`; se desactiva durante interacción manual (`notifyManualInteraction`).
8. **Portapapeles de conexión:** `Ctrl+C` en cable copia configuración (tipo, gainDb, sendMode, enabled, targetEffectId); `Ctrl+V` o menú contextual en canvas la pega creando una conexión compatible desde el mismo origen o nodo seleccionado (nuevo id generado por el core), con validación y error si no aplica.
9. **Tema y recursos:** tokens A1 (`Theme.qml`), fuente Inter registrada por `StudioResources`, iconos Lucide (`DIcon`), acento naranja `#FF8F2B`, sin librerías nuevas.

## 4. Integración en el shell Qt

- `Main.qml`: añade el contexto/editor `RoutingGrid` a la navegación de editores (junto a Arrangement, Piano Roll, Channel Rack, Device Rack, Mixer, Automation), etiquetas de fase 2B.5.
- `FollowValidationSurface.qml`: pestaña Routing Grid dentro de la superficie de validación para que la evidencia/demo y el usuario puedan inspeccionar el editor, con estado y controles reales.
- `AppController`: posee `RoutingController`, lo conecta a `TransportController::playingChanged` y `audioStatusChanged`, y lo resetea al cambiar de modo/sesión.
- `src/ui/main.cpp`:
  - fuerza backend `QSG_RHI_BACKEND=opengl` si el usuario no lo forzó (el canvas con `QSGGeometryNode` no se dibuja en renderer software/offscreen);
  - arnés local `--validation-control` (solo evidencia) ampliado con acciones `routing_select_node`, `routing_select_connection`, `routing_select_nodes`, `routing_clear_selection`, `routing_refresh`, `routing_fit`, `routing_fit_selection`, `routing_zoom_in/out`, `routing_focus_entity`, `routing_search`, `routing_set_inspector`, `resize`, `clear_highlights`, `perf_reset`; estado expone nodos/conexiones, selección, latencia, niveles, métricas del motor y frames reales (`frameSwapped`: `frameCount`, `fpsAvg`, intervalos).
- `ControlWorker`/`IpcTransport`/`DispatcherClient`: propagan `error.details` completos para que la UI muestre `cyclePath`/`projectPublished` etc.

## 5. Pruebas Qt

- `tests/qt/tst_routing_ui.cpp` (`tst_routing_ui`, **5 passed**): carga de superficie, modelo/sync desde despachador, error estructurado visible, Live Follow sobre Routing Grid (navegación, pausa/reanudar, supresión, highlights), capturas/tamaños 1280×720/1920×1080/2560×1440, ausencia de medidores falsos cuando no hay motor.
- `tst_live_follow` (28 passed): Routing Grid disponible como `EditorTarget` y contrato de navegación.
- `tst_live_follow_ui` (3 passed): smoke QML del shell.
- `tests/python/test_live_follow_studio.py`: regresión `--session` (Studio real offscreen).

## 6. Límites y notas honestas

- La superficie se etiqueta como **shell de validación 2B.5** (no UI final de producto); el diseño visual sigue A1 Modular Dark y está preparado para la revisión/aprobación de Fase 3.
- No hay mini-mapa ni edición de automatización/efectos en Routing Grid (efectos se editan en Device Rack/Mixer; Routing Grid muestra cadena/compresores y permite sidechain).
- El backend software de Qt no dibuja nodos `QSGGeometryNode` personalizados: para capturas/uso real se usa RHI OpenGL en plataforma Windows (por defecto en `src/ui/main.cpp`); en `offscreen` (tests/CI headless) las pruebas verifican controlador/modelo/estructura, no píxeles del canvas.
- No se implementa animación de señal decorativa; cuando no hay motor en vivo, los medidores muestran estado no disponible en lugar de valores inventados.

---

## Actualizacion Fase 2B.6 (2026-12-19)

`GraphCanvasItem`/`GraphCanvas.qml` se generalizaron con un proxy sobre controlador QObject para reutilizarse en FX Grid; puertos, medidores y fallback honesto se comparten entre ambos editores.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
