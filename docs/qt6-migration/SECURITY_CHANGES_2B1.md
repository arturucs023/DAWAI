# SECURITY_CHANGES_2B1 - Cambios de seguridad y rupturas compatibles (Fase 2B.1)

- **Fecha:** 2026-12-17
- **Alcance:** cambios de comportamiento deliberados aprobados en la Decision 3 (seguridad) y Decision 4 (editores headless) de Fase 2B.0/2B.1.
- **Motivo:** cerrar elevacion de permisos por payload, suposicion de actor/confirmacion, rutas sin canonicalizar/revocacion, puente de extensiones sin autenticacion, transporte de red no autenticado, carreras de concurrencia/RT y sobrescritura silenciosa de proyectos.

Los scripts y clientes externos que dependian de los comportamientos antiguos deben adaptarse como se indica.

---

## 1. `Dispatcher` ya no concede el directorio de trabajo implicitamente

- **Antes:** el constructor de `Dispatcher` hacia `allowDir(".")` y `project.save/load` concedian automaticamente el directorio padre del archivo elegido. Cualquier script podia leer/escribir en el cwd sin conceder nada.
- **Ahora:** no hay directorio implicito. `Dispatcher::allowDir(path)` / `setAllowedDirs` deben llamarse explicitamente; `project.save/load` no amplian permisos. En el daemon, los directorios se conceden con `--allow-dir` al arrancar o con `session.grant_path` (solo owner); se revocan con `session.revoke_path` / `Dispatcher::revokeDir`.
- **Rutas:** `canonicalizePath` resuelve `..`, symlinks y junctions; rechaza NUL, `\\?\`, `\\.\`, `:`, ADS (`file:stream`), unidades relativas (`C:foo`) y rutas vacias. La contencion es por directorio y case-insensitive (no confunde `C:\foo` con `C:\foobar`).
- **Componentes actualizados:** GUI Win32 (`gui_main.cpp`, `gui_studio_main.cpp`) conceden el directorio padre solo tras un dialogo/accion explicita (guardar/cargar/render/biblioteca/scan); Qt ya usaba `AllowDirEvent`/`grantDirectory`. Los tests previos conceden `allowDir` explicitamente.
- **Adaptacion:** scripts standalone deben pasar `--allow-dir` a `daw serve`/`daw mcp`/`daw script` o conceder rutas en `Dispatcher`; las rutas fuera de grants devuelven `PERMISSION_DENIED`.

## 2. `daw serve`: permisos solo reducibles, actor de servidor y confirmacion no falsificable

- **Antes:** una peticion JSONL podia incluir `"permissions":[...]` y ampliar sus permisos; `"actor"` y `"confirm":true` se aceptaban del cliente.
- **Ahora:**
  - el array `permissions` de la peticion solo puede **restringir** el perfil configurado por `--allow` (interseccion); si pide permisos no concedidos, se recortan; nunca se anaden.
  - `actor` efectivo es `local-api`; el campo `actor` del cliente se ignora.
  - `confirm` del cliente se ignora y queda en `false`; las operaciones destructivas que exigen confirmacion devuelven `CONFIRMATION_REQUIRED` (las aprobaciones de servidor llegan en 2B.9).
  - `simulate` booleano del sobre sigue soportado; los comandos con efectos externos no simulables devuelven `INVALID_OPERATION`.
- **Adaptacion:** scripts que dependian de autoconcederse `delete`/`file` o de `confirm:true` deben ejecutarse con el perfil `--allow` adecuado y, para destructivos, esperar el flujo de aprobaciones futuro (en 2B.1 no hay forma de autoconfirmar en `serve`). Las rutas requieren `--allow-dir`.

## 3. MCP: actor/confirm de servidor

- **Antes:** `McpServer::callTool` leia `_actor`/`actor` y `_confirm`/`confirm` del payload del cliente; un agente podia hacerse pasar por otro y confirmar operaciones destructivas.
- **Ahora:** `actor` efectivo es el del servidor (`mcp` por defecto, configurable en el constructor), `confirm=false`; los campos de actor/confirm del cliente se ignoran. Los argumentos de herramienta se validan contra el esquema (`additionalProperties:false`), por lo que meter `actor`/`confirm` dentro de `arguments` produce error de validacion del comando.
- **Adaptacion:** la expectativa de `testMcpAcceptance` se actualizo al actor `mcp` (se conservan los 516 checks). Los agentes que necesiten operaciones destructivas deberan usar el mecanismo de aprobaciones (2B.9) o permisos/perfil adecuados sin autoconfirmar. Las operaciones de lectura/edicion habituales no requieren cambios.

## 4. Puente de extensiones: TCP loopback eliminado; named pipe autenticado

- **Antes:** `extensions.call` abria un `ExtensionBridge` TCP en `127.0.0.1` sin autenticacion y el hilo del socket podia llamar directamente a `Dispatcher::execute` (reentrancia/carrera). El SDK Python usaba `bridge_port`.
- **Ahora:**
  - cada llamada crea un named pipe local con ACL de usuario actual, token aleatorio de un solo uso (`--bridge-pipe`/`--bridge-token`) y lanza `run_extension.py` como subproceso aislado con stdio acotado y timeout de 30 s;
  - las peticiones del puente se encolan (max. 64) y el **hilo de control** las ejecuta serializadas mediante ejecucion anidada; nunca se llama al `Dispatcher` desde el hilo del pipe;
  - permisos efectivos = interseccion de los permisos declarados por la extension con los del llamante autenticado; si no queda ninguno -> `PERMISSION_DENIED`; `actor` efectivo `extension:<id>`; `confirm=false`; `system.batch` prohibido desde extension;
  - archivo temporal de parametros con DACL privada y nombre aleatorio; `runProcessCapture` con timeout que no se queda inanicionado por salida continua; max. 8 MiB de salida capturada;
  - `daw.exe mcp`/`serve` y `daw-core` no abren puertos TCP; se elimino el enlace `ws2_32` y `winsock2`.
- **Adaptacion:** `DawClient(bridge_port=...)` lanza `UNSUPPORTED`; usar `bridge_pipe` + `bridge_token` (el lanzador `extensions.call` ya lo hace automaticamente). `run_extension.py` acepta `--bridge-pipe`/`--bridge-token` en lugar de `--bridge-port`. Las extensiones que llamaban comandos destructivos o `system.batch` recibiran error. El SDK sigue importando `socket` por compatibilidad pero ya no se usa para el puente.

## 5. Seguridad de rutas en extensiones, plugins y batch

- `extensions.load`: el manifiesto se canonicaliza y debe quedar dentro de los directorios permitidos; `entry` se canonicaliza y debe quedar dentro del directorio de la extension y de los directorios permitidos (sin symlinks/junctions que escapen).
- `plugin.scan`: cada archivo `.clap`/`.vst3` se canonicaliza y debe permanecer dentro del directorio permitido; se omiten enlaces que apunten fuera. Los directorios por defecto solo se escanean si estan concedidos; `plugin.scan` exige permiso `file` y no se simula (ejecuta plugins externos).
- `system.batch`: cada subcomando se valida con el mismo `CallContext` (permisos/confirm/actor); no se puede elevar permiso dentro del lote; `tutor.apply` y `library.preview` usan ejecucion anidada sin reentrar `Dispatcher`; profundidad maxima 8; un fallo hace rollback total.
- `effects.add_plugin`, `instrument.set_clap/set_vst3`, `project.save/load`, renders, biblioteca, grabacion, etc. usan la misma politica de rutas.

## 6. Tokens, transporte local y fichero de token

- Named pipe local con DACL solo usuario actual + SYSTEM y `PIPE_REJECT_REMOTE_CLIENTS`; max. 32 conexiones; sin puertos de red.
- Tokens de daemon y sesion generados con CNG (`BCryptGenRandom`), comparados en tiempo constante; nunca se registran en logs ni en mensajes de error.
- `dawai-core --token-file` crea el fichero con DACL restringida al usuario actual (+ SYSTEM) y restringe el ACL si ya existe. `dawai-client` lee tokens de fichero y solo imprime el token de sesion si el usuario no pasa `--token-out` (eleccion explicita).
- `dawai-core` rechaza campos no permitidos en el sobre (`permissions`, `actor`, `confirm`, etc.) con `VALIDATION_UNKNOWN_FIELD`; los mensajes malformados/UTF-8 invalido/frame excesivo se rechazan con `PROTOCOL_ERROR`/cierre.
- **Adaptacion:** usar `dawai-client`/`CoreClient` con ficheros de token; no esperar campos de elevacion en `request`; un cliente que necesite otro perfil debe pedir token al owner.

## 7. Confirmaciones destructivas no autoconfirmables (2B.1)

- En daemon/MCP/serve/puente de extensiones `confirm` es siempre `false`. Por tanto, comandos con `destructive:true` (p. ej. `track.delete`, `midi.clear_clip`, `effects.remove`, etc.) devuelven `CONFIRMATION_REQUIRED` aunque el perfil tenga `delete`. En `restricted`/`editor` sin `delete` devuelven `PERMISSION_DENIED`.
- **No es un olvido:** es la politica restrictiva aprobada hasta que 2B.9 implemente propuestas/aprobaciones de servidor no falsificables y modos de control compartido. Los tests de seguridad verifican que no se puede elevar ni autoconfirmar.

## 8. Persistencia: sin sobrescritura silenciosa y bloqueo por ruta

- **Antes:** `project.save` sobrescribia cualquier archivo permitido sin comprobar si otro proceso/sesion lo tenia abierto o si habia cambiado en disco; no habia proteccion entre dos sesiones sobre la misma ruta.
- **Ahora:**
  - `project.save` sobre un archivo existente que esta sesion no cargo/guardo antes -> `FILE_EXISTS` (hay que cargarlo o guardar en una ruta nueva).
  - `project.save` sobre un archivo conocido cuyo contenido/metadatos cambiaron externamente (o fue eliminado) -> `EXTERNAL_MODIFICATION` sin sobrescribir (huella tamano+FILETIME+SHA-256).
  - Lock cooperativo por ruta canonica (case-insensitive, symlinks/junctions resueltos): sesiones daemon lo mantienen mientras tienen el proyecto abierto; un segundo daemon/sesion o un standalone que intente cargar/guardar la misma ruta recibe `PROJECT_LOCKED`. Los `Dispatcher` standalone usan lease transitorio por operacion y conservan la huella para guardados posteriores.
  - Escritura atomica con `.tmp` + `.bak` + `MoveFileExW(REPLACE_EXISTING|WRITE_THROUGH)`; si falla no se borra el destino.
- **Adaptacion:** scripts que guardaban repetidamente sobre un archivo creado por otro proceso sin cargarlo deben cargarlo primero o usar una ruta nueva. Los tests standalone que cargan en un segundo `Dispatcher` despues de guardar siguen funcionando (lease transitorio). No hay auto-recuperacion de cambios sin guardar tras crash en 2B.1.

## 9. Concurrencia/RT y errores de publicacion

- `system.batch`/`tutor.apply`/extensiones ya no reentran `Dispatcher`; una transaccion = un undo/revision/publicacion. Si la publicacion al motor falla se devuelve `PUBLISH_FAILED` y se hace rollback logico (nunca se ignora el error).
- `project.save`/render/export/recording/jobs/extensiones son efectos externos no reversibles por rollback; `simulate` los bloquea o devuelve `INVALID_OPERATION` para los que no se pueden simular sin efectos.
- `simulate` no incrementa revision, no deja undo, no publica y no escribe archivos/cambia preview/record/plugins/extensiones (guardas indicadas en `SHARED_CORE_ARCHITECTURE.md`).
- Los jobs (`jobs.*`) protegen estado/error/resultado con mutex; `hasActiveJobs`/`reapFinishedJobThreads` son seguros; cerrar una sesion con jobs activos cancela y une los hilos en tiempo acotado.
- El puente de extensiones ya no ejecuta en el hilo del socket; el hilo de audio no destruye renderers/plugins ni cierra editores (reclamacion diferida en hilo de control/GUI; lock de editor con timeout corregido).
- **Riesgos RT restantes** (documentados para 2B.4/2B.6/2B.10): asignaciones en `BlockRenderer::renderBlock` para eventos/parametros de plugins y en hosts CLAP/VST3 por bloque, plugins de terceros no RT-safe, editores nativos fuera de headless, publicacion de snapshot completo sin grafo compilado.

---

## 10. Resumen de pruebas de seguridad nuevas

`tst_daemon` verifica: rechazo de campos `permissions`/`actor`/`confirm`, restriccion de perfiles, `PERMISSION_DENIED`/`CONFIRMATION_REQUIRED`, ausencia de tokens en logs, token-file privado, ACL/formato de token, canonicalizacion/ADS/junction/revocacion de grants, lock de proyecto entre sesiones y liberacion tras cierre/crash, deteccion de modificacion externa, rechazo de sobrescritura desconocida, JSON/UTF-8/frame invalido, cliente lento, desconexion durante operacion, cola llena, cierre con job activo, carreras de jobs, publicacion/reclamacion RT fuera de hilo audio, salida WASAPI real cuando hay dispositivo. La suite previa mantiene **516 ok / 0 fallos / 37 suites**.


---

## 11. Notas de seguridad Fase 2B.2 (sin debilitar 2B.1)

La Fase 2B.2 conserva integras las reglas de 2B.1 (named pipes locales con ACL usuario+SYSTEM y `PIPE_REJECT_REMOTE_CLIENTS`, sin TCP/red, permisos/actor/confirm derivados por el servidor, `confirm=false`, grants canonicalizados/revocables, aprobaciones destructivas restringidas hasta 2B.9, sin tokens en logs/eventos/errores, sin afirmar que ACL/tokens detienen malware del mismo usuario). Cambios y comprobaciones nuevas:

- **`resumeToken` emitido por el servidor**: aleatorio (CNG), ligado al token de sesion y perfil que lo crearon; el cliente no puede elegir `clientId`, `actor`, `permissions`, `confirm` ni `resumeToken` arbitrario. Un `resumeToken` de otra credencial/perfil o inventado -> `AUTH_FAILED`. Reanudar conserva `clientId`/`actor` solo con la misma credencial.
- **Identidad de conexion vs logica**: `connectionId` (`conn_...`) separado de `clientId` (`cli_...`); el stream de eventos usa el mismo `resumeToken` (mismo cliente logico) y `SessionManager` cuenta conexiones activas por `clientId` para que `daemon.shutdown` no confunda RPC+stream con "otro cliente", pero si detecte cualquier otro cliente logico.
- **`session.list` autorizado**: con token de daemon sin tokens de sesion devuelve lista vacia; solo revela sesiones cuyos tokens de sesion se aportan (o la propia adjunta). No filtra tokens en la respuesta.
- **`daemon.shutdown`**: con sesiones activas exige owner de su sesion, sin otros clientes logicos, dirty, jobs ni reproduccion en ninguna sesion; si no `PERMISSION_DENIED`/`SESSION_BUSY`. Sin sesiones, el token de daemon puede apagar. Cerrar Studio no apaga el daemon ni cierra la sesion.
- **MCP/API/SDK conectados**: `daw mcp --connect` y `daw serve --connect` no crean `Dispatcher`/`Project` local; ignoran `permissions`/`actor`/`confirm` del payload y usan el perfil del token de sesion. `--profile` es solo comprobacion. Claude/OpenCode config no debe incluir tokens inline; se leen de ficheros privados. `session.token`/`resume.token` escritos por la GUI usan escritura privada; el SDK/CLI escriben los ficheros indicados por el usuario (se recomienda ubicacion privada).
- **Suscripciones/backpressure**: los handlers con pump activo usan `waitReadable` (`PeekNamedPipe`) y no bloquean el hilo de control; un suscriptor lento solo bloquea su pump. `writeFrame` dejo de usar `FlushFileBuffers` y `close()` dejo de llamar `DisconnectNamedPipe` para evitar deadlocks y perdida de la respuesta final; las pruebas `tst_daemon`/`tst_sync` verifican auth/respuestas tras cierre.
- **Mutaciones inciertas**: GUI/MCP/API/SDK devuelven `OUTCOME_UNKNOWN` si se pierde la conexion durante una mutacion y no reintentan automaticamente; `STALE_REVISION`/`IDEMPOTENCY_CONFLICT`/`RESYNC_REQUIRED` se exponen de forma estructurada. No hay exactly-once tras reinicio del daemon o caducidad de la cache de idempotencia (300 s/LRU).
- **Evidencia**: `tst_sync` cubre replay idempotente tras reconexion, impugnacion de identidad, conflicto de revision, permisos editor/restricted, `session.list`, `daemon.shutdown`, gap por eviccion y suscriptor lento; `tst_shared_session` cubre estados auth/version/daemon unavailable, auto-arranque sin daemons duplicados, rechazo de aprobaciones destructivas y cierre de Studio sin cerrar sesion; `tests/python/test_shared_session.py` cubre CLI/SDK/MCP/API conectados.
