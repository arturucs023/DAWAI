# PHASE_2B3_REPORT - Live Agent Follow (Fase 2B.3)

- **Fecha:** 2026-12-17
- **Rama:** `feature/qt6-migration`
- **Base:** Fase 2B.2 aprobada, commit `9624806` (sobre 2B.1 `ae68003`)
- **Estado:** Fase 2B.3 **ejecutada, pendiente de revision/aprobacion explicita del usuario**. No se inicia 2B.4-2B.8 (grafos/DSP modular), 2B.9 (aprobaciones/control compartido de agentes) ni Fase 3.
- **Formato de proyecto:** **v7** sin cambios; sin dependencias externas nuevas; protocolo v1 con capability aditiva `clients.v1`; modo standalone/headless conservado.
- **Documentacion nueva:** `AGENT_LIVE_FOLLOW_ARCHITECTURE.md`, `SEMANTIC_NAVIGATION_CONTRACT.md`, `AGENT_ACTIVITY_MODEL.md`, `ARRANGEMENT_FEATURE_SPECIFICATION.md`, `LEARNING_GUIDE_PHASE_2B3.md`, este informe.
- **Documentacion actualizada:** `MIGRATION_PLAN.md` (estados corregidos y contradicciones historicas resueltas), `COMMUNICATION_DIAGRAM.md`, `SESSION_AND_EVENT_MODEL.md`, `COMMAND_TRANSPORT_ARCHITECTURE.md`, `AI_PRODUCER_UX.md`, `WORKSPACE_ARCHITECTURE.md`, `CLIENT_INTEGRATION_GUIDE.md`, `MCP_SHARED_SESSION_GUIDE.md`, `PHASE_2B2_REPORT.md` (addendum) y `phase2b2/README.md`.
- **Evidencia:** `docs/qt6-migration/phase2b3/` (capturas reales, `demo_live_follow.{json,log}`, benchmarks JSON, `opencode_e2e.{json,log}`, `logs/`).

---

## 1. Resumen ejecutivo

Se implemento **Live Agent Follow** como capa de **presentacion pura** en DAWAI Studio: los agentes externos (MCP/API/CLI/SDK/OpenCode) siguen operando la sesion compartida de `dawai-core` sin cambios de logica musical, y Studio muestra su actividad real de forma comprensible, agrupada, accesible y controlable por el usuario sin frenar ni detener al agente.

Puntos clave:

