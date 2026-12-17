# LEARNING_GUIDE_PHASE_2B2 - Guia de aprendizaje de la sesion compartida

Esta guia explica, desde cero y con el codigo real, como funciona la Fase 2B.2: una sola sesion autoritativa en `dawai-core` compartida por DAWAI Studio (Qt), agentes MCP, API JSONL, CLI y SDK Python, con actualizaciones incrementales, reconexion segura y convergencia multi-cliente.

---

## 1. Que problema resuelve esta fase

Antes de 2B.1/2B.2 cada proceso tenia su propio `Dispatcher` y su propio `Project`: la GUI, `daw.exe mcp` y `daw.exe serve` solo compartian el archivo `.daw.json` (ganaba la ultima escritura). En 2B.1 se creo el daemon local `dawai-core` y el protocolo IPC v1; en 2B.2 **se conectan todos los clientes a ese daemon**:

- Un agente MCP crea una pista/clip/notas en la sesion viva -> la GUI Qt lo ve al instante sin recargar.
- La GUI renombra una pista mediante el puente -> el agente MCP lo ve en `session.snapshot`/`session.events`.
- Un script Python del SDK edita una velocity o un parametro -> los modelos Qt y el resto de clientes convergen.
- Si se cierra la GUI, la sesion y los cambios siguen en el daemon; al reabrir se reconstruye el estado y se reanuda la identidad logica.

Idea clave: **un solo dueno de la verdad** (el hilo de control de la sesion en el daemon), muchos clientes de presentacion/automatizacion.

## 2. Piezas mentales basicas

### 2.1 Sesion, revision, stateVersion y eventSeq

- **Sesion (`ProjectSession`)**: un `Dispatcher` + `Project` + audio (opcional) + historial + journal + grants, ejecutandose en un hilo de control unico.
- **`revision`**: cuantas mutaciones confirmadas ha habido. Sube una vez por comando mutante confirmado (un batch entero = +1). No sube por lecturas, `simulate`, guardar, render o telemetria.
- **`stateVersion`**: version interna del `Dispatcher`; refleja cambios confirmados publicados.
- **`eventSeq`**: numero de secuencia del journal de eventos; cada comando/evento (incluidos fallos/replays/eventos de sesion) consume un `seq`. No confundir con `revision`.
- **`expectedRevision`**: precondition optimista. Si envias `5` y la sesion va por `6`, recibes `STALE_REVISION` sin efectos. Es tu red de seguridad contra sobrescrituras silenciosas.

### 2.2 Identidades: no son lo mismo

Imagina una persona (cliente logico) que llama al daemon por telefono (conexion):

- `connectionId` = esta llamada telefonica concreta (`conn_...`).
- `clientId` = la persona (`cli_...`), emitida por el servidor; sobrevive si cuelga y vuelve a llamar con su `resumeToken`.
- `actor` = `client:<clientId>`, el nombre que aparece en ChangeSets/eventos.
- `sessionId` = el proyecto/sala (`ses_...`).
- `resumeToken` = pulsera que el servidor entrega a esa persona, ligada al token de sesion y perfil; no se puede inventar ni usar con otra credencial.
- `opId` = numero de operacion para idempotencia.

### 2.3 ChangeSet

Un ChangeSet es una lista de cambios derivada comparando el `Project` antes y despues de ejecutar una mutacion en el hilo de control (`ChangeSet.cpp`). No se fia de los parametros del comando: si el comando pidio renombrar, el ChangeSet contiene el nombre real resultante; si el batch toco dos cosas, aparece un solo ChangeSet con `batchStart/batchEnd`.

Ejemplo simplificado de un evento recibido por la GUI:

```json
{
  "type":"changeset","seq":13,"revision":8,"previousRevision":7,
  "command":"track.update","actor":"client:cli_...","clientId":"cli_...",
  "topics":["track"],
  "changeSet":{
    "sessionId":"ses_...","eventSeq":13,"revision":8,"previousRevision":7,
    "batch":false,"requiresRefresh":false,
    "changes":[{"topic":"track","entity":"track","kind":"updated","id":2,"fields":["name"],
                "data":{"id":2,"name":"Nuevo nombre","kind":"midi","midiClipCount":1}}]
  }
}
```

Reglas de oro:

