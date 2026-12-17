# PHASE_2B2_REPORT - Shared Session Integration (Fase 2B.2)

- **Fecha:** 2026-12-17
- **Rama:** `feature/qt6-migration`
- **Base:** Fase 2B.1 aprobada, commit `ae68003`
- **Estado:** Fase 2B.2 **ejecutada, pendiente de revision/aprobacion explicita del usuario**. No se inicia 2B.3 (Live Follow), 2B.4-2B.8 (grafos/DSP modular), 2B.9 (aprobaciones/control compartido) ni Fase 3.
- **Formato de proyecto:** **v7** sin cambios; no se anadio v8 ni dependencias externas nuevas (solo Qt 6 ya aprobado y libs Windows existentes).
- **Documentacion nueva:** `SESSION_AND_EVENT_MODEL.md`, `COMMAND_TRANSPORT_ARCHITECTURE.md`, `CLIENT_INTEGRATION_GUIDE.md`, `MCP_SHARED_SESSION_GUIDE.md`, `LEARNING_GUIDE_PHASE_2B2.md`, este informe.
- **Documentacion actualizada:** `IPC_PROTOCOL.md`, `SHARED_CORE_ARCHITECTURE.md`, `COMMUNICATION_DIAGRAM.md`, `MIGRATION_PLAN.md`, `SECURITY_CHANGES_2B1.md`.
- **Evidencia:** `docs/qt6-migration/phase2b2/` (logs, JSON de rendimiento, capturas reales de `dawai-studio.exe` y logs de demo musical/pruebas).

---

## 1. Resumen ejecutivo

`dawai-core` es ahora la **unica sesion autoritativa** compartida por DAWAI Studio (Qt), `daw.exe mcp --connect`, `daw.exe serve --connect`, `dawai-client` y el SDK Python. Los clientes conectados **no crean `Dispatcher`/`Project`/motor de audio local**; el modo standalone in-process existente se conserva explicito y compatible.

Se implemento:

1. **ChangeSets derivados del estado** (`Project` antes/despues en el hilo de control), con actor/cliente/opId/comando/revision previa y nueva, cambios tipados por entidad y topics, batches atomicos como un unico ChangeSet (`batchStart/batchEnd`), y sin ChangeSet en `simulate`, fallos o replays idempotentes.
2. **Event journal con suscripciones push** en named pipe dedicado (`SessionEventStream` + pump por suscripcion en el daemon), orden/dedupe/gap, eviccion -> `RESYNC_REQUIRED` (nunca historia incompleta como completa), backpressure sin bloquear al hilo de control.
3. **Snapshots coherentes y paginados** (`session.snapshot`, ~6 MiB/pagina dentro del limite de 8 MiB) con `revision` + `eventSeq` y reintento ante cambio entre paginas.
4. **Identidad logica reanudable** con `resumeToken` emitido por el servidor y ligado a credencial/perfil; `connectionId`, `clientId`, `actor` y `sessionId` separados; reconexion segura sin reenviar mutaciones inciertas.
5. **Seguridad reforzada**: `session.list` solo por tokens de sesion; `daemon.shutdown` con sesiones exige owner unico limpio sin dirty/jobs/reproduccion; `confirm=false` y aprobaciones destructivas siguen reservadas a 2B.9; sin fugas de tokens en logs/eventos/telemetria.
6. **Qt `CommandTransport`** (`InProcessTransport` / `IpcTransport`), `IpcWorker` en `QThread` con `CoreClient` + `SessionEventStream`, timeouts con `abortTransport`, estados de conexion distintos, auto-arranque sin duplicar daemon, cierre de Studio sin apagar daemon ni cerrar sesion.
7. **Modelos Qt incrementales** (`TrackListModel`, `ClipListModel`/`ClipFilterModel`, `MidiNoteModel`, `ProjectController`, `TransportController`, `MeterBridge`, `AppController`) con `dataChanged`/`rowsInserted`/`rowsRemoved`, sin `modelReset` en ediciones normales, preservando seleccion/espacio de trabajo y sin auto-cambiar editor activo.
8. **MCP conectado** (`ConnectedMcpServer`), **`daw serve --connect`**, **CLI ampliada** (`session-info`, `snapshot`, `telemetry`, `list-sessions`, `detach`, `resume-token-file`), y **SDK Python** (`SharedSessionClient`, `SessionEventStream`, `runner.py` conectado).
9. **Demos y evidencia real**: demo automatizada de 22 pasos con Studio (capa Qt real) + daemon + MCP proceso real + SDK Python proceso real + WASAPI real + guardado/render/persistencia; demo con proceso real `dawai-studio.exe` y capturas; prueba musical preliminar con `dawai.piano`; benchmarks de rendimiento.
10. **Correcciones de rendimiento detectadas por el stress**: historial undo con copia O(historial) por mutacion y arboles JSON retenidos (~2.9 GiB en reposo con 20k notas) -> historial como JSON serializado (muestra ~362 MiB) y sin copiar pilas undo/redo en cada mutacion; render Float32 conserva headroom >1.0 (solo PCM recorta) sin normalizacion automatica.

