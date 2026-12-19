# SEMANTIC_NAVIGATION_CONTRACT - Navegacion semantica para Live Follow (Fase 2B.3)

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Estado:** contrato e implementacion base en Fase 2B.3. Independiente de QML, de widgets concretos y de coordenadas de pantalla.
- **Codigo:** `src/ui/app/SemanticNavigation.{hpp,cpp}`, consumo en `src/ui/app/AgentActivityController.cpp` y `src/ui/qml/FollowValidationSurface.qml`.
- **Regla:** la navegacion automatica es una **solicitud de presentacion** que se aplica **despues** de que los modelos Qt hayan aplicado el ChangeSet. Nunca muta el proyecto, nunca simula raton/teclado, nunca usa `QCursor::setPos`, accesos directos sinteticos ni automatizacion de widgets.

---

## 1. Tipos del contrato

### 1.1 `EditorTarget`

| Valor | Clave | Etiqueta | Disponible 2B.3 | Uso |
|---|---|---|---|---|
| `Arrangement` | `arrangement` | Arrangement | Si | Pistas, clips, marcadores/regiones, metadatos de proyecto |
| `Overview` | `overview` | Overview | Si | Vista general del proyecto (modo Overview) |
| `PianoRoll` | `piano_roll` | Piano Roll | Si | Notas de un clip MIDI |
| `ChannelRack` | `channel_rack` | Channel Rack | Si | Pistas/instrumentos en rejilla de canales |
| `Mixer` | `mixer` | Mixer | Si | Ganancia/pan/mute/solo/sends/master |
| `DeviceRack` | `device_rack` | Device Rack | Si | Instrumento, parametros, cadena de efectos |
| `Automation` | `automation` | Automatizacion | Si | Lanes/puntos de automatizacion (contexto y contrato en 2B.3) |
| `RoutingGrid` | `routing_grid` | Routing Grid | **Si (2B.5)** | Grafo de enrutamiento modular |
| `FxGrid` | `fx_grid` | FX Grid | **Si (2B.6)** | Grafo de efectos modular |
| `SoundGrid` | `sound_grid` | Sound Grid | **No (contrato futuro)** | Grafo de sintesis/sound design modular (2B.7+) |
| `AiProducer` | `ai_producer` | AI Producer | **No (contrato futuro)** | Consola AI Producer de producto (Fase 3) |

`editorTargetAvailable(EditorTarget)` devuelve `true` para Routing Grid (2B.5) y FX Grid (2B.6), y `false` para los dos destinos futuros restantes (Sound Grid y AI Producer). Un `SemanticNavigationRequest` a un destino no disponible se emite como solicitud y se suprime con razon `EDITOR_NOT_AVAILABLE`; nunca se cambia el editor activo a un destino futuro.

### 1.2 `FollowMode`

`LiveFollow` (`live_follow`), `Overview` (`overview`), `FreeNavigation` (`free_navigation`). Persistido en `WorkspaceState` (`follow/mode`).

### 1.3 `FollowSurface` (donde se refleja el seguimiento)

`MainEditor` (`main_editor`), `ContextPanel` (`context_panel`), `HighlightsOnly` (`highlights_only`), `ActivityOnly` (`activity_only`). Persistido en `WorkspaceState` (`follow/surface`).

### 1.4 `HighlightKind`

`Created` (`created`, simbolo `+`), `Modified` (`modified`, `~`), `Deleted` (`deleted`, `-`), `Selected` (`selected`, `*`), `Conflict` (`conflict`, `!`), `Pending` (`pending`, `...`).
El simbolo y la etiqueta acompanan siempre al color (accesibilidad: nunca solo color). `Pending` existe en el contrato pero **no se inventa** en 2B.3: el protocolo no expone estado "pending por entidad" para operaciones de un agente; solo existe `pendingCount` real de peticiones locales del cliente.

### 1.5 `ActivityKind` / `ActivityResult`

`ActivityKind`: `Track, Clip, Notes, Instrument, Mixer, Effects, Automation, Project, Transport, Jobs, Session, Permission, FileExport, Simulate, Replay, Error, Conflict, Resync, Unknown`.
`ActivityResult`: `Confirmed, Simulated, Replay, Error, Conflict` (el resultado es ortogonal al tipo musical; una simulacion de notas tiene kind `Notes` y result `Simulated`).

---

## 2. `SemanticNavigationRequest`