- Mutacion confirmada -> ChangeSet + revision +1.
- `simulate`, fallo o replay idempotente -> evento `command`, sin ChangeSet, sin revision nueva.
- Un lote `system.batch` -> un ChangeSet con `batch:true`, `batchItems`, `batchStart/batchEnd`.
- Si el diff es enorme (>4096 notas o >8192 cambios) -> `requiresRefresh:true` / `notesTruncated:true`: los clientes piden snapshot en vez de confiar en un diff parcial.

### 2.4 Journal, gap y resync

El journal es un anillo de 4096 eventos en memoria. Si un cliente se queda atras y el evento que necesitaba ya fue expulsado:

- `events.poll` responde `resyncRequired:true` y `events:[]` (no devuelve historia incompleta como si fuera completa).
- Una suscripcion activa recibe `event.gap` con `RESYNC_REQUIRED` y termina.
- El cliente pide `session.snapshot` (con `revision` y `eventSeq` coherentes), reconstruye su estado, fija el cursor en el `eventSeq` del snapshot y reabre la suscripcion desde ahi.

Esto es el corazon de "nunca perder eventos silenciosamente".

---

## 3. Recorrido de una edicion de principio a fin

### 3.1 De la GUI al daemon y vuelta

1. QML llama a un controlador (`AppController`/`ProjectController`/`TransportController`).
2. `ProjectController::renameTrack` construye params JSON y `RequestOptions` con `expectedRevision = client->revision()`.
3. `DispatcherClient::request` crea un id, guarda callback, aplica coalescencia/cancelacion si procede y llama `CommandTransport::send` (en conectado, `IpcTransport::send`).
4. `IpcTransport::send` encola una lambda al `IpcWorker` (hilo dedicado con event loop Qt) mediante `QMetaObject::invokeMethod(..., QueuedConnection)`. **El hilo GUI no hace I/O.**
5. `IpcWorker::sendRequest` llama `CoreClient::request` (named pipe principal) -> daemon -> `ProjectSession::submit`.
6. El hilo de control ejecuta `Dispatcher::execute`, incrementa revision, construye el diff antes/despues, crea el evento ChangeSet y lo añade al journal; devuelve la respuesta RPC.
7. La respuesta llega al worker -> `BridgeReply` -> senal encolada a `DispatcherClient`, que ejecuta tu callback en el hilo GUI.
8. En paralelo, el pump de la suscripcion del daemon ve el nuevo evento en el journal y lo escribe por el **segundo named pipe** (eventos). `SessionEventStream` lo lee en su hilo, `IpcWorker` lo procesa y emite `changeSetReceived`.
9. `ProjectController::applyChangeSetBytes` aplica el cambio de forma incremental: `TrackListModel::upsertFromSummaryJson` emite `dataChanged`/`rowsInserted` sin `modelReset`, preservando seleccion, scroll, zoom y editor activo.

Leccion: la respuesta RPC y el ChangeSet son dos caminos distintos. Por eso el cursor del stream (`lastEventSeq_`) **no** debe avanzarse con el `eventSeq` de la respuesta RPC: si lo haces, descartas el ChangeSet de tu propia mutacion (este bug existio durante el desarrollo de 2B.2 y lo cubre la demo: renombrar desde la GUI no se reflejaba hasta corregirlo).

### 3.2 De un agente MCP a la GUI

1. `daw.exe mcp --connect ...` habla JSON-RPC por stdio; `ConnectedMcpServer` traduce `tools/call` a `CoreClient::request` contra el daemon (no hay `Project` local).
2. El ChangeSet viaja por el pipe de eventos a la GUI.
3. La GUI aplica el diff incremental. No hay polling de proyecto ni recarga manual.

### 3.3 Del SDK Python al daemon y a la GUI

`SharedSessionClient` abre un named pipe, hace `hello`, `session.attach` (con `resumeToken` si lo tiene) y llama `request`/`call`/`call_batch`. Para eventos abre un segundo pipe con `SessionEventStream`. Al hacer `disconnect()` solo cierra su pipe: la sesion sigue viva.

---

## 4. Por que un named pipe dedicado para eventos

El protocolo RPC es estricto peticion->respuesta. Multplexar push en la misma conexion obligaria a todos los clientes a demultiplexar frames por `id` y mezclar lecturas, y un consumidor lento podria bloquear las respuestas. Un segundo pipe:

- aisla el backpressure: un suscriptor lento solo bloquea su pump en el daemon;
- mantiene el orden por `seq` y la deteccion de gap;
- no bloquea al hilo de control (el pump es un hilo por suscripcion que espera en el journal con condition variable);
- se autentica igual (`hello` + `session.attach` con el mismo `resumeToken` del cliente logico).

Detalle de Windows aprendido en 2B.2: un handle de named pipe sincrono serializa `ReadFile` y `WriteFile`. Si el handler de la conexion queda bloqueado en `ReadFile`, el pump no puede escribir eventos. La solucion es `IConnection::waitReadable()` con `PeekNamedPipe`: el handler sondea con timeout y solo llama `readFrame` cuando hay datos; el pump escribe libremente. Ademas, `writeFrame` ya no llama `FlushFileBuffers` (que bloqueaba hasta que el cliente leyera) y `close()` ya no llama `DisconnectNamedPipe` (que descartaba respuestas finales sin leer).

---

## 5. Snapshots y resync

- `session.snapshot` se ejecuta en el hilo de control: no hay carrera con una mutacion dentro de una pagina.
- Respeta el frame maximo de 8 MiB limitando cada pagina a ~6 MiB; devuelve `complete`, `nextTrackOffset`, `trackCount`, `revision`, `eventSeq`.
- `CoreClient::fetchSnapshot`/`SharedSessionClient.snapshot()` piden paginas y comparan `revision`/`eventSeq`; si cambiaron entre paginas reintentan.
- `ProjectController::applySnapshotBytes` reconstruye modelos y revalida seleccion por ids. Los cambios posteriores llegan por ChangeSet desde el cursor del snapshot.
- Si el journal expulsa eventos: `IpcWorker::doResync` detiene el stream, pide snapshot, lo emite y reabre el stream. La UI muestra toast de resync.

---

## 6. Idempotencia, conflictos y recuperacion

### 6.1 Escenarios

| Situacion | Que pasa | Que hacer |
|---|---|---|
| Reintento de red del mismo `opId` con mismo contenido | El servidor devuelve el resultado cacheado con `idempotentReplay:true`, sin nueva mutacion ni ChangeSet | Tratarlo como exito |
| Mismo `opId`, distinto contenido | `IDEMPOTENCY_CONFLICT` | Usar otro `opId` si es una operacion nueva |
| Edicion concurrente con `expectedRevision` obsoleta | `STALE_REVISION` | Pedir estado/snapshot, reconciliar, reintentar con revision nueva si procede |
| Conexion perdida durante una mutacion | Cliente devuelve `OUTCOME_UNKNOWN` | No reenviar a ciegas; consultar snapshot/revision |
| Cache expirada (300 s) o daemon reiniciado | El `opId` antiguo puede re-ejecutarse; tokens/resume se perdieron | No prometer exactly-once; reconciliar con estado |
| Destructivo remoto | `CONFIRMATION_REQUIRED` | Aprobaciones de servidor llegan en 2B.9 |

### 6.2 Identidad resumible

Al crear/adjuntar, el servidor devuelve `resumeToken`. Guardalo en un fichero privado. Al reconectar envialo junto con el mismo token de sesion: el servidor devuelve `resumed:true`, mismo `clientId`/`actor`/perfil, y la cache de idempotencia sigue asociada a ese `clientId`. Si usas otro token de sesion (p. ej. editor) con un `resumeToken` de owner -> `AUTH_FAILED`.

---

## 7. La GUI Qt: CommandTransport y modelos

### 7.1 CommandTransport

`DispatcherClient` ya no habla directamente con `ControlWorker`: habla con `CommandTransport`.

- `InProcessTransport`: crea `ControlWorker` en un `QThread` (modo standalone, comportamiento Fase 2).
- `IpcTransport`: crea `IpcWorker` en un `QThread` con `CoreClient` + `SessionEventStream` + timers de telemetria/reconexion.

Ambos exponen las mismas senales: `initialized`, `replyReady`, `telemetryUpdated`, `changeSetReceived`, `snapshotReceived`, `revisionChanged`, `eventSeqChanged`, `connectionStateChanged`, `resyncRequired`, `actionFinished`.

### 7.2 Timeouts y cancelacion