---

## 2. Que se implemento (por area)

### 2.1 Nucleo de sesion y eventos

- `src/core/session/ChangeSet.{hpp,cpp}`: `diffProjects`, `projectResetDiff`, `buildChangeSetJson`; cambios de proyecto, pistas, clips MIDI/audio, notas (created/updated/deleted con `fields`), instrumento, efectos, automation/markers/regions/groups; limite `maxNoteChanges=4096` -> `notesTruncated` + `requiresRefresh`; tope de 8192 cambios -> `requiresRefresh`.
- `ProjectSession`: snapshot como tarea en hilo de control, telemetria JSON sin eventos, topics de comando, eventos `session`/`permission`, `waitEvents`/`hasEventGapSince`, `appendSessionEvent`; idempotencia con replay como evento `command` sin ChangeSet.
- `EventJournal`: `waitSince` con condition variable, `hasGapSince`, `firstAvailableSeq`, sellado de `changeSet.eventSeq`/`timestampMs`.
- `SessionManager`: `resumeToken` por cliente logico ligado a `boundToken`+perfil; conteo de conexiones activas por `clientId`; `listAuthorizedSessions(tokens)`; `canShutdown(sessionId, clientId, isOwner, ...)`.
- `Commands`: `allCommandSpecs`, `findCommandSpec`, `commandIsMutating` (batch recursivo); optimizacion de historial undo/redo (JSON serializado, no copiar pilas en cada mutacion salvo comandos de historial/load/create); `Wav.cpp` Float32 sin clamp (PCM conserva clamp).
- `src/daemon/main.cpp` (version `0.2.0-2b2`, C++20 sin Qt): capabilities v1 ampliadas (`changesets.v1`, `subscriptions.v1`, `snapshot.v1`, `resume.v1`, `session.list.v1`, `telemetry.v1`); `session.list`, `session.detach`, `session.snapshot`, `telemetry.get`, `events.subscribe/unsubscribe` con pump y deteccion de gap/cierre; `daemon.shutdown` autorizado; `waitReadable` para concurrencia lectura/push en handles sincronos.
- `src/ipc` (`Transport.hpp`, `NamedPipeTransport_Win32`): `waitReadable` con `PeekNamedPipe`; `writeFrame` sin `FlushFileBuffers` (evita bloqueo hasta lectura del peer); `close()` sin `DisconnectNamedPipe` (permite drenar respuestas finales); sigue named pipes locales con ACL usuario+SYSTEM y `PIPE_REJECT_REMOTE_CLIENTS`, sin red.
- `src/client/CoreClient`: `resumeToken`, `connectionId`, `capabilities`, `sessionInfo`, `telemetryGet`, `snapshotPage`, `fetchSnapshot` paginado con verificacion de revision/eventSeq, `listSessions`, `detachSession`, `abortTransport` seguro; `SessionEventStream` (hilo lector, callbacks, deteccion de capabilities/gap).

### 2.2 GUI Qt

