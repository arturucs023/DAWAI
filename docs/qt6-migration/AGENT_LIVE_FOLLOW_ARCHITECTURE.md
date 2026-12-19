# AGENT_LIVE_FOLLOW_ARCHITECTURE - Live Agent Follow (Fase 2B.3)

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Estado:** implementado en Fase 2B.3 (2026-12-17) sobre la base aprobada de 2B.2 (`9624806`). **No es UI final de producto** (Fase 3) ni implementa 2B.4+, 2B.9 ni aprobaciones/control de agentes.
- **Principio:** la capa de Live Follow es **solo presentacion**. Consume eventos reales de la sesion compartida, identifica clientes por identidades emitidas por el servidor, agrupa actividad, genera highlights temporales y solicitudes de navegacion semantica; **nunca muta el proyecto, nunca ejecuta comandos desde texto mostrado, nunca simula raton/teclado o coordenadas de pantalla y nunca ralentiza artificialmente al agente**.
- **Model-agnostic:** no existe dependencia obligatoria de LLM, proveedor, OpenCode ni ChatGPT/Claude. Cualquier cliente MCP/API/CLI/SDK que use el daemon es observable; no se infiere si un cliente es una IA ni se afirma compatibilidad de proveedores.

---

## 1. Vista de componentes (implementado)

```mermaid
flowchart LR
    subgraph Daemon["dawai-core (C++20, sin Qt)"]
        S["ProjectSession / journal eventos"]
        CL["session.clients (presencia)"]
    end
    subgraph Transport["IpcTransport / IpcWorker (QThread)"]
        T1["CoreClient RPC"]
        T2["SessionEventStream (named pipe eventos)"]
    end
    subgraph GUI["DAWAI Studio (hilo GUI, Qt 6/QML)"]
        DC["DispatcherClient"]
        PC["ProjectController + Track/Clip/MidiNoteModel"]
        AC["AgentActivityController"]
        CM["AgentClientModel"]
        AT["ActivityTimelineModel + ActivityFilterModel"]
        HL["HighlightListModel"]
        NAV["SemanticNavigation (contratos)"]
        QML["Main.qml + FollowValidationSurface.qml"]
        WS["WorkspaceState (QSettings)"]
    end
    S -->|ChangeSet / command / session / permission| T2
    CL -->|session.clients| T1
    T2 --> DC
    T1 --> DC
    DC -->|changeSetReceived/snapshotReceived| PC
    PC -->|changeSetAppliedEvent / snapshotAppliedEvent| AC
    DC -->|eventReceived / resyncRequired / clients / history| AC
    AC --> CM
    AC --> AT
    AC --> HL
    AC -->|navigationRequested/Applied/Suppressed| NAV
    NAV --> QML
    CM --> QML
    AT --> QML
    HL --> QML
    AC <-->|preferencias visuales| WS
```

### 1.1 Cambios aditivos en daemon/cliente (sin romper v1, v7 ni tests previos)

- **Presencia de clientes:** `SessionManager::listClientPresence(sessionId)` + RPC `session.clients` (requiere sesion adjunta) que devuelve `{sessionId, clients:[{clientId, actor, profile, label, connected, activeConnections}]}`. Capability aditiva `clients.v1`.
- **Marca real de simulacion:** los eventos `command` incluyen `details.simulate` (y `expectedRevision`/`failedIndex` cuando existen) para que la presentacion distinga una simulacion real de una mutacion fallida/replay.
- **Etiquetas sin sobrescritura por el stream:** el `SessionEventStream` de Studio se adjunta con la misma etiqueta declarada del cliente (no `label.events`) para que la presencia refleje la etiqueta real y no un sufijo tecnico.
- **`CoreClient::sessionClients`**, `IpcWorker::refreshClients/requestHistory`, eventos completos reenviados por `DispatcherClient::eventReceived`, `sessionClientsReceived`, `eventHistoryReceived`.
- **Formato de proyecto v7 intacto.** Sin nuevas dependencias externas. El modo standalone/headless sigue igual: en standalone no hay eventos push del daemon; la superficie de validacion muestra el estado honesto "Standalone · sin sesion compartida".

### 1.2 Capa de presentacion

