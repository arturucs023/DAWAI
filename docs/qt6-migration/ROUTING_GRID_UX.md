# UX del Routing Grid (Fase 2B.5)

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Identidad visual:** A1 Modular Dark (aprobada en Fase 2A), Inter, iconos Lucide, acento naranja `#FF8F2B`, superficies `#18191E/#23242C/#2B2D37`, líneas `#3A3D4A`, textos `#E9EBF1/#9AA0B2`, semántica verde/azul/rojo/amarillo.
- **Superficie:** `src/ui/qml/RoutingGridSurface.qml` (shell de validación 2B.5, no UI final de producto).
- **Evidencia visual real:** `docs/qt6-migration/phase2b5/routing_grid_*.png` (ventana real, `QT_QPA_PLATFORM=windows`, `QSG_RHI_BACKEND=opengl`, sin mockups).

## 1. Objetivo de experiencia

Permitir que un productor humano **vea y edite** el enrutamiento real del proyecto (pistas, buses, Returns, master, sends pre/post-fader, sidechain a compresores, ganancias, pan, mute/solo, colores/layout) con la misma fuente de verdad que usan Mixer, MCP, API, CLI y SDK, mientras observa cómo un agente externo modifica el routing con Live Follow (pausa visual, highlight, foco) y reproduce audio real con medidores reales.

## 2. Estructura de pantalla

```text
┌──────────────────────────────────────────────────────────────────────────────┐
│ Shell DAWAI (top bar, transporte, Live Follow, actividad lateral derecha)    │
│  ┌────────────────────────────────────────────────────────────────────────┐  │
│  │ RoutingGridSurface                                                     │  │
│  │  Toolbar: [Buscar...] [fit][-][zoom][+][Pan] [+ Bus][+ Return] [↶][↷]  │  │
│  │           [Pausar follow] [Refrescar] [Inspector]                      │  │
│  │  Status: 7 nodos · 8 conexiones · rev N | Routing válido | PDC 480 ... │  │
│  │  ┌───────────────────────────────────────────────┐ ┌─────────────────┐ │  │
│  │  │ GraphCanvas (Scene Graph: rejilla, cables,    │ │ Inspector       │ │  │
│  │  │ tarjetas, puertos, medidores, marquee)        │ │ nodo/conexión   │ │  │
│  │  │ + etiquetas QML sobre nodos visibles          │ │ ayuda/atajos    │ │  │
│  │  └───────────────────────────────────────────────┘ └─────────────────┘ │  │
│  └────────────────────────────────────────────────────────────────────────┘  │
└──────────────────────────────────────────────────────────────────────────────┘
```

- El layout es adaptable: el inspector se oculta con el botón o se ajusta entre 232 y 310 px; en 1280×720 la captura base se toma sin inspector para maximizar el canvas, en 1920×1080/2560×1440 con inspector.
- En DPI 150 % (escala 1.5, ventana lógica 1280×720) la captura física es 1920×1080 y todos los controles siguen legibles y operables.

## 3. Elementos del canvas

### 3.1 Nodos

- Tarjeta redondeada con nombre en Inter (superpuesto en QML) y línea de tipo: `MIDI`/`AUDIO`/`BUS`/`RETURN`/`MASTER`, ganancia dB, `M` (mute), `S` (solo), instrumento (p. ej. `dawai.piano`).
- Color de acento configurable por nodo (metadata visual) o color por tipo; borde naranja si seleccionado.
- **Medidores reales L/R:** barras verticales dentro de la tarjeta cuando `routing.get_levels` devuelve niveles reales con la vista activa y reproducción. Si no hay motor en vivo, no se dibujan valores falsos y la barra de estado muestra `Medidores en pausa`/no disponibles.
- **Puertos:** salida a la derecha (`out`), entrada a la izquierda (`in` en buses/Returns/master) y entrada inferior `sidechain` en nodos no master; se resaltan al pasar el ratón y son el punto de inicio/fin de arrastre de conexiones.
- **Estados:** hover (borde más claro), selección (acento + halo), búsqueda (nodos no coincidentes atenuados), highlight de agente con color/icono semántico (creado/modificado/eliminado/seleccionado), mute/solo visibles en texto/medidor.
- **Movimiento:** arrastrar un nodo (o selección múltiple) actualiza su posición visualmente y al soltar emite `routing.update_node_metadata` (comando solo visual: no recompila audio). El layout se persiste en `metadata.ui` y se recupera al reabrir.

