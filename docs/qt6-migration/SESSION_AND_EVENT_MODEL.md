# SESSION_AND_EVENT_MODEL - Sesion compartida, ChangeSets y eventos (Fase 2B.2)

- **Estado:** implementado en Fase 2B.2 (aprobada, commit `9624806`) y ampliado de forma aditiva en Fase 2B.3 (2026-12-17, Live Agent Follow, pendiente de aprobacion). Los cambios 2B.3 son presencia `session.clients` (`clients.v1`), detalle `details.simulate` en eventos `command`, reenvio de eventos reales a la GUI y etiqueta coherente del stream de eventos; el contrato ChangeSet/revision/journal/snapshot no cambia y el formato de proyecto sigue **v7**.
- **Codigo:** `src/core/session/{SessionTypes,SessionManager,ProjectSession,ChangeSet,EventJournal,IdempotencyCache}.{hpp,cpp}`, `src/daemon/main.cpp`, `src/client/{CoreClient,SessionEventStream}.{hpp,cpp}`.
- **Formato de proyecto:** sigue siendo **v7** (sin cambios de esquema ni v8 en 2B.2).

---

## 1. Que es una sesion compartida

Una sesion es un `ProjectSession` propiedad de `dawai-core` con:

- un **hilo de control unico** que posee `Dispatcher`, `Project`, historial undo/redo, revision, cache de idempotencia, journal de eventos y (si `audio:true`) `WasapiEngine`;
- un `sessionId` aleatorio (`ses_<hex>`) y un `ProjectSessionConfig` (nombre, audio, `--allow-dir` iniciales);
- un conjunto de **tokens de sesion** asociados a un perfil de servidor (`owner`, `editor`, `restricted`);
- un **journal de eventos** en memoria acotado a 4096 entradas;
- un contador de **revision** monotono (mutaciones confirmadas) y un `stateVersion` interno del `Dispatcher`;
- un `PathGrants` de sesion compartido por todos los clientes (conceder/revocar requiere `canGrantPaths`, owner en 2B.2).

Los clientes (GUI Qt, `daw.exe mcp --connect`, `daw.exe serve --connect`, `dawai-client`, SDK Python, C++ `CoreClient`) **no poseen** `Project` ni `Dispatcher` cuando trabajan conectados: toda lectura/mutacion pasa por la sesion del daemon.

## 2. Identidades separadas

| Identidad | Formato / origen | Proposito |
|---|---|---|
| `connectionId` | `conn_<hex>` emitido en `hello` | Identifica una conexion fisica (named pipe) |
| `sessionId` | `ses_<hex>` emitido en `session.create` | Identifica la sesion/proyecto vivo |
| `clientId` | `cli_<hex>` emitido por el servidor en `session.attach/create` | Identidad **logica** del cliente (sobrevive reconexiones) |
| `actor` | `client:<clientId>` derivado por el servidor | Actor efectivo de eventos, permisos, ChangeSets y Live Follow |
| `label` | texto del cliente (<=128) | Metadato visible; nunca prueba de identidad |
| `opId` | texto cliente (1..128) por operacion | Clave de idempotencia `(sessionId, clientId, opId)` |
| `resumeToken` | `resume_...`/64 hex emitido por el servidor | Prueba de reanudacion de `clientId`, ligada al token de sesion y perfil |
| token de daemon | fichero privado `%LOCALAPPDATA%/DAWAI/daemon.token` | Autentica el transporte hacia el daemon; no autoriza gestionar otras sesiones |

Reglas clave:

- El cliente **no puede elegir** `clientId`, `actor`, `permissions` ni `confirm`: el daemon rechaza campos extra (`VALIDATION_UNKNOWN_FIELD`) y fija `confirm=false` hasta 2B.9.
- `resumeToken` se emite en `session.create`/`session.attach` y queda ligado al **token de sesion** y al **perfil** con los que se creo. En `session.attach` se envia opcionalmente; si es valido, el servidor reutiliza el mismo `clientId`/`actor`/`profile` y responde `resumed:true`. Si el `resumeToken` pertenece a otra credencial (p. ej. editor vs owner) o no existe -> `AUTH_FAILED`.
- Varias conexiones pueden reanudar el mismo cliente logico (por ejemplo la conexion RPC principal y el named pipe dedicado de eventos). `SessionManager` cuenta conexiones activas por `clientId` para que `daemon.shutdown` distinga "un solo cliente logico" de "otro cliente distinto".
- Al cerrar la GUI/Studio (`DispatcherClient::stop`) solo se cierran los named pipes: la sesion, sus cambios, su `resumeToken` y sus tokens de sesion siguen en el daemon.

## 3. Revision, `stateVersion` y `eventSeq`

- **`revision`**: contador de sesion (`RevisionCounter`). Incrementa **una vez** por mutacion confirmada (incluidos `system.batch` y cargas/creaciones de proyecto) y nunca por lecturas, `simulate`, `save`, render/export, transporte ni telemetria.
- **`stateVersion`**: version interna del `Dispatcher`; se expone en respuestas y se mantiene sincronizada en un atomico.
- **`eventSeq`**: secuencia monotona del journal de la sesion, independiente de la revision. Cada comando registrado (exito, fallo, replay idempotente, evento de sesion/permisos) consume un `seq`; cada ChangeSet es un evento con su `seq` y `changeSet.eventSeq`.
- **`expectedRevision`**: si se envia en `request` y no coincide con la revision actual (tras comprobar idempotencia), se devuelve `STALE_REVISION` (campo `expectedRevision`) sin ejecutar ni mutar nada. Aplica a cualquier mutacion, incluido `history.undo/redo`.

## 4. ChangeSets derivados del estado autoritativo

Los ChangeSets **no se construyen con los parametros del comando**, sino comparando el `Project` antes y despues dentro del hilo de control (`src/core/session/ChangeSet.cpp`):

- `diffProjects(before, after, maxNoteChanges=4096)` compara metadatos de proyecto, automation/markers/regions/groups, pistas (campos escalares, instrumento, efectos, sends), clips MIDI/audio y notas.
- `projectResetDiff(after)` se usa para `project.create/load/load_backup` y marca `requiresRefresh:true` (el cliente pide snapshot completo).
- Si hay mas de 4096 cambios de notas o >8192 cambios, `notesTruncated=true`, `requiresRefresh=true` y no se envian notas parciales; el cliente debe resincronizar snapshot.

Esquema de un evento ChangeSet (`type:"changeset"`):

```json
{
  "type": "changeset",
  "seq": 13,
  "revision": 8,
  "previousRevision": 7,
  "command": "track.update",
  "actor": "client:cli_...",
  "clientId": "cli_...",
  "opId": "op-1",
  "topics": ["track"],
  "changeSet": {
    "sessionId": "ses_...",
    "eventSeq": 13,
    "timestampMs": 1797533613197,
    "previousRevision": 7,
    "revision": 8,
    "actor": "client:cli_...",
    "clientId": "cli_...",
    "opId": "op-1",
    "command": "track.update",
    "batch": false,
    "requiresRefresh": false,
    "topics": ["track"],
    "changes": [
      {
        "topic": "track", "entity": "track", "kind": "updated",
        "id": 2, "trackId": 2, "fields": ["name"],
        "data": { "id": 2, "name": "Nuevo nombre", "kind": "midi", "...": "..." }
      }
    ]
  }
}
```

Propiedades:

- `kind`: `created` / `updated` / `deleted` / `reset` (proyecto). Cada cambio lleva ids estables (`id`, `trackId`, `clipId`, `effectId` segun entidad) y `data` con el estado autoritativo (resumen de pista, clip con `noteCount`, nota completa, instrumento, efecto, etc.).
- **Batch**: `system.batch` ejecuta todos los subcomandos como una transaccion unica (rollback total y `failedIndex` si falla); emite **un solo** ChangeSet y una sola incremento de revision con `batch:true`, `batchItems:N`, `batchStart:true`, `batchEnd:true`, `batchIndex:0`.
- **Simulate**: no emite ChangeSet, no incrementa revision ni muta el proyecto; solo un evento `command` (con `ok`/error). Desde 2B.3 el evento incluye `details.simulate:true` (y `expectedRevision`/`failedIndex` si proceden) para que la presentacion distinga simulacion real, fallo y replay sin inferir nada del comando.
- **Fallo**: rollback total; evento `command` con `ok:false`, `errorCode`, topic `errors`; sin ChangeSet.
- **Presencia de clientes (2B.3)**: RPC `session.clients` devuelve `{sessionId, clients:[{clientId, actor, profile, label, connected, activeConnections}]}`; la etiqueta es metadato declarado del cliente y no prueba identidad. Capability aditiva `clients.v1`; la GUI la usa para el selector de cliente seguido y para mostrar Conectado/Desconectado real.
- **Replay idempotente**: mismo `opId` + misma huella (comando, simulate, expectedRevision, params) devuelve el resultado original con `idempotentReplay:true`; emite evento `command` de replay, **nunca** un ChangeSet duplicado. Mismo `opId` con contenido distinto -> `IDEMPOTENCY_CONFLICT`. La cache es LRU/TTL (1024 entradas, 300 s) en memoria y no persiste entre reinicios: no hay garantia exactly-once tras reinicio/caducidad; los clientes no deben reintentar a ciegas mutaciones inciertas.

### Topics

- ChangeSet: topics derivados de las entidades cambiadas (`project`, `track`, `clip`, `notes`, `instrument`, `effects`, `mixer`, etc.).
- Eventos `command`: siempre `activity` + topic de prefijo (`transport`, `jobs`, `session`, `library`, `plugins`, `extensions`, `project`, etc.); en fallo ademas `errors`.
- Eventos de sesion: `session`; permisos/grants: `permissions`.
- La telemetria (`telemetry.get`: posicion, tempo, pico, audio, jobs activos, dirty, clientes) es **separada** y no genera eventos ni mutaciones.

## 5. Journal, suscripciones push y resync

- `EventJournal` es un anillo de 4096 eventos por sesion con condicion variable (`waitSince`, `hasGapSince`, `firstAvailableSeq`, `lastSeq`).
- **Suscripcion push**: `events.subscribe` en una conexion dedicada crea un hilo pump por suscripcion (`src/daemon/main.cpp`). El pump hace `waitEvents(cursor, limit, timeout)` y escribe frames `event`, `event.gap` o `event.session_closed` en SU conexion.
- **Por que una conexion dedicada y no multiplexar en la conexion RPC**: el protocolo RPC es estricto `peticion -> respuesta` con `id`; mezclar push en la misma conexion obligaria a todos los clientes (incluidos `CoreClient` y `daw serve`) a un demultiplexor completo y expondria la entrega de eventos al bloqueo de una peticion larga. Un segundo named pipe aislado (`SessionEventStream`, `IpcWorker`) permite que un consumidor lento solo bloquee su pump, mantiene el orden por `seq` y deja el hilo de control libre. El coste (una conexion extra autenticada y attach con el mismo `resumeToken`) es acotado y explicito.
- **Backpressure / clientes lentos**: los handlers de conexion con suscripcion activa no quedan bloqueados en `ReadFile` (handle sincrono de Windows serializa lectura/escritura); usan `IConnection::waitReadable()` (`PeekNamedPipe`) y solo leen cuando hay peticion entrante. El pump puede bloquearse escribiendo a un cliente lento sin afectar al hilo de control ni a otros clientes; el journal sigue avanzando y al reanudar se detecta la eviccion.
- **Eviccion/gap**: si el cursor del suscriptor ya no esta en el anillo, el pump envia `event.gap` con `code:"RESYNC_REQUIRED"`, `firstAvailableSeq`, `eventSeq`, `revision` y termina. `events.poll` con `sinceSeq` eviccionado devuelve `resyncRequired:true` y `events:[]` (nunca historia incompleta marcada como completa). `events.subscribe` con `sinceSeq` eviccionado responde `resyncRequired:true` sin crear suscripcion.
- **Orden/dedupe**: los eventos se entregan en orden creciente de `seq`; el cliente (`IpcWorker`, SDK) descarta `seq <= cursor`. El cursor del stream solo avanza con eventos recibidos por el stream, **nunca** con el `eventSeq` de una respuesta RPC (una respuesta puede reflejar el ChangeSet causado por la propia peticion y no debe saltarse su entrega push).
- **Filtros de topics**: el daemon acepta `topics` (`"*"` o lista, max 32); el pump avanza el cursor global aunque filtre la entrega. La GUI se suscribe con `["*"]` para tener secuencia global continua y deteccion de gap por `seq`. Los clientes que filtran deben confiar en `event.gap`/resync del servidor y recordar que los `seq` entregados pueden no ser contiguos.
- **Session closed**: al cerrarse la sesion el pump envia `event.session_closed` y termina; la GUI pasa a estado `Sesion cerrada` (no cae a standalone).