`IpcTransport` arma un `QTimer` cuando el worker avisa `requestStarted(id)` y lo para con `requestFinished(id)`. Si expira, llama `abortTransportThreadSafe()` que cierra el named pipe activo (`CoreClient::abortTransport` usa un `shared_ptr` seguro): la lectura bloqueada se desbloquea, el worker responde `TIMEOUT` (lectura/simulate) o `OUTCOME_UNKNOWN` (mutacion) y programa reconexion. `DispatcherClient` mantiene la cola de pendientes (max 256), coalescencia por `coalesceKey` y `cancelPending`.

### 7.3 Estados de conexion

`Standalone`, `Connecting`, `Connected`, `Reconnecting`, `Disconnected`, `SessionClosed`, `DaemonUnavailable`, `AuthError`, `VersionIncompatible`, `Error`. La UI nunca cambia sola a standalone; muestra el estado y toast asociado. El auto-arranque comprueba primero si el pipe existe para no lanzar un segundo daemon; ademas el daemon usa `FILE_FLAG_FIRST_PIPE_INSTANCE`.

### 7.4 Modelos incrementales

- `ProjectController::applyChangeSetBytes` cambia solo las filas afectadas:
  - pista: `TrackListModel::upsertFromSummaryJson` (`dataChanged` o `beginInsertRows`) / `removeById`.
  - clip: `ClipListModel::upsertFromClipChangeJson` / `removeById`; actualiza `noteCount`; `ClipFilterModel` se invalida de forma dirigida.
  - nota: `MidiNoteModel::applyNoteChange` en el clip seleccionado (`beginInsertRows`, `beginRemoveRows`, `dataChanged`).
- No se llama `refreshAll` ni se hace `modelReset` en ediciones normales: `perf_studio.json` mide `modelResetsDuringEdits=0`, `fullRefreshesDuringEdits=0`, 100 cambios visuales en ~47 ms.
- La seleccion (track/clip) se conserva por ids; si el clip seleccionado cambia por fuera, no se cambia automaticamente de editor (eso sera Live Follow en 2B.3).

---

## 8. Seguridad: que se mantiene y que se anadio

Se mantiene 2B.1: named pipes locales con ACL del usuario actual + SYSTEM, `PIPE_REJECT_REMOTE_CLIENTS`, sin TCP/red, permisos/actor/confirm derivados por servidor, `confirm=false`, grants canonicalizados/revocables, destructivos `CONFIRMATION_REQUIRED` hasta 2B.9, tokens fuera de logs/errores/eventos, y la advertencia de que ACL/tokens no detienen malware del mismo usuario.

Anadido 2B.2:

- `resumeToken` solo lo emite el servidor y esta ligado a token de sesion + perfil.
- `session.list` no lista sesiones sin token de sesion; no filtra tokens.
- `daemon.shutdown` con sesiones activas exige owner unico limpio (sin otros clientes logicos, dirty, jobs, reproduccion); RPC+stream del mismo cliente cuentan como uno.
- MCP/API conectados no tienen `Project` local ni aceptan `permissions/actor/confirm` del payload; `--profile` solo verifica.
- Cerrar Studio no apaga el daemon ni descarta cambios.

---

## 9. Como ejecutar y reproduciir

```powershell
# Configurar/compilar
cmake --preset windows-core-release
cmake --build --preset core-release --parallel 8

# Suite nucleo clasica (516 checks / 37 suites)
python scripts\run_tests.py --exe build\core-release\Release\daw_tests.exe --level full

# Pruebas 2B.2
.\build\core-release\Release\tst_daemon.exe      # 251 ok
.\build\core-release\Release\tst_sync.exe        # 145 ok
python tests\python\test_shared_session.py --exe-dir build\core-release\Release   # 34 ok

# Qt Release (compila dawai-studio, daemon, daw, tests...)
cmake --preset windows-qt-release
cmake --build --preset qt-release --parallel 8
ctest --test-dir build\qt-release -C Release --output-on-failure

# Demo musical piano (WASAPI real + MCP + SDK + WAV + persistencia)
python scripts\phase2b2_musical_test.py --exe-dir build\core-release\Release

# Demo con proceso real dawai-studio.exe y capturas
python scripts\phase2b2_studio_process_demo.py --exe-dir build\qt-release\Release

# Benchmarks
python scripts\phase2b2_bench.py --exe-dir build\core-release\Release
.\build\core-release\Release\bench_2b2.exe tests\fixtures\phase2_demo.daw.json
# bench_studio_shared.exe con DAWAI_BENCH_STUDIO_OUT=<ruta.json>

# Validacion completa Release/Debug con logs
python scripts\phase2b2_validate.py --stage release
python scripts\phase2b2_validate.py --stage debug
```

