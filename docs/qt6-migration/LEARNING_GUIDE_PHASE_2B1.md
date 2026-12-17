# LEARNING_GUIDE_PHASE_2B1 - Daemon compartido, IPC, sesiones y RT base

- **Fecha:** 2026-12-17
- **Para quien:** desarrollador con C++ moderno basico que quiere entender que se construyo en 2B.1, por que, como probarlo y como razonar sobre concurrencia/seguridad/tiempo real.
- **Lectura previa recomendada:** `PHASE_2B_AUDIT.md`, `PHASE_2B_IMPLEMENTATION_PLAN.md`, `SHARED_CORE_ARCHITECTURE.md`, `IPC_PROTOCOL.md`.

---

## 1. El problema que resuelve 2B.1

Antes de 2B.1, cada proceso de DAWAI (`dawai-studio.exe`, `daw.exe serve`, `daw.exe mcp`, scripts) tenia **su propio `Dispatcher` y su propio `Project` en memoria**. Compartir un proyecto entre dos clientes solo era posible guardando/cargando un `.daw.json`; si dos procesos editaban, el ultimo en guardar pisaba al otro. Tampoco habia una autoridad unica para permisos, undo, revisiones o estado de audio.

La Fase 2B propone un **nucleo compartido**: un proceso local headless (`dawai-core`) que posee las sesiones y es la autoridad sobre el proyecto vivo. 2B.1 es el primer paso: construye ese daemon, su protocolo local, su cliente C++ y las bases de concurrencia/seguridad/persistencia/RT, **sin migrar todavia** la GUI Qt, MCP/API/SDK ni los grafos modulares.

### Que es un daemon

Un daemon es un proceso de larga vida que no tiene ventana principal. En DAWAI:

- escucha en un named pipe local;
- mantiene sesiones de proyecto en memoria;
- atiende peticiones de uno o varios clientes;
- sigue vivo aunque se desconecten clientes (segun las decisiones de ciclo de vida aprobadas);
- se cierra de forma ordenada con `session.close` (sesion) y `daemon.shutdown` (proceso).

`dawai-core` es consola (sin Qt, enlaza solo `dawlib` + Win32). Se puede compilar y ejecutar en build core-only.

### Que es IPC

IPC = comunicacion entre procesos. Aqui los procesos clients (`dawai-studio` en el futuro, `dawai-client`, tests, MCP/API/SDK en 2B.2) envian mensajes JSON a `dawai-core` por un **named pipe** de Windows.

Un named pipe es un canal bidireccional del kernel con un nombre (`\\.\pipe\dawai-core`), pensado para comunicacion local. Ventajas frente a TCP:

- no abre puertos de red ni es accesible desde otra maquina (ademas ponemos `PIPE_REJECT_REMOTE_CLIENTS`);
- su ACL (lista de control de acceso) se restringe al usuario actual (+ SYSTEM);
- el sistema operativo nos da control de instancias/conexiones;
- no hay firewall ni exposicion de red.

**Importante:** la ACL del pipe dice "solo procesos de este usuario pueden abrir el pipe", pero **no distingue** entre aplicaciones del mismo usuario (un malware del mismo usuario tambien podria abrir el pipe). Por eso anadimos autenticacion propia: token de daemon en el handshake, `clientId` por conexion, token de sesion y perfil de permisos derivado por el servidor.

---

## 2. Framing, UTF-8 y JSON

Por un pipe de bytes no llegan "mensajes JSON" delimitados magicamente: llegan bytes. Nuestro **framing** es:

```text
[ 4 bytes: longitud N en little-endian ] [ N bytes: payload JSON UTF-8 ]
```

- Si N = 0 o N > 8 MiB -> error/cierre. No se reserva memoria por encima del limite.
- El recv puede devolver los datos en trozos (`ReadFile` puede leer menos de lo pedido), por eso `readExact` itera hasta completar la cabecera y el payload.
- Antes de parsear JSON validamos **UTF-8 estricto**: no aceptamos bytes invalidos, secuencias truncadas, sobrelargos (`C0 AF`), surrogados UTF-8 (`ED A0 80`) ni NUL incrustado. La libreria JSON tambien limita la profundidad de anidamiento (200).
- El parser JSON es estricto: si el texto no es JSON valido no se ejecuta nada; se responde `PROTOCOL_ERROR` (y tras 8 errores seguidos se cierra la conexion).