- `BridgeTypes.{hpp,cpp}`: `ConnectionState` + labels, `RequestOptions` con `expectedRevision`/`opId`, `BridgeReply` con revision/eventSeq/idempotentReplay/detalle.
- `CommandTransport.hpp`, `InProcessTransport.{hpp,cpp}` (ControlWorker standalone), `IpcTransport.{hpp,cpp}` (IpcWorker+QThread, CoreClient, SessionEventStream, telemetria, reconexion, auto-arranque, timeout/abort).
- `DispatcherClient` refactorizado sobre `CommandTransport`; API historica intacta + propiedades conectadas y senales de snapshot/ChangeSet/resync/authorizedSessions/actionFinished; cola/coalescencia/cancelacion preservadas.
- `AppController`: `connectToDaemon`, `startConnected`, `reconnectDaemon`, `closeRemoteSession`, `shutdownRemoteDaemon`, `requestResync`, `queryAuthorizedSessions`, `authorizeDirectory`; toasts por estado/error (`AUTH_FAILED`, `DAEMON_UNAVAILABLE`, `PROTOCOL_VERSION_UNSUPPORTED`, `SESSION_CLOSED`, `STALE_REVISION`, `CONFIRMATION_REQUIRED` con aviso 2B.9, `OUTCOME_UNKNOWN`), sin duplicar toasts de conflicto.
- `ProjectController`: `applySnapshotBytes`, `applyChangeSetBytes` incremental con dedupe por `seq`, `requiresRefresh`/reset -> resync, `expectedRevision` en operaciones interactivas, `renameTrack`, `conflictDetected`; revalidacion de seleccion sin auto-switch.
- Modelos: `TrackListModel::removeById`, `ClipListModel::{upsertFromClipChangeJson,removeById,updateNoteCount}`, `ClipFilterModel` invalida en `dataChanged`, `MidiNoteModel::applyNoteChange`.
- `src/ui/main.cpp`: flags `--connect`, `--daemon-pipe`, `--daemon-token-file`, `--session`, `--session-token-file`, `--resume-token-file`, `--create-session`, `--session-name`, `--auto-start-daemon`, `--label`, `--profile`, `--screenshot-delay`; `--connect --create-session` crea sesion con audio opcional.
- `src/ui/qml/Main.qml`: estado de conexion/modo/sesion/perfil/actor/revision/eventSeq en top bar/panel y botones `Reconectar`, `Resincronizar`, `Cerrar sesion` (shell de validacion, no UI definitiva).

### 2.3 MCP / API / CLI / SDK

- `src/client/ConnectedMcpServer.{hpp,cpp}`: MCP stdio como fachada de `CoreClient` sin `Project`/`Dispatcher` local; mismas herramientas/esquemas (`allCommandSpecs` + `specToInputSchema`) + meta `session.status`, `session.snapshot`, `session.events`; `_simulate`/`_expectedRevision`/`_opId` en params de `tools/call`; errores estructurados; notificaciones `notifications/message` de eventos/ChangeSets y aviso de resync; stdout solo JSON-RPC.
- `src/main.cpp`: `daw mcp --connect ...` y `daw mcp --standalone`; `daw serve --connect` / `--connect-create` con comandos meta (`session.status/info/snapshot/events`, `events.poll`, `telemetry.get`) y errores `TRANSPORT_ERROR`/`OUTCOME_UNKNOWN`; reattach seguro para la siguiente peticion, nunca reenvio de la fallida; standalone preservado.
- `src/client/main.cpp`: `--resume-token-file`, `--profile`, `dawai-client` con `session-info`, `snapshot`, `telemetry`, `list-sessions`, `detach`, replays/expectedRevision/opId/simulate; tokens a fichero.
- `sdk/python/dawai.py`: `DawError` extendido; `DawClient` standalone conservado; `SharedSessionClient` (hello/attach/create/resume, call/request/call_batch con expectedRevision/opId/simulate, snapshot paginado, telemetry/session_info/events poll, grants/issue_token/list_sessions, reconnect con verificacion de identidad, disconnect/close seguro sin cerrar sesion, close_session/detach) + `SessionEventStream` con lector por polling `PeekNamedPipe` no bloqueante; `runner.py` con modo conectado.

---

## 3. Decisiones y cambios relevantes

