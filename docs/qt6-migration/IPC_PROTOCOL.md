# IPC_PROTOCOL - Protocolo v1 del daemon compartido (Fase 2B.1 + extensiones 2B.2)

- **Estado:** protocolo **v1** (sin cambiar `kProtocolVersion=1`) con extensiones compatibles 2B.2 negociadas por `capabilities`; implementado y probado en 2B.1/2B.2.
- **Implementacion:** `src/ipc/Protocol.{hpp,cpp}`, `src/ipc/NamedPipeTransport_Win32.{hpp,cpp}`, `src/daemon/main.cpp`, `src/client/CoreClient.{hpp,cpp}`, `src/client/SessionEventStream.{hpp,cpp}`, `src/core/session/*`.
- **Transporte:** Windows named pipes locales. No hay TCP, HTTP, WebSocket ni puertos de red. La interfaz `ITransportServer`/`IConnection` permite anadir Unix domain sockets en el futuro sin cambiar protocolo/sesiones.
- **Compatibilidad v1:** un cliente 2B.1 que ignora las nuevas capabilities sigue funcionando (mismos tipos base, `hello` con `protocol:1`, mismas respuestas); las nuevas capacidades son aditivas y se anuncian en `hello.result.capabilities`. Un daemon sin `snapshot.v1`/`subscriptions.v1`/`changesets.v1` provoca `PROTOCOL_VERSION_UNSUPPORTED` en el cliente 2B.2 (estado UI `Version incompatible`).

---

## 1. Transporte y framing

- **Named pipe:** `\\.\pipe\<nombre>` (por defecto `dawai-core`; configurable con `--pipe`). El servidor crea la primera instancia con `FILE_FLAG_FIRST_PIPE_INSTANCE`, modo byte (`PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT`) y `PIPE_REJECT_REMOTE_CLIENTS`.
- **ACL:** DACL `D:P(A;;GA;;;<SID usuario actual>)(A;;GA;;;SYSTEM)`; solo el usuario actual y SYSTEM pueden abrir el pipe. No se aceptan conexiones remotas.
- **Limites de transporte:** maximo 32 conexiones simultaneas (las extra se rechazan); buffers de pipe 64 KiB; una conexion sirve peticiones secuencialmente (peticion -> respuesta); clientes lentos solo bloquean su propio hilo de conexion, nunca el hilo de control. En 2B.2 una conexion con suscripcion push activa sondea con `PeekNamedPipe` (`IConnection::waitReadable`) en lugar de quedar bloqueada en `ReadFile`, para que el hilo pump pueda escribir eventos en el mismo handle sincrono sin serializarse con la lectura; `writeFrame` no usa `FlushFileBuffers` (evita bloquear al escritor hasta que el peer lea) y `close()` no llama `DisconnectNamedPipe` (permite drenar respuestas finales ya escritas).
- **Framing:** cada mensaje es `uint32_t little-endian length` + `length` bytes de payload JSON UTF-8. `length` no puede ser 0 ni superar **8 MiB** (`kMaxFrameBytes = 8*1024*1024`). El servidor rechaza longitudes invalidas y cierra la conexion (no se asigna memoria por encima del limite).
- **Validacion estricta:** antes de parsear JSON se valida UTF-8 estricto (rechaza NUL, secuencias sobrelargas, truncadas, sustitutos y puntos de codigo > U+10FFFF). El parser JSON tiene profundidad maxima 200 y rechaza JSON invalido. Los errores de parseo responden con `PROTOCOL_ERROR` y cierran la conexion tras 8 errores de parseo.
- **IDs:** cada mensaje cliente incluye `id` entero; la respuesta lleva el mismo `id`. Un `id` ausente/no entero recibe `PROTOCOL_ERROR`.
- **Version:** `protocol` entero = `1`. `hello` debe incluirlo; cualquier mensaje con `protocol` presente y distinto de 1 recibe `PROTOCOL_VERSION_UNSUPPORTED` y cierra.

---

## 2. Handshake y autenticacion

### 2.1 Token de daemon