```cpp
struct SemanticNavigationRequest {
    quint64 id = 0;                 // reservado para extensiones; el controlador emite el objeto
    EditorTarget target;            // dominio semantico destino
    bool available = true;          // editorTargetAvailable(target)
    qint64 trackId = 0;             // ids estables del proyecto (0 = no aplica)
    qint64 clipId = 0;
    qint64 noteId = 0;
    qint64 effectId = 0;
    QString instrumentId;           // p.ej. dawai.piano si el cambio lo aporta
    QString parameter;              // parametro afectado si es conocido
    qint64 startTick = -1;          // rango musical opcional (contract futuro)
    qint64 endTick = -1;
    QString actor;                  // actor autoritativo del evento
    QString clientId;
    qint64 revision = 0;
    qint64 eventSeq = 0;
    QString reason;                 // notes_changed, track_changed, clip_changed, mixer_changed, ...
    int priority = 0;               // 20 batch / 10 normal (informativo)
    bool batch = false;
    QString operation;              // comando real del ChangeSet
};
```

- `toVariantMap()` serializa el contrato para QML/tests con claves `target`, `targetLabel`, `available`, `trackId`, `clipId`, `noteId`, `effectId`, `instrumentId`, `parameter`, `startTick`, `endTick`, `actor`, `clientId`, `revision`, `eventSeq`, `reason`, `priority`, `batch`, `operation`.
- **No contiene** coordenadas de pantalla, posicion de raton, clics, teclas, rutas de archivo ni texto ejecutable. Los ids son enteros estables del proyecto; nunca indices de fila QML.
- En 2B.3 `noteId`/`startTick`/`endTick`/`parameter` se reservan en el contrato; el controlador actual rellena los ids de entidad y el contexto de clip/pista para seleccionar/abrir el editor. Editores futuros pueden usar el resto sin romper el contrato.

---

## 3. Clasificacion de cambios → dominio

Resumen de la derivacion implementada en `AgentActivityController::buildChangeSetGroup` (detalle de eventos en `AGENT_ACTIVITY_MODEL.md`):

| Cambio real confirmado | `ActivityKind` | `EditorTarget` | Entidades/ids |
|---|---|---|---|
| `notes` created/updated/deleted | `Notes` | `PianoRoll` | `trackId`, `clipId` de las notas |
| `instrument` (o `track.update` con campo `instrument`, excepto `track.create` con instrumento por defecto) | `Instrument` | `DeviceRack` | `trackId` |
| `effects` / plugins (`track.update` campo `effects`) | `Effects` | `DeviceRack` | `trackId`, `effectId` |
| `mixer.*` o `track.updated` solo con `gainDb/pan/mute/solo/sends`, o master gain | `Mixer` | `Mixer` | `trackId` (0 = master) |
| `clip` sin cambios de notas | `Clip` | `Arrangement` | `trackId`, `clipId` |
| `track` | `Track` | `Arrangement` | `trackId` (en `track.create` con instrumento por defecto, el dominio es la pista, no Device Rack) |
| `automation.*` / `project.fields=[automationLanes]` | `Automation` | `Automation` | `trackId`, lane ids si estan en `data` |
| `markers`/`regions`/`groups`/metadatos de proyecto | `Project` | `Arrangement` | `-` |
| `system.batch` mixto | dominio dominante por prioridad Notes > Instrument > Effects > Mixer > Clip > Track > Automation > Project | segun dominio | ids del dominio si existen |
| `transport.*` (play/stop/posicion/tempo), `render.*`, `jobs.*`, `session.*`, `permission.*`, `project.save` | `Transport`/`FileExport`/`Jobs`/`Session`/`Permission`/`Project` | **sin navegacion** | actividad/highlights si aplica |
| ChangeSet `requiresRefresh`/`notesTruncated`/reset | `Resync` | **sin navegacion** | limpia highlights, pide snapshot |
| ChangeSet vacio (comando confirmado sin cambios efectivos) | kind del comando | **sin navegacion** | `Sin cambios (...)` en actividad, sin highlights |
| `simulate`, error, replay idempotente | kind del comando / Error / Conflict | **sin navegacion** | sin highlights de modificacion |

`track.create` de una pista MIDI incluye en el nucleo un instrumento por defecto (`track.created` + `instrument.created`); se clasifica como `Track`/`Arrangement` para que la creacion de pista se muestre como creacion de pista y no salte a Device Rack. Una operacion `instrument.set_*` posterior si cambia a `DeviceRack`.

---

## 4. Politica de aplicacion (modos, superficie, pausa, prioridad)

Se evalua en este orden en `AgentActivityController::applyNavigation`:

1. **Cliente seguido:** si el actor no es el cliente externo seleccionado (o es el Studio local), no se aplica (`CLIENT_NOT_FOLLOWED`). Los eventos de clientes no seguidos siguen apareciendo en actividad/highlights, pero no mueven el contexto.
2. **Pausa visual:** si `manualSuspended || interactionSuspended`, se suprime con `SUSPENDED`. La actividad sigue registrandose.
3. **Modo Overview:** se suprime con `MODE_OVERVIEW`; `activeEditor` permanece en `overview` y la seleccion del usuario no cambia.
4. **Modo Free Navigation:** se suprime con `MODE_FREE_NAVIGATION`; editor, seleccion, zoom, scroll y contexto activo no cambian. Los modelos y highlights si se actualizan.
5. **Superficie `HighlightsOnly`:** `SURFACE_HIGHLIGHTS_ONLY`; no se navega.
6. **Superficie `ActivityOnly`:** `SURFACE_ACTIVITY_ONLY`; no se navega y no se crean highlights.
7. **Disponibilidad:** si `!available`, se suprime con `EDITOR_NOT_AVAILABLE`.
8. **Superficie `ContextPanel`:** no se modifica el editor principal ni la seleccion; si el contexto seguido (target/trackId/clipId/effectId/reason) cambia, se actualiza `followContext` y se emiten `navigationRequested`/`navigationApplied`. Si es el mismo contexto no se repite la solicitud (evita spam por notas repetidas).
9. **Superficie `MainEditor`:** se calcula si cambia el editor (`activeEditor != target`) o si cambia la seleccion de pista/clip hacia un id existente. Si nada cambia, no se emite navegacion (asi cientos/miles de notas del mismo clip no generan cientos de solicitudes/animaciones). Si cambia:
   - se emite `navigationRequested(req)` antes de aplicar;
   - si cambia el dominio, se actualiza `activeEditor` y se emite `activeEditorChanged` (solo transiciones de dominio);
   - se seleccionan pista/clip en `ProjectController` **solo si el id existe** y difiere del actual (`selectTrack`/`selectClip`);
   - se anade highlight `Selected` al target si no hay ya un highlight Created/Modified/Conflict para el; se emite `navigationApplied(req)` y se incrementa `navigationAppliedCount`.
10. **Supresiones:** `navigationSuppressed(req, reason)` + `navigationSuppressedCount` para auditar y testear (ver razones arriba).

### 4.1 Cambio de modo

- `setFollowMode("overview")`: guarda `preOverviewEditor` y fija `activeEditor="overview"`; persiste.
- `setFollowMode("free_navigation")`: no toca el editor/seleccion actuales; persiste.
- `setFollowMode("live_follow")`: si el editor estaba en `overview`, restaura el editor previo (o `arrangement`); no navega hasta el siguiente evento seguido.
- Preferencias de animacion/reducir movimiento (`animationsEnabled`, `reduceMotion`) se persisten y son consumidas por QML (`motionReduced` desactiva animaciones de highlights/color); no afectan a la logica de navegacion.

### 4.2 Interaccion humana

- En QML, las acciones manuales reales (clic en pista/clip/fila de mezcla, cambio de pestana de editor, transporte, boton de crear pista) llaman primero a `AgentActivityController::notifyManualInteraction(kind)` y luego ejecutan la accion normal del controlador. En Live Follow esto activa la suspension temporal (`interactionCooldownMs`, por defecto 3000 ms) y reinicia el temporizador; el usuario puede reanudar antes con el boton "Reanudar seguimiento".
- `suspendFollow()` (boton "Pausar seguimiento visual") es una pausa manual persistente hasta `resumeFollow()`; **no** detiene al agente ni cancela operaciones (no existe API de stop de agente en 2B.3).
- Si el usuario esta en `Overview` o `FreeNavigation`, `notifyManualInteraction` no suspende (no hay navegacion automatica que pausar).

---

## 5. Garantias de orden y datos

- La navegacion se dispara desde `ProjectController::changeSetAppliedEvent`, emitida **despues** de aplicar el ChangeSet a `TrackListModel`, `ClipListModel`, `MidiNoteModel` y revalidar seleccion. Por tanto, cuando QML recibe `activeEditor`/seleccion, los modelos ya contienen el estado real (requisito de capturas y de UI).
- En `snapshotAppliedEvent` no se navega; se limpian highlights y se actualiza la cache de nombres. La seleccion existente se revalida por ids en `ProjectController` (si desaparecio, se limpia); si en el arranque de Studio no hay seleccion, la propia shell QML selecciona la primera pista/clip (accion local de presentacion, no follow).
- El contrato no depende de QML: un editor futuro (Scene Graph, panel acoplado, ventana separada) puede consumir `navigationRequested`/`navigationApplied`/`activeEditor`/`followContext` sin cambiar el controlador.
- Los tests `tst_live_follow` (28 casos) cubren contratos, modos, superficies, suspension, no-op, batch, resync, historial y limites; `tst_live_follow_ui` valida carga real de `FollowValidationSurface` en `Main.qml` con `AppController`.

---

## 6. Extensiones futuras (contratos preparados, no implementadas)