| Decision | Motivo |
|---|---|
| Protocolo sigue **v1** con capabilities aditivas | Compatibilidad con clientes 2B.1; sin romper sobre ni framing; cliente 2B.2 exige `changesets.v1/subscriptions.v1/snapshot.v1` |
| Suscripcion push en **named pipe dedicado** | Aisla consumidores lentos/backpressure del RPC secuencial; el pump no bloquea al hilo de control; justificado en `SESSION_AND_EVENT_MODEL.md` |
| `resumeToken` emitido por servidor y ligado a token/perfil | Impide elegir `clientId`/suplantar; permite reanudar identidad logica y replay idempotente tras reconexion |
| `daemon.shutdown` con sesiones exige owner unico limpio | Evita que un token de daemon o un cliente corte trabajo de otros; RPC+stream del mismo cliente logico cuentan como uno |
| Snapshot por paginas ~6 MiB | Respeta frame max 8 MiB y evita respuestas gigantes; coherencia revision+eventSeq comprobada entre paginas |
| Stream cursor separado del `eventSeq` de respuestas RPC | Corrige bug real: una respuesta podia avanzar el cursor y descartar el ChangeSet de la propia mutacion |
| Historial undo como JSON serializado + no copiar pilas | Hallazgo del stress 20k notas: copias O(historial) y arboles JSON retenidos causaban ~2.9 GiB y ~900 ms/edicion; ahora ~362 MiB idle y ~30 ms/edicion en stress |
| `Wav.cpp` Float32 conserva headroom >1.0; PCM clampa | Distingue clipping real de mezcla float; sin normalizacion automatica (normalize sigue opt-in) |
| `waitReadable` + sin `FlushFileBuffers`/`DisconnectNamedPipe` | Los handles sincronos de Windows serializan ReadFile/WriteFile; sin esto el pump push no podia escribir eventos mientras el handler leia; y cerrar con `DisconnectNamedPipe` descartaba respuestas finales |
| MCP/API conectados ignoran `permissions/actor/confirm` | Perfil y actor derivados del token de sesion; no elevacion desde payload |
| OpenCode | Se documenta config MCP local reproducible; **no** se ejecuto OpenCode end-to-end en este entorno (solo proceso `daw.exe mcp --connect` con JSON-RPC real) |

---

## 4. Pruebas y validacion

### 4.1 Suites nuevas y previas (Release)

| Prueba | Resultado | Evidencia |
|---|---|---|
| Suite nucleo `daw_tests` (core-release) | **516 ok / 0 fallos / 37/37 suites** | `phase2b2/logs/core-tests-core-release.txt`, `core-tests-core-release.json` |
| Suite nucleo `daw_tests` (qt-release) | **516 ok / 0 fallos / 37/37 suites** | `phase2b2/logs/core-tests-qt-release.txt`, `.json` |
| `tst_daemon` Release | **251 ok / 0 fallos** (base 2B.1 preservada) | `phase2b2/logs/tst_daemon-core-release.txt`, `tst_daemon-qt-release.txt` |
| `tst_sync` Release (journal, ChangeSet, batch, simulate, fallo, replay, conflicto, snapshot paginado, daemon real, stream push, resume, session.list, shutdown, gap/eviccion, slow subscriber) | **145 ok / 0 fallos** | `phase2b2/logs/tst_sync-core-release.txt`, `tst_sync-qt-release.txt` |
| `tests/python/test_shared_session.py` (SDK + CLI + `daw serve --connect` + MCP proceso real) | **34 ok / 0 fallos** | `phase2b2/logs/tst-python-sdk-core-release.txt`, `-qt-release.txt` |
| `tst_shared_session` (Qt real): modelos incrementales/conflictos/cierre-resume, estados de conexion/auto-arranque/version incompatible, MCP+serve procesos, demo 22 pasos con WASAPI real/persistencia/render | **PASS** (4 tests + init/cleanup; 3691 ms en CTest / 3742 ms directo) | `phase2b2/logs/tst_shared_session-release.txt` (detalle demo) y `phase2b2/logs/ctest-release.txt` |
| CTest core-release (4 tests: daw_tests, tst_daemon, tst_sync, tst_python_sdk) | **4/4 passed** (18.3 s) | `phase2b2/logs/ctest-core-release.txt` |
| CTest qt-release (12 tests) | **12/12 passed** (32.3 s) | `phase2b2/logs/ctest-release.txt` |
| Smoke `dawai-studio --smoke-test` | OK | `phase2b2/logs/dawai-studio-smoke.txt` |
| GUI Win32 `daw-gui.exe` | Ventana visible + WM_CLOSE limpio, exit 0 | `phase2b2/logs/gui-win32-smoke.txt` |
| Render standalone `daw render phase2_demo.daw.json` | exit 0, stats reales | `phase2b2/logs/daw-render-standalone.txt` |
| No Qt en core-only | `DAWAI_BUILD_QT_UI=OFF`, sin `Qt6_DIR` en cache, sin `dawai-studio.exe`; build core ok | `phase2b2/logs/configure-core-release.txt`, `build-core-release.txt` |
| Debug (builds + CTest core-debug/qt-debug) | **Builds OK; CTest core-debug 4/4 passed (52.06 s), CTest qt-debug 12/12 passed (131.27 s)**; `tst_sync` Debug direct 145 ok | `phase2b2/logs/build-*-debug.txt`, `ctest-core-debug.txt`, `ctest-debug.txt` |