El daemon lee `--token-file` (por defecto `%LOCALAPPDATA%\DAWAI\daemon.token`); si no existe lo genera con CNG (`BCryptGenRandom`, 32 bytes -> 64 caracteres hex) y lo escribe con DACL restringida al usuario actual (+ SYSTEM); si existe lo valida (longitud 16..256) e intenta restringir su ACL. **El token nunca se registra en logs**; solo se registra la ruta del fichero.

### 2.2 `hello`

Cliente -> servidor:

```json
{"type":"hello","id":1,"protocol":1,"token":"<daemon-token>","clientName":"dawai-studio"}
```

Campos permitidos: `type`, `id`, `protocol`, `token`, `clientName`. Cualquier otro campo (incluidos `permissions`, `actor`, `confirm`) -> `VALIDATION_UNKNOWN_FIELD` y cierre. Token ausente/incorrecto -> `AUTH_FAILED` y cierre (comparacion en tiempo constante). Un segundo `hello` -> `INVALID_OPERATION`.

Respuesta:

```json
{
  "type":"response","id":1,"ok":true,
  "result":{
    "protocol":1,"daemonVersion":"0.2.0-2b2",
    "connectionId":"conn_<hex>","clientId":"conn_<hex>","maxFrameBytes":8388608,
    "capabilities":["sessions.v1","events.poll.v1","changesets.v1","subscriptions.v1",
                     "snapshot.v1","resume.v1","session.list.v1","telemetry.v1"]
  },
  "revision":0,"stateVersion":0,"eventSeq":0
}
```

`clientId` del handshake es un id de **conexion** (`conn_...`) y se usa solo en el sobre; al adjuntar una sesion se asigna un `clientId` de cliente (`cli_...`) y un `actor` de servidor.

Cualquier mensaje distinto de `hello` antes de autenticar -> `AUTH_FAILED` y cierre.

---

## 3. Sesiones, tokens y permisos

### 3.1 Perfiles

| Perfil | Permisos | `canManageSession` | `canGrantPaths` |
|---|---|---|---|
| `owner` | `read, edit, delete, file, export` | si | si |
| `editor` | `read, edit, file, export` | no | no |
| `restricted` | `read` | no | no |

- Los permisos son **del servidor**: el cliente no envia permisos en las peticiones. `actor` se deriva como `client:<clientId>`; la etiqueta (`label`) es solo metadato y no puede suplantar a otro actor.
- `confirm` no se acepta del cliente: daemon/MCP/`serve`/puente de extensiones fijan `confirm=false`. Las operaciones destructivas que requieren confirmacion devuelven `CONFIRMATION_REQUIRED` (o `PERMISSION_DENIED` si falta el permiso). El mecanismo de aprobaciones de servidor llega en 2B.9.
- Tokens de sesion: generados con CNG (32 bytes -> 64 hex); maximo 128 por sesion; se comparan en tiempo constante; se almacenan en memoria de la sesion (no se persisten entre reinicios del daemon).

### 3.2 Mensajes de sesion

En todos los mensajes, `type` e `id` son obligatorios. Cada tipo tiene una lista cerrada de campos permitidos; campos extra -> `VALIDATION_UNKNOWN_FIELD`.

#### `session.create` (solo autenticado, sin sesion adjunta)

```json
{"type":"session.create","id":2,"name":"Mi sesion","audio":false}
```

- `name` opcional (string <=128, defecto `Untitled Session`); `audio` booleano opcional (si `true` intenta abrir el motor WASAPI en la sesion; si no hay dispositivo la sesion sigue con `audioReady=false`).
- Maximo 32 sesiones activas.
- Respuesta: `sessionId` (`ses_<hex>`), `sessionToken` (token owner inicial), `clientId` (`cli_<hex>`), `actor`, `profile` (`owner`), `permissions`, `revision`, `eventSeq`. La conexion queda adjuntada como owner.

#### `session.attach`

```json
{"type":"session.attach","id":3,"sessionId":"ses_...","sessionToken":"<token>","label":"client-b"}
```