| Componente | Archivos | Responsabilidad |
|---|---|---|
| `AgentActivityController` | `src/ui/app/AgentActivityController.{hpp,cpp}` | Consume ChangeSets **despues** de aplicarse en modelos y eventos crudos de comando/sesion; identifica actor/cliente; agrupa; genera highlights; aplica politica de modos/superficie/pausa; produce `SemanticNavigationRequest`; mantiene estado de presencia/estado verificable; acota modelos y caches. |
| `SemanticNavigation` | `src/ui/app/SemanticNavigation.{hpp,cpp}` | Enums y contratos independientes de QML (`EditorTarget`, `FollowMode`, `FollowSurface`, `HighlightKind`, `SemanticNavigationRequest`, claves/etiquetas/Simbolos). |
| `AgentActivityModels` | `src/ui/models/AgentActivityModels.{hpp,cpp}` | `AgentClientModel`, `ActivityTimelineModel`, `ActivityFilterModel`, `HighlightListModel`; saneado de etiquetas (`sanitizeClientLabel`), limites configurables y roles QML. |
| `ProjectController` | `src/ui/app/ProjectController.{hpp,cpp}` | Emite `changeSetAppliedEvent` y `snapshotAppliedEvent` **solo tras aplicar/revalidar modelos**; expone `trackInfo`, `clipInfo`, `maxClipEndTick`, `masterGainDb`; modelos `TrackListModel` con instrumento/params/effects reales y `MidiNoteModel::revision`. |
| `MidiPreviewItem` | `src/ui/items/MidiPreviewItem.{hpp,cpp}` | `QQuickPaintedItem` que dibuja notas reales del `MidiNoteModel` (rejilla, pitch/tiempo/velocity, tinte de highlight) sin datos demo. |
| QML de validacion | `src/ui/qml/{Main,FollowValidationSurface}.qml` | Superficie de validacion A1/Inter/Lucide: selector de modo/cliente/superficie, estado de conexion real, boton de pausa visual, highlights, contextos Arrangement/Piano Roll/Channel Rack/Device Rack/Mixer/Automation/Overview, timeline con filtros y diagnostico compacto. **No es la UI final de Fase 3.** |
| `WorkspaceState` | claves `follow/*` en `QSettings` | Persistencia de preferencias visuales (modo, superficie, animaciones, reducir movimiento, cliente seguido, editor activo) sin tocar el proyecto v7. |

### 1.3 Orden garantizado de procesamiento

1. `IpcWorker` (worker) recibe eventos del stream y emite `changeSetReceived(eventJson)` y `eventReceived(eventJson)` encolados al hilo GUI.
2. `ProjectController::applyChangeSetBytes` deduplica por `seq`, aplica/revalida modelos y **despues** emite `changeSetAppliedEvent`.
3. `AgentActivityController` procesa el ChangeSet desde `changeSetAppliedEvent` (no desde `eventReceived`; los changeset crudos se ignoran para evitar doble proceso). Asi la navegacion y los highlights ocurren cuando los modelos ya contienen el estado autoritativo.
4. `snapshotAppliedEvent` se emite tras `applySnapshotBytes` (resync/reopen/load); el controlador limpia highlights, actualiza el grupo de resync y sincroniza caches de nombres **sin inventar operaciones individuales**.
5. Los eventos `command`/`session`/`permission` se procesan en `eventReceived`; nunca crean highlights de modificacion salvo `Conflict` en su caso (ver `AGENT_ACTIVITY_MODEL.md`).

---

## 2. Identidad, clientes y modelo-agnosticismo

- Studio se identifica con `AppController`/`DispatcherClient`: recibe `sessionInfoChanged(sessionId, profile, actor)` del servidor y lo pasa a `AgentActivityController::setLocalIdentity`. Su fila se marca `isLocal` y **nunca se auto-sigue como agente externo**.
- Los clientes externos se descubren por `session.clients` (RPC periodicamente consultado y actualizado al conectar). La etiqueta (`label`) es **metadato declarado por el cliente**: se sanea (`sanitizeClientLabel`: sin controles, sin `< > & "`, sin bidi, max 64 caracteres) y se muestra como "etiqueta declarada"; no es prueba de identidad ni de permisos (actor/clientId/profile vienen del servidor).
- El usuario puede elegir que cliente externo seguir (`follow_client`/selector de chips). Si no hay eleccion previa valida, el controlador selecciona el primer cliente externo conectado; si el cliente persistido ya no existe en la sesion, se limpia al llegar la presencia real.
- No se afirma que un cliente sea IA ni se infiere proveedor/modelo. La etiqueta y el tipo se muestran solo si el cliente los declara; en 2B.3 el protocolo expone `label` y `profile`, no un campo de proveedor/modelo.