**Ejercicio mental:** ¿por que no usar simplemente `\n` como delimitador? Porque JSON puede contener `\n` dentro de una cadena con escape, habria que escapar/parsear de forma especial y un payload malicioso podria crecer sin limite. La longitud binaria explicita es simple, robusta y acota recursos.

### Handshake y autenticacion

Al arrancar, el daemon tiene un **token de daemon** (secreto compartido entre los clientes locales y el daemon). Se guarda en un fichero (`--token-file`) con DACL privada. El cliente envia:

```json
{"type":"hello","id":1,"protocol":1,"token":"<token>","clientName":"mi-cliente"}
```

El servidor compara el token en tiempo constante (`constantTimeEquals`), responde con `clientId` de conexion y version del protocolo. Despues el cliente crea una sesion (`session.create`) o se adjunta con un token de sesion (`session.attach`). El servidor le asigna entonces un **`clientId` de cliente** y un **actor derivado**: `client:<clientId>`. El cliente no puede elegir su actor ni sus permisos.

**Concepto clave:** separar *transporte* (pipe), *autenticacion de daemon* (token de daemon), *autorizacion de sesion* (token de sesion + perfil) y *autorizacion de operacion* (permisos efectivos + grants de rutas). Cada capa resuelve un problema distinto.

---

## 3. Sesiones y perfil de permisos

Una **sesion** representa un proyecto vivo:

- tiene `sessionId` (`ses_...`);
- tiene un hilo de control propio;
- posee un `Dispatcher`, un `Project`, undo/redo, revision, idempotencia, journal, grants y opcionalmente un `WasapiEngine`;
- tiene tokens de sesion asociados a perfiles (`owner`, `editor`, `restricted`);
- sobrevive a la desconexion de clientes; puede reconectarse con el token;
- se cierra explicitamente (`session.close` por owner), por `daemon.shutdown` o por idle timeout seguro si se configura.

**Desconexion de cliente != cierre de sesion != apagado del daemon.** Esta distincion es central:

| Evento | Efecto |
|---|---|
| Cliente cierra su conexion | Se descuenta `clientCount`; la sesion sigue viva |
| `session.close` (owner) | Se detiene la sesion, se drenan peticiones, se cancelan jobs, se libera el lock |
| `daemon.shutdown` (token daemon) | Se cierran todas las sesiones y el servidor de pipe; el proceso termina |
| Idle timeout (si >0) | Solo cierra sesiones sin clientes, dirty=false, sin jobs, sin reproduccion y con inactividad suficiente |

Perfiles:

| Perfil | Permisos | Puede gestionar sesion/rutas |
|---|---|---|
| `owner` | read, edit, delete, file, export | si |
| `editor` | read, edit, file, export | no |
| `restricted` | read | no |

**Confirmacion:** en 2B.1 el servidor fija `confirm=false` en daemon/MCP/`serve`/puente de extensiones. Una operacion destructiva (`destructive:true`, como `track.delete`) exige ademas `confirm=true`; como no se acepta del cliente, en 2B.1 devuelve `CONFIRMATION_REQUIRED`. El flujo de aprobaciones de servidor pertenece a 2B.9. Esto evita que un cliente se autoconfirme una accion sensible.

---

## 4. Hilo de control, Dispatcher y races

### 4.1 Por que un hilo de control unico por sesion

`Dispatcher` y `Project` **no son thread-safe**: tienen vectores, `std::map`, historial, `libraryDb_`, etc., y `Dispatcher::execute` modifica estado sin locks. Si dos hilos llaman a `execute` simultaneamente sobre el mismo `Project`, hay una **data race** (comportamiento indefinido en C++).

La solucion arquitectonica es **confinar** el `Dispatcher` a un unico hilo: el hilo de control de `ProjectSession`. Las conexiones IPC no tocan el `Dispatcher`; solo validan la peticion, la meten en una cola acotada (`submit`) y esperan una respuesta. El hilo de control saca peticiones en orden total, ejecuta y responde.

Esto elimina de raiz las carreras en el proyecto, simplifica el razonamiento de transacciones y evita locks finos por todas partes. El precio es que las operaciones lentas (render offline grande, escaneo de plugins, extension) bloquean temporalmente la cola de esa sesion; por eso existen limites/backpressure (`QUEUE_FULL`) y jobs en segundo plano sobre copias.

### 4.2 Que es una race condition

Una race condition ocurre cuando dos hilos acceden al mismo dato, al menos uno escribe, y no hay sincronizacion. En 2B.1 se corrigieron carreras concretas de la auditoria:

- `jobs.*`: el hilo del job escribia `state/error/result` mientras `jobs.status/list` los leia -> ahora `Job::mutex` protege esos campos; `hasActiveJobs()` y `reapFinishedJobThreads()` tambien son seguros.
- `pendingParams_` en VST3/CLAP: el hilo de control anadia parametros mientras el hilo de audio los leia/limpiaba -> ahora mutex; el audio usa `try_lock` y si no lo consigue los aplica en el siguiente bloque (no se bloquea el hilo RT).
- `revision_`/`stateVersion_`: se leen desde hilos de conexion/manager -> ahora `std::atomic` (`RevisionCounter` y `stateVersion_` de `ProjectSession`).
- `SnapshotChannel`: antes el hilo de audio podia quedarse con un puntero y otro hilo borrarlo -> ahora handshake de adopcion y reclamacion diferida; nunca se borra en el consumidor.
- `NamedPipeConnection`: `handle_`/`open_` se acceden desde hilos de cierre/lectura/escritura -> `handle_` atomico, `open_` atomico, `CancelIoEx` + cierre seguro; `store` con `memory_order_release` (¡ojo! un `store` no admite `acquire`/`acq_rel`, MSVC Debug lanza `Invalid memory order`; lo descubrimos ejecutando el test en Debug).
- `ControlWorker`: el lambda de editor mantenia el mutex de estado mientras llamaba al plugin; si el plugin se colgaba, `waitForEditorCall` no podia bloquearse para leer `cancelled` y expirar -> ahora se suelta el mutex antes de llamar al plugin y se toma al volver.

### 4.3 Que es un deadlock y como evitarlo

Deadlock = dos o mas hilos esperan recursos que el otro posee. Ejemplos que evitamos en 2B.1:

- El puente de extensiones antiguo llamaba `Dispatcher::execute` desde el hilo del socket; ahora las peticiones se encolan y se ejecutan en el hilo de control mientras el subproceso espera respuesta (si el hilo de control se bloquea en el pipe, hay deadlock). En el handler del pipe nunca escribimos mientras tenemos el mutex de estado del puente.
- `WasapiEngine::publish` no se puede llamar mientras el hilo RT intenta adquirir un mutex del control; el handoff es lock-free y el unico mutex del audio es `try_lock` para el monitor ring.
- `Dispatcher::~Dispatcher` cancela y hace `join` de jobs; los jobs no esperan al hilo de control.
- `SessionManager::closeSession` llama `ProjectSession::stop` que hace `join` del hilo de control; `stop` tiene su propio `stopMutex_` para que dos cierres concurrentes no hagan `join` dos veces. Si se llamara `stop()` desde el propio hilo de control (no ocurre en el diseno), no debe auto-unirse.
- `ControlWorker` usa timeouts para no bloquear el hilo de control indefinidamente esperando al hilo GUI de un editor.

**Regla practica:** si dos hilos se esperan mutuamente, normalmente falta definir quien es el dueno de los datos o falta un timeout/cola. En 2B.1 el patron es "un solo dueno del Dispatcher + cola + operacion asincrona para lo lento".

---

## 5. Transacciones, undo, revision, stateVersion, eventSeq

### 5.1 Transaccion

Una transaccion es una operacion que se aplica **toda o nada**. En `Dispatcher::executeInternal`:

1. Se toma una instantanea previa si la operacion muta o es `simulate` (proyecto, undo/redo, `stateVersion_`, estado de biblioteca/learning/plugins/extensiones, etc.).
2. Se ejecuta el handler.
3. Si falla -> `rollback()` restaura todo.
4. Si tiene exito y muta -> se apila **un** undo, `stateVersion_ = preVersion + 1`, se llama `afterMutation()` una vez (publish al motor). Si publish devuelve error -> rollback y `PUBLISH_FAILED`.
5. `simulate` siempre hace rollback del estado y devuelve el resultado con `simulated:true`.

`system.batch` usa `executeNested` para los subcomandos: no toman instantanea ni publican ni apilan undo por separado; el lote entero es una transaccion. Si el subcomando i falla, se devuelve `failedIndex` y rollback total.

**Efectos externos:** escribir un WAV/MP3, guardar un archivo, grabar audio o llamar a una extension no se puede deshacer con `rollback()`. Por eso `simulate` tiene guardas explicitas y la documentacion distingue mutaciones reversibles de efectos externos no reversibles.

