# SHARED_CORE_ARCHITECTURE - Nucleo compartido y daemon local (Fases 2B.1 + 2B.2)

- **Fecha:** 2026-12-17 (actualizado tras Fase 2B.2)
- **Rama:** `feature/qt6-migration`
- **Alcance:** Fases **2B.1 (aprobada, commit `ae68003`)** y **2B.2 (aprobada, commit `9624806`)**; **2B.3 aprobada** (`67e5e0f`) amplia la presentacion (Live Follow). La Fase 2B.2 migra GUI Qt (transporte IPC + modelos incrementales), MCP (`daw.exe mcp --connect`), API (`daw.exe serve --connect`), CLI y SDK Python a la **misma sesion compartida** del daemon, con ChangeSets derivados del estado, suscripciones push en named pipe dedicado, snapshots paginados/coherentes, reconexion segura con identidad logica resumible y demo real multi-proceso. **Nota de estado tras 2B.4 (2026-12-18):** `dawgraph`/`dawdsp` existen ya como librerias aisladas C++20 sin Qt (validacion/compilador/runtime/serializacion/publicacion, 23 nodos nativos y demo headless); se integran en 2B.5 como RoutingGraph autoritativo en `Project` v8, `dawai-core`, `BlockRenderer`/WASAPI/render offline y MCP/API/CLI/SDK/Qt (Routing Grid); FX/Sound Grid siguen en 2B.6-2B.7. **No** se implementan 2B.6-2B.10 ni Fase 3. El formato de proyecto pasa a **v8** en 2B.5 (v7 si no hay perdida) y el protocolo/daemon de 2B.1/2B.2 se conserva con propagacion de `details` y metadatos de routing en snapshot. **Actualizacion 2B.5 (2026-12-18):** Routing Grid ejecutada y pendiente de aprobacion: `Project.routing` autoritativo en formato v8 (v7 si no hay perdida), 16 comandos `routing.*` (total 180), `Error.details` propagado por CoreClient/daemon/MCP/IpcTransport/ControlWorker/`src/main.cpp`, ChangeSets `routing_node`/`routing_connection` y snapshot con metadatos canonicos en la primera pagina. Se preservan permisos de servidor, `confirm=false`, revisiones, idempotencia y seguridad IPC; no se inician 2B.6-2B.10 ni Fase 3.
- **Documentos relacionados:** `SESSION_AND_EVENT_MODEL.md`, `COMMAND_TRANSPORT_ARCHITECTURE.md`, `CLIENT_INTEGRATION_GUIDE.md`, `MCP_SHARED_SESSION_GUIDE.md`, `PHASE_2B2_REPORT.md`, `LEARNING_GUIDE_PHASE_2B2.md`, `IPC_PROTOCOL.md`, `SECURITY_CHANGES_2B1.md`, `PHASE_2B1_REPORT.md`, `LEARNING_GUIDE_PHASE_2B1.md`, `PHASE_2B_AUDIT.md`, `PHASE_2B_IMPLEMENTATION_PLAN.md`, evidencia en `phase2b1/` y `phase2b2/`.

---

## 1. Vision implementada

`dawai-core` es un proceso local headless en C++20 **sin Qt** que posee sesiones de proyecto. Cada sesion tiene **un hilo de control propio** que es el unico dueno de su `Dispatcher`, `Project`, historial/undo, revisiones y `WasapiEngine` (si la sesion pidio audio). Los clientes se conectan por **named pipe local de Windows** con ACL del usuario actual; nunca por red. Varios clientes independientes pueden adjuntarse a la misma sesion usando tokens de sesion emitidos por el servidor y perfiles de permisos (`owner`, `editor`, `restricted`).

La comunicacion es solicitud/respuesta con framing de longitud + JSON UTF-8 estricto, autenticacion por token de daemon y token de sesion, `expectedRevision` opcional, `opId` idempotente, `simulate`, y errores estructurados.

**Actualizacion 2B.2:** el journal de eventos (anillo de 4096) ya no es solo poll: `ProjectSession` deriva **ChangeSets** del estado autoritativo antes/despues de cada mutacion (un ChangeSet por lote atomico), `ActivityJournal`/`EventJournal` soporta espera/gap, `events.subscribe` crea un pump push sobre un named pipe dedicado, `session.snapshot` sirve snapshots paginados/coherentes, `session.attach` admite `resumeToken` emitido por el servidor (identidad logica reanudable `clientId`/`actor` ligada a la credencial), `session.list` solo revela sesiones autorizadas por tokens y `daemon.shutdown` exige owner unico limpio o cero sesiones. GUI Qt, MCP, `daw serve`, CLI y SDK Python usan ya la misma sesion por IPC (`CommandTransport`/`IpcTransport`, `ConnectedMcpServer`, `runServeConnected`, `SharedSessionClient`); el modo standalone se conserva explicito.

El modo standalone existente (`daw.exe serve/mcp/render`, GUI Qt in-process, GUI Win32 `daw-gui`) sigue funcionando, con las correcciones de seguridad de 2B.1 documentadas en `SECURITY_CHANGES_2B1.md`.

---

## 2. Mapa de componentes y archivos