Cobertura especifica de requisitos en `tst_sync` y `tst_shared_session`:

- ChangeSets derivados del estado (no de params), previous/new revision, actor/clientId/opId/command, topics; batch un unico ChangeSet/revision con flags; simulate/fallo/replay sin duplicacion visual; conflicto `expectedRevision` sin sobrescritura.
- EventJournal orden/dedupe/gap; stream push con `SessionEventStream`; `events.poll` sin duplicar; eviccion -> `event.gap`/`resyncRequired`, suscriptor lento no bloquea peticiones del control thread.
- Resume de identidad: `resumed=true`, mismo `clientId`/`actor`, `connectionId` distinto; replay idempotente tras desconexion; impugnacion de identidad (resume de editor con token owner, resume inventado, `clientId` elegido por cliente rechazado).
- Permisos: editor/restricted no mutan lo prohibido; destructivos `CONFIRMATION_REQUIRED`; `session.list` autorizado sin filtrar otras sesiones/tokens; `daemon.shutdown` `PERMISSION_DENIED`/`SESSION_BUSY`/permitido limpio; sin tokens en eventos/telemetria/logs.
- GUI: `modelReset=0` y `rowsInserted`/`dataChanged` en altas/ediciones externas; seleccion/editor activo preservados (no auto-switch); batch -> un ChangeSet; conflictos/approvals con toasts entendibles; cerrar Studio no apaga daemon ni pierde cambios; reabrir con resume reconstruye y conserva identidad; resync/reconexion; estados `daemon_unavailable`, `auth_error`, `version_incompatible`, `session_closed`, `reconnecting`/`connected`; auto-arranque y rechazo de daemon duplicado (`FIRST_PIPE_INSTANCE`).
- MCP/API/SDK/CLI conectados con procesos reales; stdout MCP solo JSON-RPC; sin `Project` local en conectado; snapshot/eventos/errores estructurados; SDK reconnect no cierra sesion.
- Demo 22 pasos: sesion vacia -> MCP proceso real crea pista/clip/notas -> Studio Qt actualiza incrementalmente -> GUI renombra -> MCP lo ve -> SDK Python edita nota/params/lote -> converge -> reproduccion WASAPI real (`Altavoces (Artur)`, sr 48000, ch 2, peak 0.2716) + edicion durante playback -> cerrar Studio -> MCP sigue editando -> reabrir Studio con resume -> persistencia -> guardar + render WAV -> cierre ordenado (`phase2b2/logs/ctest-release.txt`).
- Demo con proceso real `dawai-studio.exe` (`phase2b2/logs/studio-live-demo.log`, capturas `studio_live_mcp_updates.png`, `studio_reopen_persisted.png`): Studio real crea sesion, MCP crea pista/clip/notas mientras esta abierto (captura muestra pista "Piano Creado por MCP" y `1M` clip, estado Conectado r4), tras cerrar Studio MCP sigue editando (revision 6), se relanza Studio real y captura de nuevo, sesion viva y cierre ordenado.

### 4.2 Prueba musical preliminar `dawai.piano`

Evidencia: `phase2b2/musical_piano_test.log` (script `scripts/phase2b2_musical_test.py`).

