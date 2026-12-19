# CLIENT_INTEGRATION_GUIDE - GUI, CLI, API, SDK y C++ sobre sesiones compartidas (Fase 2B.2)

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Estado:** implementado y probado en Fase 2B.2 (aprobada, commit `9624806`) y ampliado en Fase 2B.3 (2026-12-17, Live Agent Follow, pendiente de aprobacion) con presencia `session.clients` (`clients.v1`), detalle `details.simulate` en eventos `command`, helper SDK `clients()` y prueba real de OpenCode v2.5.0. El contrato de identidad/permisos/confirm se conserva.
- **Regla comun:** el cliente no elige `actor`/`permissions`/`confirm`; el daemon los deriva del token de sesion. Los tokens se leen de ficheros y no se imprimen en logs. Las operaciones destructivas remotas devuelven `CONFIRMATION_REQUIRED` hasta 2B.9. Los clientes no deben reintentar automaticamente mutaciones con resultado incierto (`OUTCOME_UNKNOWN`).

---

## 1. Arrancar el daemon

```powershell
# Token de daemon por defecto: %LOCALAPPDATA%\DAWAI\daemon.token
.\build\core-release\Release\dawai-core.exe --pipe dawai-core

# Pipe y token-file explicitos + directorios iniciales permitidos para save/render
.\build\core-release\Release\dawai-core.exe --pipe dawai-test `
  --token-file C:\temp\dawai\daemon.token --allow-dir C:\temp\dawai\proyectos
```

- Solo named pipes locales con ACL del usuario actual + SYSTEM (`PIPE_REJECT_REMOTE_CLIENTS`); no hay TCP/red.
- `FILE_FLAG_FIRST_PIPE_INSTANCE` evita un segundo daemon en el mismo pipe. `dawai-studio --auto-start-daemon` detecta el pipe antes de lanzar el proceso.
- El fichero de token de daemon se crea con DACL privada. El daemon no escribe tokens en logs.

## 2. CLI `dawai-client`

Flags globales: `--pipe NOMBRE`, `--token-file RUTA`, `--session ID`, `--session-token-file RUTA` (repetible para `list-sessions`), `--resume-token-file RUTA`, `--profile owner|editor|restricted`, `--label TEXTO`.

Comandos:

```powershell
$cli = ".\build\core-release\Release\dawai-client.exe"
$cli --pipe dawai-core --token-file C:\temp\dawai\daemon.token `
  create-session --name "Sesion compartida" --token-out C:\temp\dawai\session.token `
  --resume-token-out C:\temp\dawai\studio.resume
# JSON: sessionId, clientId, connectionId, actor, profile, resumeToken (o ruta si se pidio fichero), revision, eventSeq
# No imprime sessionToken si se paso --token-out.

$cli --pipe dawai-core --token-file C:\temp\dawai\daemon.token `
  --session ses_... --session-token-file C:\temp\dawai\session.token `
  --resume-token-file C:\temp\dawai\editor.resume --profile owner session-info
# Identidad, perfil, capabilities, revision, eventSeq (sin tokens)