1. **`AgentActivityController`** consume ChangeSets **despues** de aplicarse a los modelos (`ProjectController::changeSetAppliedEvent`) y eventos reales de comando/sesion/permisos; identifica clientes por `actor/clientId/profile` del servidor, separa el Studio local, permite elegir cliente externo seguido y mantiene todo acotado.
2. **Tres modos** (`Live Follow`, `Overview`, `Free Navigation`) + **cuatro superficies** (`main_editor`, `context_panel`, `highlights_only`, `activity_only`) persistidas en `WorkspaceState`; cambio de editor solo en transiciones de dominio y seleccion por ids; en Overview no cambia editor/seleccion; en Free Navigation el contexto del usuario queda intacto mientras los modelos se actualizan.
3. **Prioridad humana:** pausa visual temporal ante interacciones manuales reales (`notifyManualInteraction` + cooldown configurable) y pausa manual persistente (`suspendFollow/resumeFollow/toggleSuspend`). Es **solo visual**: el agente sigue trabajando, la actividad se registra; **no existe boton ni API de detener agente** (2B.9).
4. **Agrupacion inteligente:** lotes `system.batch` como una transaccion de actividad (`batchId`, `batchItems`); rafagas del mismo actor/operacion/entidad fusionadas por ventana deslizante de 800 ms (configurable, 0 desactiva) en un solo grupo y un unico highlight agregado (`"200 notas creadas en Piano 01"`, `"400 notas modificadas en Bench Clip"`), sin retraso artificial y preservando orden autoritativo.
5. **Highlights temporales A1 accesibles:** `created/modified/deleted/selected/conflict` (simbolo + etiqueta + descripcion, nunca solo color), con expiracion, limpieza de entidades borradas, limpieza total en snapshot/resync y respeto de `animationsEnabled`/`reduceMotion`; `pending` queda en contrato pero no se inventa; nunca hay highlights por `simulate`, replay, error, `requiresRefresh` ni historial.
6. **Navegacion semantica independiente de QML** (`SemanticNavigationRequest` con ids/entidades, sin coordenadas ni simulacion de raton/teclado): Arrangement, Piano Roll, Channel Rack, Mixer, Device Rack, Automation y Overview implementados; Routing Grid/FX Grid/Sound Grid/AI Producer son contratos futuros (`editorTargetAvailable=false`).
7. **Timeline real con filtros** por cliente/tipo/resultado y detalle expandible (`opId`, `batchId`, `revision`, `eventSeq`, `errorCode`, contadores); **historial del journal** acotado marcado `historical=true` (badge HISTORIAL), nunca usado para navegar/resaltar; **resync/truncado** limpia highlights y reconstruye desde snapshot sin inventar operaciones.
8. **Superficie QML de validacion** (no UI final): FollowValidationSurface + Main con A1/Inter/Lucide, selector de modos/cliente/superficie, estado de conexion real, boton de pausa visual, highlights, editor contextual real (Arrangement con clips/linea temporal, Piano Roll con `MidiPreviewItem` + notas, Channel Rack, Device Rack con instrumento/params reales, Mixer con gain/pan/mute/solo/master, Automation con contrato/highlights, Overview), timeline con filtros y diagnostico compacto. No reutiliza datos DEMO de `dawai-design-preview`.
9. **Evidencia real de 30 pasos** con daemon + `dawai-studio.exe` real (offscreen) + MCP real + SDK Python + WASAPI real + cierre/reapertura de Studio + guardado/render + 11 capturas obligatorias; **OpenCode CLI real v2.5.0** probado end-to-end en este entorno; **bug 2B.2 de `--session` corregido** y capturas 2B.2 regeneradas.
10. **Rendimiento medido y honesto:** 50 pistas/300 clips/20.000 notas; 200 notas → highlight ~1.3 ms totales; 1000 updates → 1 grupo (~35.9 ms); proceso Studio real con rafaga de 400 updates → 1 grupo, poll UI p95 ~22.8 ms, delta memoria ~1.8 MB, resync/reconnect ~44 ms; se repitio el benchmark 2B.2 y se mantiene visible el coste ~30 ms de edicion individual en 20k notas del nucleo (no se oculta ni se optimiza de forma invasiva).

---

## 2. Cambios implementados

### 2.1 Nucleo/daemon/cliente (aditivos, sin romper v1/v7)

- `SessionTypes.hpp`: `ClientPresence {clientId, actor, profile, label, connected, activeConnections}`.
- `SessionManager::{listClientPresence}` devuelve clientes logicos conectados/desconectados de la sesion; `SessionManager::attachSession` conserva la etiqueta logica (el stream usa la misma etiqueta declarada desde `IpcWorker`).
- `daemon/main.cpp`: capability `clients.v1`; RPC `session.clients` (adjunto obligatorio); evento `command` con `details.simulate`/`expectedRevision`/`failedIndex` ya existentes en `ProjectSession::appendCommandEvent` (2B.3 los rellena para presentacion).
- `ProjectSession.cpp`: `details.simulate` real en todos los eventos `command`.
- `CoreClient::{sessionClients}`.
- `sdk/python/dawai.py`: helper `SharedSessionClient.clients()` (usa `session.clients`).
- **Nada de esto altera ChangeSet, revision, journal, snapshot, permisos/ACL ni formato v7.**

### 2.2 GUI / modelos / QML