- MCP proceso real: pista MIDI, `instrument.set_native dawai.piano preset Grand`, `instrument.set_params brightness=0.72 decayScale=1.25`, clip, 49 notas con velocidades variables en un lote atomico, tempo 92.
- Reproduccion WASAPI real: `audioReady=True`, `playing=True`, dispositivo `Altavoces (Artur)`, 48000 Hz, 2 ch, `outputPeak=0.689399`.
- Edicion multi-cliente durante reproduccion (SDK editor): cambios de velocity/length, params `brightness=0.84 decayScale=1.4`, lote con 2 notas; revision 10, `playing=True`, peak 0.540.
- Export WAV: PCM16 `frames=500870` (10.43 s), stats float peak `1.787744`, RMS `0.2331`; muestras PCM16 recortadas `3672/1001740 (0.367%)`. Float32: `float_file_peak=1.787744` (>1.0 conservado, sin normalizar).
- Persistencia: `project.save` -> `prelude_piano.daw.json` (5770 bytes, 51 notas, `dawai.piano`); render desde fichero guardado en proceso nuevo (`daw.exe render`) rc=0, mismos frames y peak.

**Matriz honesta de capacidades (sin simular):**

| Capacidad | Estado real 2B.2 |
|---|---|
| `dawai.piano` | Nativo modelado (`NS_PIANO`), presets `Grand`/`Mellow`, params `gainDb`, `brightness`, `decayScale`, `cutoffHz`; no es piano sampleado multicapa/multimicro |
| Velocidades / dinamica | Si: velocity por nota 1..127, `midi.scale_velocity`, params de instrumento; parcial (sin aftertouch/modwheel/CC ni curvas de expresion) |
| Humanizacion | Si: `midi.humanize`, `midi.groove_humanize` (offsets deterministas de timing/velocity) |
| Variacion de tempo | Solo `transport.set_tempo` estatico; **no** tempo map/automatizacion de tempo |
| Sustain pedal / CC64 | **No soportado** (no hay comandos CC ni campo pedal) |
| Articulaciones / keyswitches | **No soportado** |
| Piano realista con resonancia | Parcial/limitado; resonancia simpatica/pedal y bibliotecas sampleadas son requerimientos futuros |

Requerimientos futuros registrados: CC64/sustain y pedal, articulaciones/keyswitches, tempo map, dinamica continua (CC/aftertouch), piano muestreado realista con resonancia.

---

## 5. Rendimiento y analisis de render

Evidencia: `phase2b2/perf_results.json` (daemon/SDK, `scripts/phase2b2_bench.py`), `phase2b2/perf_studio.json` (`bench_studio_shared`), `phase2b2/perf_render_block.json` (`bench_2b2`), logs en `phase2b2/logs/`.

### 5.1 Medidas principales

| Metrica | Resultado | Contexto |
|---|---|---|
| IPC Studio <-> daemon | avg **0.53 ms**, p50 0.50, p95 0.73 | `system.info`, 200 muestras, Release |
| MCP -> GUI (proceso MCP real) | avg **1.05 ms**, p50 0.89, p95 1.75 | 25 renombrados `track.update` -> modelo `TrackListModel` |
| Edicion de nota individual -> modelo Qt | avg **1.89 ms**, p95 3.05 | `midi.update_note` + ChangeSet push |
| ChangeSet de edicion de nota | **767 bytes** avg 766.5 | 1 cambio `notes.updated` (sin proyecto completo) |
| Actualizacion visual | **100 cambios en 46.7 ms (~2142 updates/s)** | batch de 100 notas -> 100 `dataChanged` |
| `modelReset` en ediciones normales | **0** | tracks/clips/notes; solo resync/snapshot los provoca |
| Refrescos completos durante ediciones | **0** | `refreshCount` sin cambios |
| Reconnect (snapshot + stream reabierto) | **5.05 ms** | mismo `clientId`, resumed |
| Resync snapshot explicito | **1.99 ms** | proyecto de prueba GUI (100 notas) |
| Studio idle | **0 % CPU / 33.3 MB** (working set) | 2 s idle, sin audio; en otra corrida 0.78% |
| Stress 50 pistas / 300 clips / 20,000 notas | tracks 16 ms, clips 50 ms, 20,000 notas en 200 lotes: **5.9 s** (avg 29.5 ms/lote, p95 50 ms) | SDK/daemon Release |
| Snapshot completo stress | **86.4 ms**, **2,086,708 bytes** (2.1 MB) | 50/300/20k, revision 206 |
| Edicion single-note en stress 20k | avg **31.6 ms**, p50 31.1, p95 36.5; push avg 35.8 ms | incluye snapshot undo/diff/publicacion en proyecto 20k |
| Batch 200 updates distintas | **71.6 ms**, revision +1, ChangeSet 43,582 bytes | una transaccion/ChangeSet |
| Edicion durante playback real | avg **30.0 ms**, p95 30.9; `playing=true`, peak 4.45 | WASAPI `Altavoces (Artur)`, sesion 50/300/20k |
| Reconnect stress / resync snapshot | **0.49 ms** / **86.4 ms** (2.37 MB resultado JSON) | SDK sobre sesion stress |
| Daemon idle tras stress | **361.8 MiB** working set, **0 % CPU** | 2 s idle; antes de optimizar historial eran ~2.9 GiB |
| `BlockRenderer::init` (50/300/20k, piano) | **1.03 ms** | reconstruccion de snapshot de audio por edicion |
| Render 100 bloques x 4096 frames (20k) | **1030 ms** (~8.9x tiempo real para 8.53 s de audio) | pista densa, 50 pistas piano |
| Render fixture `phase2_demo.daw.json` | **14.7 ms**, 180,000 frames | 48 kHz stereo |

