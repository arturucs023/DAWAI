# PHASE_2B1_REPORT - Shared Core Daemon (`dawai-core`)

- **Fecha:** 2026-12-17
- **Rama:** `feature/qt6-migration` — **commit independiente de 2B.1** (base `45c8513`, Fase 2B.0)
- **Alcance:** Fase 2B.1 aprobada: daemon local headless C++20 sin Qt, IPC v1 por named pipes, sesiones, hilo de control/Dispatcher único, transacciones/revisión/idempotencia base, seguridad de rutas/extensiones/serve/MCP, persistencia con lock/huella, base de publicación RT, cliente C++/CLI, tests y documentación.
- **Fuera de alcance (no iniciado):** 2B.2 (migración GUI/MCP/API/CLI/SDK al daemon, ChangeSets/push/reconexión/CommandTransport+IpcTransport), 2B.3 (Live Agent Follow), 2B.4–2B.8 (grafos/DSP/modular/v8), 2B.9 (aprobaciones/control compartido), 2B.10 (validación final) y Fase 3. **El formato de proyecto sigue siendo v7.**
- **Documentos:** `SHARED_CORE_ARCHITECTURE.md`, `IPC_PROTOCOL.md`, `SECURITY_CHANGES_2B1.md`, `LEARNING_GUIDE_PHASE_2B1.md`, evidencia en `phase2b1/`.

---

## 1. Resultado ejecutivo

Implementado y verificado:

1. **`dawai-core`** (target core-only, C++20, sin Qt): proceso headless que escucha en `\\.\pipe\<nombre>`, autentica clientes con token de daemon, gestiona sesiones (`SessionManager`) y ejecuta cada sesión en su propio hilo de control (`ProjectSession`) dueño único de `Dispatcher`/`Project`/revisiones/undo/`WasapiEngine`.
2. **Protocolo IPC v1** (`src/ipc/`): framing `uint32_le` + JSON UTF-8 estricto, max 8 MiB, handshake `hello`, versionado, límites, errores estructurados, sesiones/tokens/perfiles, `request` con `expectedRevision`/`opId`/`simulate`, `events.poll`, `session.close`, `daemon.shutdown`. Named pipes con DACL del usuario actual (+ SYSTEM), `PIPE_REJECT_REMOTE_CLIENTS`, sin puertos de red; interfaz de transporte preparada para Unix domain sockets futura.
3. **Cliente C++ y CLI**: `CoreClient` reutilizable con mutex interno (`dawclient`) y `dawai-client` (create-session/request/grant-path/revoke-path/list-grants/issue-token/poll-events/close-session/shutdown-daemon) con tokens leídos/escritos en ficheros.
4. **Concurrencia y transacciones**: un solo hilo de control por sesión; conexiones solo encolan/responden; cola acotada 256 con `QUEUE_FULL`; `system.batch` como una transacción (un undo/una revisión/una publicación), rollback consistente y `failedIndex`; `tutor.apply`/`library.preview` sin reentrar `Dispatcher`; `PUBLISH_FAILED` con rollback lógico; jobs y `pendingParams_` de plugins sin carreras; `revision`/`stateVersion`/`eventSeq` separados; sin subida de revisión en lecturas/simulate/save/render/transporte.
5. **Seguridad**: perfiles de servidor `owner`/`editor`/`restricted`; cliente no puede declarar `permissions`/`actor`/`confirm` en el sobre; actor derivado por servidor; confirmaciones destructivas no falsificables (`confirm=false`; aprobaciones en 2B.9); sin cwd implícito; `PathGrants` canonicalizados/revocables (rechaza NUL, `\\?\`, `\\.\`, ADS `:`, unidades relativas; resuelve `..`/symlinks/junctions; contención case-insensitive); misma política aplicada a extensiones/manifiesto/entry y `plugin.scan`; puente de extensiones TCP eliminado y sustituido por named pipe local autenticado con token de un solo uso, subproceso aislado, pump serializado en hilo de control y permisos efectivos interseccionados; `daw serve` solo permite reducir permisos y fija actor `local-api`; MCP fija actor `mcp` e ignora actor/confirm del cliente; tokens CNG, comparación en tiempo constante, nunca en logs; token-file con DACL privada.
6. **Persistencia**: `ProjectFileLease` cooperativo por ruta canónica (hash SHA-256 de ruta normalizada case-insensitive, archivo de lock `share=0` + `DELETE_ON_CLOSE`): persistente en sesiones daemon (una sesión/proyecto; `PROJECT_LOCKED` para duplicados/standalone), transitorio en standalone; `FileStamp` (tamaño + FILETIME + SHA-256) detecta modificación/borrado externo (`EXTERNAL_MODIFICATION`) y rechaza sobrescribir archivo existente desconocido (`FILE_EXISTS`); escritura atómica `.tmp` + `.bak` + `MoveFileExW(REPLACE_EXISTING|WRITE_THROUGH)`; tras crash el OS libera el lock y el `.daw.json` guardado sigue cargable; sin auto-recuperación completa (documentado).
7. **Base RT/audio**: `SnapshotChannel` SPSC lock-free con adopción en frontera de bloque y reclamación diferida en hilo de control; `WasapiEngine` prepara renderer fuera de RT, nunca destruye/cierra en el hilo de audio, preserva transporte, usa `try_lock` para monitor ring y parámetros de plugins; `outputPeak` corregido (solo muestras renderizadas, reset en stop/stopPlayback); runner de editores en hilo GUI con timeout corregido (sin mutex retenido durante plugin); `dawai-core` headless devuelve error estructurado honesto en `plugin.open_editor`; riesgos RT restantes documentados para 2B.4/2B.6/2B.10.
8. **Componentes actualizados**: `daw serve`, MCP, puente de extensiones y GUIs Win32 conceden directorios explícitamente; tests previos conservados (**516 ok / 0 fallos / 37 suites**; 164 comandos; formato v7) con solo el ajuste documentado de la expectativa de actor MCP.

---

## 2. Archivos y cambios estructurales

### Nuevos (núcleo sin Qt)

- `src/core/session/SessionTypes.{hpp,cpp}`, `Revision.hpp`, `PathGrants.{hpp,cpp}`, `ProjectFileGuard.{hpp,cpp}`, `IdempotencyCache.{hpp,cpp}`, `EventJournal.{hpp,cpp}`, `ProjectSession.{hpp,cpp}`, `SessionManager.{hpp,cpp}`.
- `src/ipc/Transport.hpp`, `Protocol.{hpp,cpp}`, `Security.{hpp,cpp}`, `NamedPipeTransport_Win32.{hpp,cpp}`.
- `src/audio/SnapshotChannel.hpp`.
- `src/daemon/main.cpp` (target `dawai-core`).
- `src/client/CoreClient.{hpp,cpp}` (lib `dawclient`) y `src/client/main.cpp` (target `dawai-client`).
- `tests/tst_daemon.cpp` (target CTest `tst_daemon`).
- Documentación: `docs/qt6-migration/SHARED_CORE_ARCHITECTURE.md`, `IPC_PROTOCOL.md`, `SECURITY_CHANGES_2B1.md`, `LEARNING_GUIDE_PHASE_2B1.md`, `PHASE_2B1_REPORT.md`, `phase2b1/README.md` + logs.

### Modificados

- `CMakeLists.txt`: `dawlib` ampliado con session/ipc/projectfileguard; `dawclient`, `dawai-core`, `dawai-client`, `tst_daemon` y `add_test`; enlace `advapi32`/`bcrypt` (bibliotecas del sistema; retirado `ws2_32`).
- `src/core/Commands.{hpp,cpp}`: transacciones únicas/batch/nested/rollback/publish, `simulate` guards, `PathGrants`/`allowDir`/`revokeDir`/`setAllowedDirs`, jobs con `Job::mutex`/`hasActiveJobs`/`reapFinishedJobThreads`, puente de extensiones autenticado en hilo de control, canonicalización de manifiesto/entry/plugin scan, `writeTextAtomic`/`readTextFile` Win32 + `MoveFileExW` + huella/lock de proyecto, ajustes de flags `mutating`/descripciones.
- `src/audio/Wasapi.{hpp,cpp}`: publicación por `SnapshotChannel`, retiro/reclamación fuera de RT, runner de editores, telemetría `outputPeak` corregida, `publishMutex_`, limpieza segura.
- `src/plugins/Vst3Host.{hpp,cpp}`, `src/plugins/ClapHost.{hpp,cpp}`: `pendingParams_` con mutex + `try_lock` en audio.
- `src/ui/bridge/ControlWorker.cpp`: `setEditorTaskRunner` marshalling a hilo GUI con timeout; corrección del mutex en `runEditorCall` (no se retiene durante plugin).
- `src/main.cpp`: `serve` solo reduce permisos, actor `local-api`, confirm false; ayuda de `script` sin `--actor` falso.
- `src/ai/McpServer.{hpp,cpp}`: actor de servidor y confirm false; campos de cliente ignorados.
- `src/gui_main.cpp`, `src/gui_studio_main.cpp`: concesión explícita de directorios tras diálogos/acciones (sin cwd implícito).
- `sdk/python/dawai.py`, `sdk/python/run_extension.py`: puente por `bridge_pipe`/`bridge_token` (framing length-prefixed), `bridge_port` rechazado con `UNSUPPORTED`.
- `tests/tests.cpp`: `allowDir` explícito para SDK/extensiones y expectativa de actor `mcp` en aceptación MCP.
- `scripts/run_tests.py`: reglas de módulos para `src/core/session`, `src/ipc`, `src/daemon`, `src/client`.
- `.github/workflows/ci.yml`: paso CTest `tst_daemon` en core-only (no ejecutado en GitHub Actions desde este entorno).
- Roadmap/diagrama: `MIGRATION_PLAN.md`, `COMMUNICATION_DIAGRAM.md`.

---

## 3. Concurrencia, transacciones y errores corregidos

| Problema auditado | Corrección 2B.1 | Prueba |
|---|---|---|
| `Dispatcher` no thread-safe / acceso concurrente | Hilo de control único por `ProjectSession`; conexiones solo encolan; `submit` con cola 256 | `testDaemonConcurrentClientsAndConflict`, flujo A/B |
| Reentrancia de `system.batch`, `tutor.apply`, extensiones | `executeNested` sin recursión; `system.batch` manejado en `handle`; extensión con pump en hilo de control | 516 tests previos + `testDaemonFunctionalFlow` batch/extensiones |
| `system.batch` publicaba/undo/revisión por subcomando; fallo parcial inconsistente | Una transacción: snapshot/rollback/undo/stateVersion/publish únicos; `failedIndex` | `testDispatcherTransactionsAndPersistence`, batch válido/inválido daemon |
| `stateVersion` sin revisión ni `expectedRevision` | `RevisionCounter` atómico por sesión + `expectedRevision`/`STALE_REVISION`; `stateVersion` sincronizado; `eventSeq` separado | stale revision, concurrencia con reintentos |
| Carreras `Job.state/error/result` | `Job::mutex`, `hasActiveJobs`, `reapFinishedJobThreads`, jobs sobre copia | polling concurrente + cierre con job activo |
| `pendingParams_` VST3/CLAP carrera control/audio | mutex + `try_lock` audio | compilación/tests VST3/CLAP previos; revisión código |
| Hilo RT destruía renderer/cerraba editores o tomaba locks | `SnapshotChannel`, retiro/reclamación control o runner GUI, `try_lock`, `outputPeak` corregido | `testSnapshotAndWasapiBase`, `testRealAudioWhenPossible` |
| Editor timeout bloqueado por mutex | Se suelta mutex de estado antes de llamar al plugin | Qt `tst_bridge` (timeout/cancelación) |
| Clientes lentos/bloqueos | Hilo por conexión; control solo ejecuta; cola acotada; `CancelIoEx`/handles atómicos | cliente parcial lento no bloquea A |
| Desconexión durante operación | Idempotencia y estado consistente; daemon sigue vivo | test raw disconnect + `project.get` consistente |
| Cierre con jobs activos | `Dispatcher::~Dispatcher` cancela/joins; `ProjectSession::stop` con `stopMutex_`; cola drenada | daemon J `jobs.start` + cierre con estado `running` |
| Error de publicación ignorado | `afterMutation` devuelve error -> `PUBLISH_FAILED` + rollback | `testDispatcherTransactionsAndPersistence` |
| `outputPeak` obsoleto al final/stop | Solo muestras renderizadas del bloque; 0 en stopPlayback/stop | test base + WASAPI real (peak 0.1949, reset) |

---

## 4. Seguridad implementada (resumen; detalle en `SECURITY_CHANGES_2B1.md`)

- Named pipe local `\\.\pipe\...` con DACL usuario actual + SYSTEM, `PIPE_REJECT_REMOTE_CLIENTS`, `FILE_FLAG_FIRST_PIPE_INSTANCE`, sin TCP/HTTP/WebSocket/puertos; 32 conexiones; 8 MiB frame; 8 parse errors.
- Handshake con `protocol:1`, token de daemon CNG, comparación en tiempo constante, `clientId`, `capabilities`; token-file privado; tokens nunca en logs (verificado en test de flujo).
- Sesiones/tokens/perfiles: `owner`/`editor`/`restricted`; `session.issue_token`/`grant_path`/`revoke_path`/`close` solo owner; attach con token; actor `client:<clientId>` de servidor.
- Sobre de `request`: allow-list de campos; `permissions`/`actor`/`confirm` rechazados con `VALIDATION_UNKNOWN_FIELD`; params validados por spec; `confirm=false` en daemon/MCP/serve/extensión; destructivos -> `PERMISSION_DENIED`/`CONFIRMATION_REQUIRED` (aprobaciones en 2B.9).
- `PathGrants`: canonicalización/junctions/symlinks/ADS/case; revocación; aplicada a proyecto, extensiones (manifiesto+entry) y plugin.scan (cada archivo canonicalizado dentro del dir permitido); sin cwd implícito ni auto-grant de padre.
- Extensiones: puente TCP eliminado; named pipe local + token único + subproceso aislado + pump serializado + permisos efectivos interseccionados + `confirm=false` + sin `system.batch` + cola 64 + timeout 30 s + params temporal con DACL privada.
- `daw serve`: permisos del payload solo intersección con `--allow`; actor `local-api`; `confirm=false`; `simulate` soportado. MCP: actor `mcp` de servidor, `confirm=false`, campos cliente ignorados.
- Persistencia: lock cooperativo (no solo mapa en memoria; archivo de lock del OS por proceso), huella SHA-256+tamaño+FILETIME, atomización, rechazo de sobrescritura desconocida/modificada.

---

## 5. Pruebas y evidencia

> Resultados locales de este entorno; **GitHub Actions no se ejecutó** desde aquí. Logs en `docs/qt6-migration/phase2b1/logs/` (ver `phase2b1/README.md`).

### 5.1 Matriz de validación (rellenar con timings finales)

| Validación | Resultado | Tiempo | Log |
|---|---|---|---|
| Build core-only Release (`core-release`) | **OK**, exit 0 | 15,20 s | `build-core-release.txt` |
| Build Qt Release (`qt-release`) | **OK**, exit 0 | 170,74 s | `build-qt-release.txt` |
| Build Qt Debug (`qt-debug`) | **OK**, exit 0 | 161,65 s | `build-qt-debug.txt` |
| Core suite Release fresca (`scripts/run_tests.py --level full`) | **516 ok / 0 fallos / 37/37 suites** | 22,7 s (wall) | `core-tests-core-release.{txt,json}` |
| Core suite Qt Release | **516 ok / 0 fallos / 37/37 suites** | 21,3 s (wall) | `core-tests-qt-release.{txt,json}` |
| `tst_daemon` Release (unit + standalone + daemon real + concurrencia + crash + RT/audio real) | **251 ok / 0 fallos**, exit 0 | 8,13 s | `tst-daemon-release.txt` |
| `tst_daemon` Debug (asserts/checks STL MSVC) | **251 ok / 0 fallos**, exit 0 | 113,16 s | `tst-daemon-debug.txt` |
| CTest Qt Release (`ctest --preset qt-release`) | **9/9 passed** (incluye `tst_daemon`) | 43,60 s | `ctest-release.txt` |
| CTest Qt Debug (`ctest --preset qt-debug`) | **9/9 passed** (incluye `tst_daemon`) | 536,16 s | `ctest-debug.txt` |
| `daw.exe info` (164 comandos, v7) | **164 tools, `formatVersion: 7`**, 3 dispositivos de salida | 0,05 s | `daw-info.json` |
| `dawai-core.exe` sin dependencias Qt (`dumpbin /dependents`) | **Sin DLLs Qt** (solo sistema: ole32, AVRT, MFPlat, ADVAPI32, bcrypt, KERNEL32, USER32, CRT/MSVC) | — | `dawai-core-dependents.txt` |
| Audio real WASAPI salida (`Altavoces (Artur)` 48 kHz, 2 ch) | **OK**: `peak=0.194869`, `pos=8640`, snapshot publicado durante reproducción, `outputPeak` reset a 0 | incluido en test | `tst-daemon-release.txt`, `tst-daemon-debug.txt` |
| Audio real grabación (shard `recording` de la suite previa, 23 checks) | **OK** en core-release y qt-release | incluido en suites | `core-tests-*.txt` |
| GUI Win32 `daw-gui.exe` (arranque/cierre controlado) | **OK**: ventana `DAWAI Studio - AI-Native DAW` visible, cierre WM_CLOSE limpio, exit 0 | ~2 s | `gui-win32-smoke.txt` |
| Standalone `daw.exe serve` real en `tst_daemon` | **OK**: permisos solo reducibles, actor `local-api`, confirm/delete denegado | incluido en test | `tst-daemon-release.txt`, `tst-daemon-debug.txt` |
| Standalone offline `daw.exe render` (`phase2_demo.daw.json`) | **OK**: 180000 frames, 3,75 s, 48 kHz estéreo, peak 1,4721776, WAV 720044 bytes | 0,04 s | `daw-render-standalone.txt` |
| `dawai-core --version` / `dawai-client --help` | **OK**: `dawai-core 0.1.0-2b1 (C++20, sin Qt)` | 0,02/0,04 s | `dawai-core-version.txt`, `dawai-client-help.txt` |

### 5.2 Pruebas nuevas (`tst_daemon`)

Cubre, con procesos reales y `CoreClient` real (no mocks):

- **Protocolo/seguridad unidad**: UTF-8 sobrelargo/truncado/surrogado/NUL/`>10FFFF`, JSON estricto sin modificar salida en error, frames 0/max/exceso, error JSON, tokens CNG/formato/tiempo constante, fichero privado.
- **Rutas/grants**: rechazos NUL/`\\?\`/`\\.\`/ADS/unidad relativa, normalización `..`/case, límites de contención, junction real (`mklink /J`) resuelto y bloqueado fuera del grant, duplicados/TTL/revocación/clear.
- **Idempotencia/journal**: hit/miss/conflicto/aislamiento sesión-cliente/TTL/LRU acotada, journal ring/since/limit.
- **Dispatcher**: pista/clip, batch válido (1 undo/1 stateVersion/1 publish), batch inválido rollback+failedIndex, simulate sin efectos/archivo/publish, fallo de publish -> `PUBLISH_FAILED`+rollback, persistencia standalone, modificación externa -> `EXTERNAL_MODIFICATION`, archivo existente desconocido -> `FILE_EXISTS`, lock persistente -> `PROJECT_LOCKED`, liberación al cerrar, revokeDir.
- **Jobs/cola**: proyecto pesado, `jobs.start` render real con polling concurrente de `jobs.status` + `hasActiveJobs`, cancelación/join en destructor, `ProjectSession` maxQueue=1 -> `QUEUE_FULL`, render completado.
- **RT**: `SnapshotChannel` 8 publicaciones con destrucción exclusiva en hilo productor, timeout retira oferta sin perder ownership, `WasapiEngine::publish` sin audio con runner de editores en hilo control, `outputPeak` reset, audio real WASAPI (Altavoces 48 kHz): inicia, publica, reproduce con peak > 0, publica snapshot durante reproducción, stop limpio.
- **MCP**: `actor`/`confirm` spoof en payload ignorados; log actor `mcp`.
- **Standalone `daw.exe serve` real**: proceso con stdio; `permissions` solicitados no elevan `--allow read`; actor efectivo `local-api`; confirm/delete spoof denegado; exit 0.
- **Flujo funcional obligatorio con daemon real**: arranque `dawai-core`; A crea sesión vacía y pista MIDI; B es un **proceso independiente** (`tst_daemon --helper-b`) que usa `CoreClient`, observa la pista y crea clip; A consulta proyecto y añade nota; B (conexión independiente) añade nota; convergencia; batch válido; batch inválido rollback; `expectedRevision` obsoleta; `opId` retry/conflicto/aislamiento por cliente; cliente restricted + intentos de elevación por campos del sobre; editor no puede delete ni elevar por batch; owner no autoconfirma destructivo; peticiones malformadas JSON/UTF-8/oversize/sin auth/token incorrecto; cliente lento con frame parcial no bloquea A; desconexión durante operación deja estado consistente; desconexión de ambos y reconexión A2/B2 con proyecto/revisión/notas persistentes; grant-path, save, render WAV legible con peak, revocación de grant deniega render/save; segunda sesión C no puede cargar/guardar el proyecto en uso (`PROJECT_LOCKED`), D sí puede tras cerrar A; modificación externa detectada en daemon; cierre con job activo (`estado job: running`, cierre rápido); cierre ordenado de sesión/daemon, exit 0 y log sin tokens.
- **Concurrentes**: 4 hilos con `CoreClient` independientes, 5 mutaciones exitosas cada uno con `expectedRevision` y reintentos `STALE_REVISION`; 20 mutaciones = exactamente 20 revisiones.
- **Crash/restart**: sesión con lock persistente y proyecto guardado; `TerminateProcess` del daemon; reinicio con mismo pipe/token-file; nueva sesión carga el `.daw.json` (lock liberado), conserva pista; apagado limpio.

### 5.3 Suite previa conservada

- **516 ok / 0 fallos / 37 suites** (`daw_tests --level full`); **164 comandos**; **formato v7**.
- Cambio justificado en test: `testMcpAcceptance` espera actor `mcp` (antes `mcp-aceptacion` del cliente), según la política de actor de servidor. Resto sin cambios funcionales; se añadieron `allowDir` explícitos donde los tests dependían del cwd implícito (seguridad).

### 5.4 Herramientas de estrés/memoria/concurrencia

- Ejecutados: tests concurrentes reales (clientes CoreClient en hilos), jobs/polling concurrente, pruebas de crash/restart, render pesado, builds Debug con comprobaciones STL/asserts de MSVC (detectaron dos usos inválidos de `memory_order` en atomics, corregidos), WASAPI real.
- Disponibilidad en el entorno: `Application Verifier`/`verifier.exe` presentes pero no se habilitó a nivel de sistema (requiere configuración/privilegios y afecta a todo el sistema); no hay ASan/TSan configurados en los presets del proyecto. Se documenta como límite; no se afirma cobertura de sanitizers.

---

## 6. Decisiones aplicadas y desviaciones

- Decisiones 1–8 de 2B.0 aplicadas:
  - Ciclo de vida: daemon activo tras cerrar clientes; idle timeout configurable por defecto 0; nunca cierra sesión con clientes/jobs/playback/dirty; sin autosave/discard; reconexión a la sesión viva; distinción cliente/sesión/daemon.
  - Transporte: named pipes locales con ACL, sin TCP/HTTP/WebSocket; abstracción de transporte; protocolo versionado; límites.
  - Seguridad: cambios breaking permitidos y documentados en `SECURITY_CHANGES_2B1.md`; actor/permisos/confirm de servidor; lock de proyecto cooperativo; rutas canonicalizadas; puente TCP retirado; `serve`/MCP endurecidos.
  - Editores headless: `plugin.open_editor` devuelve error estructurado honesto; sin editor no implica sin procesado; estrategia de affinity en 2B.6/2B.10.
  - Formato: v7 conservado; sin v8 en 2B.1.
- No se introdujo ninguna dependencia externa nueva (solo bibliotecas del sistema Windows ya disponibles: `bcrypt`, `advapi32`).
- No se inició 2B.2 ni fases posteriores.
- Límite honesto documentado: `project.save` que falla en publicación tras escribir el archivo deja el archivo escrito (efecto externo no reversible); los locks son cooperativos frente a terceros; no hay auto-recuperación de cambios sin guardar; idempotencia/cache/journal/sesiones son en memoria y no sobreviven a un reinicio/crash; la publicación RT base aún tiene asignaciones en eventos/parámetros de plugins y riesgos de plugins de terceros para 2B.4/2B.6/2B.10.

---

## 7. Preparación para 2B.2 (sin iniciar)

- Base lista para 2B.2: `SessionManager`/`ProjectSession`/`EventJournal`, `revision`/`expectedRevision`/idempotencia, `CoreClient` y protocolo v1, `PathGrants`, transporte abstracto y `SnapshotChannel`.
- 2B.2 deberá abordar: ChangeSets/diffs incrementales y suscripción push con `sinceSeq`/resync, backpressure por suscriptor y coalescencia, `CommandTransport`/`IpcTransport` en Qt sustituyendo el acoplamiento directo conservando la fachada `DispatcherClient`/QML, fachadas MCP/API/CLI/SDK conectadas al daemon, reconexión y pruebas de contrato/paridad entre transportes.
- No se ha modificado el puente Qt a IPC ni migrado MCP/API/SDK; siguen en modo in-process/standalone.

---

## 8. Estado de aceptación

- Fase 2B.1 **ejecutada y verificada localmente**; pendiente de **revisión y aprobación explícita del usuario**.
- **No iniciar 2B.2** hasta recibir aprobación. La Fase 3 no se inicia hasta completar/aprobar toda la Fase 2B.
- CI de GitHub Actions inspeccionada y actualizada en el repo, pero **no ejecutada en GitHub desde este entorno**; la validación aquí es local con los comandos registrados en `phase2b1/README.md`.