- `sessionId`, `sessionToken` obligatorios; `label` <=128 opcional; `resumeToken` opcional (2B.2, ver 8.1).
- Token invalido/sesion inexistente -> `AUTH_FAILED`. Si la sesion esta cerrada -> `SESSION_CLOSED`. `resumeToken` invalido o de otra credencial -> `AUTH_FAILED`.
- Respuesta: `sessionId`, `connectionId` (conexion fisica), `clientId` (identidad logica `cli_...`, reanudable con `resumeToken`), `actor` (`client:<clientId>`), `profile`, `permissions`, `resumeToken`, `resumed`, `revision`, `eventSeq`. Una conexion solo puede adjuntar una sesion; otra -> `INVALID_OPERATION`.

#### `session.info` (requiere sesion adjunta)

Sin parametros. Respuesta: `{sessionId,name,revision,stateVersion,eventSeq,clientCount,closing,dirty,audioReady,playing}`.

#### `session.issue_token` (solo `owner`)

```json
{"type":"session.issue_token","id":4,"profile":"editor","label":"agente"}
```

`profile` en `owner|editor|restricted`; `label` <=128. Devuelve `{token, profile}`. El token se entrega solo en esta respuesta autenticada; no se registra en logs. Maximo 128 tokens por sesion.

#### `session.grant_path` (solo `canGrantPaths`, owner en 2B.1)

```json
{"type":"session.grant_path","id":5,"path":"C:\\proyectos\\tema","ttlSeconds":0}
```

`path` <=4096; `ttlSeconds` entero >=0 (0 = sin caducidad). Se canonicaliza la ruta (resuelve `..`, symlinks/junctions; rechaza NUL, prefijos extendidos/dispositivo, ADS `:`, unidades relativas). Devuelve `{grantId, path}` con la ruta canonica. Los grants son por sesion y se aplican a todas las cuentas de la sesion; solo owner los concede/revoca.

#### `session.revoke_path` (solo owner)

```json
{"type":"session.revoke_path","id":6,"grantId":"grant-1"}
```

Elimina el grant; las siguientes peticiones de la sesion que accedan a esa ruta reciben `PERMISSION_DENIED`. (Un job o comando ya iniciado con la ruta autorizada no se interrumpe; la revocacion aplica a peticiones posteriores.)

#### `session.list_grants` (sesion adjunta)

Devuelve array de `{grantId, path, expiresAtEpochMs}` sin grants caducados.

#### `session.close` (solo owner)

Sin parametros. Cierra la sesion, drena la cola de control, cancela/une jobs, detiene audio y libera el lease de persistencia. Respuesta `{closed: sessionId}` con ultima revision/eventSeq. La conexion queda sin sesion; puede crear/adjuntar otra o cerrarse.

#### `daemon.info` (autenticado; con o sin sesion)

Devuelve `{version, protocol, pipe, maxFrameBytes, sessionCount}`.

#### `daemon.shutdown` (autenticado; con o sin sesion)

Responde `{shuttingDown:true}` y solicita el apagado ordenado del daemon (detiene sesiones y servidor de pipe; exit 0).

#### `request` (requiere sesion adjunta)

```json
{
  "type":"request","id":7,"sessionId":"ses_...",
  "command":"midi.add_note",
  "params":{"trackId":2,"clipId":3,"pitch":69,"startTick":0,"lengthTicks":480,"velocity":100},
  "expectedRevision":5,
  "opId":"op-123",
  "simulate":false
}
```

Campos permitidos: `type`, `id`, `protocol`, `sessionId`, `command`, `params`, `expectedRevision`, `opId`, `simulate`.
- `command` obligatorio, 1..128 chars, debe existir en el `Dispatcher` (164 comandos actuales).
- `params` objeto JSON (por defecto `{}`), validado por el esquema del comando.
- `expectedRevision` entero opcional; si no coincide con la revision actual (comprobado despues de la idempotencia) -> `STALE_REVISION`.
- `opId` string 1..128 opcional; idempotencia por `(sessionId, clientId, opId)`; mismo `opId` con contenido distinto -> `IDEMPOTENCY_CONFLICT`.
- `simulate` booleano opcional; ejecuta sin efectos/revision/undo/publicacion (ver arquitectura).
- `sessionId` si se incluye debe coincidir con la sesion adjunta.
- **Rechazados explicitamente** (no permitidos): `permissions`, `actor`, `confirm`, `ctx`, etc. -> `VALIDATION_UNKNOWN_FIELD`.

