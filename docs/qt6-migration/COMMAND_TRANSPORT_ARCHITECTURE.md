# COMMAND_TRANSPORT_ARCHITECTURE - CommandTransport in-process / IPC (Fase 2B.2)

- **Estado:** implementado en Fase 2B.2 (aprobada, commit `9624806`) y ampliado en Fase 2B.3 (2026-12-17, pendiente de aprobacion) para Live Agent Follow. El contrato de transporte 2B.2 se conserva; 2B.3 anade reenvio de eventos completos, presencia/historial y la correccion del parseo de `--session` en Studio.
- **Objetivo:** permitir que `DispatcherClient`, controladores, modelos y QML funcionen igual en modo **standalone** (in-process) o **sesion compartida** (daemon `dawai-core`) sin bloquear el hilo GUI y sin duplicar logica musical.
- **Archivos:** `src/ui/bridge/{BridgeTypes,CommandTransport,InProcessTransport,IpcTransport,DispatcherClient}.{hpp,cpp}`, `src/client/{CoreClient,SessionEventStream}.{hpp,cpp}`, `src/ui/app/ProjectController.{hpp,cpp}`, `src/ui/app/AppController.{hpp,cpp}`, `src/ui/models/*`, `src/ui/qml/Main.qml`, `src/ui/main.cpp`.

---

## 1. Interfaz `CommandTransport`

`src/ui/bridge/CommandTransport.hpp` define un `QObject` abstracto con:

- Propiedades de estado: `isIpc()`, `ready()`, `closing()`, `audioReady()`, `audioError()`, `deviceName()`, `revision()`, `eventSeq()`, `modeName()`.
- Ciclo de vida: `startStandalone(StandaloneTransportOptions)`, `startConnected(DaemonConnectionOptions)`, `stop()`, `reconnect()`, `closeSession()`, `shutdownDaemon()`, `requestResync()`.
- Peticiones: `send(TransportRequest)` (asincrono, nunca bloquea al llamante), `grantDirectory(dir)`, `cancelPending()`.
- Senales: `initialized`, `replyReady(BridgeReply)`, `telemetryUpdated(...)`, `changeSetReceived(eventJson)`, `snapshotReceived(snapshotJson)`, `revisionChanged`, `eventSeqChanged`, `connectionStateChanged(state, detail)`, `resyncRequired(reason)`, `sessionInfoChanged`, `authorizedSessionsReceived`, `actionFinished`; **2B.3:** `eventReceived(eventJson)` (todos los eventos reales, incluidos command/session/permission), `sessionClientsReceived(clientsJson)`, `eventHistoryReceived(historyResultJson)`.
- Metodos virtuales 2B.3: `requestSessionClients()` y `requestEventHistory(limit)` (no-op por defecto en transportes que no los soportan; `IpcTransport` los implementa; standalone sigue sin eventos push).

`TransportRequest` lleva id, comando, params JSON, flags (`confirmedDestructive`, `userConfirmed`, `simulate`, `notifyOnError`), `grantDirectory`, `coalesceKey`, prioridad, `expectedRevision`, `opId` y `CancelToken`. `BridgeReply` lleva resultado/error estructurado (`errorCode`, `errorMessage`, `errorField`, `errorDetailsJson`), `stateVersion`, `revision`, `eventSeq`, `idempotentReplay`, `cancelled`, `notifyOnError`.

## 2. `InProcessTransport` (standalone)

- Conserva la arquitectura Fase 2: crea un `ControlWorker` en un `QThread` dedicado (hilo de control), con `Dispatcher` propio, `WasapiEngine` principal/preview y hooks de transporte; recibe `CommandEvent`/`AllowDirEvent` por `postEvent` priorizado.
- El hilo GUI nunca toca `Dispatcher` ni `WasapiEngine`; recibe respuestas/telemetria por senales encoladas.
- `ControlWorker::initialized`, `replyReady`, `telemetryUpdated` se reenvian al contrato comun; `revision()` refleja `stateVersion` del standalone.
- No emite ChangeSets push (las mutaciones locales en standalone siguen aplicando respuestas dirigidas/refrescos existentes); se mantiene compatibilidad total con `tst_bridge` y `tst_models`.