## 6. Snapshots y resincronizacion

- `session.snapshot` se ejecuta como tarea en el hilo de control: construye el JSON del proyecto en una revision/eventSeq coherentes y devuelve `{sessionId, revision, stateVersion, eventSeq, trackOffset, trackLimit, trackCount, complete, nextTrackOffset, project}`.
- **Paginacion**: el servidor limita cada pagina a ~6 MiB (`handleSnapshot`, reduce `trackLimit` si hace falta) para respetar el frame maximo de 8 MiB. `CoreClient::fetchSnapshot`/SDK piden paginas y verifican que `revision` y `eventSeq` no cambien entre paginas; si cambian reintentan (hasta 3) para evitar mezclar estados. Si una sola pista excede el limite -> `FRAME_TOO_LARGE`; para notas concretas usar `midi.get_clip`/consultas selectivas.
- **Coherencia**: la sesion ejecuta requests y snapshots serialmente en el hilo de control; no hay carrera snapshot/mutacion dentro de una pagina. El cliente combina snapshot con el cursor `eventSeq` y abre el stream desde ese cursor.
- **Resync en GUI**: `IpcWorker::doResync` detiene el stream, pide snapshot paginado, lo emite al hilo GUI (`snapshotReceived`), actualiza `revision`/`eventSeq` y reabre el stream desde el cursor. `ProjectController::applySnapshotBytes` reconstruye modelos y revalida seleccion por ids; los cambios posteriores llegan por ChangeSets incrementales.

## 7. Conflictos y convergencia

- El daemon es la unica autoridad; todos los clientes convergen a su estado.
- `expectedRevision` es el mecanismo para evitar sobrescritura silenciosa: la GUI lo envia en mutaciones interactivas (`createTrack`, `renameTrack`, `addNote`, `deleteNote`, `loadProject`); agentes/SDK pueden enviarlo por operacion. Un conflicto devuelve `STALE_REVISION` con la revision actual y no reintenta automaticamente.
- **Notas/clips/pistas/params** se actualizan por ChangeSet derivado del estado, por lo que una edicion concurrente se reconcilia al recibir el ChangeSet/snapshot posterior. La UI muestra toast de conflicto y conserva la seleccion; no hay auto-merge silencioso de dos escrituras en el mismo campo.
- **Undo/redo**: el historial vive en la sesion (`Dispatcher`), es unico y compartido; `history.undo/redo` es una mutacion con `expectedRevision` opcional. En 2B.2 los snapshots de undo se guardan como JSON serializado (optimizacion de memoria); el limite sigue siendo 100 entradas.
- **Fallos inciertos de transporte**: si se pierde la conexion durante una mutacion, el cliente (IpcWorker, MCP, `daw serve`, SDK) devuelve `OUTCOME_UNKNOWN` (o `TRANSPORT_ERROR` si era lectura/simulate) y **no reenvia** la operacion; el cliente debe consultar snapshot/revision y reconciliar.