### 5.2 Revision del pico >1.0 del render 2B.1

`bench_2b2` sobre `tests/fixtures/phase2_demo.daw.json`:

- Mezcla float (stats del renderer): **peak 1.4721776**, RMS 0.3062 (headroom > 0 dBFS).
- Salida PCM16 (`normalize:false`): **1074 / 360000 muestras recortadas (0.298%)** a +/-1.0; el clipping es real en PCM16.
- Salida Float32: tras la correccion 2B.2 (Float32 ya no clampa en `writeWav`), el fichero conserva **peak 1.4721776** y 1074 muestras >1.0; no se normaliza automaticamente.
- `normalize` sigue siendo una opcion explicita (`normalize:true` -> 0.999); no se aplica normalizacion automatica. La causa del pico >1.0 es la suma de mezcla (pistas/bus/master sin limitador); no es un bug de cuantizacion. Se documenta como riesgo/decision musical (posible limitador/mastering futuro; fuera de 2B.2).

---

## 6. Archivos principales modificados/nuevos

- Nucleo/sesion: `src/core/session/{ChangeSet,SessionTypes,EventJournal,ProjectSession,SessionManager}.{hpp,cpp}`, `src/core/{Commands,Wav}.{hpp,cpp}`, `src/ipc/{Transport.hpp,NamedPipeTransport_Win32.{hpp,cpp}}`.
- Daemon/cliente: `src/daemon/main.cpp`, `src/client/{CoreClient,SessionEventStream,ConnectedMcpServer}.{hpp,cpp}`, `src/client/main.cpp`, `src/main.cpp`.
- GUI: `src/ui/bridge/{BridgeTypes,CommandTransport,InProcessTransport,IpcTransport,DispatcherClient}.{hpp,cpp}`, `src/ui/app/{ProjectController,AppController}.{hpp,cpp}`, `src/ui/models/{TrackListModel,ClipListModel,MidiNoteModel}.{hpp,cpp}`, `src/ui/main.cpp`, `src/ui/qml/Main.qml`.
- SDK: `sdk/python/dawai.py`, `sdk/python/runner.py`.
- Tests/scripts: `tests/tst_sync.cpp`, `tests/qt/tst_shared_session.cpp`, `tests/python/test_shared_session.py`, `tests/bench_2b2.cpp`, `tests/qt/bench_shared_session.cpp`, `scripts/phase2b2_{bench,musical_test,studio_process_demo,validate}.py`; `CMakeLists.txt`, `scripts/run_tests.py`/CI actualizados (`tst_sync`/`tst_python_sdk` en CI core-only; CTest Qt incluye `tst_shared_session` automaticamente). GitHub Actions no se ejecuto desde este entorno.

---

## 7. Limitaciones, riesgos y decisiones abiertas