### 3.2 Cables

- Curvas Bézier suaves con flecha de dirección.
- **Directo:** línea continua gris-azulada.
- **Send:** discontinua azul; el modo **pre-fader** lleva una doble marca transversal en el punto medio (distinción no dependiente solo del color).
- **Sidechain:** punteada amarilla con rombo en el punto medio y flecha hacia la entrada `sidechain`.
- **Deshabilitado:** más tenue, discontinua y con cruz roja.
- **Seleccionado:** halo naranja y grosor aumentado; **highlight de agente** con halo/color semántico.
- **Actividad real:** si hay medidor RMS real en el nodo origen, el cable se aclara/engrosa proporcionalmente (sin animación decorativa).
- Leyenda visible en el canvas (`directa`, `envio (guiones)`, `sidechain (diamante)`, `seleccion`).

## 4. Toolbar y estado

| Control | Acción / comando | Notas |
|---|---|---|
| Búsqueda (`Ctrl+F`) | Filtra/atenúa nodos y centra la primera coincidencia (`focusSearch`) | Busca por nombre, id, tipo, instrumento, pista; contador de coincidencias. |
| Ajustar (F) | `fitAll` | Encaja todo el grafo en el viewport. |
| Zoom −/+ | `zoomBy(1/1.15, 1.15)` | Rueda también hace zoom al cursor. |
| Pan | Alterna modo pan | También Alt+arrastre, botón central o Espacio+arrastre. |
| `+ Bus` | Diálogo nombre/ganancia/pan → `routing.create_bus` | Crea pista Bus + nodo + busmaster al master. |
| `+ Return` | Diálogo → `routing.create_return` | Crea pista Bus + nodo Return + busmaster al master. |
| Deshacer / Rehacer | `history.undo`/`redo` (`Ctrl+Z`, `Ctrl+Y`/`Ctrl+Shift+Z`) | Igual que cualquier comando; muestra error si no hay historial. |
| Pausar/Reanudar follow | `agentActivity.suspendFollow`/`resumeFollow` | Solo seguimiento visual; no detiene agente ni audio; indicado en UI. |
| Refrescar | `routing.describe`/latencia/engine/levels | Útil tras cambios externos. |
| Inspector | Muestra/oculta panel lateral | Estado local de presentación. |

La barra de estado muestra datos reales: `N nodos · M conexiones · rev R`, badge `Routing válido` o texto de errores de validación, `PDC <samples> samp · <ms> ms`, estado de medidores (`Medidores en vivo`/`en pausa`), dispositivo/estado del motor (`<device> · latencia ... · transiciones ... · hot params ...`), y mensaje de Live Follow (`Follow: nodo ...`, `Follow: conexion ...`, `Follow: sin contexto`). Tooltips explican los límites honestos (p. ej. medidores requieren reproducción real).

## 5. Inspector

### 5.1 Sin selección
Ayuda breve, latencia/PDC por nodo (muestras y llegada) y lista de atajos de teclado.

### 5.2 Nodo seleccionado
- Cabecera: nombre, tipo (`MIDI`/`AUDIO`/`BUS`/`RETURN`/`MASTER`), id (`track.9`, `bus.11`, ...), chip de pista.
- **Ganancia/pan** (pista/bus/return): campo numérico + slider; emite `mixer.set_gain_db`/`mixer.set_pan` (hot params si no cambia topología). Pan con texto L/R.
- **Mute/Solo** (`mixer.set_mute`/`mixer.set_solo`): botones toggle; reflejan estado real del proyecto.
- **Master gain** (nodo master): campo + slider (`mixer.set_master_gain`).
- **Instrumento/cadena:** chips con instrumento nativo y efectos de la pista; los compresores aparecen resaltados en amarillo y se listan los `compressorEffectIds` que admiten sidechain.
- **Color:** paleta de tokens de pista; cambia metadata visual (`routing.update_node_metadata`), sin recompilar DSP; el texto lo indica explícitamente.
- Botón `Ajustar` (fit selection).