## 8. Datos para Live Follow (implementado en 2B.3)

`AgentActivityController` consume los eventos reales de la sesion (ChangeSets aplicados, comandos, sesion/permisos) y los expone en la capa de presentacion:

- identidad `sessionId/clientId/actor/profile` (server-derived) y `label` solo como metadato saneado; `session.clients` aporta presencia y conexiones activas;
- actividad agrupada por actor/operacion/entidad/ventana/batch con resultado real (`Confirmed/Simulated/Replay/Error/Conflict`), `details.simulate` y errores estructurados;
- highlights temporales y solicitudes de navegacion semantica **despues** de que `ProjectController` aplique el ChangeSet (`changeSetAppliedEvent`), sin mutar el proyecto ni usar coordenadas de raton/pantalla;
- resync/snapshot limpia highlights y no inventa operaciones; el historial recuperado del journal se marca `historical` y nunca navega ni resalta;
- `IpcWorker` reenvia todos los eventos reales (`eventReceived`) y mantiene una suscripcion `["*"]`; el stream de eventos se adjunta con la misma etiqueta declarada del cliente para no sobrescribir su presencia con un sufijo `.events`;
- sin afirmar que un cliente sea IA ni inferir proveedor/modelo; sin boton/API de detener agente (control compartido en 2B.9).

Detalle completo en `AGENT_LIVE_FOLLOW_ARCHITECTURE.md`, `AGENT_ACTIVITY_MODEL.md` y `SEMANTIC_NAVIGATION_CONTRACT.md`.

## 9. Limites conocidos y decisiones

- El journal es en memoria (4096 eventos) y se pierde al reiniciar el daemon; los tokens de sesion y `resumeToken` tampoco persisten entre reinicios del daemon (la sesion muere con el proceso).
- `resumeToken` es una capacidad portadora ligada a la credencial de sesion; si se pierde, el cliente puede adjuntarse como cliente nuevo con el token de sesion (nueva identidad logica, sin replay idempotente antiguo).
- La cache de idempotencia expira a 300 s o por LRU; pasada la expiracion el mismo `opId` puede re-ejecutarse: no hay promesa exactly-once.
- Un snapshot de una sola pista >6 MiB falla con `FRAME_TOO_LARGE` (diseno para 8 MiB; futura segmentacion por clips/notas si se requiere).
- ACL/tokens protegen contra otros usuarios y errores de cliente, **no** contra malware ejecutandose como el mismo usuario.
- Aprobaciones destructivas de servidor siguen reservadas a 2B.9; `confirm=false` en todos los clientes remotos.

## 10. Extensiones 2B.3 (aditivas, sin romper 2B.1/2B.2)

- `SessionManager::listClientPresence` y RPC `session.clients` (`clients.v1`); los clientes logicos desconectados se conservan en la sesion con `connected:false`/`activeConnections:0` (hecho real; no se borran hasta cerrar la sesion).
- `ProjectSession` anade `details.simulate`, `details.failedIndex` y `details.expectedRevision` a los eventos `command` (fallos/conflictos/simulaciones/replays); los ChangeSets no cambian de esquema.
- El evento `changeset` sigue siendo la unica fuente de mutacion confirmada; en 2B.3 la GUI lo entrega a presentacion tras aplicarlo a modelos, nunca antes.
- El journal sigue siendo un anillo en memoria de 4096 eventos; 2B.3 lo consulta de forma acotada para mostrar historial reciente marcado como tal, sin presentarlo como historial permanente ni auditoria/undo atribuido (2B.9).