Respuesta de exito:

```json
{
  "type":"response","id":7,"ok":true,
  "result":{...},
  "revision":6,"stateVersion":6,"eventSeq":12,
  "idempotentReplay":false
}
```

`idempotentReplay:true` solo aparece en replays idempotentes. La respuesta de error mantiene `ok:false`, `error` y los mismos `revision`/`stateVersion`/`eventSeq`; en lotes fallidos `error.details.failedIndex` indica el indice (0-based).

#### `events.poll` (requiere sesion adjunta)

```json
{"type":"events.poll","id":8,"sinceSeq":0,"limit":100}
```

`sinceSeq` >=0 (defecto 0); `limit` 1..1000 (defecto 100). Respuesta:

```json
{"events":[
  {"seq":1,"revision":1,"type":"command","command":"track.create",
   "actor":"client:cli_...","clientId":"cli_...","ok":true,
   "stateVersion":1,"timestampMs":176...}
],"nextSeq":1,"lastSeq":12}
```

El journal es un anillo de 4096 eventos en memoria por sesion. Desde 2B.2, si un cliente pide un `sinceSeq` anterior al evento mas antiguo disponible (`hasGapSince`) `events.poll` devuelve `resyncRequired:true` y `events:[]` (nunca historia incompleta como completa); `events.subscribe` con `sinceSeq` eviccionado responde `resyncRequired:true, reason:"EVENTS_EVICTED"` sin crear suscripcion, y una suscripcion activa recibe `event.gap`. El detalle de suscripciones, ChangeSets, snapshot y resume esta en la seccion 8. Los eventos de replay idempotente llevan `idempotentReplay:true`.

---

## 4. Revisiones, estado y errores

### 4.1 Respuesta y error estructurado

Todas las respuestas llevan `type:"response"`, `id`, `ok`, y `revision`, `stateVersion`, `eventSeq` (0 para mensajes sin sesion). Error:

```json
{
  "ok":false,
  "error":{
    "code":"STALE_REVISION",
    "message":"revision obsoleta: esperada 4, actual 5",
    "field":"expectedRevision",
    "retryable":false,
    "details":null
  }
}
```

`field` se omite si esta vacio; `details` se omite si es null. `retryable` es un booleano del servidor.

### 4.2 Codigos principales

| Codigo | Significado |
|---|---|
| `AUTH_FAILED` | Token de daemon/sesion invalido, conexion sin autenticar o hello duplicado/incorrecto |
| `PROTOCOL_ERROR` | JSON/UTF-8 invalido, `type`/`id` ausente, mensaje desconocido |
| `PROTOCOL_VERSION_UNSUPPORTED` | `protocol` distinto de 1 |
| `VALIDATION_UNKNOWN_FIELD` | Campo no permitido en el sobre (incluye intentos de elevar permisos/actor/confirm) |
| `VALIDATION_*` | Validacion de parametros (`MISSING_FIELD`, `INVALID_TYPE`, `OUT_OF_RANGE`) |
| `PERMISSION_DENIED` | Permiso insuficiente o ruta fuera de grants |
| `CONFIRMATION_REQUIRED` | Operacion destructiva sin confirmacion de servidor (2B.1 no permite autoconfirmar) |
| `STALE_REVISION` | `expectedRevision` no coincide con la revision actual |
| `IDEMPOTENCY_CONFLICT` | Mismo `opId` y cliente/sesion con contenido distinto |
| `QUEUE_FULL` | Cola de sesion (256) o del puente de extensiones (64) llena |
| `SESSION_CLOSED` / `SESSION_NOT_FOUND` | Sesion cerrada o inexistente |
| `PROJECT_LOCKED` | Otra sesion/proceso mantiene el lease del proyecto |
| `EXTERNAL_MODIFICATION` | Archivo del proyecto modificado/eliminado externamente antes de guardar |
| `FILE_EXISTS` | Intento de sobrescribir un archivo existente no cargado/guardado por esta sesion |
| `PUBLISH_FAILED` | El motor de audio no adopto el snapshot; se hizo rollback logico |
| `TRANSPORT_ERROR` | Error de audio/transporte (p. ej. editor de plugin no disponible en headless) |
| `UNSUPPORTED` / `INVALID_OPERATION` / `NOT_FOUND` / `CONFLICT` / `IO_ERROR` / `PARSE_ERROR` | Codigos existentes del Dispatcher |