- Nuevos: `src/ui/app/{SemanticNavigation,AgentActivityController}.{hpp,cpp}`, `src/ui/models/AgentActivityModels.{hpp,cpp}`, `src/ui/items/MidiPreviewItem.{hpp,cpp}`, `src/ui/qml/FollowValidationSurface.qml`.
- `CommandTransport`/`IpcTransport`/`DispatcherClient`: `eventReceived`, `sessionClientsReceived`, `eventHistoryReceived`, `requestSessionClients`, `requestEventHistory`; `IpcWorker` reenvia todos los eventos reales, consulta presencia (`session.clients`, solo emite cambios) y recupera historial acotado (`events.poll` desde ultimo/firstAvailable); stream con etiqueta del cliente sin `.events`.
- `ProjectController`: emite `changeSetAppliedEvent`/`snapshotAppliedEvent` tras aplicar/revalidar modelos (incluye rama `requiresRefresh`/reset); `trackInfo`, `clipInfo`, `maxClipEndTick`, `masterGainDb`; `projectMetaChanged`; `TrackListModel` con `instrumentKind/Preset/Params/EffectsSummary` reales; `MidiNoteModel::revision`.
- `AppController`: propiedad `agentActivity`, reset de estado por sesion, toast de conflicto observado de clientes externos.
- `src/ui/main.cpp`: parseo de argumentos originales antes de `QGuiApplication` (fix `--session`), arnes local `--validation-control` (solo evidencia; acciones de presentacion + `state` + `screenshot` + `resync`/`reconnect`/`quit`).
- `WorkspaceState` (QSettings): claves `follow/{mode,surface,animations,reduceMotion,selectedClient,activeEditor}`; sin tocar proyecto.
- `Main.qml` + `FollowValidationSurface.qml`: shell de validacion con datos reales, timeline con filtros/detalle, modo/cliente/superficie, pausa visual, highlights accesibles, contextos Arrangement/Piano Roll/Channel Rack/Device Rack/Mixer/Automation/Overview y nota honesta de que grids/AI Producer son contratos futuros.
- `MidiPreviewItem`: `QQuickPaintedItem` con notas reales (`MidiNoteModel`), rejilla, velocity, tinte temporal de highlight; sin datos demo.

### 2.3 Documentacion y especificacion

- `AGENT_LIVE_FOLLOW_ARCHITECTURE.md`: componentes, flujo, identidad, modos/superficie, prioridad humana, limites, implementado vs contrato vs futuro.
- `SEMANTIC_NAVIGATION_CONTRACT.md`: enums, `SemanticNavigationRequest`, politica de aplicacion/supresion, disponibilidad de editores, extensiones futuras.
- `AGENT_ACTIVITY_MODEL.md`: identidad/etiquetas no confiables, fuentes/dedupe, clasificacion/resultados, agrupacion, highlights, timeline/historial/resync, estado honesto, cotas, seguridad.
- `ARRANGEMENT_FEATURE_SPECIFICATION.md`: roadmap preliminar (Slice/splits/snap/free/multi-cut/notas cruzando cortes, Select/Draw/Paint/Erase/Mute, Slip, Stretch, Range/Razor, fades/crossfades, clip gain/pitch, Glue/Merge, Consolidate, Linked/Make Unique, Track Groups, Arrangement Sections, Ripple, Insert/Remove/Duplicate Time, markers, protected regions, annotations, clip automation, Tempo Map/time signatures, futuro Comping/Warp/Freeze) con requisito de paridad MCP/API/CLI/SDK para toda operacion musical futura y registro de capacidades pendientes del objetivo pianista; sin codigo/assets propietarios.
- `LEARNING_GUIDE_PHASE_2B3.md`: guia didactica con recorridos reales, ejercicios y reproduccion de tests/demo.
- Actualizaciones de `MIGRATION_PLAN.md` (2B.2 pasa a aprobada, 2B.3 ejecutada pendiente de aprobacion; corregidas contradicciones historicas que decian "2B.2 pendiente" o "2B.2-2B.10 pendientes"), `COMMUNICATION_DIAGRAM.md` (seccion 4C Live Follow), `SESSION_AND_EVENT_MODEL.md` (seccion 8 actualizada + extensiones), `COMMAND_TRANSPORT_ARCHITECTURE.md` (seccion 6), `AI_PRODUCER_UX.md`, `WORKSPACE_ARCHITECTURE.md`, `CLIENT_INTEGRATION_GUIDE.md`, `MCP_SHARED_SESSION_GUIDE.md`.

---

## 3. Correccion de evidencia 2B.2

- **`studio_reopen_persisted.png` vacio / `SESSION_NOT_FOUND`:** causa raiz: `QGuiApplication` consume opciones con guion simple/estilo X11 y muta `argc/argv` antes del parser de `dawai-studio`; `--session` no llegaba a `DaemonConnectionOptions.sessionId` (`optsSid=''`). Corregido copiando los argumentos originales al inicio de `main()` antes de construir `QGuiApplication`. Regresion automatizada en `tests/python/test_live_follow_studio.py` (crea sesion, agente escribe pista/clip/notas, cierra, reabre con `--connect --session <sid>`, exige `SCREENSHOT OK` y ausencia de `SESSION_NOT_FOUND`) y demo 2B.2 regenerada.
- **`studio_live_mcp_updates.png` sin notas:** la shell 2B.2 no seleccionaba automaticamente el clip/notas creados por MCP; con Live Follow 2B.3 el clip se selecciona tras el ChangeSet y el Piano Roll muestra las notas reales. Capturas 2B.2 regeneradas el 2026-12-17 (`docs/qt6-migration/phase2b2/`, log en `phase2b3/phase2b2_screenshot_fix.log` y `phase2b3/logs/phase2b2-studio-demo-rerun.txt`).
- Ambas correcciones se documentan tambien en el addendum de `PHASE_2B2_REPORT.md` y `phase2b2/README.md`.