$cli ... --session ses_... --session-token-file ... request track.create '{"kind":"midi","name":"Piano"}' --expected-revision 0 --op-id op-1
$cli ... request system.batch '{"commands":[{"command":"transport.set_tempo","params":{"bpm":128}}]}'
$cli ... --simulate request track.create '{"kind":"midi","name":"DryRun"}'
$cli ... poll-events --since 0 --limit 100
$cli ... snapshot            # snapshot coherente paginado
$cli ... telemetry           # posicion/tempo/audio/outputPeak/jobs/dirty
$cli ... list-grants
$cli ... grant-path C:\temp\dawai\proyectos --ttl 0
$cli ... issue-token --profile editor --label agente --token-out C:\temp\dawai\editor.token
$cli ... detach              # cierra el pipe sin cerrar la sesion; conserva resumeToken en fichero
$cli ... close-session       # solo owner; destruye la sesion en el daemon
$cli --pipe dawai-core --token-file ... list-sessions C:\temp\dawai\session.token
$cli --pipe dawai-core --token-file ... shutdown-daemon
```

Notas:

- `list-sessions` solo muestra sesiones cuyos tokens de sesion se pasan (o la sesion propia adjunta). El token de daemon por si solo no lista ni gestiona sesiones ajenas.
- `create-session`/`session.attach` escriben el `resumeToken` actualizado en `--resume-token-file`; en reconexiones se reenvia para conservar `clientId`/`actor` e idempotencia.
- `--expected-revision`, `--op-id` y `--simulate` se envian en el sobre `request`. Un `STALE_REVISION` o `IDEMPOTENCY_CONFLICT` devuelve JSON estructurado y exit code 1.

## 3. `daw.exe serve` (API JSONL)

### 3.1 Standalone (sin cambios de contrato)

```powershell
.\build\core-release\Release\daw.exe serve --no-audio --allow read,edit,export,file --allow-dir C:\proyectos
```

Una linea JSON por peticion: `{"id":1,"command":"track.create","params":{...},"permissions":[...],"simulate":false}`. `permissions` solo puede restringir el perfil del proceso; `actor`/`confirm` se ignoran (`confirm=false`).

### 3.2 Conectado a una sesion del daemon

```powershell
# Adjuntar a sesion existente
.\build\core-release\Release\daw.exe serve --connect --pipe dawai-core `
  --token-file C:\temp\dawai\daemon.token --session ses_... `
  --session-token-file C:\temp\dawai\session.token `
  --resume-token-file C:\temp\dawai\api.resume --label local-api --profile owner

# Crear sesion desde el proceso API (escribe tokens en ficheros, nunca stdout)
.\build\core-release\Release\daw.exe serve --connect-create --session-name "API" `
  --pipe dawai-core --token-file C:\temp\dawai\daemon.token `
  --session-token-out C:\temp\dawai\session.token --resume-token-out C:\temp\dawai\api.resume
```

Sobre de entrada: `{"id":1,"command":"...","params":{...},"expectedRevision":N,"opId":"...","simulate":false}`. Campos `permissions`/`actor`/`confirm` no se reenvian; manda el perfil del token.

Respuesta: `{"id":1,"command":"...","ok":true|false,"revision":N,"stateVersion":M,"eventSeq":E,"idempotentReplay":true?,"result":...}` o `"error":{"code","message","field"?,"retryable","details"?}`.

Comandos meta conectados (no pasan por el `Dispatcher`): `session.status` (modo, conexion, identidad, perfil, permisos, capabilities, revision, eventSeq, session info y telemetria), `session.info`, `session.snapshot` (snapshot coherente), `session.events`/`events.poll` (`{"sinceSeq":N,"limit":M}` -> eventos, `resyncRequired` si hubo eviccion), `telemetry.get`. Ademas cualquier comando real del catalogo (`system.batch` atomico, `project.get`, `track.*`, `midi.*`, ...).

Errores de transporte: si se pierde el daemon durante una peticion, la respuesta es `TRANSPORT_ERROR` (lectura/simulate) o `OUTCOME_UNKNOWN` (mutacion, resultado incierto). El proceso no reenvia la peticion; en la siguiente peticion intenta un reattach seguro con el `resumeToken` guardado (no crea sesiones nuevas).

## 4. SDK Python (`sdk/python/dawai.py`)

Dos clientes:

- `DawClient`: standalone historico (`daw.exe serve` o `bridge_pipe` + `bridge_token`); `call(command, params, confirm, simulate, permissions)`, `project()`, `tracks()`, `close()`.
- `SharedSessionClient`: sesion compartida por named pipe.