Los mensajes de error nunca incluyen tokens ni credenciales.

### 4.3 Idempotencia: ventana y garantias

- Clave: `(sessionId, clientId, opId)`, con huella `command + simulate + expectedRevision + stringify(params)`.
- Cache en memoria por sesion: maximo 1024 entradas, TTL 300 s, politica LRU (se actualiza el uso en cada hit; se purgan expiradas).
- Solo se guardan respuestas exitosas; un replay devuelve el resultado original con `idempotentReplay:true` y la revision/stateVersion actuales, sin ejecutar de nuevo ni incrementar revision.
- **No hay garantia exactly-once entre procesos ni tras un crash/reinicio**: la cache se pierde al cerrar el daemon o la sesion. Un cliente que no sepa si su operacion se aplico debe usar `expectedRevision`/`project.get`/`events.poll` o un `opId` mientras la sesion y el proceso sigan vivos. Los efectos externos (archivos de render/save, extensiones) no son transaccionales ni idempotentes por si mismos fuera de la cache.

### 4.4 Separacion de contadores

- `revision`: revision de proyecto/sesion; +1 por mutacion confirmada (o batch como una sola); no sube en lecturas, `simulate`, `project.save`, render/export ni cambios de transporte.
- `stateVersion`: version interna del proyecto en `Dispatcher`; se mantiene para compatibilidad y se actualiza con las mutaciones; no es la posicion de transporte.
- `eventSeq`: secuencia global de eventos de la sesion (journal); independiente de la revision; incluye fallos/replays.
- `expectedRevision` valida contra `revision` de sesion.

---

## 5. Limites y comportamiento ante abuso

- Frame max. 8 MiB; payload vacio rechazado.
- 8 errores de parseo consecutivos por conexion -> cierre.
- Conexiones simultaneas: 32 (las extra se rechazan al aceptar).
- Sesiones: 32; tokens por sesion: 128.
- Cola de peticiones por sesion: 256 (exceso -> `QUEUE_FULL`); no bloquea el hilo de control por un cliente lento.
- Journal de eventos: 4096; `events.poll` limit 1..1000.
- Cache de idempotencia: 1024 entradas / 300 s.
- JSON profundidad maxima 200.
- Extensiones: cola de peticiones del puente 64; timeout 30 s; frame maximo 8 MiB; pipe local + token de un solo uso; sin `system.batch` anidado.
- Lecturas de archivo de proyecto limitadas a 128 MiB en `readTextFile`; no se sigue `..`/symlinks fuera de grants.

---

## 6. Seguridad del protocolo y cambios de comportamiento

- El cliente **no** puede declarar `permissions`, `actor` ni `confirm` en el sobre de `request`/`hello`/`session.attach`; el servidor rechaza campos desconocidos. Los comandos del `Dispatcher` siguen recibiendo el `CallContext` derivado de la identidad autenticada.
- En standalone (`daw serve`), el array `permissions` de una peticion solo puede **reducir** el perfil configurado (interseccion); no puede ampliarlo. `actor` es `local-api` y `confirm=false`.
- En MCP, `actor` es `mcp` (o el configurado en el constructor) y `confirm=false`; `_actor/actor/_confirm/confirm` del cliente se ignoran. Las operaciones destructivas requieren aprobaciones de servidor (2B.9) y en 2B.1 devuelven `CONFIRMATION_REQUIRED` si el permiso existe.
- El puente de extensiones antiguo por TCP loopback fue retirado; ver `SECURITY_CHANGES_2B1.md`.
- Los tokens se leen/escriben en ficheros con ACL privada; no se imprimen en logs del daemon ni en mensajes de error. `dawai-client create-session` solo muestra el token si no se le pasa `--token-out`.

---

## 7. Compatibilidad y evolucion