---

## 4. Demo real de 30 pasos y evidencia visual

Script: `scripts/phase2b3_live_follow_demo.py` (procesos reales `dawai-core.exe`, `dawai-studio.exe` offscreen con `--validation-control`, `daw.exe mcp --connect` y SDK Python `SharedSessionClient`; daemon con audio de sesion habilitado). Resultado: **OK, 65 checks, 0 fallos**, `demo_live_follow.json` / `demo_live_follow.log`.

Pasos cubiertos (30): arranque daemon/Studio/sesión; MCP + segundo cliente SDK y presencia; `track.create` → Arrangement y highlight; `instrument.set_native` → Device Rack; `midi.create_clip`; lote 5 notas → Piano Roll; lote atomico 200 notas → grupo/highlight agregado; 24 ediciones rapidas agrupadas (`mergedEvents=24`, `coalescedEvents=23`); params de instrumento → Device Rack; gain/pan → Mixer; cambio a Overview; cambio externo en Overview sin mover editor/seleccion; cambio a Free Navigation con contexto de usuario; `track.create` externo sin tocar contexto; vuelta a Live Follow y contexto MCP; pausa visual + cambio externo sin navegar ni resaltar (highlights 0); reanudar; segundo cliente SDK no seguido; seleccionar SDK y seguir su clip/notas; volver a MCP; reproduccion real WASAPI y captura durante reproduccion; conflicto `STALE_REVISION` real sin mutar proyecto; `simulate=true` sin cambios ni highlights; cerrar Studio #1 y seguir editando con MCP; reabrir Studio #2 con `--session` y convergencia (3 pistas, 205 notas, historial 51 grupos, resync 1, cliente seguido MCP persistido); guardar `.daw.json` y renderizar WAV real; cierre ordenado de Studio/MCP/SDK/sesion/daemon; resumen.

Capturas (todas en `docs/qt6-migration/phase2b3/`, tomadas solo tras confirmar estado real via `state`):

| Captura | Contenido verificado |
|---|---|
| `live_follow_track_created.png` | Pista `Piano Agente` creada por MCP Agent, Arrangement, highlight `+ Creado`, actividad real |
| `live_follow_midi_notes.png` | Piano Roll tras 5 notas creadas en lote, `MidiPreviewItem` con notas reales, highlight `+ Creado: 5 notas creadas en Piano 01` |
| `live_follow_batch_highlight.png` | Lote atomico de 200 notas: badge `LOTE x200`, descripcion `200 notas creadas en Piano 01`, highlight agregado, sin 200 entradas |
| `live_follow_device_context.png` | Device Rack con instrumento `dawai.piano`, preset Grand y parametros reales `40=0.84 · 41=1.4`, highlight de instrumento |
| `live_follow_mixer_context.png` | Mixer con ganancia `-4.5 dB`, pan `L30`, master real y highlight de mezcla |
| `overview_mode.png` | Overview con proyecto/track/clip reales, highlights/actividad actualizados sin conmutar editor/seleccion |
| `free_navigation_mode.png` | Free Navigation: nueva pista `Bajo Libre` en modelo/actividad/highlight, contexto del usuario `Piano Agente`/`Piano 01`/Arrangement intacto |
| `follow_suspended.png` | Pausa visual manual: aviso "SOLO VISUAL - el agente externo sigue conectado", `Reanudar seguimiento`, cambio de mezcla en actividad sin navegacion ni highlights |
| `multiple_clients.png` | Chips MCP Agent + SDK Agent, SDK seleccionado, Piano Roll con `SDK Pad`/3 notas, actividad de ambos clientes |
| `real_playback.png` | Reproduccion real WASAPI en Piano Roll (notas visibles, `REPRODUCIENDO`, 96 BPM, medidor activo con dispositivo `Headphone (Realtek(R) Audio)`) |
| `reconnect_restored_project.png` | Studio #2 adjuntado con `--session`: 3 pistas, `Piano Persistido`, 205 notas restauradas, historial marcado HISTORIAL, resync sin highlights inventados |