```python
import sys
sys.path.insert(0, r"C:\ruta\DAW\sdk\python")
from dawai import SharedSessionClient, SessionEventStream, DawError

c = SharedSessionClient(
    pipe_name="dawai-core",
    token_file=r"C:\temp\dawai\daemon.token",
    session_id="ses_...",                 # o None si create_session
    session_token_file=r"C:\temp\dawai\session.token",
    resume_token_file=r"C:\temp\dawai\editor.resume",
    label="mi-agente", profile="editor",
)
c.connect_and_attach()                    # connect + hello + attach (reanuda si hay resumeToken)
# o para crear: c.connect(); c.create_session("Mi sesion", audio=False)

try:
    print(c.status())                     # connected/attached/sessionId/clientId/actor/profile/caps/revision/eventSeq
    rev = c.revision
    tr = c.call("track.create", {"kind": "midi", "name": "Piano"},
                expected_revision=rev, op_id="crear-piano-1")
    c.call("midi.create_clip", {"trackId": tr["id"], "name": "Riff", "lengthTicks": 7680})
    # Lote atomico (una revision, un ChangeSet)
    c.call_batch([
        {"command": "transport.set_tempo", "params": {"bpm": 126}},
        {"command": "midi.add_note", "params": {"trackId": tr["id"], "clipId": 1,
                                                "pitch": 60, "startTick": 0, "lengthTicks": 240}},
    ], expected_revision=c.revision, op_id="lote-1")
    snap = c.snapshot()                   # {sessionId, revision, stateVersion, eventSeq, project}
    ev = c.poll_events(since_seq=0, limit=100)   # events, nextSeq, lastSeq, firstAvailableSeq, resyncRequired
    tel = c.telemetry()
    print(c.session_info(), c.list_grants(), c.list_sessions())
except DawError as e:
    print(e.code, e.message, e.field, e.revision, e.event_seq, e.details)  # error estructurado
```

- Errores: `DawError` lleva `code`, `message`, `field`, `retryable`, `details`, `revision`, `event_seq`, `idempotent_replay`.
- Replay idempotente: repetir `call`/`request` con el mismo `opId` y mismo contenido (`params`, `expectedRevision`, `simulate`) devuelve el resultado original con `idempotentReplay=true`; distinto contenido -> `IDEMPOTENCY_CONFLICT`. La huella incluye `expectedRevision`.
- `reconnect()`: cierra el pipe, reconecta y adjunta con el `resumeToken` del servidor; conserva `clientId`/`actor` y lanza `IDENTITY_MISMATCH` si el servidor asignara otro cliente. No reenvia peticiones pendientes.
- `disconnect()` / `close()`: cierran solo el pipe local; **no cierran la sesion**. `detach()` hace `session.detach` + cierre local. `close_session()` es destructivo y requiere owner.
- `grant_path(path, ttl_seconds=0)`, `revoke_path(grant_id)`, `issue_token(profile, label)`, `list_sessions(tokens)` estan disponibles para owner.

### Stream de eventos push en Python

```python
stream = SessionEventStream(c.pipe_name, c.daemon_token, c.session_id, c.session_token,
                            c.resume_token, since_seq=c.event_seq, topics=["*"], label="eventos")
try:
    stream.start()                        # lanza DawError("RESYNC_REQUIRED") si sinceSeq fue eviccionado
    ev = stream.get_event(timeout=2.0)    # ChangeSet/evento; lanza RESYNC_REQUIRED o SESSION_CLOSED
finally:
    stream.stop()                         # cierre no bloqueante (lector con PeekNamedPipe)
```

Tras `RESYNC_REQUIRED`: `c.snapshot()`, fijar `c.event_seq` al `eventSeq` del snapshot y reabrir el stream desde ahi.

### Runner conectado

```powershell
python sdk\python\runner.py mi_script.py --pipe dawai-core --token-file C:\temp\dawai\daemon.token `
  --session ses_... --session-token-file C:\temp\dawai\session.token `
  --resume-token-file C:\temp\dawai\script.resume --profile editor
```

Inyecta `daw` como `SharedSessionClient` (o `DawClient` en modo standalone) y `DawError`, `SessionEventStream`, etc.

## 5. `daw.exe mcp` conectado

Ver `MCP_SHARED_SESSION_GUIDE.md` para configuracion OpenCode y detalles de herramientas. Resumen:

```powershell
.\build\core-release\Release\daw.exe mcp --connect --pipe dawai-core `
  --token-file C:\temp\dawai\daemon.token --session ses_... `
  --session-token-file C:\temp\dawai\session.token `
  --resume-token-file C:\temp\dawai\mcp.resume --label agente --profile owner