Prueba manual rapida GUI+MCP:

1. `dawai-studio.exe --connect --create-session --session-name Demo --daemon-token-file C:\tmp\daemon.token --session-token-file C:\tmp\session.token --resume-token-file C:\tmp\studio.resume --auto-start-daemon --no-audio`
2. `dawai-client --pipe dawai-core --token-file C:\tmp\daemon.token list-sessions C:\tmp\session.token` para obtener `sessionId`.
3. `daw.exe mcp --connect --pipe dawai-core --token-file C:\tmp\daemon.token --session ses_... --session-token-file C:\tmp\session.token --label mcp` y llamar `track.create`.
4. La pista aparece en Studio sin pulsar Recargar.

---

## 10. Errores tipicos y como diagnosticarlos

| Sintoma | Causa probable | Solucion |
|---|---|---|
| `AUTH_FAILED` al adjuntar | token de sesion incorrecto, `resumeToken` de otra credencial | revisar ficheros; no reutilizar resume de owner con token editor |
| `SESSION_CLOSED` | owner cerro la sesion o daemon reiniciado | crear nueva sesion; los tokens/resume no persisten |
| `DAEMON_UNAVAILABLE` | pipe inexistente / daemon caido | arrancar `dawai-core` o `--auto-start-daemon` |
| `Version incompatible` | daemon antiguo sin `snapshot.v1/subscriptions.v1/changesets.v1` | actualizar `dawai-core` |
| GUI no refleja un cambio externo | stream cerrado/gap o RPC avanzo cursor por error | revisar logs/states; `requestResync`; tests cubren cursor separado |
| MCP stdout con basura | logs enviados a stdout en vez de stderr | corregir logs; stdout solo JSON-RPC |
| `CONFIRMATION_REQUIRED` | operacion destructiva remota | esperar 2B.9; usar standalone con confirmacion local solo si aplica |
| `OUTCOME_UNKNOWN` | timeout/desconexion durante mutacion | consultar snapshot/revision; no reintentar a ciegas |
| Cliente lento bloquea? | suscriptor lento | el pump solo bloquea su conexion; journal puede evictar -> `event.gap` -> resync |

---

## 11. Glosario

- **ChangeSet**: diff tipado derivado del estado autoritativo tras una mutacion.
- **EventJournal**: anillo de eventos por sesion con `seq`, espera y deteccion de gap.
- **Snapshot**: foto completa coherente `revision`+`eventSeq`, paginada si es grande.
- **Resync**: reconstruir estado con snapshot tras gap/eviccion y reabrir stream.
- **`resumeToken`**: credencial de servidor para reanudar la misma identidad logica (`clientId`/`actor`).
- **`opId`**: clave de idempotencia por cliente/sesion.
- **`expectedRevision`**: precondicion optimista contra sobrescritura.
- **IpcWorker / SessionEventStream**: hilo worker IPC y stream push dedicado de la GUI.
- **ConnectedMcpServer**: fachada MCP conectada sin `Project` local.
- **SharedSessionClient**: cliente Python de la sesion compartida.

---

## 12. Ejercicios sugeridos

1. Ejecuta `dawai-studio.exe --connect --create-session --session-token-file ...` y crea una pista desde `daw.exe mcp --connect`. Observa en la shell Qt `Revision`/`EventSeq` y el `TrackListModel`; comprueba que no hay `modelReset` (puedes usar `tst_shared_session` como referencia).
2. Abre dos clientes SDK Python sobre la misma sesion y edita la misma nota con `expected_revision`; fuerza un `STALE_REVISION` y explica por que no se reintenta automaticamente.
3. Llena el journal con >4096 eventos (`system.info`) con un suscriptor lento y observa `event.gap`; pide snapshot y reabre el stream.
4. Deten el daemon durante una mutacion y verifica `OUTCOME_UNKNOWN`; reconstruye el estado con la nueva sesion.
5. Ejecuta `phase2b2_musical_test.py` y compara la salida PCM16 (clipping) con Float32 (headroom conservado); explica por que no se normaliza automaticamente.
6. Mide `bench_2b2` y `bench_studio_shared` y relaciona el coste de la edicion en 20k notas con el snapshot de undo y el diff completo; propon una optimizacion futura sin romper el contrato.