Datos de la demo (corrida final): conflicto `"Conflicto de revision: midi.update_note (esperada r0, actual r41)"`; simulacion `"Simulacion: midi.add_note (sin cambios aplicados)"` con `noteCount=205`; playback `audioReady=true`, `playingAtShot=true`, `positionBefore=138 → positionAfter=845`, `peakDb=-8.38`; proyecto guardado 21.992 bytes, WAV 480.044 bytes; reopen 205 notas / 51 grupos historicos / 1 resync / cliente `MCP Agent`.

**OpenCode:** CLI real **v2.5.0** instalado en el entorno (proveedor ya configurado). `scripts/phase2b3_opencode_check.py` creo un `opencode.json` local con `daw.exe mcp --connect` (perfil editor, label `OpenCode Agent`) y ejecuto `opencode run --standalone --auto --format json`; OpenCode llamo `session.status` y `track.create` via MCP, creo `"OpenCode Track"` y el cliente aparecio en `session.clients` con perfil `editor`. Evidencia `opencode_e2e.{json,log}`. Es una prueba puntual de este entorno; no se afirma compatibilidad con todos los modelos/proveedores ni se usa OpenCode como dependencia.

---

## 5. Tests y validacion

### 5.1 Suites preservadas (Release core-release y qt-release)

- Nucleo `daw_tests`: **516 ok, 0 fallos, 37/37 suites** en `core-release` y `qt-release` (`core-tests-*.json/.txt`).
- `tst_daemon`: **251 ok** en ambas configuraciones.
- `tst_sync`: **145 ok** en ambas configuraciones.
- Python SDK/CLI/API/MCP (`tests/python/test_shared_session.py`): **34 ok** en ambas.
- `tst_shared_session`, `tst_studio_smoke`, `tst_qml_shell`, `tst_bridge`, `tst_models`, `tst_design_preview_*` siguen pasando via CTest; `dawai-studio --smoke-test` OK; render standalone `daw.exe render tests/fixtures/phase2_demo.daw.json` OK.

### 5.2 Tests nuevos 2B.3

- `tests/qt/tst_live_follow.cpp`: **28 passed** (26 casos + init/cleanup QtTest), cubre: contratos de todos los editores y disponibilidad futura; saneado de etiquetas; persistencia de preferencias; presencia local/externo; snapshot sin ops inventadas; flujo pista/clip/notas (orden modelos→highlight/navegacion); instrumento/mixer/effects/automation; simulate/replay/error sin highlights falsos; conflicto real con highlight Conflict; duplicados/stale; agrupacion 200 notas sin highlights por nota; ventana temporal/0; batch transaccional; Overview; Free Navigation; superficies; pausa temporal con auto-resume; pausa manual persistente; pausa solo visual (sin cancelar operaciones ni API de stop agente); `requiresRefresh`; ChangeSet vacio/no-op; resync snapshot; historial que no navega y promocion a live; reconexion/presencia honesta; limites/bounds; estado verificado sin inventar progreso.
- `tests/qt/tst_live_follow_ui.cpp`: **3 passed** (carga real de `Main.qml` + `FollowValidationSurface` con `AppController`, bindings a datos reales de proyecto/notas, cambio de modo/superficie, pausa, evento simulado sin highlights).
- `tests/python/test_live_follow_core.py`: **29 ok** (daemon+SDK reales: `clients.v1`, `session.clients`, etiquetas/perfiles/actor, `simulate` en evento sin ChangeSet ni mutacion, batch con `batchId/batchItems`, conflicto con `expectedRevision` real en evento, replay idempotente sin ChangeSet, desconexion reportada honestamente).
- `tests/python/test_live_follow_studio.py`: **OK** (procesos reales Studio/daemon: regresion `--connect --session <sid>` al reabrir, captura no vacia, persistencia de pista/notas).
- **CTest Release:** `build/core-release` **5/5** (`daw_tests`, `tst_daemon`, `tst_sync`, `tst_python_sdk`, `tst_python_live_follow`); `build/qt-release` **16/16** (incluye `tst_live_follow`, `tst_live_follow_ui`, `tst_python_live_follow_studio`, `tst_shared_session`, `tst_studio_smoke`, `tst_qml_shell`, `tst_bridge`, `tst_models`, preview controllers/UI).
- **CTest Debug:** resultados en `phase2b3/logs/ctest-core-debug.txt` y `phase2b3/logs/ctest-debug.txt`; ver resumen en la seccion 5.3.