```

Sin `--connect` (o con `--standalone`) arranca el servidor MCP standalone historico con `Dispatcher`/`Project` local y `--allow`/`--allow-dir`.

## 6. DAWAI Studio (Qt)

```powershell
# Standalone (comportamiento Fase 2)
.\build\qt-release\Release\dawai-studio.exe --no-audio --smoke-test
.\build\qt-release\Release\dawai-studio.exe --project tests\fixtures\phase2_demo.daw.json

# Conectado a una sesion existente
.\build\qt-release\Release\dawai-studio.exe --connect --daemon-pipe dawai-core `
  --daemon-token-file C:\temp\dawai\daemon.token --session ses_... `
  --session-token-file C:\temp\dawai\session.token --resume-token-file C:\temp\dawai\studio.resume `
  --label "DAWAI Studio" --profile owner

# Crear sesion nueva (owner) y auto-arrancar dawai-core si el pipe no existe
.\build\qt-release\Release\dawai-studio.exe --connect --create-session --session-name "Studio"`
  --daemon-pipe dawai-core --daemon-token-file C:\temp\dawai\daemon.token `
  --session-token-file C:\temp\dawai\studio-session.token `
  --resume-token-file C:\temp\dawai\studio.resume --auto-start-daemon --no-audio
```

La shell de validacion QML muestra estado de conexion/modo/sesion/perfil/actor/revision/eventSeq y ofrece `Reconectar`, `Resincronizar`, `Cerrar sesion`. Cerrar Studio **no** apaga el daemon ni cierra la sesion: los cambios siguen en el daemon y al reabrir con el mismo `--resume-token-file` se reanuda el mismo cliente logico y se reconstruye el proyecto por snapshot.

## 7. Cliente C++ (`CoreClient` / `SessionEventStream`)

```cpp
#include "client/CoreClient.hpp"
#include "client/SessionEventStream.hpp"

daw::client::CoreClient c;
std::string err;
c.connect("dawai-core", daemonToken, "mi-cliente", err);
daw::client::Reply r;
c.attachSession(sessionId, sessionToken, "mi-cliente", r, resumeToken); // resumeToken opcional
daw::client::RequestOptions o;
o.expectedRevision = c.revision();
o.opId = "op-1";
c.request("track.create", params, o, r);   // r.ok, r.result, r.error{code,message,field}, r.revision, r.eventSeq, r.idempotentReplay
// snapshot paginado coherente:
daw::json::Value snap;
c.fetchSnapshot(snap, err, 3);
// eventos push en un pipe dedicado:
daw::client::SessionEventStream stream;
daw::client::EventStreamCallbacks cb;
cb.onEvent = [](const daw::json::Value& ev) { /* changeset/command/session... */ };
cb.onGap = [](const daw::json::Value& msg) { /* RESYNC_REQUIRED / session_closed */ };
std::string serr, scode;
stream.start("dawai-core", daemonToken, sessionId, sessionToken, c.resumeToken(), "cliente.events",
             c.eventSeq(), {"*"}, cb, serr, &scode);