## 3. `IpcTransport` / `IpcWorker` (sesion compartida)

### 3.1 Hilos y propiedad

```text
Hilo GUI (Qt)
  QML / AppController / ProjectController / models
        |  request() (asincrono, cola/coalescencia/cancelacion)
        v
  DispatcherClient (hilo GUI: ids, callbacks, prioridad, coalescencia)
        |  signals/slots encolados
        v
  IpcTransport (hilo GUI: watchdog de timeout, estado de conexion)
        |  QMetaObject::invokeMethod(QueuedConnection)
        v
Hilo worker IpcWorker (QThread dedicado, event loop Qt)
  - CoreClient (RPC sincrono sobre named pipe principal)
  - SessionEventStream (segundo named pipe, hilo lector propio)
  - QTimer de telemetria (~33 ms configurable)
  - QTimer de reconexion con backoff acotado (250 ms..2 s)
        |
        v
  dawai-core: conexion RPC + conexion de eventos (resumeToken comun)
```

- **El hilo GUI nunca hace I/O de named pipe**: `IpcTransport::send()` solo encola una lambda al worker. Las respuestas, eventos, snapshots, revision y estado cruzan por senales Qt encoladas.
- **Nunca se crea un `Dispatcher`/`Project` local en la GUI conectada**; `startConnected` instancia `IpcTransport`, no `InProcessTransport`.
- **Timeout y cancelacion**: `IpcTransport` mantiene un `QTimer` single-shot por peticion activa (`requestStarted`/`requestFinished` del worker). Al expirar llama `IpcWorker::abortTransportThreadSafe()` -> `CoreClient::abortTransport()` cierra de forma segura (shared_ptr) el named pipe para desbloquear la lectura; el worker devuelve un error estructurado `TIMEOUT` (lectura/simulate) o `OUTCOME_UNKNOWN` (mutacion) y programa reconexion. Nunca se reintenta automaticamente una mutacion incierta.
- **Backpressure**: `DispatcherClient` limita a 256 peticiones pendientes (`QUEUE_FULL`), `IpcTransport` encola al worker; el worker ejecuta secuencialmente sobre `CoreClient` (una peticion RPC a la vez) y la cola del daemon (`ProjectSession::submit`) tiene maximo 256. La coalescencia por `coalesceKey` (refrescos/telemetria) evita acumular trabajo obsoleto; `cancelPending`/`CancelToken` cancelan localmente y descartan callbacks.
- **Respuestas obsoletas**: `DispatcherClient` empareja por `id`; una respuesta de una peticion cancelada/coalescida se ignora. `ProjectController` usa generaciones (`m_refreshGeneration`) y `lastChangeSetEventSeq` para descartar respuestas/eventos viejos.
- **Peticiones antes de `ready`**: `DispatcherClient` las encola en `m_unpostedOrder` y las envia al recibir `initialized` o al volver a `Connected` tras reconexion; las que ya estaban en vuelo cuando cae la conexion reciben `OUTCOME_UNKNOWN`/`TRANSPORT_ERROR` y se eliminan de pendientes.

### 3.2 Conexion, snapshot inicial y stream de eventos

`IpcWorker::connectAndSync()`:

1. Lee tokens de fichero (`daemonTokenFile`, `sessionTokenFile`, `resumeTokenFile`), con valores por defecto `%LOCALAPPDATA%/DAWAI/daemon.token` si no se especifica.
2. Si `autoStartDaemon` y el pipe no responde, lanza `dawai-core.exe --pipe ... --token-file ...` (detecta pipe existente antes para no duplicar daemons; el daemon usa `FILE_FLAG_FIRST_PIPE_INSTANCE` como segunda barrera). Espera token y pipe con timeout.
3. `CoreClient::connect` + `hello`: valida token de daemon y protocolo 1; comprueba **capabilities** `changesets.v1`, `subscriptions.v1`, `snapshot.v1` (si faltan -> `PROTOCOL_VERSION_UNSUPPORTED` -> estado `Version incompatible`).
4. `session.create` (si `createSession`, escribe `sessionTokenFile`/`resumeTokenFile` con permisos privados) o `session.attach` con `resumeToken` si existe; verifica `expectedProfile` si se indico; actualiza `resumeTokenFile`.
5. `fetchSnapshot` paginado y coherente (reintenta si cambia la revision entre paginas); emite `revisionChanged`, `eventSeqChanged`, `snapshotReceived`.
6. `telemetryGet` inicial; arranca `SessionEventStream` desde `lastEventSeq_` (snapshot cursor) suscrito a `["*"]`.
7. Emite `initialized`, `sessionInfoChanged` y estado `Connected`.

`SessionEventStream` abre un **segundo named pipe**, hace `hello`, `session.attach` (con el mismo `resumeToken` del cliente logico) y `events.subscribe`. Un hilo lector bloqueante entrega eventos/gaps al worker via `QMetaObject::invokeMethod` encolado. `IpcWorker::handleStreamEvent` mantiene el cursor **exclusivo del stream** (`lastEventSeq_`): descarta duplicados (`seq <= cursor`), detecta huecos (`seq > cursor+1` -> `resyncRequired` + `doResync`), actualiza revision/eventSeq y emite `changeSetReceived` solo para `type=="changeset"`. Importante: las respuestas RPC (`sendRequest`, telemetria) **no** avanzan `lastEventSeq_`; si lo hicieran, el ChangeSet causado por la propia peticion se descartaria como duplicado (bug detectado y corregido en 2B.2).

`doResync(reason)`: detiene el stream, pide snapshot completo, lo emite, fija cursor/revision y reabre el stream desde el nuevo cursor. `requestResync()` fuerza el mismo camino. `handleStreamGap` en `event.session_closed` pasa a estado `SessionClosed`; en `event.gap` fuerza resync.

### 3.3 Estados de conexion

`ConnectionState` (en `BridgeTypes`): `Standalone`, `Connecting`, `Connected`, `Reconnecting`, `Disconnected`, `SessionClosed`, `DaemonUnavailable`, `AuthError`, `VersionIncompatible`, `Error`. `ConnectionStateKey/Label` se exponen por `DispatcherClient` como propiedades QML (`connectionState`, `connectionStateLabel`, `connectionDetail`) y `AppController` muestra toasts distintos y entiende el detalle. La UI conectada nunca cae automaticamente a standalone: si la sesion se cierra o el daemon desaparece, se muestra el estado correspondiente y se conserva el modo IPC.

### 3.4 Reconexion y cierre

- `reconnect()`: el worker detiene stream, desconecta y repite `connectAndSync` adjuntando con el `resumeToken` guardado; conserva `clientId`/`actor` y vuelve a emitir snapshot/estado `Connected`.
- Perdida de conexion durante una peticion: error `OUTCOME_UNKNOWN` (mutacion) o `TRANSPORT_ERROR` (lectura/simulate), estado `Reconnecting`, backoff y reintento de conexion; las peticiones que aun no se habian enviado se posponen y se envian al reconectar (no se reenvia la fallida).
- `closeSession()`: `session.close` (owner); `SessionClosed`; el daemon elimina la sesion.
- `shutdownDaemon()`: `daemon.shutdown`; el daemon solo lo permite con autorizacion owner y sesion unica limpia (sin otros clientes logicos, dirty, jobs ni reproduccion), o con token de daemon sin sesiones. Tras exito estado `Disconnected`.
- `stop()` de Studio cierra los pipes y el hilo worker (join acotado), **sin** cerrar la sesion ni apagar el daemon; los cambios y la identidad `resumeToken` quedan en el daemon para la siguiente apertura.