### 5.3 Conexión seleccionada
- Cabecera: tipo (`DIRECTA`/`ENVIO`/`SIDECHAIN`), origen → destino, chip `ENVIO PRE-FADER`/`POST-FADER` cuando es send.
- **Ganancia** (dB) campo + slider; `routing.set_send_gain` o `routing.update_connection` según tipo; muestra rango −60..+12.
- **Modo de envío:** chips `Post-fader`/`Pre-fader` (solo send) → `routing.set_send_mode`.
- **Estado:** activar/desactivar (`routing.set_connection_enabled`).
- Datos de PDC: `Retardo PDC: N samp` desde `routing.get_latency`.
- Acciones: `Copiar` configuración (`Ctrl+C`) y `Eliminar conexion` (`routing.disconnect`, rojo).
- En sidechain muestra `targetEffectId` y que la extracción es post-FX/pre-fader.

## 6. Crear y editar conexiones

1. **Arrastrar puerto:** desde el puerto `out` de un nodo a `in` de bus/return/master crea una conexión directa (reemplaza el direct existente del origen); con `Shift` se crea un **send** (post-fader inicialmente; el inspector permite cambiar a pre-fader y ganancia); soltar en el puerto inferior `sidechain` de una pista con compresor crea una conexión sidechain eligiendo el primer compresor disponible (o valida compatibilidad y muestra mensaje si no hay).
2. **Preview de compatibilidad:** durante el arrastre se calcula `compatibility` local y el canvas muestra mensaje/color (válido o motivo del rechazo: p. ej. destino pista, ciclo potencial, sin compresor); al soltar, el `Dispatcher` valida de nuevo y si rechaza se muestra el error estructurado (p. ej. `ROUTING_CYCLE_DETECTED` con `cyclePath`).
3. **Menú contextual:** clic derecho en cable ofrece seleccionar/copiar/eliminar; en nodo seleccionar/centrar/ajustar/mute/solo; en canvas ajustar, pegar configuración, crear Bus/Return.
4. **Copiar/pegar conexión:** `Ctrl+C` guarda la configuración de la conexión seleccionada; `Ctrl+V` (o menú) abre la creación de una conexión equivalente desde el mismo origen (o nodo seleccionado) con nuevo id generado por el core; si no es compatible muestra error, sin duplicar estado inventado.

## 7. Búsqueda y selección

- `Ctrl+F` enfoca la búsqueda; escribe para atenuar nodos no coincidentes y resaltar coincidencias; `Enter`/`focusSearch` centra la primera coincidencia; botón limpiar.
- Selección simple (clic), múltiple (Ctrl/Shift+clic), marquee (arrastre en fondo; Ctrl añade), `Ctrl+A` todos, `Tab`/`Shift+Tab` recorre nodos y centra, `Escape` limpia/cancela.
- La selección es presentación local; no modifica el proyecto. Los cambios externos actualizan selección si el nodo/cable desaparece.

## 8. Live Follow en Routing Grid