### 5.2 Revision vs stateVersion vs eventSeq

- **`stateVersion`**: version interna del proyecto en el Dispatcher (sube con mutaciones confirmadas). Se mantiene por compatibilidad.
- **`revision` de sesion**: contador atomico de la sesion; sube **una vez** por operacion confirmada que cambio el proyecto (un batch = una revision). No sube en lecturas, guardar, render, simulate ni cambios de transporte. Es contra lo que se valida `expectedRevision`.
- **`eventSeq`**: secuencia del journal de eventos; cada comando/evento registrado (incluidos fallos y replays) recibe un `seq` nuevo. Es independiente de la revision.
- **posicion/transporte**: `transport.set_position/play/stop` no son mutaciones del proyecto; su estado vive en `WasapiEngine`/Dispatcher y no entra en undo/revision.

**Ejercicio:** un cliente lee `revision=5`, envia un lote de 10 notas con `expectedRevision=5`. Si otro cliente metio una nota antes (revision=6), el lote se rechaza con `STALE_REVISION` sin efectos. Si se aplica, la sesion pasa a revision 6 (no 15) y hay un solo undo. Un `project.get` posterior no cambia la revision.

### 5.3 Idempotencia

Problema: un cliente envia una mutacion, se corta la red/pipe antes de recibir la respuesta, y no sabe si se aplico. Si reenvia, podria duplicarla. Solucion: `opId`.

- El servidor guarda por `(sesion, cliente, opId)` la huella del contenido (`comando`, `simulate`, `expectedRevision`, `params`) y la respuesta de exito.
- Reintento con mismo `opId` y misma huella -> devuelve la respuesta cacheada con `idempotentReplay:true`, **sin** volver a ejecutar ni subir revision.
- Mismo `opId` con contenido distinto -> `IDEMPOTENCY_CONFLICT`.
- Otro `clientId` con el mismo `opId` es independiente (aislamiento por cliente autenticado).
- Cache LRU acotada (1024) con TTL (300 s) **en memoria**; se pierde al reiniciar la sesion/daemon. No hay promesa exactly-once entre procesos ni tras crash. Los fallos no se cachean; los efectos externos pueden no ser idempotentes por si mismos.
- Se comprueba idempotencia antes que `expectedRevision`: un reintento legitimo con la `expectedRevision` original sigue devolviendo el replay aunque la revision actual haya avanzado; el sobre informa la revision actual.

---

## 6. Seguridad: permisos, tokens, rutas y confirmaciones

- **Token de daemon:** secreto de arranque; viaja en `hello`; se compara en tiempo constante; nunca se registra en logs; el archivo tiene ACL privada.
- **Token de sesion:** emitido por owner; identifica un perfil y una etiqueta; multiples conexiones pueden usar el mismo token (cada una recibe su propio `clientId`/`actor`); max. 128.
- **Permisos efectivos:** vienen del perfil de servidor, no del payload. `request` rechaza campos `permissions`, `actor`, `confirm`.
- **Rutas:** `PathGrants` canonicaliza y valida; no hay cwd implicito; los grants se revocan (`session.revoke_path`) y se sincronizan al Dispatcher antes de cada peticion. La canonicalizacion resuelve `..`, symlinks y junctions y rechaza NUL, prefijos extendidos/dispositivo y ADS (`:`). Un junction dentro de un directorio permitido que apunta fuera se rechaza porque la ruta canonica final sale del grant.
- **Extensiones:** el puente TCP sin autenticar se sustituyo por pipe local + token de un solo uso; las peticiones se ejecutan en el hilo de control con permisos efectivos = interseccion(permisos extension, permisos llamante), actor `extension:<id>`, `confirm=false`; sin `system.batch`; cola 64 y timeout 30 s.
- **Confirmaciones destructivas:** `ctx.confirm=false` siempre en transportes remotos; no se puede autoconfirmar. Las operaciones destructivas quedan bloqueadas hasta que exista el flujo de aprobaciones (2B.9). Es una decision deliberada de seguridad.

**Ejercicio:** un cliente `restricted` envia `{"type":"request",...,"permissions":["read","edit","delete"]}`. El servidor responde `VALIDATION_UNKNOWN_FIELD`; si envia `params` de `track.create`, el CallContext sigue teniendo solo `read` -> `PERMISSION_DENIED`. No hay elevacion.

---

## 7. Persistencia: lock cooperativo y huella de archivo