```

## 8. Politicas de conflicto y errores recomendadas

| Situacion | Respuesta del servidor | Accion del cliente |
|---|---|---|
| Revision local obsoleta en mutacion | `STALE_REVISION` (campo `expectedRevision`) | No reintentar sola; pedir snapshot/estado, reconciliar y reintentar con nueva revision si procede |
| Mismo `opId` mismo contenido | `ok` + `idempotentReplay:true` | Tratar como exito ya aplicado; no duplicar UI |
| Mismo `opId` contenido distinto | `IDEMPOTENCY_CONFLICT` | Generar nuevo `opId` si es una operacion nueva |
| Perdida de conexion durante mutacion | `OUTCOME_UNKNOWN` | Consultar snapshot/revision; no reenviar a ciegas |
| Gap/eviccion de eventos | `event.gap` / `resyncRequired:true` | Pedir snapshot, fijar cursor, reabrir stream |
| Destructivo remoto | `CONFIRMATION_REQUIRED` | Mostrar aviso claro; aprobaciones llegan en 2B.9 |
| Permiso insuficiente | `PERMISSION_DENIED` | Pedir token de perfil adecuado al owner; nunca elevar en cliente |
| Daemon ausente/auth/version | estados `DaemonUnavailable`/`AuthError`/`VersionIncompatible` en GUI; errores en CLI/SDK | Revisar pipe/token/capabilities; no crear sesiones nuevas silenciosamente |

## 9. Seguridad y almacenamiento de tokens

- Guarde tokens en ficheros con ACL del usuario actual (p. ej. bajo `%LOCALAPPDATA%\DAWAI\`), nunca en argumentos de linea de comandos ni en repositorios.
- `dawai-client`/SDK escriben los ficheros que se le indiquen; el daemon y la GUI usan escritura privada para los que crean.
- `resumeToken` no es un token de sesion: por si solo no permite abrir otro proyecto; esta ligado a la credencial y perfil con que se emitio.
- Las ACL y tokens protegen frente a otros usuarios y errores de cliente, no frente a malware ejecutandose como el mismo usuario.


## 8. Live Agent Follow: que necesita saber un cliente (Fase 2B.3)

- **No hay API de "follow" para el agente:** Live Follow es presentacion local de Studio. Los agentes siguen usando los mismos comandos (`request`/`tools/call`/`call_batch`) con `expectedRevision`, `opId`, `simulate`, permisos del token y `confirm=false`. No se anade ningun campo de control de UI ni de "detener/ceder" (eso sera 2B.9).
- **Identidad y presencia:** `session.clients` (RPC control, requiere sesion adjunta; capability aditiva `clients.v1`) devuelve `{sessionId, clients:[{clientId, actor, profile, label, connected, activeConnections}]}`. El SDK Python expone `SharedSessionClient.clients()`. `label` es metadato declarado por el cliente (<=128; Studio lo sanea y acota a 64 para mostrar); no es prueba de identidad ni permisos. El actor/clientId/profile siempre los emite el servidor.
- **Eventos que observa Studio:** todos los eventos reales del journal (`changeset`, `command`, `session`, `permission`). Los `command` incluyen ahora `details.simulate` (bool), `details.expectedRevision` y `details.failedIndex` cuando aplica; los `changeset` no cambian de esquema. `simulate=true` no emite ChangeSet ni incrementa revision; replay idempotente emite `command` con `idempotentReplay:true`; conflicto `STALE_REVISION` emite `command` con `ok:false`/`errorCode` y `details.expectedRevision`; nunca se presenta como exito.
- **Etiquetas y texto:** los agentes pueden declarar `label` y `profile`; no se infiere proveedor/modelo/IA. Texto mostrado en actividad se acota/sanea; nunca se ejecuta ni se abre ninguna ruta por mostrarla. No se exponen tokens en eventos, logs ni UI.
- **Limites de presentacion:** actividad 200 grupos, highlights 256, agrupacion por lotes/ventana temporal (800 ms), historial del journal recuperado acotado (80 eventos) y marcado como historial; no es auditoria permanente ni replay/undo atribuido (2B.9).
- **OpenCode:** en este entorno se probo OpenCode CLI real v2.5.0 con configuracion MCP local (`opencode.json` con `daw.exe mcp --connect ... --label "OpenCode Agent" --profile editor`): llamo `session.status` y `track.create`, creo `"OpenCode Track"` y aparecio en `session.clients`. Evidencia en `phase2b3/opencode_e2e.{json,log}`; es una prueba puntual, no una certificacion de todos los proveedores/modelos. La configuracion reproducible sigue en `MCP_SHARED_SESSION_GUIDE.md`.
- **Operaciones musicales futuras:** toda funcionalidad de edicion nueva (Arrangement, fades, ripple, tempo map, freeze, etc.) debera tener equivalente MCP/API/CLI/SDK ademas de UI; ver `ARRANGEMENT_FEATURE_SPECIFICATION.md`. 2B.3 no implementa ninguna.

---

## Actualizacion Fase 2B.6 (2026-12-19)

Clientes pueden crear/editar dispositivos FX Grid y automatizacion `fxgridParam`/`fxgridMacro`; los clientes GUI reciben ChangeSets `fxgrid` incrementales y el snapshot incluye `fxGrids`/`masterEffects`.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