### 5.3 Debug y repetibilidad

- Builds Debug (`core-debug`, `qt-debug`) y CTest Debug ejecutados con `python scripts/phase2b3_validate.py --stage debug`: **core-debug 5/5** (52,8 s) y **qt-debug 16/16** (138,2 s, incluidos `tst_live_follow`, `tst_live_follow_ui`, `tst_python_live_follow_studio` y el resto de suites); logs en `phase2b3/logs/ctest-core-debug.txt` y `ctest-debug.txt` (`DEBUG FAILURES: []`).
- Validacion Release completa: `python scripts/phase2b3_validate.py --stage release` termino con **`RELEASE FAILURES: []`**; logs en `phase2b3/logs/`. El unico fallo transitorio observado durante el desarrollo (una comparacion `NoneType` en el script de demo por una clave ausente en un `state` intermedio) se corrigio con coercion defensiva y se re-ejecuto la demo con **OK 65/0**; logs finales en `phase2b3/logs/live-follow-demo-console.txt` y `demo_live_follow.{json,log}`.

---

## 6. Rendimiento y estabilidad

Benchmarks nuevos y repeticion 2B.2 (JSON en `phase2b3/`):

### 6.1 Capa Qt / Live Follow (`bench_live_follow`, 50 pistas / 300 clips / 20.000 notas)

| Metricas | Valor (corrida final `perf_live_follow.json`) |
|---|---|
| Snapshot JSON (2.116.378 bytes) → modelos Qt + resync | **78,8 ms** (rango observado 64-79 ms) |
| ChangeSet lote 200 notas → highlight agregado (total) | **2,24 ms** avg / **2,63 ms** p95 |
| Procesamiento en `AgentActivityController` (200 notas) | **0,92 ms** avg / **1,12 ms** p95 |
| Navegacion semantica (cambio de dominio) | **0,113 ms** avg / **0,160 ms** max |
| 1000 updates individuales rapidos | **58,8 ms** totales (**0,059 ms/evento**), **1 grupo**, **999 fusiones**, 2 highlights de notas (rango 36-59 ms entre corridas) |
| 1000 eventos command (simulate/conflicto/error) | **0,010 ms** avg / 0,014 ms p95, 0 highlights de modificacion nuevos (solo 1 Conflict agregado) |
| 50 lotes x 50 notas (intenso) | **19,9 ms** total, **66,6 % CPU** del proceso bench |
| Reposo (1,5 s) | **0 % CPU**, working set **17,4 → 21,65 MB** (pico 21,8 MB), modelos acotados 200/256 |

### 6.2 Proceso Studio real (`phase2b3_bench.py`, Studio offscreen + SDK; el harness de validacion sondea a 15 ms)

| Metrica | Valor (corrida final `perf_live_follow_process.json`) |
|---|---|
| Reposo 2 s | CPU **~5,5 %** (rango 2,3-5,5 % con el harness de validacion sondeando cada 15 ms; `perf_studio_2b2_repeat.json` sin harness: **0 %**), working set **63,9 MB**, poll de estado avg **22,1 ms** |
| Rafaga 400 updates externos | **1 grupo** `"400 notas modificadas en Bench Clip"` (399 fusiones), 1.845 ms (rango 1.742-1.845), CPU Studio ~86,4 % durante rafaga, delta memoria **+2,07 MB** |
| Latencia de poll/UI durante rafaga | avg ~22,4 ms, **p95 ~22,8 ms**, max ~23,0 ms (el poll base del harness es ~22 ms por el timer local de 15 ms) |
| Cola pendiente (`DispatcherClient.pendingCount`) | **max 0** |
| Highlights tras rafaga | 5 (acotados; sin 400 entradas) |
| Resync bajo demanda | **~44,1 ms**, convergido `noteCount=400`, highlights 0, `lastResyncReason=SNAPSHOT` |
| Reconexion (`--connect`/reconnect interno) | **~44,0 ms**, convergido |
| Modelos | actividad max 200, highlights max 256 |