Problema: dos sesiones/daemon abren el mismo `.daw.json` y se pisan; o un editor externo modifica el archivo entre cargar y guardar.

En 2B.1:

1. **`ProjectFileLease`**: archivo de lock en `%LOCALAPPDATA%\DAWAI\locks\project-<hash>.lock`, abierto con `share=0` y `FILE_FLAG_DELETE_ON_CLOSE`. Si otro proceso DAWAI lo tiene abierto -> `ERROR_SHARING_VIOLATION` -> `PROJECT_LOCKED`. La clave usa la ruta canonica en minusculas (case-insensitive, symlinks/junctions resueltos). El OS libera el handle si el proceso muere; el archivo de lock se reutiliza/borra.
2. **Politica:** las sesiones daemon mantienen el lock **persistente** mientras tienen el proyecto abierto (hasta `project.load` a otra ruta, `project.create`, cierre de sesion o apagado). Los `Dispatcher` standalone usan un lease **transitorio** solo durante `load`/`save`; asi los tests/flujos standalone que cargan en otro Dispatcher siguen funcionando, pero no pueden tocar un proyecto que una sesion daemon tiene bloqueado.
3. **`FileStamp`**: al cargar/guardar se guarda tamano + FILETIME + SHA-256. Antes de sobrescribir se recalcula; si cambio -> `EXTERNAL_MODIFICATION`; si el archivo de destino existe y esta sesion nunca lo cargo/guardo -> `FILE_EXISTS`. Un archivo nuevo se puede crear.
4. **Escritura atomica:** `.tmp` + flush + `.bak` de la version anterior + `MoveFileExW(REPLACE_EXISTING|WRITE_THROUGH)`; si falla no se borra el destino.
5. **Crash:** no hay auto-recuperacion completa; los cambios sin guardar se pierden, el lock queda libre y el proyecto guardado sigue cargable. `.bak` existe como copia de la version anterior.

**Limite honesto:** el lock es cooperativo entre procesos DAWAI; una aplicacion externa que ignore el lock puede editar el archivo. La huella lo detecta antes del siguiente guardado, pero no es una transaccion atomica frente a terceros.

---

## 8. Snapshot publication y tiempo real (RT)

En audio en tiempo real el callback debe terminar dentro del periodo del buffer (p. ej. unos pocos ms). Si hace malloc, espera un mutex, lee disco o destruye un plugin, puede producir glitches/xruns.

En 2B.1 sentamos la **base** de publicacion:

- **Control thread** construye un `BlockRenderer` nuevo (carga WAVs/plugins, preasigna buffers) fuera de RT.
- **`SnapshotChannel<T>`**: el productor ofrece el puntero; el consumidor (hilo RT) en una frontera de bloque hace `poll()` e intercambia el puntero activo. El anterior se guarda en `returned_` y el contador `adopted_` avisa al productor. El hilo RT **nunca borra** el snapshot anterior.
- El productor espera la adopcion (timeout 2.5 s); si el consumidor nunca lo tomo, retira la oferta y conserva ownership. Si ya fue tomado, espera el ack antes de devolver para no liberar memoria viva.
- El productor recibe el puntero anterior y lo reclama en el hilo de control: cierra editores en el hilo propietario (via `EditorTaskRunner`, p. ej. hilo GUI Qt con timeout) y destruye el renderer; si el runner no esta disponible, queda en `pendingCleanup_` y se reintenta/limpia tras `stop()`.
- `WasapiEngine` preserva `localPos`, seek pendiente y `playing_`; al adoptar hace `seekSample(localPos)`. `monitorRing_` se actualiza con `try_lock`; `pendingParams_` de plugins usa `try_lock` en audio.
- `outputPeak_` mide solo las muestras realmente renderizadas del ultimo bloque, se resetea en `stopPlayback()` y `stop()`.

**Terminos de atomics utiles:** `offer_.exchange(nullptr, acq_rel)` es lock-free; `adopted_.fetch_add(1, release)` publica la adopcion; el productor hace `load(acquire)` para verla. Un `store` solo admite `relaxed/release/seq_cst`; un `compare_exchange_strong` con exito `acq_rel` necesita fallo `acquire` (no `seq_cst` por defecto si el exito es mas debil), o MSVC Debug aborta con "Invalid memory order". Esto se detecto ejecutando `tst_daemon` en Debug.