### 3.5 Telemetria

`IpcWorker` consulta `telemetry.get` cada `telemetryIntervalMs` (33 ms por defecto) cuando no hay peticion en vuelo; emite `telemetryUpdated` con posicion, playing, tempo, outputPeak, audioReady, sampleRate, channels, deviceName y audioError. En standalone el `ControlWorker` emite la misma senal desde el `WasapiEngine` local. La telemetria no se persiste ni genera eventos/ChangeSets.

## 4. `DispatcherClient` y capa de presentacion

`DispatcherClient` mantiene la API historica de la GUI (request/requestObject/grantDirectory/cancelPending, callbacks en hilo GUI) y anade propiedades conectadas (`revision`, `eventSeq`, `connectionState*`, `sessionId`, `profile`, `actor`, `connectedMode`, contadores de coalescencia/completadas) y senales (`changeSetReceived`, `snapshotReceived`, `resyncRequired`, `authorizedSessionsReceived`, `actionFinished`). `workerThread()` sigue disponible para tests.

`ProjectController` consume (y en 2B.3 emite `changeSetAppliedEvent`/`snapshotAppliedEvent` **despues** de aplicar/revalidar los modelos para que `AgentActivityController` navegue con el estado ya aplicado):

- `snapshotReceived` -> `applySnapshotBytes`: reconstruye modelos (`resetFromProjectJson`), conserva nombres/ids de seleccion via `revalidateSelection`, recarga notas del clip seleccionado.
- `changeSetReceived` -> `applyChangeSetBytes`: deduplica por `seq`, detecta `requiresRefresh`/reset de proyecto y pide resync, y aplica cambios incrementales:
  - pistas: `TrackListModel::upsertFromSummaryJson` (inserta fila con `beginInsertRows` o `dataChanged`), `removeById`.
  - clips: `ClipListModel::upsertFromClipChangeJson`/`removeById` (incluye `noteCount`); `ClipFilterModel` se invalida de forma dirigida.
  - notas: `MidiNoteModel::applyNoteChange` (`created/updated/deleted`) solo para el clip seleccionado; preserva seleccion/scroll/zoom/editor activo (no auto-cambia de clip ni de editor).
- `renameTrack`, `createTrack`, `addNoteToSelectedClip`, `deleteNoteFromSelectedClip`, `loadProject` envian `expectedRevision = client->revision()` en modo conectado y emiten `conflictDetected` en `STALE_REVISION` (toast claro, sin reintento).
- En standalone las mismas operaciones usan las respuestas dirigidas/refresco acotado existentes.

`AppController` anade la API de ciclo de vida del daemon (`connectToDaemon`, `startConnected`, `reconnectDaemon`, `closeRemoteSession`, `shutdownRemoteDaemon`, `requestResync`, `queryAuthorizedSessions`, `authorizeDirectory`), `connectedMode`, `authorizedSessionsJson`, toasts distintos por estado/errores (auth, daemon no disponible, version incompatible, sesion cerrada, conflicto, `CONFIRMATION_REQUIRED` con aviso de aprobaciones 2B.9, `OUTCOME_UNKNOWN`), y conecta `ProjectController::resyncRequested` a snapshot/resync o recarga standalone.

## 5. Arranque de DAWAI Studio conectado

`dawai-studio.exe [--connect] [--daemon-pipe N] [--daemon-token-file F] [--session ID] [--session-token-file F] [--resume-token-file F] [--create-session [--session-name N]] [--auto-start-daemon] [--label L] [--profile P] [--no-audio]`. Sin `--connect`/`--create-session`/`--session` arranca standalone como antes. La shell QML de validacion muestra estado de conexion, modo, sesion, perfil, actor, revision, eventSeq y botones `Reconectar`, `Resincronizar`, `Cerrar sesion` (ademas de recarga standalone); el estado de audio/dispositivo procede de la telemetria del daemon. La shell QML sigue siendo una pantalla de validacion, no la UI definitiva de Fase 3.