### 6.3 Repeticion 2B.2 (`perf_2b2_repeat.json`, `perf_studio_2b2_repeat.json`)

- Stress 50 pistas/300 clips/20.000 notas: creacion ~11 ms pistas / ~49,6 ms clips / ~5.987 ms 20k notas en 200 lotes (avg lote ~29,9 ms, p95 ~50,1 ms); snapshot **85,7 ms / 2.086.708 bytes**.
- Edicion individual en 20k notas: IPC **31,7 ms** avg (p50 31,2 / p95 36,3), request→ChangeSet push **36,9 ms** avg (p95 42,0); ChangeSet ~813 bytes. **El coste ~30 ms del nucleo sigue visible y sin optimizacion invasiva de historial/diff/renderer.**
- Batch 200 updates: **67,8 ms**, ChangeSet ~43,6 KB, revision +1.
- Reproduccion real durante benchmark 2B.2: `audioReady=true`, dispositivo `Headphone (Realtek(R) Audio)`, `playing=true`, peak ~4,45 en mezcla, edicion durante playback ~29,9 ms avg.
- Reconnect ~0,64 ms; resync snapshot ~87,7 ms; daemon idle CPU 0 %, working set ~398 MB con 20k notas/100 undo (heredado 2B.2).
- `perf_studio_2b2_repeat.json` (bench_studio_shared, sin harness): IPC Studio↔daemon avg **0,57 ms** (p95 0,68), latencia MCP→GUI avg **0,80 ms** (p95 0,91), request→modelo de nota avg **0,91 ms** (p95 1,08), tasa de actualizacion visual de 100 cambios **1.586 updates/s** (63,0 ms), 0 resets/refrescos completos durante ediciones, reconnect **5,84 ms**, resync snapshot **7,93 ms**, idle Studio **0 % CPU / 34,1 MB** working set.

### 6.4 Estabilidad y limites

- Sin bloqueo del hilo GUI/audio en la capa de presentacion: eventos procesados en hilo GUI con coalescing O(1) por evento y highlights/modelos acotados; temporizador de expiracion coarse de 250 ms solo activo si hay highlights o pausa por interaccion.
- Sin `modelReset` por ediciones normales en modelos de proyecto (se conserva comportamiento 2B.2); `MidiPreviewItem` repinta con `revisionChanged` del `MidiNoteModel`.
- Limites honestos: snapshot de una pista >6 MiB (`FRAME_TOO_LARGE`) heredado; journal 4096 en memoria; idempotencia TTL 300 s/LRU; `dawai.piano` sin CC64/articulaciones/tempo map/piano sampleado; sin control/aprobaciones de agentes (2B.9); `Pending` highlight no se crea porque no hay estado pending por entidad en el protocolo; la shell QML no es UI final de Fase 3.

---

## 7. Decisiones y arquitectura

1. **Presentacion pura:** `AgentActivityController` no tiene acceso a `Dispatcher`/daemon; solo lee eventos/modelos y selecciona pista/clip via `ProjectController` cuando aplica navegacion. No ejecuta comandos ni simula widgets.
2. **Orden estricto modelos→presentacion:** ChangeSet se procesa en `changeSetAppliedEvent`; evitar abrir/colorear entidades antes de existir en modelos.
3. **Navegacion semantica sin spam:** solo se emite cuando cambia editor o seleccion/contexto; misma pestana+seleccion no repite solicitud ni anima. `navigationSuppressed` con razones auditables.
4. **Agrupacion determinista sin retraso:** batch = transaccion; coalescing solo con la cola por actor/kind/operacion/entidad y ventana deslizante configurable; orden autoritativo intacto.
5. **Seguridad/privacidad:** etiquetas saneadas/acotadas, sin HTML ni ejecucion; sin tokens en eventos/UI; sin rutas sensibles en actividad; `confirm=false`/permisos del servidor intactos; jugadas destructivas siguen en 2B.9.
6. **Model-agnostic:** ningun campo requerido de proveedor/LLM; no se infiere IA; OpenCode probado como cliente real puntual con evidencia, sin dependencia.
7. **Preferencias visuales en `WorkspaceState`:** claves `follow/*`; no cambia v7 ni escribe en daemon.
8. **Cambios de nucleo minimos y aditivos:** `clients.v1`/`session.clients` y `details.simulate`; correccion de etiqueta de stream; fix `--session` solo en arranque de Studio.