**Que queda para 2B.4/2B.6/2B.10 (honesto):** `BlockRenderer::renderBlock` aun crea vectores locales de eventos/parametros de plugins por bloque y los hosts CLAP/VST3 pueden asignar en `process`; plugins de terceros pueden tener locks propios; no hay grafo compilado separado de topologia/DSP; no hay crossfade ni reconexion de dispositivo. `dawai-core` headless no abre editores nativos (`plugin.open_editor` devuelve error estructurado honesto). La ausencia de editor no significa ausencia de procesado.

---

## 9. Errores, limites y observabilidad

- Las respuestas llevan `ok` y, si falla, `error{code,message,field,retryable,details}`. `failedIndex` de batch va en `details.failedIndex`.
- Codigos clave: `AUTH_FAILED`, `PROTOCOL_ERROR`, `VALIDATION_UNKNOWN_FIELD`, `PERMISSION_DENIED`, `CONFIRMATION_REQUIRED`, `STALE_REVISION`, `IDEMPOTENCY_CONFLICT`, `QUEUE_FULL`, `PROJECT_LOCKED`, `EXTERNAL_MODIFICATION`, `FILE_EXISTS`, `PUBLISH_FAILED`, `SESSION_CLOSED`.
- Limites: frame 8 MiB; conexiones 32; sesiones 32; tokens/sesion 128; cola de sesion 256; journal 4096; eventos poll 1000; idempotencia 1024/300 s; extensiones cola 64, timeout 30 s; parse errors 8.
- Logs del daemon: solo eventos operativos (sesion creada/cerrada, apagado, errores de escritura); nunca tokens. El token-file se registra solo por su ruta.
- No se promete exactly-once entre caidas; no hay auto-recuperacion completa; el journal es en memoria.

---

## 10. Como depurar y verificar (recetas)

1. **Compilar core-only y ejecutar tests:**
   ```powershell
   cmake --preset windows-core-release
   cmake --build --preset core-release --parallel 8
   .\build\core-release\Release\daw_tests.exe --level full
   .\build\core-release\Release\tst_daemon.exe
   ```
2. **Depurar un fallo de protocolo:** usar `tst_daemon` (tests raw) o abrir el pipe con `NamedPipeConnection` y enviar frames; mirar `error.code` y el log `daemon.log` (sin tokens). Recordar que las rutas JSON en Windows necesitan `\\`.
3. **Reproducir concurrencia/conflictos:** `tst_daemon` incluye `testDaemonConcurrentClientsAndConflict` (4 clientes con reintento de `STALE_REVISION`), cola llena, cliente lento, desconexion y cierre con job activo. Ejecutar tambien en Debug (los chequeos de MSVC detectan ordenes de memoria invalidos y asserts de STL).
4. **Reproducir crash/restart:** `testDaemonCrashRestart` mata el proceso con `TerminateProcess` mientras una sesion tiene lock persistente, reinicia con el mismo pipe/token-file, carga el `.daw.json` guardado y verifica que el lock se libero.
5. **Persistencia/externo:** guardar en un `Dispatcher` y cargar en otro; modificar el archivo con un editor y volver a guardar -> debe dar `EXTERNAL_MODIFICATION`; intentar guardar desde un segundo Dispatcher sobre un archivo existente no cargado -> `FILE_EXISTS`; dos sesiones sobre la misma ruta -> `PROJECT_LOCKED`.
6. **RT/audio:** `tst_daemon` publica snapshots y comprueba que la destruccion ocurre en el hilo productor; ademas, si hay dispositivo de salida, arranca WASAPI real, publica un proyecto con una nota, verifica `outputPeak()>0`, publica durante reproduccion y resetea `stopPlayback()`.
7. **Hilos:** buscar `std::this_thread::get_id()` en tests; usar `std::atomic` y mutex correctamente; en Debug MSVC una orden de memoria invalida aborta inmediatamente. No ejecutar builds concurrentes sobre los mismos binarios mientras CTest corre.

---

## 11. Ejercicios propuestos