| Componente | Archivos | Responsabilidad |
|---|---|---|
| Tipos de sesion/perfiles | `src/core/session/SessionTypes.{hpp,cpp}` | `ProfileSpec` (`owner`/`editor`/`restricted`), `ClientIdentity`, `SessionInfo`, `EventRecord`, serializacion JSON de eventos |
| Revision | `src/core/session/Revision.hpp` | Contador monotono atomico de revision de sesion (`RevisionCounter`) |
| Grants de rutas | `src/core/session/PathGrants.{hpp,cpp}` | Canonicalizacion de rutas Windows (rechaza NUL, `\\?\`, `\\.\`, ADS/`:`, unidad relativa), resolucion de `..`, symlinks/junctions, contencion case-insensitive, grants con TTL/revocacion |
| Persistencia | `src/core/session/ProjectFileGuard.{hpp,cpp}` | `FileStamp` (tamano + FILETIME + SHA-256) y `ProjectFileLease` (bloqueo cooperativo entre procesos via archivo de lock `FILE_FLAG_DELETE_ON_CLOSE`) |
| Idempotencia | `src/core/session/IdempotencyCache.{hpp,cpp}` | Cache LRU acotada (1024 entradas) con TTL (300 s) en memoria, clave `(sesion, cliente, opId)` + huella de contenido |
| Journal | `src/core/session/EventJournal.{hpp,cpp}` | Anillo acotado (4096 eventos) con `seq` monotono independiente de la revision |
| Sesion | `src/core/session/ProjectSession.{hpp,cpp}` | Hilo de control unico; cola acotada (256) con `QUEUE_FULL`; sincroniza grants al `Dispatcher`; valida `expectedRevision`; aplica idempotencia; incrementa revision una vez por mutacion confirmada; publica eventos; hooks de audio/headless |
| Manager | `src/core/session/SessionManager.{hpp,cpp}` | Alta/baja de sesiones (max. 32), tokens de sesion (max. 128 por sesion), attach con identidad derivada por servidor, `issueToken`, `closeSession`, `shutdownAll`, `pruneIdle` seguro |
| Protocolo | `src/ipc/Protocol.{hpp,cpp}` | Version 1, frame max. 8 MiB, validacion UTF-8 estricta (sin NUL/sobrelargo/surrogados/truncados), parseo JSON estricto, errores estructurados |
| Seguridad IPC | `src/ipc/Security.{hpp,cpp}` | Tokens con `BCryptGenRandom` (CNG), comparacion en tiempo constante, formato de token, fichero privado con DACL del usuario actual (+ SYSTEM) |
| Transporte | `src/ipc/Transport.hpp`, `src/ipc/NamedPipeTransport_Win32.{hpp,cpp}` | Interfaz `ITransportServer`/`IConnection` (preparada para Unix domain sockets futura) e implementacion named pipe Win32: DACL usuario+SYSTEM, `PIPE_REJECT_REMOTE_CLIENTS`, `FILE_FLAG_FIRST_PIPE_INSTANCE`, max. 32 conexiones, lectura/escritura con timeout de cliente, cierre seguro |
| Daemon | `src/daemon/main.cpp` (target `dawai-core`) | Proceso consola C++20 sin Qt; handshake/auth; dispatch de mensajes de sesion; rechazo de campos de elevacion; apagado ordenado; token-file privado |
| Cliente C++ | `src/client/CoreClient.{hpp,cpp}` (lib `dawclient`) | Cliente sincrono reutilizable con mutex interno: connect/hello, sesiones, tokens, grants, request, events, close/shutdown |
| CLI cliente | `src/client/main.cpp` (target `dawai-client`) | Utilidad de linea de comandos para arrancar sesiones, emitir tokens a fichero, pedir comandos, conceder/revocar rutas, consultar eventos y cerrar |
| Noyau modificado | `src/core/Commands.{hpp,cpp}`, `src/audio/Wasapi.{hpp,cpp}`, `src/audio/SnapshotChannel.hpp`, `src/plugins/*Host.*`, `src/ui/bridge/ControlWorker.cpp`, `src/main.cpp`, `src/ai/McpServer.*` | Transacciones/revision/publicacion unicas, seguridad de rutas/extensiones/serve/MCP, snapshot publication base y correcciones de carreras |
| Tests | `tests/tst_daemon.cpp` (target `tst_daemon`, CTest) y `tests/tests.cpp` | Pruebas unitarias + daemon real + flujo funcional obligatorio + concurrencia/crash/audio real; suite previa de 516 checks |
| ChangeSets (2B.2) | `src/core/session/ChangeSet.{hpp,cpp}` | Diff autoritativo `Project` antes/despues -> cambios tipados por entidad/topic, reset de proyecto, `requiresRefresh`/truncado de notas, JSON de ChangeSet con metadatos batch/actor/cliente/opId |
| Transporte GUI (2B.2) | `src/ui/bridge/{BridgeTypes,CommandTransport,InProcessTransport,IpcTransport}.{hpp,cpp}` | Contrato asincrono comun; standalone in-process y sesion compartida por IPC en hilo worker dedicado + stream de eventos + watchdog de timeout/reconexion/estados |
| Cliente C++/eventos (2B.2) | `src/client/{CoreClient,SessionEventStream}.{hpp,cpp}` | `resumeToken`/`capabilities`/snapshot paginado coherente/list/telemetry; stream push dedicado en hilo lector |
| MCP conectado (2B.2) | `src/client/ConnectedMcpServer.{hpp,cpp}`, `src/main.cpp` | Fachada MCP stdio sobre `CoreClient` sin `Project`/`Dispatcher` local, mismas herramientas + meta `session.status/snapshot/events`, notificaciones de eventos |
| GUI/API/SDK conectados (2B.2) | `src/ui/*`, `src/client/main.cpp`, `sdk/python/dawai.py` | Modelos incrementales Qt, `daw serve --connect`, CLI ampliada, `SharedSessionClient`+`SessionEventStream` Python |
| Tests 2B.2 | `tests/tst_sync.cpp`, `tests/qt/tst_shared_session.cpp`, `tests/python/test_shared_session.py`, `tests/bench_2b2.cpp`, `bench_studio_shared` | ChangeSets/batch/gap/slow/resume/conflictos/permisos/shutdown; GUI incremental + estados + MCP/API/SDK reales; demo 22 pasos con audio/persistencia; benchmarks |

---

## 3. Modelo de hilos y propiedad

```text
Hilo(s) de conexion IPC (un hilo por conexion aceptada, max. 32)
  - leen frames, validan protocolo/autenticacion, construyen RequestInput
  - llaman ProjectSession::submit(...) y esperan la respuesta
  - escriben la respuesta en SU conexion (un cliente lento solo bloquea su hilo)
        |
        v  cola acotada (256) del ProjectSession
Hilo de control UNICO por sesion (ProjectSession::runLoop)
  - unico propietario de Dispatcher, Project, undo/redo, revision, idempotencia,
    PathGrants sincronizados, EventJournal y WasapiEngine
  - ejecuta Dispatcher::execute una vez por peticion (o system.batch como una
    transaccion unica) y publica el snapshot al motor
        |
        +--> Hilo RT WASAPI (solo si la sesion pidio audio=true)
        |      - adopta snapshot inmutable en frontera de bloque (SnapshotChannel)
        |      - nunca destruye snapshots/renderers/plugins ni toma locks bloqueantes
        |
        +--> Hilos de jobs del Dispatcher (render/analisis)
        |      - trabajan sobre una copia del Project; actualizan Job bajo Job::mutex
        |
        +--> Puente de extensiones (subproceso Python aislado)
               - conexion local autenticada por token; las peticiones se encolan y
                 se ejecutan serializadas en el hilo de control (nunca en el hilo
                 del pipe)
```

**Invariantes:**

1. Ningun otro hilo llama `Dispatcher::execute`, toca `Project` ni el historial de la sesion.
2. Las conexiones IPC solo validan, encolan y responden; no ejecutan logica musical.
3. Los jobs no mutan el `Project` vivo: reciben una copia/snapshot.
4. El hilo de audio solo lee del `BlockRenderer` activo (snapshot inmutable preparado fuera de RT) y escribe picos/posicion en atomos.
5. Los snapshots retirados y los editores nativos se cierran/destruyen fuera del hilo RT (hilo de control o runner del hilo GUI propietario del editor).
6. `SessionManager` y las conexiones pueden consultar `revision()`/`info()`/`hasActiveJobs()` de forma segura mediante atomos/mutex; nunca leen `Project` directamente.

---

## 4. Ciclo de vida de sesiones, clientes y daemon

- **Arranque:** `dawai-core [--pipe NOMBRE] [--token-file RUTA] [--allow-dir RUTA]... [--idle-timeout SEGUNDOS]`.
  - Token de daemon: se lee de `--token-file`; si no existe se genera con CNG (32 bytes -> 64 hex) y se escribe con DACL restringida al usuario actual (+ SYSTEM). Si existe se intenta restringir su ACL. El token nunca se escribe en logs; solo se registra la ruta del fichero.
  - `--allow-dir` concede directorios iniciales a cada sesion nueva (canonicalizados). Sin `--allow-dir`, una sesion no tiene acceso a archivos hasta que un `owner` conceda rutas con `session.grant_path`.
  - `--idle-timeout` es configurable y por defecto **0 (desactivado)**. `pruneIdle` nunca cierra una sesion con clientes conectados, jobs activos, reproduccion, cambios sin guardar (`dirty`) o cierre en curso.
- **Crear sesion:** `session.create` crea una sesion vacia (opcionalmente `audio:true` para abrir `WasapiEngine` en su hilo de control; si no hay dispositivo la sesion sigue sin audio y `audioReady=false`). Devuelve `sessionId` y `sessionToken` (owner inicial). El cliente queda adjuntado como `owner`.
- **Emitir tokens:** solo un `owner` puede llamar `session.issue_token` con perfil `owner|editor|restricted` y etiqueta. Cada conexion que se adjunta recibe un `clientId` aleatorio y un `actor` derivado por el servidor (`client:<clientId>`); la etiqueta es solo metadato.
- **Adjuntar:** `session.attach` valida `sessionToken` en tiempo constante contra los tokens de la sesion y adjunta la conexion con el perfil asociado. Los clientes pueden desconectarse y reconectarse con el mismo token mientras la sesion siga viva; los cambios de proyecto y la revision persisten en la sesion.
- **Desconexion de cliente:** al cerrarse una conexion se descuenta su presencia de la sesion; la sesion **no se cierra** automaticamente. Puede quedar viva sin clientes (hasta cierre explicito, apagado del daemon o idle timeout configurado y seguro).
- **Cierre de sesion:** solo `owner` (`session.close`); detiene el hilo de control, drena la cola, detiene el audio, cancela/une jobs y libera el lease de persistencia. Devuelve la ultima revision/eventSeq.
- **Apagado del daemon (2B.2):** `daemon.shutdown` sin sesiones activas esta permitido con cualquier conexion autenticada por token de daemon. Con sesiones activas requiere que el solicitante sea `owner` de su sesion, sin otros clientes logicos, cambios sin guardar, jobs activos ni reproduccion, y que ninguna otra sesion tenga clientes/cambios/jobs/reproduccion; si no -> `PERMISSION_DENIED`/`SESSION_BUSY`. Las conexiones RPC+stream del mismo `clientId` cuentan como un cliente logico. El daemon sigue vivo tras cerrar clientes o sesiones (el cierre de Studio no lo apaga ni descarta cambios); nunca guarda ni descarta cambios silenciosamente.

---

## 5. Transacciones, revisiones, publicacion y idempotencia

### 5.1 Ejecucion transaccional (nucleo `Dispatcher`)

- `Dispatcher::execute`/`executeBatch` pasan por `executeInternal`. Las mutaciones toman una instantanea previa (proyecto, undo/redo, version, estado de biblioteca/learning/extensiones/plugins, etc.), ejecutan el handler y confirman **una sola vez**:
  - `stateVersion_` aumenta exactamente 1 por operacion mutante confirmada;
  - se apila **un** undo (salvo `project.create/load/load_backup/history.undo/redo`);
  - se llama `afterMutation()` una sola vez (publicacion al motor);
  - si el handler falla, se hace rollback completo (estado, `stateVersion_`, undo/redo, permisos de directorio, preview, etc.);
  - si la publicacion al motor falla, se hace rollback logico y se devuelve `PUBLISH_FAILED`; nunca se ignora el error.
- `system.batch` se trata como **una transaccion** en `handle("system.batch")`; los subcomandos se ejecutan con `executeNested` (sin snapshot/undo/revision/publicacion propios, sin recursion; profundidad max. 8; `system.batch` no anidable). Un fallo en el indice `i` hace rollback total y devuelve `failedIndex: i` en `error.details`.
- `tutor.apply` y `library.preview` usan ejecucion anidada en lugar de reentrar `Dispatcher::execute`.
- `simulate`: toma instantanea, ejecuta el handler (con guardas para efectos externos), hace rollback siempre y devuelve el resultado marcado `simulated`; no modifica proyecto/undo/estado, no publica, no incrementa revision ni escribe archivos (guardas en `project.save`, renders, stems, process_stretch, library.*, recording.*, plugin.scan/open_editor/close_editor/save_state, audio.preview/library.stop_preview, extensions.call; `extensions.call`, `recording.*` y `plugin.scan` devuelven `INVALID_OPERATION` si se intentan simular).
- **Efectos externos no reversibles:** escrituras de archivo de `project.save`, renders/MP3/stems, grabaciones, jobs, previews y llamadas a extensiones no pueden deshacerse con el rollback logico. Se documenta explicitamente; no se promete exactamente-una-vez para efectos externos ni entre caidas.

### 5.2 Revision de sesion, `stateVersion` y `eventSeq`

- **`revision`:** contador de sesion (`RevisionCounter`, atomico). Empieza en 0. `ProjectSession` lo incrementa **una vez** cuando `Dispatcher` confirma una mutacion (`stateVersion` posterior > anterior). Lecturas, `simulate`, `project.save`, render/export y cambios de transporte no incrementan la revision. `project.load`/`create` incrementan una vez.
- **`stateVersion`:** version interna del `Dispatcher`/proyecto; se expone en respuestas y se mantiene sincronizada en un atomico de sesion para consultas desde conexiones. No debe confundirse con estado de transporte (posicion/play/stop) ni con `eventSeq`.
- **`eventSeq`:** secuencia monotona del `EventJournal` de la sesion (independiente de la revision); cada comando/evento registrado recibe un `seq` nuevo, tambien los fallos y replays idempotentes. El journal es un anillo de 4096 entradas en memoria.
- **`expectedRevision`:** si se envia y no coincide con la revision actual antes de ejecutar (tras comprobar idempotencia), se devuelve `STALE_REVISION` con la revision actual y sin efectos. La respuesta incluye siempre `revision`, `stateVersion`, `eventSeq`.
- **Idempotencia:** `opId` opcional (1..128 chars). Clave aislada por `(sessionId, clientId, opId)`; huella de contenido = comando + `simulate` + `expectedRevision` + JSON de `params`; mismo `opId` con contenido distinto -> `IDEMPOTENCY_CONFLICT`. Se cachean solo respuestas **exitosas**; un reintento devuelve el resultado original con `idempotentReplay:true` sin nueva mutacion/revision, pero con la revision actual en el sobre. La cache es LRU/TTL en memoria (1024 entradas / 300 s por sesion), **no persiste** entre reinicios del daemon y no hay promesa de exactly-once entre procesos/caidas. Operaciones fallidas o efectos externos interrumpidos pueden reintentarse; usar `expectedRevision`/estado para reconciliar.
- **Transporte separado:** `transport.set_position/play/stop` no son mutaciones del proyecto ni entran en undo/revision; el estado de transporte vive en `Dispatcher`/`WasapiEngine` (posicion atomica, `playing_`, seek pendiente) separado del proyecto.

---

## 6. Seguridad y permisos (resumen; detalle en `IPC_PROTOCOL.md` y `SECURITY_CHANGES_2B1.md`)

- **Perfiles de servidor:**
  - `owner`: `read,edit,delete,file,export` + `canManageSession` + `canGrantPaths`.
  - `editor`: `read,edit,file,export` (sin `delete` ni gestion de sesion/rutas).
  - `restricted`: solo `read`.
- **Identidad:** `actor` siempre derivado por el servidor (`client:<clientId>`; `extension:<id>` en el puente de extensiones; `local-api`/`mcp` en modos standalone). Un cliente no puede declarar `actor`, `permissions` ni `confirm` en el sobre de peticion (`VALIDATION_UNKNOWN_FIELD`); los campos dentro de `params` se validan contra el esquema del comando.
- **Confirmaciones sensibles:** en 2B.1 daemon/MCP/`serve`/puente de extensiones fijan `confirm=false`; no se puede autoconfirmar una operacion destructiva. Las aprobaciones de servidor se implementan en 2B.9; mientras tanto las operaciones destructivas que exigen confirmacion devuelven `CONFIRMATION_REQUIRED` (ademas de requerir permiso `delete`).
- **Rutas:** `PathGrants` canonicaliza cada ruta (resuelve `..`, symlinks/junctions, normaliza unidad/separadores) y aplica contencion case-insensitive por directorio. Se rechazan NUL, prefijos extendidos/dispositivo (`\\?\`, `\\.\`), `:` adicionales (ADS) y unidades relativas. `Dispatcher` ya **no** concede el directorio de trabajo implicitamente; `project.save/load` ya no conceden el directorio padre automaticamente. `allowDir`/grants son explicitos y revocables (`session.revoke_path` se sincroniza antes de cada peticion; `Dispatcher::revokeDir` retira permisos en standalone). Se aplica la misma politica a `pathAllowed` en todos los comandos, al manifiesto/entry de extensiones y al escaneo de plugins (cada archivo se canonicaliza y debe permanecer dentro del directorio permitido).
- **Puente de extensiones:** se elimino el antiguo TCP loopback sin autenticacion. Cada llamada `extensions.call` crea un named pipe local con ACL de usuario, token aleatorio de un solo uso y un subproceso aislado (`run_extension.py --bridge-pipe ... --bridge-token ...`). Las peticiones del subproceso se ejecutan serializadas en el hilo de control con los permisos efectivos (interseccion de permisos de la extension con los del llamante), actor `extension:<id>`, `confirm=false`, sin `system.batch`; el archivo temporal de parametros usa DACL privada; cola de peticiones del puente acotada (64) y timeout de 30 s.
- **Transporte local:** named pipe `\\.\pipe\<nombre>`, DACL solo usuario actual + SYSTEM, `PIPE_REJECT_REMOTE_CLIENTS`, `FILE_FLAG_FIRST_PIPE_INSTANCE`, sin puertos TCP/HTTP/WebSocket. `No se aceptan conexiones remotas`.
- **Limites:** frame 8 MiB; 8 errores de parseo por conexion; max. 32 conexiones; max. 32 sesiones; max. 128 tokens/sesion; cola de sesion 256 (devuelve `QUEUE_FULL`); eventos max. 1000 por poll; journal 4096; cache idempotencia 1024/300 s; profundidad JSON 200; extensiones: cola 64 y timeout 30 s. Los clientes lentos solo bloquean su propio hilo de conexion.

---

## 7. Persistencia y proteccion de proyectos

- **Bloqueo cooperativo por ruta (`ProjectFileLease`):**
  - Archivo de lock en `%LOCALAPPDATA%\DAWAI\locks\project-<sha256(ruta canonica en minusculas UTF-16LE)>.lock` (o `%TEMP%\dawai-locks` si no hay `LOCALAPPDATA`). Se abre con `CreateFileW(..., share=0, OPEN_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE)`; otra sesion/proceso obtiene `ERROR_SHARING_VIOLATION` -> `PROJECT_LOCKED`.
  - Las sesiones daemon activan **lease persistente** (`Dispatcher::setPersistentProjectLock(true)`): mantienen el lock de su ruta de proyecto desde `project.load`/`project.save` hasta cerrar sesion, cambiar de proyecto (`project.load` a otra ruta / `project.create`) o apagar. Dos sesiones (o una sesion y un standalone) no pueden abrir/guardar simultaneamente el mismo proyecto.
  - Los `Dispatcher` standalone usan un lease **transitorio** durante `load`/`save` y lo liberan al terminar; conservan la huella de contenido para detectar modificaciones externas en guardados posteriores. Esto mantiene la compatibilidad de los tests y flujos standalone que cargan el archivo en otro `Dispatcher` despues de guardar.
  - El lock es cooperativo entre procesos DAWAI; si el proceso muere abruptamente el sistema operativo libera el handle (y el archivo se reutiliza/elimina al siguiente intento). No sustituye a un bloqueo de sistema de archivos frente a aplicaciones de terceros.
- **Deteccion de modificacion externa (`FileStamp`):** al cargar/guardar se registra ruta canonica + tamano + `FILETIME` de ultima escritura + SHA-256. Antes de sobrescribir un archivo conocido se recalcula la huella; si falta, cambio de tamano/fecha/hash o fue eliminado -> `EXTERNAL_MODIFICATION` (sin sobrescribir). Si se intenta guardar sobre un archivo existente que esta sesion no cargo/guardo -> `FILE_EXISTS` (evita sobrescritura silenciosa; guardar como nueva ruta). Un archivo nuevo se crea sin problema y los guardados posteriores de la misma sesion se permiten si la huella coincide.
- **Escritura atomica (`writeTextAtomic`):** escribe `.tmp` con flush a disco, copia la version anterior a `.bak` si existe y publica con `MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`. Si falla no borra el archivo destino. `writeTextAtomic`/`readTextFile` usan Win32 con conversion UTF-8 -> UTF-16.
- **Caida del daemon:** las sesiones y cambios no guardados viven en memoria y se pierden si el proceso muere; no hay auto-recuperacion completa en 2B.1 (los `.bak` existen por guardado, y los locks quedan liberados). El proyecto guardado antes de la caida sigue siendo cargable en un daemon reiniciado (probado en `tst_daemon`). La recuperacion automatica/avanzada corresponde a fases posteriores.
- **Efectos no reversibles:** un fallo de publicacion tras `project.save` puede dejar el archivo ya escrito aunque el estado logico haga rollback; se documenta como limite de transaccion (los efectos de archivo no se revierten).

---

## 8. Publicacion RT y base de audio (que se hizo y que queda para 2B.4/2B.6/2B.10)

### 8.1 Implementado en 2B.1

- **`SnapshotChannel<T>` (`src/audio/SnapshotChannel.hpp`):** handoff SPSC lock-free entre hilo de control y hilo RT:
  - el productor prepara el snapshot fuera de RT, lo ofrece y espera a que el consumidor lo adopte; si vence el timeout y aun no fue tomado, retira la oferta y conserva ownership;
  - el consumidor (audio) hace `poll()` en frontera de bloque: intercambia el puntero, devuelve el anterior por `returned_` (sin destruirlo) y publica `adopted_`; nunca borra memoria;
  - al terminar el consumidor, `consumerExit(active)` entrega el activo para reclamacion en el hilo de control; el productor/cleanup recoge `returned_`/`exitReturn_`/`offer_` y destruye fuera de RT.
  - Semantica de memoria revisada para MSVC Debug (ordenes de exito/fallo validos en `compare_exchange_strong` y `store`).
- **`WasapiEngine` (`Wasapi.hpp/cpp`):**
  - `publish()` construye e inicializa un `BlockRenderer` nuevo en el hilo de control (carga de WAV/plugins/recursos fuera de RT), lo ofrece por `SnapshotChannel` y espera adopcion; actualiza `apiRenderer_` bajo `apiMutex_`; los renderers retirados se cierran/eliminan en el hilo de control mediante `retireRenderer` (con `EditorTaskRunner` si existe, p. ej. hilo GUI Qt) o quedan en `pendingCleanup_` para reintentos; `cleanupAllRenderersAfterStop` los reclama tras `join` del hilo de audio. Un mutex `publishMutex_` serializa publicaciones del hilo de control.
  - El hilo RT ya no llama `closeAllEditors()` ni destruye renderers/plugins; en cada bloque adopta el snapshot con `channel_.poll(renderer)`, preserva `localPos`/`seekRequest`/`playing_` y aplica `renderer->seekSample(localPos)` al adoptar; `monitorRing_` se actualiza con `try_lock` (nunca bloquea RT).
  - `outputPeak_` se calcula solo sobre muestras realmente renderizadas en el ultimo bloque (sin cola obsoleta al final del proyecto) y se pone a 0 en `stopPlayback()`/`stop()`; test real con dispositivo WASAPI (`Altavoces`, 48 kHz) verifica `peak > 0` y reset.
  - El audio callbacks usa buffers `scratch` preasignados antes del bucle; no hay `new/delete` propios en el callback.
- **Editores de plugins:** `ControlWorker` instala un `EditorTaskRunner` que marshalea el cierre al hilo GUI con timeout (`waitForEditorCall`); se corrigio el mutex de estado que podia impedir el timeout si un plugin se colgaba (se libera el mutex antes de llamar al plugin). Los editores nativos no se abren en `dawai-core` headless: `plugin.open_editor` devuelve error estructurado honesto (`TRANSPORT_ERROR` con mensaje de no disponible en 2B.1; estrategia en 2B.6/2B.10). La ausencia de editor no implica ausencia de procesado del plugin.
- **Carreras de plugins:** `Vst3PluginInstance` y `ClapPluginInstance` protegen `pendingParams_` con mutex; el hilo de audio usa `try_lock` y si no lo obtiene deja los cambios para el siguiente bloque (no bloquea RT). `onPerform` de VST3 tambien usa `try_lock`.
- **Jobs:** `Job::state/error/result` protegidos por `Job::mutex`; `Dispatcher::hasActiveJobs()` seguro; `reapFinishedJobThreads()` une hilos terminados; destructor cancela y une jobs; jobs trabajan sobre copia del proyecto.
- **ControlWorker:** timeout de editor sin bloquear el mutex de estado; `setEditorTaskRunner` conectado solo si hay audio.

### 8.2 Riesgos y deuda RT honesta (para 2B.4/2B.6/2B.10)

- `BlockRenderer::renderBlock` aun no es 100 % libre de asignaciones en pistas con plugins: crea vectores locales `evts`/`fxParams` por bloque (`Render.cpp`), y los hosts CLAP/VST3 construyen estructuras de eventos (`EventListCtx`, `ParamChangesHost`, etc.) que pueden asignar en `process`. Los buffers internos de pistas/efectos si se preasignan en `init`.
- El snapshot publicado es una copia completa del `Project` en `BlockRenderer`, no un grafo compilado separado de topologia/configuracion vs DSP mutable; la separacion fina/compilacion pertenece a `dawgraph` (2B.4+) y a la publicacion por parametros/automatizacion.
- Los plugins externos pueden tener locks internos, hilos propios, editores dependientes de hilo y comportamiento no RT-safe; los editores siguen abriendose en el hilo GUI (o no se abren en daemon headless); la captura/restauracion de estado y el acceso concurrente a instancias vivas de plugin requieren validacion y aislamiento en 2B.6/2B.10.
- No se implementa reconexion de dispositivo, cambio dinamico de sample rate/canales, ni crossfade de snapshot; el renderer se sustituye en frontera de bloque con `seekSample(localPos)`.
- La prueba de audio real depende del dispositivo de salida de la maquina; si no hay dispositivo, el test lo registra como omitido.
- `WasapiEngine::publish` espera hasta 2.5 s la adopcion por el hilo RT; un dispositivo bloqueado produce `PUBLISH_FAILED` y rollback logico (no se ignora).

---

## 9. Limites conocidos de 2B.1

- **Sin prototipo v8**: el proyecto sigue en v7; no hay grafos, routing avanzado ni cambios de formato (2B.4-2B.7).
- **Sin push de eventos ni ChangeSets/reconexion de UI**: `events.poll` consulta el journal; la GUI Qt sigue usando el transporte in-process; MCP/API/SDK standalone no migran al daemon hasta 2B.2.
- **Sin aprobaciones/control compartido (2B.9)**: confirmaciones destructivas no falsificables se resuelven denegando/`CONFIRMATION_REQUIRED`; no hay cola de aprobaciones ni modos Manual/Copilot/Autopilot.
- **Sin auto-recuperacion completa**: solo `.bak` de guardado y locks liberados por el OS; no se recuperan cambios sin guardar de una sesion muerta.
- **Seguridad de archivos**: el lock es cooperativo; aplicaciones externas que ignoren el lock pueden editar el archivo (se detecta por huella al guardar, pero una carrera entre la comprobacion y la escritura no es atomica frente a terceros). El token de daemon en fichero tiene ACL restringida; el token de extension se pasa como argumento de subproceso (visible para el mismo usuario), ademas de la ACL/token del pipe.
- **Extensiones**: siguen ejecutandose como subprocesos Python con los permisos efectivos interseccionados; no es un sandbox de sistema operativo completo.
- **No se ejecuta todo a traves del daemon**: la UI Win32/Qt y CLI standalone conservan su modo embebido; solo `dawai-core`/`dawai-client`/`CoreClient` y el puente de extensiones usan el nuevo nucleo compartido en esta subfase.

---

## 10. Como arrancar, conectar, consultar y cerrar el daemon (manual reproducible)

Requisitos: build core-only o Qt Release; binarios `dawai-core.exe`, `dawai-client.exe` en `build\core-release\Release` (o `build\qt-release\Release`).

```powershell
# 1) Arrancar el daemon (token-file se genera si no existe; no se imprime el token)
$tmp = Join-Path $env:TEMP ("dawai-demo-" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $tmp | Out-Null
$pipe = "dawai-core-demo"
$core = ".\build\core-release\Release\dawai-core.exe"
$client = ".\build\core-release\Release\dawai-client.exe"
$p = Start-Process -FilePath $core -ArgumentList @("--pipe",$pipe,"--token-file",(Join-Path $tmp "daemon.token"),"--allow-dir",$tmp) -PassThru -RedirectStandardOutput (Join-Path $tmp "daemon.out.log") -RedirectStandardError (Join-Path $tmp "daemon.err.log")
Start-Sleep -Milliseconds 500

# 2) Crear sesion vacia, guardar su token en fichero y capturar el sessionId
$created = & $client --pipe $pipe --token-file (Join-Path $tmp "daemon.token") create-session --name Demo --token-out (Join-Path $tmp "session.token") | ConvertFrom-Json
$sid = $created.result.sessionId

# 3) Consultar / mutar con la sesion (cada invocacion es un cliente independiente)
$common = @("--pipe",$pipe,"--token-file",(Join-Path $tmp "daemon.token"),"--session",$sid,"--session-token-file",(Join-Path $tmp "session.token"))
& $client @common request track.create '{"kind":"midi","name":"Lead"}'
& $client @common request project.get '{}'
& $client @common grant-path $tmp
& $client @common request project.save ("{`"path`":`"" + (Join-Path $tmp "demo.daw.json").Replace('\','\\') + "`"}")
& $client @common request render.offline ("{`"outputPath`":`"" + (Join-Path $tmp "demo.wav").Replace('\','\\') + "`"}")
& $client @common poll-events --since 0

# 4) Emitir token para otro cliente y adjuntarlo (ejemplo; no imprimir el token)
& $client @common issue-token --profile editor --token-out (Join-Path $tmp "editor.token")
# Otro proceso/cliente usa --session $sid --session-token-file editor.token y label --label client-b

# 5) Cierre ordenado
& $client @common close-session
& $client --pipe $pipe --token-file (Join-Path $tmp "daemon.token") shutdown-daemon
$p.WaitForExit(5000) | Out-Null
```

- En `dawai-client request`, `PARAMS_JSON` debe ir entre comillas simples en PowerShell; las rutas JSON requieren `\\` escapado.
- `dawai-client create-session` sin `--token-out` muestra el token en su salida JSON (eleccion explicita del usuario); con `--token-out` lo escribe a fichero y resume sin credenciales. En tests y automatizaciones se usa siempre fichero.
- `Session.close`, `daemon.shutdown` y el cierre de clientes son acciones distintas: cerrar un cliente no cierra la sesion; cerrar la sesion no apaga el daemon; el daemon solo termina con apagado explicito (o senal del sistema operativo).
- Pruebas automatizadas: `build\core-release\Release\tst_daemon.exe` (unitarias + flujo real); `daw_tests.exe --level full`; `ctest --preset qt-release` / `qt-debug`.

---

## 11. Preparacion para 2B.2 (historico, ejecutada en Fase 2B.2)

2B.1 deja listos: `CoreClient`, protocolo versionado, `ProjectSession`/`SessionManager`, revisiones/`expectedRevision`, cache de idempotencia, journal bounded, `PathGrants`, transporte abstracto, `SnapshotChannel` y la separacion de `stateVersion`/revision/eventSeq. 2B.2 debera anadir: `ChangeSet`/eventos incrementales con suscripcion/push y resync, backpressure por conexion/salida, `CommandTransport`/`IpcTransport` en Qt y fachadas MCP/API/CLI/SDK conectadas al daemon, reconexion de clientes, y las pruebas de contrato de paridad entre transportes. No se ha avanzado nada de esto en 2B.1.


---

## 12. Actualizacion Fase 2B.2 (implementada, pendiente de aprobacion)

- **Sesion autoritativa unica:** Studio, MCP, `daw serve`, CLI y SDK se conectan a la misma sesion del daemon. Los clientes conectados no crean `Dispatcher`/`Project`/motor local; el modo standalone sigue disponible explicitamente (`--standalone`, sin `--connect`, `dawai-studio` sin flags de daemon).
- **ChangeSets y eventos:** cada mutacion confirmada deriva un ChangeSet del estado antes/despues; `system.batch` = un ChangeSet/revision con `batchStart/batchEnd`; `simulate`/fallo/replay no duplican cambios; topics separados (proyecto/pista/clip/notas/instrumento/efectos/transporte/jobs/sesion/permisos/errores/actividad); telemetria separada. Journal acotado con `event.gap`/`resyncRequired` (nunca historia incompleta como completa).
- **Suscripciones:** `events.subscribe` en conexion dedicada con pump por suscripcion; `SessionEventStream` en C++/Python y `IpcWorker` en Qt usan un segundo named pipe. Los clientes lentos no bloquean al hilo de control.
- **Snapshots/resync:** `session.snapshot` paginado (~6 MiB/pagina, limite de frame 8 MiB) con revision+eventSeq coherentes; `fetchSnapshot` reintenta si cambia la revision entre paginas.
- **Identidad/reconexion:** `resumeToken` emitido por el servidor y ligado a credencial+perfil; `resume.v1`; reconexion segura sin reenviar mutaciones inciertas (`OUTCOME_UNKNOWN`); sin exactly-once tras reinicio/caducidad de cache.
- **Seguridad:** `session.list` solo por tokens de sesion; `daemon.shutdown` con sesiones exige owner unico limpio; destructivos siguen `CONFIRMATION_REQUIRED` hasta 2B.9; sin tokens en logs/eventos/errores; named pipes locales con ACL.
- **GUI:** `CommandTransport` con `InProcessTransport`/`IpcTransport`; modelos Qt incrementales (`TrackListModel`, `ClipListModel`/`ClipFilterModel`, `MidiNoteModel`, `ProjectController`, `TransportController`, `MeterBridge`, `AppController`) sin `modelReset` en ediciones normales y preservando seleccion/espacio de trabajo; estados de conexion distintos y toasts entendibles; cerrar Studio no apaga el daemon.
- **Rendimiento (evidencia `phase2b2/perf_*.json`):** IPC Studio<->daemon ~0.5 ms; MCP->GUI ~1.0 ms; actualizacion visual 100 notas ~2.1k updates/s; ChangeSet de edicion de nota ~767 bytes; snapshot 50/300/20k en ~86 ms (2.1 MB); stress 50 pistas/300 clips/20k notas; BlockRenderer::init ~1.03 ms para 20k notas; optimizacion 2B.2 de historial undo (JSON serializado + no copiar toda la pila) redujo el daemon idle de ~2.9 GiB a ~362 MiB en el stress.
- **Limites:** snapshot de una sola pista >6 MiB devuelve `FRAME_TOO_LARGE`; edicion individual en proyecto de 20k notas ~30 ms (snapshot undo/diff completos); `dawai.piano` sin CC64/articulaciones/tempo map/piano sampleado; aprobaciones compartidas/control en 2B.9; Live Follow UI en 2B.3; sin garantia exactly-once entre reinicios.

## Actualizacion 2B.5 - Routing Graph en el nucleo compartido

- **Fuente unica:** `Project.routing` (nodos `track.*`/`bus.*`/`return.*`/`master`; conexiones `direct`/`send`/`sidechain`) es persistido en v8 y compilado con `dawgraph` para el motor (`BlockRenderer`/WASAPI/render offline). `Track.sends` y `effects.params.sidechainTrackId` son proyecciones derivadas en memoria para clientes/efectos historicos; un v8 con duplicados se rechaza.
- **Contrato de sesion:** los 16 comandos `routing.*` pasan por `ProjectSession`/`Dispatcher` con `expectedRevision`, `opId`, `simulate`, `system.batch`, undo/redo, permisos de servidor y errores estructurados; el invariante de routing se valida tras cada mutacion (tambien en subcomandos de lote) con rollback. `daw.exe info` expone 180 herramientas y `formatVersion: 8`.
- **Propagacion de detalles:** `Error.details` (p. ej. `cyclePath`, `projectChanged`) se conserva en CoreClient, daemon, MCP, `IpcTransport`, `ControlWorker` y `daw.exe`; los clientes MCP/API/SDK reciben el mismo codigo/campo/detalles que la UI.
- **Sincronizacion:** `ChangeSet::diffRoutingGraph` emite cambios `routing_node`/`routing_connection` y snapshots incluyen el grafo; el snapshot paginado envia metadatos canonicos (incluido `routing`) solo en `trackOffset == 0` para mantener el presupuesto de bytes y la paginacion historica (`tst_sync` 145 ok).
- **Pruebas:** `tst_routing` 509, `tst_routing_live` 43, `tst_routing_ui` 5, `test_routing_sdk.py` 44; `tst_daemon` 251, `tst_sync` 145, `tst_graph` 309, `daw_tests` 516/37, Python SDK 34, Live Follow core 29; CTest core 9/9 y Qt 21/21 en Release y Debug. Logs en `phase2b5/logs/`.

---

## Actualizacion Fase 2B.6 (2026-12-19)

- El catalogo del Dispatcher crece a **206 comandos** (180 previos + 26 `fxgrid.*`); todos pasan por `ProjectSession`/`Dispatcher` con `expectedRevision`, `opId`, `simulate`, `system.batch`, undo/redo, permisos de servidor, errores estructurados con `details` y ChangeSets topic `fxgrid`. El snapshot incluye `fxGrids` y `masterEffects`; `project.save` mantiene v8 con rechazo `UNSUPPORTED` de v7 con perdida.
- Evidencia: `PHASE_2B6_REPORT.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_ARCHITECTURE.md` y `phase2b6/`. Las afirmaciones historicas de este documento sobre 180 comandos o FX Grid futuro quedan supersedidas por esta addenda.