---

## 8. Archivos principales nuevos/modificados

- **Nuevos:** `src/ui/app/AgentActivityController.{hpp,cpp}`, `src/ui/app/SemanticNavigation.{hpp,cpp}`, `src/ui/models/AgentActivityModels.{hpp,cpp}`, `src/ui/items/MidiPreviewItem.{hpp,cpp}`, `src/ui/qml/FollowValidationSurface.qml`, `tests/qt/tst_live_follow.cpp`, `tests/qt/tst_live_follow_ui.cpp`, `tests/qt/bench_live_follow.cpp`, `tests/python/test_live_follow_core.py`, `tests/python/test_live_follow_studio.py`, `scripts/phase2b3_{live_follow_demo,bench,validate,opencode_check}.py`, docs nuevos (`AGENT_LIVE_FOLLOW_ARCHITECTURE.md`, `SEMANTIC_NAVIGATION_CONTRACT.md`, `AGENT_ACTIVITY_MODEL.md`, `ARRANGEMENT_FEATURE_SPECIFICATION.md`, `LEARNING_GUIDE_PHASE_2B3.md`, `PHASE_2B3_REPORT.md`).
- **Modificados:** `src/core/session/{SessionTypes,SessionManager,ProjectSession}.{hpp,cpp}`, `src/daemon/main.cpp`, `src/client/CoreClient.{hpp,cpp}`, `sdk/python/dawai.py`, `src/ui/bridge/{CommandTransport,IpcTransport,DispatcherClient}.{hpp,cpp}`, `src/ui/app/{AppController,ProjectController}.{hpp,cpp}`, `src/ui/models/{TrackListModel,MidiNoteModel}.{hpp,cpp}`, `src/ui/main.cpp`, `src/ui/qml/Main.qml`, `CMakeLists.txt`, docs actualizados de la seccion 0 y `docs/qt6-migration/phase2b2/`.
- **Evidencia nueva:** `docs/qt6-migration/phase2b3/` (11 PNG, `demo_live_follow.json/.log`, `core-tests-*.json`, `perf_*.json`, `opencode_e2e.json/.log`, `phase2b2_screenshot_fix.log`, `logs/`); capturas 2B.2 regeneradas en `docs/qt6-migration/phase2b2/`.

---

## 9. Capacidades pendientes registradas (no implementadas en 2B.3)

- **Objetivo futuro pianista de 3 minutos (NO implementado aqui):** CC64/sustain y half-pedal, articulaciones/keyswitches, tempo variable/tempo map y time signatures, performance expresiva (microtiming/dinamica por voz/pedal/fraseo), recursos de piano realistas (sampler multinivel con licencias compatibles o sintesis fisica; nunca assets propietarios), dinamica y fraseo a 3 minutos, evaluacion iterativa (metricas por pasaje/antes-despues/clipping real) y exportacion final sin clipping con true-peak/limitador explicito y verificacion. Registrado en `ARRANGEMENT_FEATURE_SPECIFICATION.md` (seccion 5), `AI_PRODUCER_UX.md` y este informe; no se simula ni implementa en 2B.3.
- **Roadmap Arrangement:** toda la seccion 2 de `ARRANGEMENT_FEATURE_SPECIFICATION.md` es especificacion preliminar; ninguna operacion de edicion de Arrangement se implemento en 2B.3. Cualquier fase futura requiere comandos equivalentes MCP/API/CLI/SDK.
- **Control compartido de agentes:** 2B.9/Fase 3 (Manual/Copilot/Autopilot, aprobaciones, Take Control/Resume, stop/cancelar agente, undo/replay atribuido, historial/auditoria permanente, proveedor LLM/modelo) sigue pendiente; 2B.3 solo muestra y pausa la vista, nunca controla al agente.

---

## 10. Solicitud de aprobacion

Se solicita revision y aprobacion de la Fase 2B.3 (`Live Agent Follow`) antes de iniciar cualquier trabajo de 2B.4-2B.8 (grafos/DSP modular), 2B.9/2B.10 (aprobaciones/control compartido/validacion final) o Fase 3. No se ha iniciado ninguna de esas fases. El commit independiente de esta fase en `feature/qt6-migration` y su hash se indican en la entrega final; la base sigue siendo `9624806`.