---

## 3. Modos, superficie y prioridad humana

| Modo | Navegacion/editor/seleccion | Highlights | Actividad |
|---|---|---|---|
| **Live Follow** | Solicitudes del cliente seguido se aplican en `MainEditor` (cambio de editor solo en transicion de dominio; seleccion solo si cambia el id); en `ContextPanel` solo se actualiza `followContext` sin tocar editor/seleccion | Se actualizan (salvo superficie `ActivityOnly` o pausa) | Se registra siempre |
| **Overview** | `activeEditor = overview`; cambios externos no conmutan editor ni seleccion | Si | Si |
| **Free Navigation** | Editor, seleccion, zoom, scroll y contexto activo del usuario **intactos**; los modelos siguen actualizandose | Si (no mueve el contexto) | Si |

Superficie (`followSurface`, preferencia persistente):

- `main_editor`: navegacion completa en el editor principal.
- `context_panel`: solo panel contextual (`followContext`), sin cambiar editor principal ni seleccion.
- `highlights_only`: sin navegacion; solo highlights/actividad.
- `activity_only`: limpia highlights y no crea nuevos; solo timeline.

**Prioridad humana (pausa visual):**

- `notifyManualInteraction(kind)` (clic en pista/clip, cambio de editor manual, transporte, creacion local, etc.) suspende temporalmente el seguimiento **solo en Live Follow** durante `interactionCooldownMs` (defecto 3000 ms, configurable 200..60000); se reanuda automaticamente al expirar. En Free Navigation/Overview no es necesario y no suspende.
- `suspendFollow()`/`resumeFollow()`/`toggleSuspend()` son controles manuales persistentes: la pausa manual no expira sola. `suspended = manualSuspended || interactionSuspended`; `suspendReason` y `suspendRemainingMs` se exponen en QML.
- **Solo es pausa visual:** las operaciones del agente siguen aplicandose en la sesion/modelos y la actividad se registra; durante la pausa no se crean highlights nuevos ni se navega. **No existe boton ni metodo de "detener agente"**: el control del agente corresponde a 2B.9 y no se simula.
- Reanudar **no reproduce** navegaciones atrasadas; el siguiente evento seguido vuelve a navegar. Los highlights previos siguen su expiracion natural.
- La UI muestra el aviso "SOLO VISUAL · el agente externo sigue conectado" y tooltips explicando que no cancela operaciones locales ni detiene al agente.

---

## 4. Navegacion semantica (resumen; contrato completo en `SEMANTIC_NAVIGATION_CONTRACT.md`)

- `SemanticNavigationRequest` contiene `target`, `available`, ids estables (`trackId`, `clipId`, `noteId`, `effectId`), `instrumentId`, `parameter`, rango temporal (`startTick/endTick`), `actor/clientId/revision/eventSeq`, `reason`, `priority`, `batch`, `operation`.
- Dominios implementados en la superficie de validacion: Arrangement, Overview, Piano Roll, Channel Rack, Mixer, Device Rack, Automation, Routing Grid (2B.5) y FX Grid (2B.6). **Sound Grid y AI Producer siguen como contrato futuro** (`editorTargetAvailable=false`; un request a esos destinos se suprime con `EDITOR_NOT_AVAILABLE`).
- Cambios de dominio observados en la demo real: `track.create` → Arrangement; `midi.add_note`/edicion de notas → Piano Roll; `instrument.*`/`effects.*` → Device Rack; `mixer.*` → Mixer; `automation.*` → Automation; metadatos de proyecto/marcadores → Arrangement; `transport.play/stop`, render/jobs/sesion/permisos se registran sin navegar.
- **Transiciones de dominio:** si la peticion apunta al mismo editor y misma seleccion, no se emite una nueva solicitud ni se anima por cada nota/parametro; esto evita spam en rafagas de cientos/miles de operaciones. `navigationRequested`, `navigationApplied` y `navigationSuppressed(request, reason)` permiten auditar y testear (`SUSPENDED`, `MODE_OVERVIEW`, `MODE_FREE_NAVIGATION`, `SURFACE_HIGHLIGHTS_ONLY`, `SURFACE_ACTIVITY_ONLY`, `EDITOR_NOT_AVAILABLE`, `CLIENT_NOT_FOLLOWED`).
- No hay coordenadas de pantalla, eventos de raton simulados ni automatizacion de widgets; los editores consumen el contrato por ids/entidades.