## 6. Invariantes y limites

1. El hilo GUI no ejecuta I/O de pipe ni `Dispatcher`; el worker IPC no bloquea al hilo de control del daemon.
2. Los eventos de la sesion llegan por un pipe dedicado; un cliente/subscriptor lento no bloquea el control thread (ver `SESSION_AND_EVENT_MODEL.md`).
3. No hay refresco completo en ediciones normales (`modelReset=0`, `refreshCount` sin cambios medido en `perf_studio.json`); solo snapshot/resync/reset recargan modelos.
4. Los snapshots pueden paginar; el limite de frame de 8 MiB se respeta con margen (~6 MiB por pagina).
5. La GUI conectada no crea `Dispatcher`/`Project` local ni duplica motores de audio.
6. `confirm` remoto sigue deshabilitado; las operaciones destructivas devuelven `CONFIRMATION_REQUIRED` hasta 2B.9.
7. El estado de error de transporte de una mutacion es `OUTCOME_UNKNOWN`; nunca se reintenta sola.


## 6. Ampliacion 2B.3: eventos para Live Follow y estabilidad

- **Eventos crudos en GUI:** `IpcWorker::handleStreamEvent` sigue emitiendo `changeSetReceived` (consumido por `ProjectController`) y ademas `eventReceived` con el JSON completo de cada evento. `DispatcherClient` reenvia `eventReceived`, `sessionClientsReceived` y `eventHistoryReceived`. `AgentActivityController` ignora `eventReceived` de tipo `changeset` (se procesa en `changeSetAppliedEvent`) y usa el resto para actividad de comandos/sesion/permisos.
- **Presencia e historial:** `IpcWorker` consulta `session.clients` al conectar y periodicamente (solo emite si cambio) y `requestHistory(limit)` pide `events.poll` acotado desde el ultimo `lastSeq`/`firstAvailableSeq`; la GUI marca esos grupos como historial y nunca los usa para navegar/resaltar.
- **Parseo de argumentos en Studio (`--session`):** `QGuiApplication` consume opciones con guion simple/estilo X11 y mutaba `argc/argv` antes de nuestro parser; desde 2B.3 `src/ui/main.cpp` copia los argumentos originales antes de construir `QGuiApplication`. Esto corrige el fallo 2B.2 de `dawai-studio --connect --session <sid>` (`SESSION_NOT_FOUND` / "faltan sessionId o sessionToken") y la captura `studio_reopen_persisted.png` vacia. Regresion cubierta por `tests/python/test_live_follow_studio.py` y por la demo 2B.2 regenerada.
- **Arnes de validacion:** `--validation-control <archivo>` activa un temporizador local (solo si el flag esta presente) que lee comandos JSON de accion (`state`, `screenshot`, `set_mode`, `set_surface`, `suspend`, `resume`, `follow_client`, `open_editor`, `select_track`, `select_clip`, `resync`, `reconnect`, `clear_highlights`, `quit`) y escribe un ack. Es exclusivamente para el script de evidencia/demo 2B.3; no es un canal de producto ni usa red; las acciones de presentacion son las mismas que expone `AgentActivityController`/`ProjectController` a QML.
- **Standalone preservado:** `InProcessTransport`/`ControlWorker` no cambian su contrato; `SessionClients`/historial son no-op en standalone y la superficie QML muestra "Standalone · sin sesion compartida". Los tests `tst_bridge`, `tst_models`, `tst_studio_smoke` y `dawai-studio --smoke-test` siguen pasando.
- **Cierre/telemetria:** `stop()` sigue cerrando solo los pipes de Studio sin cerrar la sesion; `IpcWorker` detiene los timers (telemetria, reconexion, clientes) al apagar. La telemetria de audio/transporte no cambia.