1. **Aprobaciones destructivas**: siguen bloqueadas en clientes remotos (`CONFIRMATION_REQUIRED`) hasta 2B.9; la UI muestra aviso claro. No es un olvido.
2. **Idempotencia**: cache en memoria con TTL 300 s/LRU; no hay exactly-once tras reinicio del daemon ni tras caducidad; `resumeToken`/tokens de sesion no persisten si el daemon muere. Los clientes no reintentan mutaciones inciertas.
3. **Snapshot de una pista >6 MiB**: `FRAME_TOO_LARGE`; futura segmentacion por clips/notas/on-demand si aparece el caso. El frame max sigue 8 MiB.
4. **Rendimiento en proyectos muy grandes**: una edicion individual en 20k notas cuesta ~30 ms porque el historial undo guarda snapshot completo antes de mutar y `diffProjects` recorre el proyecto; la memoria idle del stress con 100 undo es ~362 MiB. Optimizaciones futuras (undo incremental/por entidad, diff incremental por comando) quedan para 2B.3+ sin cambiar el contrato.
5. **Telemetria GUI**: polling configurable (33 ms por defecto) por conexion RPC; idle medido 0-0.8% CPU; podria migrarse a push de telemetria si se requiere.
6. **QML**: la shell de validacion no es la UI de producto (Fase 3); no implementa Live Follow (2B.3), piano roll completo, mezclador completo ni editores de plugins conectados (editores nativos siguen no disponibles en daemon headless hasta 2B.6/2B.10).
7. **Musica**: `dawai.piano` es sintetizador nativo modelado; sin CC64/sustain, articulaciones, tempo map ni piano sampleado realista (documentado como requerimientos futuros).
8. **MCP/OpenCode**: `daw mcp --connect` validado con procesos y JSON-RPC reales; no se ejecuto OpenCode completo en este entorno. La config MCP local se documenta en `MCP_SHARED_SESSION_GUIDE.md`.
9. **Seguridad**: ACL/tokens protegen frente a otros usuarios y errores de cliente; no frente a malware del mismo usuario. Sin TCP/red. `confirm=false` y grants siguen siendo la politica hasta 2B.9.
10. **Render >1.0**: mezcla float sin limitador; PCM16 recorta, Float32 conserva headroom; sin normalizacion automatica.
11. **Debug/GitHub Actions**: Debug validado (builds core-debug/qt-debug y CTest 4/4 + 12/12, incluido `tst_sync` Debug que detecto y permitio corregir un `std::find` sobre iteradores de vectores temporales distintos en el test); CI workflow actualizado pero no ejecutado en GitHub Actions.

---

## 8. Solicitud de aprobacion

Se solicita revision y aprobacion de la Fase 2B.2 antes de iniciar la Fase 2B.3 (Live Agent Follow). No se ha iniciado ningun trabajo de 2B.3, grafos 2B.4-2B.8, aprobaciones 2B.9/2B.10 ni Fase 3. No se requiere nueva dependencia externa ni reescritura mayor; los cambios de nucleo fueron aditivos/correctivos y documentados (historial undo, Float32 WAV, transporte `waitReadable`/cierre).


---

## Addendum 2B.3 - Correccion de evidencia de capturas 2B.2

Durante 2B.3 se investigaron dos problemas de evidencia de 2B.2:

1. `studio_reopen_persisted.png` mostraba una sesion cerrada/vacia al reabrir Studio con `--connect --session <sid>`. Causa real: `QGuiApplication` consume opciones con guion simple/estilo X11 y mutaba `argc/argv` antes del parser de `dawai-studio`, de modo que `--session` llegaba vacio al worker IPC (`SESSION_NOT_FOUND` / "faltan sessionId o sessionToken para adjuntar"). Corregido en `src/ui/main.cpp` copiando los argumentos originales antes de construir `QGuiApplication`; cubierto por `tests/python/test_live_follow_studio.py` y por la demo 2B.2 regenerada.
2. `studio_live_mcp_updates.png` no mostraba notas porque la shell 2B.2 no seguia automaticamente el clip/notas creados por MCP. Con Live Follow (2B.3) la shell selecciona y muestra el Piano Roll con las notas reales.

Ambas capturas se regeneraron con `scripts/phase2b2_studio_process_demo.py` el 2026-12-17 (evidencia en `phase2b2/` y log `phase2b3/phase2b2_screenshot_fix.log` / `phase2b3/logs/phase2b2-studio-demo-rerun.txt`). Las capturas 2B.3 de la nueva shell muestran el mismo caso en `phase2b3/live_follow_midi_notes.png` y `phase2b3/reconnect_restored_project.png`.