1. **Revision:** en `testDaemonFunctionalFlow`, calcula cuantas revisiones debe haber tras crear track (1), clip (2), dos notas (4), batch de 2 notas (5) y una nota con opId (6). Comprueba que un `project.get`, `project.save`, `render.offline` y `simulate` no cambian la revision. ¿Que pasa si un batch contiene solo comandos de lectura? (No deberia subir revision ni undo.)
2. **Idempotencia:** envia la misma nota con el mismo `opId` desde dos conexiones distintas con el mismo token de sesion. ¿Se deduplica? (No: distinto `clientId` -> clave distinta; el aislamiento por cliente es intencional). ¿Y desde la misma conexion? (Si, replay).
3. **Batch fallido:** construye un batch con dos `midi.add_note` donde el segundo tiene pitch 200. Verifica `failedIndex=1`, que no queda ninguna nota nueva, que undo no cambio, y que la respuesta tiene la revision actual.
4. **Simulate:** intenta `project.save`, `render.offline`, `recording.start`, `plugin.scan` y `extensions.call` con `simulate:true`. Clasifica cuales devuelven resultado simulado sin efecto y cuales `INVALID_OPERATION`; explica por que.
5. **Seguridad:** intenta anadir `permissions`, `actor` y `confirm` al sobre de `request` y despues dentro de `params`. ¿Por que el primero da `VALIDATION_UNKNOWN_FIELD` y el segundo depende del esquema del comando? Intenta escapar de un grant con `..`, `C:\permitido\..\fuera`, un junction y un nombre de dispositivo `NUL`/`\\?\`.
6. **Persistencia:** guarda un proyecto, modifica el archivo externamente, intenta guardar -> `EXTERNAL_MODIFICATION`. Borra el archivo y guarda -> `EXTERNAL_MODIFICATION`. Crea un archivo nuevo con otro Dispatcher y guarda sobre el -> `FILE_EXISTS`. Cierra la sesion y comprueba que otra sesion puede cargar el proyecto (`PROJECT_LOCKED` desaparece).
7. **RT:** explica por que el hilo de audio no puede hacer `delete renderer`. Implementa mentalmente la secuencia `publish -> poll -> adopted -> producer recibe returned -> cleanup`. ¿Que pasa si el consumer muere antes de adoptar? (El productor retira la oferta por CAS; si ya la tomo, espera el ack; `stop()` hace cleanup de `exitReturn/offer/returned`).
8. **Deadlock:** imagina que `ProjectSession::stop()` se llamase desde el propio hilo de control y hiciese `thread_.join()`. ¿Por que se cuelga? ¿Como lo evita el codigo? (Se comprueba `std::this_thread::get_id() != thread_.get_id()`; en el diseno real `stop()` se llama desde manager/conexion, no desde el control.)
9. **Extensiones:** describe el flujo de `extensions.call`: el hilo de control lanza el subproceso, su hilo de conexion del pipe encola peticiones, el subproceso espera, el hilo de control bombea la cola y responde, y al final se cierra el pipe y se mata si excede 30 s. ¿Por que ya no hay reentrancia del Dispatcher?

---

## 12. Preguntas de entrevista (con orientacion de respuesta)

1. **¿Por que un solo hilo de control por sesion y no locks por dato en el Dispatcher?**
   - Porque el estado del proyecto es un grafo de objetos interconectados; atomicos/locks finos son fragiles y no dan atomicidad de transacciones/undo/publish. Confinar todo a un hilo da orden total, transacciones simples y elimina carreras; las conexiones solo encolan.
2. **¿Como distingues desconexion de cliente, cierre de sesion y apagado del daemon?**
   - Desconexion: solo decrementa `clientCount`; sesion viva. `session.close` (owner): para hilo de control, cancela jobs/audio, libera lease. `daemon.shutdown`: cierra todas las sesiones y el servidor; exit 0. Idle timeout solo con condiciones seguras.
3. **¿Que es una data race y en que se diferencia de un deadlock?**
   - Data race: accesos concurrentes no sincronizados con al menos una escritura -> UB. Deadlock: espera circular de recursos. Soluciones aqui: confinamiento/mutex/atomicos para races; ownership, orden de locks, timeouts, colas y `try_lock` en RT para deadlocks.
4. **¿Por que `try_lock` en el hilo de audio para `pendingParams_` y no `lock_guard`?**
   - Un `lock_guard` puede bloquear si el hilo de control tiene el mutex; el audio tiene plazo estricto. Con `try_lock`, si no lo consigue deja los cambios para el siguiente bloque; se pierde latencia minima, no se bloquea el callback.
5. **¿Como garantizas que un snapshot retirado no se destruye mientras el audio lo usa?**
   - El audio solo adopta via intercambio atomico; el productor espera el contador de adopcion antes de recibir el puntero anterior; el audio guarda el anterior en `returned_` en vez de borrarlo; el productor lo reclama y destruye en su hilo. Al parar, `consumerExit` devuelve el activo y `stop()` hace join y limpia todo fuera de RT.
6. **¿Que diferencia hay entre revision, stateVersion y eventSeq?**
   - Revision de sesion = confirmaciones de mutacion (batch = 1) para optimistic concurrency; stateVersion = version interna del proyecto en Dispatcher (compatibilidad); eventSeq = secuencia del journal de eventos (incluye fallos/replays). Transporte no afecta a la revision.
7. **¿Como funciona la idempotencia y que garantiza tras un crash?**
   - Clave `(sesion, cliente, opId)` + huella de contenido; cache LRU/TTL en memoria de exitos; replay devuelve resultado marcado `idempotentReplay`; conflicto -> `IDEMPOTENCY_CONFLICT`. Tras crash/reinicio la cache se pierde: no hay exactly-once; hay que reconciliar con `expectedRevision`/estado.
8. **¿Por que se rechaza `permissions` en `request` y por que `confirm=false` en remoto?**
   - Para que la autorizacion sea del servidor y no autodeclarada; evita elevacion de privilegios y autoconfirmacion de acciones destructivas. La aprobacion humana/servidor se gestionara en 2B.9.
9. **¿Como evitas que un cliente lento bloquee a los demas?**
   - Cada conexion tiene su hilo; el hilo de control no escribe en sockets, solo ejecuta y devuelve al estado de la peticion; la conexion escribe en su pipe. Hay cola acotada (`QUEUE_FULL`), max. 32 conexiones y frame 8 MiB. (Push/backpressure por suscriptor completo llega en 2B.2.)
10. **¿Como detectas modificaciones externas y sesiones duplicadas en el mismo proyecto?**
    - Lock cooperativo por ruta canonica (archivo de lock con `share=0`, hash de ruta normalizada case-insensitive) persistente en daemon y transitorio en standalone (`PROJECT_LOCKED`); huella de archivo (tamano+FILETIME+SHA-256) antes de sobrescribir (`EXTERNAL_MODIFICATION`) y rechazo de sobrescritura de archivo desconocido (`FILE_EXISTS`).
11. **¿Por que canonicalizar rutas y rechazar `:\\?\` o `:`?**
    - Para evitar bypass de grants via `..`, symlinks/junctions, mayusculas/minusculas, alias de dispositivo o NTFS alternate data streams; la ruta canonica final debe quedar dentro del directorio permitido.
12. **¿Que fallo de RT queda pendiente y como se abordara?**
    - Asignaciones por bloque en eventos/parametros de plugins y en hosts VST3/CLAP, plugins de terceros no RT-safe, falta de grafo compilado separado e hilos de editores; se aborda en 2B.4/2B.6/2B.10 con snapshots compilados/parametros preasignados y validacion real de plugins.
13. **¿Que cambia en el puente de extensiones y por que?**
    - Antes: TCP loopback sin auth y ejecucion directa en el hilo del socket (reentrancia). Ahora: named pipe local con ACL, token de un solo uso, subproceso aislado, cola acotada, ejecucion serializada en el hilo de control con permisos efectivos interseccionados y confirm=false.
14. **¿Como probarias una fuga de lock tras un crash?**
    - Matar el proceso daemon con `TerminateProcess` mientras la sesion tiene lock persistente; reiniciar con el mismo pipe/token-file; cargar el proyecto guardado; debe funcionar porque el OS cerro el handle del lock (y el archivo de lock con delete-on-close se reutiliza/elimina). `testDaemonCrashRestart` lo hace.

---

## 13. Resumen de lo aprendido

- Un daemon local + named pipes con ACL + protocolo versionado da un nucleo compartido real sin abrir red.
- La autoridad unica por sesion (hilo de control + Dispatcher) simplifica concurrencia, transacciones, undo, revisiones y seguridad.
- La seguridad se disena en capas: transporte local, token de daemon, token de sesion/perfil, permisos de servidor, grants de rutas canonicalizadas, confirmaciones no falsificables.
- La persistencia segura requiere lock cooperativo + huella de contenido + escritura atomica; y hay que ser honesto con lo que no cubre (terceros, crash recovery completo).
- El audio RT necesita snapshots inmutables, handoff sin locks, reclamacion diferida y `try_lock` en los pocos datos compartidos; aun queda trabajo de plugins/grafo para 2B.4/2B.6/2B.10.
- Probar con procesos reales, concurrencia, fallos, Debug y audio real descubrio bugs reales (ordenes de memoria atomicas, assertions, carreras) que las pruebas unitarias aisladas no habrian visto.