- `AgentActivityController` clasifica comandos `routing.*` como `ActivityKind::Routing`, con descripción legible agregada (`Routing: N creados, M actualizados, K eliminados`) y cambios `routing_node`/`routing_connection` en ChangeSets; las lecturas (`routing.describe`, `validate`, `list_*`, `inspect`, `get_latency`, `get_levels`) no navegan ni crean actividad.
- Un comando `routing.*` con cambios de routing navega a `EditorTarget::RoutingGrid` con `routingId`/`routingEntityType` del primer cambio; cambios legacy (p. ej. `effects.update` sidechain) que generan cambios de routing también navegan si no hay un dominio más específico.
- Al llegar el contexto:
  - si el editor no está en Routing Grid, se abre la superficie Routing Grid;
  - `RoutingGridSurface.applyFollowFocus` espera a que el nodo/conexión exista en el modelo (reintento), selecciona y centra (`focusRoutingEntity`);
  - se crean highlights reales (`Nodo creado/actualizado/eliminado`, `Conexion creada/actualizada/eliminada`, `Contexto seguido`), dibujados en el canvas con halo/color;
  - si el usuario interactúa manualmente (seleccionar, arrastrar, cambiar inspector, etc.) se registra `notifyManualInteraction` para la prioridad humana de 2B.3;
  - **pausa manual:** el botón/shortcut pausa solo la presentación visual (`suspended=true`); cambios externos siguen llegando al modelo y a la actividad, pero no cambian editor/foco/selección/contexto; al reanudar se aplica la siguiente navegación real y se actualiza el foco;
  - **resync/reconnect:** snapshot reconstruye el Routing Graph y limpia highlights/contexto sin inventar operaciones; el grafo sigue válido y editable; `reconnect` conserva sesión y modelo.
- Barra lateral `FollowValidationSurface` incluye pestaña Routing Grid con estado/modelo real para validación y demo.

## 9. Accesibilidad y teclado

- Etiquetas `Accessible.name`/`description` en canvas, búsqueda, botones principales y campos (`Ganancia`, `Pan`, `Master gain`, etc.).
- Atajos: `Ctrl+F` buscar, `F`/`Home` ajustar, `+`/`-` zoom, `Espacio` pan temporal, `Alt`/botón central pan, `Esc` cancelar/limpiar, `Tab`/`Shift+Tab` siguiente/anterior nodo, `Ctrl+A` todos, `Delete`/`Backspace` borrar cable, `Ctrl+C`/`Ctrl+V` copiar/pegar configuración, `Ctrl+Z` deshacer, `Ctrl+Y`/`Ctrl+Shift+Z` rehacer.
- Los controles deshabilitados/no disponibles (p. ej. medidores sin motor, sidechain sin compresor) explican el motivo; no hay botones decorativos.
- Colores de estado combinados con forma/texto (p. ej. pre-fader con doble marca, deshabilitado con cruz, sidechain con rombo) para no depender solo del color.

## 10. Flujos de validación (`tst_routing_ui` + demo real)

- Carga de `RoutingGridSurface` y sincronización de modelo desde despachador.
- `GraphCanvasItem` presente, `fitAll`/selección/zoom/pan; pipeline OpenGL RHI en Studio real.
- Error estructurado visible en UI al intentar conexión inválida.
- Live Follow: navegación a Routing Grid, foco de conexión/nodo, pausa/reanudar/supresión, highlights reales; resync/reconnect.
- Capturas reales 1280×720, 1920×1080, 2560×1440, DPI 150 % (1920×1080 física), reproducción con medidores reales, topología en vivo, inspector de nodo/conexión, follow pausado/reanudado.
- Sin medidores falsos cuando no hay motor (`tst_routing_ui` verifica `available=false` honesto).

## 11. Límites UX conocidos

- Superficie de validación 2B.5 (no diseño final Fase 3): sin mini-mapa, sin edición inline de efectos/automatización en el canvas, sin drag de cables con enrutado ortogonal manual (Bézier automático).
- El backend software de Qt no dibuja el canvas (`QSGGeometryNode` personalizado); en entornos sin RHI OpenGL (p. ej. `offscreen` en CI) la UI muestra las etiquetas/paneles pero no la geometría del grafo. En escritorio Windows se usa OpenGL por defecto.
- El teclado del canvas requiere foco del item; los campos de texto capturan sus propias teclas (atajos deshabilitados mientras se escribe).
- No se muestra animación de flujo de señal decorativa; la actividad visual depende de niveles reales del motor.

---

## Actualizacion Fase 2B.6 (2026-12-19)

La UI Routing Grid comparte `GraphCanvasItem` con la nueva superficie FX Grid; el componente comun soporta ambos dominios sin duplicar dibujo Scene Graph.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