---

## 5. Resync, duplicados, historico y limites

- **Duplicados/stale:** `ProjectController` descarta ChangeSets con `seq <= ultimo`; `AgentActivityController` mantiene un set acotado (1024) de `seq` vistos para no duplicar actividad ante entrega repetida; los eventos crudos `changeset` se ignoran (se usan solo tras aplicar).
- **`requiresRefresh`/`notesTruncated`/reset:** se limpian highlights, se registra un grupo `Resync` y se solicita snapshot; **no** se generan highlights parciales ni operaciones inventadas. El snapshot posterior actualiza el mismo grupo pendiente y sincroniza caches.
- **Resync/reconnect:** al llegar `snapshotAppliedEvent` se limpia todo highlight (incluidos conflictos), se actualiza `resyncCount/lastResyncReason`, se reconstruye la cache de nombres y se refresca la presencia; no se navega por el snapshot.
- **Historial del journal:** `IpcWorker::requestHistory(80)` recupera eventos recientes y el controlador los convierte en grupos marcados `historical=true` (badge HISTORIAL en QML); nunca generan highlights ni navegacion ni cambian el cliente seguido. Si un evento historico llega luego en vivo, se promueve a live sin duplicarlo (dedupe por `seq+operation+actor`). El journal de 4096 eventos **no** se presenta como historial permanente ni audit/undo atribuido.
- **Limites:** actividad 200 grupos (10..1000), highlights 256 (16..1000), clientes 32, caches de nombres 640 pistas/2304 clips, detalle textual acotado (640 chars; listas de detalles max 10 lineas), highlight/solicitudes por evento max 32 entradas. Configurables via propiedades del controlador (`maxActivityEntries`, `maxHighlightEntries`, `coalesceWindowMs`, `highlightDurationMs`, `interactionCooldownMs`).
- **Preferencias persistidas (`WorkspaceState`, QSettings):** `follow/mode`, `follow/surface`, `follow/animations`, `follow/reduceMotion`, `follow/selectedClient`, `follow/activeEditor`. No se escribe en `.daw.json` (v7) ni se envian comandos al daemon para cambiar preferencias.

---

## 6. Superficie QML de validacion (no UI final)

- `FollowValidationSurface.qml` incluye: barra de modos Live Follow/Overview/Free Navigation; chips de clientes externos con estado Conectado/Desconectado/desconocido y contador de operaciones; estado seguido con tooltip de hechos verificables; boton **"Pausar seguimiento visual" / "Reanudar seguimiento"** con aviso de solo visual; selector de superficie; toggles persistentes Animaciones / Reducir movimiento; franja de highlights con simbolo+etiqueta (no solo color); pestanas de editor; editor contextual con datos reales (Arrangement con clips/linea temporal; Piano Roll con `MidiPreviewItem` + lista de notas; Channel Rack; Device Rack con instrumento/params/effects reales; Mixer con ganancia/pan/mute/solo/master reales; Automation con contexto/contrato y highlights; Overview con resumen general).
- `Main.qml` mantiene el shell de validacion: top bar real (transporte, medidor, audio, conexion, revision), panel izquierdo de pistas reales con highlights y seleccion manual, panel derecho de actividad con filtros cliente/operacion/resultado y detalle expandible, diagnostico compacto del puente y botones Recargar/Resincronizar/Reconectar/Cerrar sesion. **No reutiliza los datos DEMO de `dawai-design-preview`.**
- **Arnes de validacion:** `dawai-studio.exe --validation-control <archivo>` es un canal local de archivo, **solo para el script de demo/evidencia**, que permite al script pedir capturas y acciones de presentacion equivalentes a la UI (modo, pausa, seleccion de cliente, seleccion de pista/clip, abrir editor, resync/reconnect, estado JSON). No es un canal de producto, no usa red y no anade logica musical.

---