- Version actual: **1**. El campo `protocol` permite rechazar versiones futuras con `PROTOCOL_VERSION_UNSUPPORTED`; el daemon y `CoreClient` comparten `kProtocolVersion = 1`.
- Formato de proyecto: **sin cambios en 2B.1**, sigue siendo v7; no se introduce v8.
- **2B.2 (implementado):** las extensiones 2B.2 son aditivas sobre protocolo v1 y se anuncian por `capabilities`: `changesets.v1`, `subscriptions.v1`, `snapshot.v1`, `resume.v1`, `session.list.v1`, `telemetry.v1`. Incluyen `resumeToken`/`resumed` en `session.create/attach`, `session.list`, `session.detach`, `session.snapshot` paginado, `telemetry.get`, `events.poll` con `resyncRequired`, `events.subscribe/unsubscribe` con pump push, eventos `changeset`, reglas de `daemon.shutdown`, y campos `revision/stateVersion/eventSeq/idempotentReplay` en respuestas. Los clientes 2B.1 que no usan estas extensiones siguen siendo compatibles con el sobre v1.

---

## 8. Extensiones 2B.2 sobre protocolo v1

### 8.1 Identidad logica y resume

- `session.create` y `session.attach` devuelven `connectionId` (id de conexion fisica), `clientId` (id logico `cli_...`), `actor` (`client:<clientId>`), `profile`, `permissions`, `resumeToken`, `resumed` y `revision`/`eventSeq`.
- `session.attach` acepta opcionalmente `resumeToken`. El servidor solo lo acepta si pertenece a la misma sesion, fue emitido para el **mismo token de sesion** y mismo perfil; entonces reutiliza `clientId`/`actor`/`profile` y responde `resumed:true`. Token invalido o de otra credencial -> `AUTH_FAILED`. El cliente no puede enviar `clientId`/`actor`/`permissions`/`confirm` (campos no permitidos -> `VALIDATION_UNKNOWN_FIELD`).
- Varias conexiones (RPC + stream de eventos) pueden reanudar el mismo cliente logico con el mismo `resumeToken`; `SessionManager` cuenta conexiones por `clientId` para la autorizacion de apagado.
- `resumeToken` y tokens de sesion viven en memoria del daemon: no sobreviven a un reinicio del daemon.

### 8.2 `session.list`, `session.detach`, `session.snapshot`, `telemetry.get`

- `session.list`: `{"type":"session.list","id":N,"tokens":["<sessionToken>",...]}` (max 64; puede usarse sin sesion adjunta). Devuelve solo `SessionInfo` + `profile`/`label` de sesiones cuyos tokens coincidan con los enviados, mas la sesion propia adjunta si existe. El token de daemon sin tokens de sesion no lista nada. Las respuestas no incluyen tokens.
- `session.detach`: desadjunta la conexion de la sesion (no la cierra), desregistra la conexion logica y conserva la sesion.
- `session.snapshot`: `{"since..."}` no; campos `trackOffset` (>=0) y `trackLimit` (0 = todas las restantes). Ejecuta en el hilo de control; devuelve `{sessionId, revision, stateVersion, eventSeq, trackOffset, trackLimit, trackCount, complete, nextTrackOffset, project}`; si la pagina excede ~6 MiB reduce `trackLimit`; si una sola pista excede el limite -> `FRAME_TOO_LARGE`. El cliente debe comprobar que `revision`/`eventSeq` no cambian entre paginas y reintentar (resync) si cambian.
- `telemetry.get`: sin parametros; devuelve `{sessionId, revision, stateVersion, eventSeq, tempoBpm, sampleRate, dirty, clientCount, jobsActive, audioReady, playing, positionTick, positionSamples, outputPeak, engineSampleRate, channels, deviceName, audioError}`. No genera eventos ni muta el proyecto.

### 8.3 Eventos, ChangeSet y suscripciones