- **Grids futuros:** Routing Grid, FX Grid, Sound Grid podran consumir `SemanticNavigationRequest` con ids de nodo/grafo que se anadiran de forma aditiva al contrato (campos nuevos opcionales; no romper los actuales). Mientras no existan, `editorTargetAvailable=false` y la UI muestra "contratos futuros (no disponibles en 2B.3)".
- **AI Producer:** destino `AiProducer` reservado para Fase 3; cuando exista, podra recibir contexto de actividad/cliente/highlights con el mismo contrato, sin que el controlador de Live Follow ejecute comandos.
- **Parametros/rango:** `parameter`, `startTick`, `endTick`, `noteId` ya estan en el struct para que Piano Roll/Device Rack/Automation puedan resaltar un parametro o rango concreto cuando esos editores de producto existan.
- **Vista/zoom/scroll:** el contrato no ordena posiciones de pixeles; los editores futuros decidiran como desplazar su viewport para mostrar la entidad senalada, respetando Free Navigation y la prioridad humana.

---

## 7. Preparación 2B.4 para grafos (contrato de IDs, sin editores todavía)

La Fase 2B.4 implementa el motor modular `dawgraph` y prepara identificadores estables que los futuros editores/contratos de navegación podrán usar de forma aditiva:

- `graphId`, `nodeId`, `portId`, `paramId`, `edgeId`, `laneId` y `subgraphId` son strings validados y estables en `GraphDocument`/`CompiledGraph` (no índices de array ni coordenadas).
- Los eventos/actividades futuros de creación/eliminación de nodos, conexión/desconexión, cambio de parámetro, carga de preset, agrupación o subgrafo podrán referenciar esos IDs estables y, si aplica, `expectedRevision`/`opId`/ChangeSet de servidor.
- **Nada de esto activa Routing Grid, FX Grid ni Sound Grid**: `EditorTarget::RoutingGrid/FxGrid/SoundGrid` siguen `editorTargetAvailable=false`; no hay UI de nodos, ni comandos mutantes `graph.*` en el Dispatcher, ni actividad ficticia generada por 2B.4.
- La información de grafos compilados/diagnóstico puede consultarse fuera de la UI mediante `GraphApi` (validar/describir/compilar/inspeccionar/contratos); no se integra aún en Live Follow ni en el seguimiento visual. Cualquier navegación futura hacia nodos/puertos seguirá siendo una solicitud de presentación emitida tras aplicar el estado autoritativo, nunca manipulación de ratón/teclado.

## Actualizacion 2B.5 (Routing Grid)

- `EditorTarget::RoutingGrid` (`routing_grid`) pasa a estar **disponible** (`editorTargetAvailable(RoutingGrid) == true`); `FxGrid`, `SoundGrid` y `AiProducer` siguen como destinos futuros no disponibles.
- `SemanticNavigationRequest` incluye `routingId` (string, id estable del nodo/cable) y `routingEntityType` (`routing_node` | `routing_connection`), serializados en `toVariantMap()` / `followContext`.
- `ActivityKind` incorpora `Routing` (`routing` / etiqueta `Routing`); `routing.describe/validate/list_nodes/list_connections/inspect/get_latency/get_levels` son comandos de lectura excluidos de actividad/navegacion.
- Un ChangeSet con cambios de topic `routing` (`routing_node`/`routing_connection`) agrega la actividad (`Routing: N creados, M actualizados, K eliminados`), crea highlights reales (`Nodo creado/actualizado/eliminado`, `Conexion creada/actualizada/eliminada`) con hash estable de `routingId` y emite navegacion a `RoutingGrid` con el primer cambio. Los comandos `routing.*` tienen prioridad de dominio Routing Grid aunque toquen proyecciones legacy (sends/sidechain/alta de pista Bus).
- La superficie `RoutingGridSurface` consume `followContext`: espera a que el nodo/cable exista en `RoutingController` (reintento), selecciona y centra (`focusRoutingEntity`), muestra `Live Follow: nodo/conexion ...`; pausa manual (`suspended`) conserva contexto y modelo converge sin navegar; reanudar aplica la siguiente navegacion; resync/reconnect limpian highlights/contexto desde snapshot sin inventar operaciones.
- La navegacion sigue siendo presentacion pura: no muta el proyecto, no simula raton/teclado y se aplica despues de que los modelos Qt procesan modelos/ChangeSet. Verificado en `tst_routing_ui`, `tst_live_follow` (28 passed) y demo real (`routing_grid_live_follow.png`, `routing_grid_follow_paused.png`).

---

## Actualizacion Fase 2B.6 (2026-12-19)

`EditorTarget::FxGrid` (`fx_grid`) ahora disponible. `SemanticNavigationRequest` anade campos aditivos `fxGridId` y `fxGridEntityType`; Sound Grid y AI Producer siguen como contratos futuros.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