## 7. Rendimiento medido (ver `PHASE_2B3_REPORT.md` y `phase2b3/`)

- 50 pistas / 300 clips / 20.000 notas: `snapshotApplyMs` ~64-79 ms en capa Qt; ChangeSet de 200 notas → highlight agregado ~1,3-2,6 ms totales (~0,6-1,1 ms en `AgentActivityController`); navegacion semantica ~0,07-0,16 ms; 1000 actualizaciones rapidas de nota → 1 grupo de actividad (999 fusionadas), ~36-59 ms totales (~0,04-0,06 ms/evento), sin 1000 highlights.
- Proceso Studio real: idle ~2-5 % CPU con el harness de validacion (que sondea 15 ms; `bench_studio_shared` 2B.2 reporta 0 % sin harness), ~64 MB working set; rafaga de 400 updates externos → 1 grupo de actividad ("400 notas modificadas", 399 fusionadas), poll de estado p95 ~22,8 ms, CPU ~86-89 % durante la rafaga, delta de memoria ~1,8-2,1 MB; resync/reconnect ~44 ms; cola `pendingCount` max 0.
- El coste ~30 ms de edicion individual en proyecto de 20k notas (diff/historial del nucleo) **no se oculta ni se optimiza de forma invasiva** en 2B.3; se repitio el benchmark 2B.2 (`perf_2b2_repeat.json`: edicion individual ~31.7 ms IPC / ~36.9 ms push, batch 200 ~67.8 ms).

---

## 8. Implementado vs contrato vs futuro

| Area | Estado 2B.3 |
|---|---|
| Eventos reales, presencia de clientes, follow por cliente, agrupacion, highlights, timeline/filtros, modos, pausa visual, resync/historial, persistencia, superficie QML real | **Implementado y probado** |
| Contratos `SemanticNavigation` (incluidos Routing/FX/Sound Grids y AI Producer), `HighlightKind::Pending`, metadata futura de agente | **Contrato definido**; `Pending` no se inventa (sin estado pending por entidad en el protocolo); grids/AI Producer no disponibles |
| Controles Manual/Copilot/Autopilot compartidos, aprobaciones, Take Control/Resume real, stop/cancelar agente, undo atribuido, replay visual/auditoria, historial permanente, proveedor LLM/modelo | **Futuro (2B.9 / Fase 3)**; no implementado ni simulado |
| Edicion real de Arrangement/automatizacion/DSP modular | **Futuro** (`ARRANGEMENT_FEATURE_SPECIFICATION.md` y fases 2B.4-2B.10) |

---

## 9. Archivos principales de la fase

- Nuevos: `src/ui/app/AgentActivityController.{hpp,cpp}`, `src/ui/app/SemanticNavigation.{hpp,cpp}`, `src/ui/models/AgentActivityModels.{hpp,cpp}`, `src/ui/items/MidiPreviewItem.{hpp,cpp}`, `src/ui/qml/FollowValidationSurface.qml`, `tests/qt/tst_live_follow.cpp`, `tests/qt/tst_live_follow_ui.cpp`, `tests/qt/bench_live_follow.cpp`, `tests/python/test_live_follow_core.py`, `tests/python/test_live_follow_studio.py`, `scripts/phase2b3_{live_follow_demo,bench,validate,opencode_check}.py`.
- Modificados (aditivos/correctivos): `src/core/session/{SessionTypes,SessionManager,ProjectSession}.{hpp,cpp}`, `src/daemon/main.cpp`, `src/client/CoreClient.{hpp,cpp}`, `sdk/python/dawai.py`, `src/ui/bridge/{CommandTransport,IpcTransport,DispatcherClient}.{hpp,cpp}`, `src/ui/app/{AppController,ProjectController}.{hpp,cpp}`, `src/ui/models/{TrackListModel,MidiNoteModel}.{hpp,cpp}`, `src/ui/main.cpp`, `src/ui/qml/Main.qml`, `CMakeLists.txt`.

---

## Actualizacion Fase 2B.6 (2026-12-19)

`EditorTarget::FxGrid` pasa a estar disponible. ChangeSets topic `fxgrid` generan ActivityKind::FxGrid, highlights `fxgrid_node/connection/macro` y navegacion con `fxGridId/fxGridEntityType`, respetando pausa, superficies, resync y reconnect.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