- El sobre de cada evento (`eventToJson`) incluye `seq`, `revision`, `previousRevision`, `type` (`changeset`|`command`|`session`|`permission`), `command`, `actor`, `clientId`, `opId?`, `ok`, `errorCode?`, `idempotentReplay?`, `stateVersion`, `timestampMs`, `topics`, `topic` y `details?`. Los `changeset` incluyen `changeSet` con `sessionId`, `eventSeq`, `timestampMs`, `previousRevision`, `revision`, `actor`, `clientId`, `opId?`, `command`, `batch`, `batchItems?`, `batchStart?`, `batchEnd?`, `batchIndex?`, `requiresRefresh`, `notesTruncated?`, `affectedClipIds?`, `topics`, `changes[]`.
- Cada cambio: `{topic, entity, kind ("created"|"updated"|"deleted"|"reset"), id?, trackId?, clipId?, effectId?, clipKind?, fields?[], data?}`. Se derivan del estado autoritativo del proyecto (`diffProjects`), no de los parametros del comando.
- `system.batch` produce un unico ChangeSet/revision con `batch:true`, `batchStart:true`, `batchEnd:true`, `batchItems:N`. `simulate`, fallo y replay idempotente no producen ChangeSet (solo evento `command`).
- `events.poll` (`sinceSeq`, `limit` 1..1000) devuelve `{events, nextSeq, lastSeq, firstAvailableSeq, resyncRequired}`; `resyncRequired:true` si hubo eviccion.
- `events.subscribe` (`sinceSeq`, `topics[]` opcional, `"*"` o nombres; max 32): si no hay gap responde `{resyncRequired:false, firstAvailableSeq, eventSeq, revision, topics, subscriptionId}` y arranca un hilo pump que envia frames:
  - `{"type":"event","subscriptionId","sessionId","event":{...}}` en orden creciente de `seq` (el pump avanza el cursor global aunque filtre topics);
  - `{"type":"event.gap","subscriptionId","sessionId","code":"RESYNC_REQUIRED","firstAvailableSeq","eventSeq","revision"}` y termina;
  - `{"type":"event.session_closed","subscriptionId","sessionId"}` y termina.
  Si `sinceSeq` esta eviccionado responde `resyncRequired:true, reason:"EVENTS_EVICTED", subscriptionId:""` sin pump. Los suscriptores lentos solo bloquean su pump; el handler de la conexion usa `waitReadable` para no bloquear la escritura de eventos.
- `events.unsubscribe`: detiene el pump de la conexion y responde `{unsubscribed:true|false}`.
- El GUI (`IpcWorker`) usa un **segundo named pipe dedicado** (`SessionEventStream`) y `topics:["*"]`; justificacion en `SESSION_AND_EVENT_MODEL.md`.

### 8.4 `daemon.shutdown` con sesiones

- Sin sesiones activas: permitido con cualquier conexion autenticada por token de daemon (`daemon.info`/`daemon.shutdown` no requieren sesion adjunta).
- Con sesiones activas: requiere que el solicitante este adjunto como `owner` (`canManageSession`), que en su sesion no haya otros clientes logicos distintos ni cambios sin guardar (`dirty`), jobs activos ni reproduccion; y que ninguna otra sesion tenga clientes, cambios sin guardar, jobs ni reproduccion. Si no -> `PERMISSION_DENIED` (sin owner/sesion) o `SESSION_BUSY` (sucio/ocupado). Las conexiones multiples del mismo `clientId` (RPC + stream) cuentan como un solo cliente logico.
- Respuesta correcta `{shuttingDown:true}` y el daemon inicia apagado ordenado (cierra sesiones, servidor y sale 0).

### 8.5 Errores y codigos nuevos

`SESSION_NOT_FOUND`, `SESSION_CLOSED`, `AUTH_FAILED`, `PROTOCOL_VERSION_UNSUPPORTED`, `STALE_REVISION`, `IDEMPOTENCY_CONFLICT`, `CONFIRMATION_REQUIRED`, `PERMISSION_DENIED`, `INVALID_OPERATION`, `VALIDATION_UNKNOWN_FIELD`, `QUEUE_FULL`, `FRAME_TOO_LARGE`, `RESYNC_REQUIRED`, `SESSION_BUSY`, `TRANSPORT_ERROR`, `OUTCOME_UNKNOWN` (este ultimo generado por clientes cuando una mutacion pudo quedar incierta por perdida de conexion/timeout). Todos los errores de protocolo llevan `{code,message,field?,retryable,details?}` y el sobre incluye `revision`, `stateVersion`, `eventSeq`.
- El `transport` abstracto (`ITransportServer`/`IConnection`) permite implementar Unix domain sockets en el futuro sin cambiar el protocolo JSON/framing.
