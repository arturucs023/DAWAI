# PHASE_2B_IMPLEMENTATION_PLAN — Shared Core, Live AI & Modular Architecture

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Fecha:** 2026-12-17 (actualizado 2026-12-19 tras Fase 2B.6)
- **Rama:** `feature/qt6-migration` · **Base:** commit `dadaad8` (Fase 2A aprobada; dirección visual A1 Modular Dark por defecto, A2/A3 seleccionables).
- **Estado:** plan posterior a la auditoria `PHASE_2B_AUDIT.md` (2B.0). **Ejecutadas y aprobadas:** 2B.0, 2B.1 (`ae68003`), 2B.2 (`9624806`), 2B.3 (`67e5e0f`, + ajuste `20b9872`) y 2B.4 (`00817f9`). **Ejecutadas y pendientes de aprobacion explicita:** **2B.5 - Routing Grid** (2026-12-18): RoutingGraph autoritativo en `Project` v8, migracion v1..v7 y escritor v7/v8, 16 comandos `routing.*` (180 totales), ejecucion real en `BlockRenderer`/WASAPI con PDC/sidechain/hot params/crossfade, Routing Grid Qt sobre Scene Graph reutilizable, Live Follow, pruebas y evidencia; **2B.6 - FX Grid** (2026-12-19): `dawdsp` compartido con los 18 efectos y paridad numerica, 80 tipos de nodo FX reales, dispositivo insertable en pistas/buses/returns/Master, PDC interno/global, sidechain, macros/automatizacion, presets v1, 26 comandos `fxgrid.*` (206 totales), editor Qt sobre `GraphCanvas`, Live Follow `EditorTarget::FxGrid`, 8 presets demo y evidencia en `phase2b6/`. **No iniciadas:** 2B.7-2B.10 ni Fase 3. El formato de proyecto es **v8** (se escribe v7 si no hay perdida).
- **Regla de ejecución:** una subfase = un commit independiente + informe (`PHASE_2Bn_REPORT.md`) + guía de aprendizaje (`LEARNING_GUIDE_PHASE_2Bn.md`) + pruebas y evidencia. No se declara una subfase completada sin compilación Release/Debug/core-only, suite del núcleo y tests nuevos en verde, y sin documentar límites reales.
- **Criterio rector:** mantener C++20 sin Qt en el núcleo/daemon/grafos, preservar los 164 comandos y los 516 checks actuales, no duplicar lógica musical entre GUI/MCP/API/SDK, no simular capacidades, no romper la GUI Win32 (`daw-gui`) ni los modos standalone/headless.

---

## 1. Objetivos y principios de la Fase 2B

1. **Núcleo compartido entre procesos:** un daemon local headless es la autoridad sobre la sesión/proyecto activo; GUI, MCP, API JSONL, CLI y SDK son clientes del mismo estado vivo.
2. **Seguimiento en vivo de agentes:** la GUI observa cambios semánticos reales de agentes (no ratón simulado, no animaciones artificiales, no cambiar de editor por cada comando de un lote de cientos).
3. **Arquitectura modular real:** motor de grafos reutilizable para routing, FX y síntesis; los editores muestran y editan el grafo real del motor; los analizadores reciben señal real.
4. **Infraestructura de control humano/agente:** modos compartidos Manual/Copilot/Autopilot, Take Control, aprobaciones, permisos por agente/sesión, revocación, límites, auditoría, undo atribuido, cancelación y recuperación.
5. **Biblioteca DSP compartida** y base para la futura Native Plugin Suite, Sound Intelligence, presets on-demand y compatibilidad sonora, sin implementar esas líneas futuras completas en 2B.
6. **Estabilidad y rendimiento:**audio RT sin locks/asignaciones/IO, snapshots inmutables, arranque y operación medibles, sin regresiones de audio ni de contratos.
7. **Compatibilidad:** los clientes actuales siguen funcionando en modo standalone; el daemon y los grafos son aditivos/opcionales por feature y formato versionado; los cambios estructurales del núcleo se hacen con tests de paridad y rollback.

### 1.1 Clasificación de cambios (de `PHASE_2B_AUDIT.md §5.3`)

- **Aditivo:** nuevos módulos (`src/core/session`, `src/ipc`, `src/daemon`, `src/graph`, `src/dsp`…), target `dawai-core`, comandos nuevos `session.*`, `control.*`, `graph.*`, campos opcionales en `CallContext`/`LogEntry`/`CommandSpec`/`ParamSpec`, cliente `CommandTransport`/`IpcTransport`, `DawModular`/`GraphCanvas`, tests y docs.
- **Estructural controlado:** pipeline de ejecución del `Dispatcher` (transacción/revisión/publicación única, sin reentradas, snapshots reducidos); publicación RT-safe y ciclo de vida de plugins/editores; formato de proyecto v8 con migraciones; integración del renderer con grafos compilados; extracción de DSP; sustitución del acoplamiento directo `DispatcherClient`→`ControlWorker` por transporte inyectable conservando la fachada y QML; correcciones de seguridad de `serve`/MCP/extension bridge.
- **No se toca:** `dawlib` se amplía pero no se reescribe WASAPI/VST3/CLAP/DSP existentes sin necesidad; GUI Win32, CLI standalone, contratos públicos actuales se preservan; `dawai-design-preview` (2A) no se convierte en producto ni se rediseña.

---

## 2. Mapa propuesto de módulos, archivos y targets

> Nombres indicativos; se confirmarán en el informe de cada subfase. Todo el código nuevo de núcleo/daemon/grafos debe compilar en `windows-core-release` sin Qt.

| Área | Archivos/target propuestos | Subfase |
|---|---|---|
| Sesión/servicio | `src/core/session/SessionTypes.hpp`, `SessionManager.{hpp,cpp}`, `ProjectSession.{hpp,cpp}`, `Revision.{hpp,cpp}`, `ChangeSet.{hpp,cpp}`, `ProjectDiff.{hpp,cpp}`, `EventJournal.{hpp,cpp}`, `IdempotencyCache.{hpp,cpp}`, `PathGrants.{hpp,cpp}`, `ApprovalQueue.{hpp,cpp}` | 2B.1+ |
| IPC | `src/ipc/Transport.hpp` (interfaz), `Protocol.{hpp,cpp}` (framing/envelope/errores), `NamedPipeTransport_Win32.{hpp,cpp}`, `JsonLineTransport` (standalone), `src/ipc/CMake` dentro de `dawlib` o librería `dawipc` | 2B.1/2B.2 |
| Daemon | `src/daemon/main.cpp`, target `dawai-core` (consola, C++20, sin Qt); flags `--pipe`, `--project`, `--audio/--no-audio`, `--idle-timeout`, `--log`, `--allow-dir` inicial, `--version`, `--help` | 2B.1 |
| Cliente C++ | `src/client/CoreClient.{hpp,cpp}` (cliente IPC síncrono/asíncrono para CLI/proxies/tests); reutilizable por `daw.exe` y tests | 2B.1/2B.2 |
| Proxies MCP/API/CLI/SDK | `daw.exe mcp --connect <pipe>` / `--session <id>`; `daw.exe serve --connect`; `sdk/python` `DawClient(pipe=...)` o wrapper mediante `daw serve --connect`; modo embebido por defecto intacto | 2B.2 |
| Graph engine | Librería `dawgraph` (`src/graph/`): implementada en 2B.4 con `GraphTypes.{hpp,cpp}`, `NodeRegistry.{hpp,cpp}`, `BuiltinNodes.{hpp,cpp}`, `NodeRuntimeInternal.hpp`, `GraphValidation.{hpp,cpp}`, `GraphCompiler.{hpp,cpp}`, `GraphRuntime.{hpp,cpp}`, `GraphSerialization.{hpp,cpp}`, `GraphPublication.{hpp,cpp}`, `GraphApi.{hpp,cpp}`; DSP mínimo `dawdsp` en `src/dsp/DspPrimitives.{hpp,cpp}`. Sin comandos mutantes en Dispatcher todavía (contratos en `GraphApi`). | 2B.4 (ejecutada; pendiente de aprobación) |
| DSP compartido | Librería `dawdsp` (`src/dsp/`): biquads, dinámica, delay/reverb, modulación, saturación, FFT/ventanas, loudness; adaptadores en `EffectChain` y nodos de grafo | 2B.6/2B.7 |
| Routing/FX/Sound | `src/core/RoutingGraph.*`/integración en `Project` v8; `src/audio/GraphMixEngine.*`; nodos `src/graph/nodes/Routing*`, `Fx*`, `Sound*`; presets versionados | 2B.5–2B.7 |
| Qt modular | `src/ui/modular/` (C++ `GraphCanvasItem`, `GraphSelectionModel`, `ModularModuleModel`, `AgentActivityController`) + QML `Dawai.Modular`; target de desarrollo/validación `dawai-modular-preview` o extensión controlada de `dawai-studio`; tokens A1 de `DESIGN_SYSTEM.md` v3 | 2B.3/2B.5–2B.7 |
| Qt bridge | `src/ui/bridge/CommandTransport.hpp`, `InProcessTransport.{hpp,cpp}`, `IpcTransport.{hpp,cpp}` (Win32 pipe vía hilo lector, sin añadir Qt Network si no hace falta), adaptación de `DispatcherClient` y modelos a eventos/reconexión | 2B.2 |
| Tests | Ampliación de `tests/tests.cpp` (nuevas suites) y/o tests de integración C++/CTest de daemon (proceso real, named pipe); Qt Test para transporte/eventos/follow/grafos; fixtures de proyecto v1..v8 y de audio (deterministas); scripts de estrés/benchmark | Cada subfase |

**CMake:** nuevos targets dentro del bloque core (sin Qt) para `dawgraph`/`dawdsp`/`dawai-core` y de tests; bloques Qt solo dentro de `if(DAWAI_QT_UI_ENABLED)`; core-only debe seguir sin `Qt6_DIR`, sin `dawai-studio.exe`/`dawai-modular.exe`. Actualizar `scripts/run_tests.py` (`MODULE_RULES` para `src/core/session`, `src/ipc`, `src/daemon`, `src/graph`, `src/dsp`, `src/client`; nuevas suites/deps) y CI (compilar daemon en core-only, ejecutar tests de daemon, Debug opcional/gate, CTest completo).

---

## 3. Arquitectura detallada propuesta

### 3.1 Componentes y responsabilidades

| Componente | Responsabilidad | No debe hacer |
|---|---|---|
| `dawai-core` (daemon) | Proceso headless C++20; escucha named pipe; `SessionManager`; lifecycle; logging; sin Qt | No abre ventanas de producto ni contiene lógica de presentación |
| `SessionManager` | Crear/abrir/adjuntar/cerrar sesiones; mapear `sessionId`; evitar dos sesiones activas sobre el mismo proyecto por defecto; tokens de cliente; límites globales | No ejecuta comandos directamente |
| `ProjectSession` | Hilo de control propio; dueño de `Dispatcher` + `Project` + revisiones + historial + motor/grafo + jobs de sesión; serializa peticiones; emite ChangeSets | No comparte `Project` entre hilos; no llama a QML |
| `TransportServer`/`NamedPipeTransport` | Framing, handshake, autenticación local, cola de salida por conexión, desconexión limpia, límites | No ejecuta lógica musical ni toca `Project` |
| `EventJournal`/suscripciones | Almacenar eventos por sesión con `(revision, seq, topic)`; push a suscriptores; replay desde `sinceSeq`; detectar gap y pedir resync | No bloquea el hilo de control por un cliente lento |
| `Revision`/`Transaction` | Validar `expectedRevision`; asignar una revisión por operación confirmada; rollback atómico; idempotencia | No confundir `stateVersion` histórico con revisión de proyecto |
| `JobManager` | Pool acotado de trabajos async; estados/progreso/cancelación; ownership/actor; retención; eventos coalescidos | No mutar `Project` (trabaja sobre copia/snapshot) |
| `Audio Engine` | `WasapiEngine` (o backend nulo/headless) propio de la sesión; hilo RT aislado; snapshot compilado inmutable; telemetría por atómicos/SPSC | No cargar archivos/plugins en RT; no cerrar editores en RT |
| `dawgraph` | Tipos de señal/puertos/nodos, registro, validación, compilador, runtime RT-safe, serialización, presets/subgrafos | No depender de Qt, QML ni del `Project` concreto |
| `EffectChain`/`dawdsp` | Procesadores DSP reutilizables con parámetros/unidades/rangos; adaptadores a nodos | No duplicar algoritmos entre motor, FX Grid y futura suite nativa |
| GUI Qt (`CommandTransport`) | `InProcessTransport` (modo actual) o `IpcTransport`; eventos incrementales; reconexión; misma fachada `DispatcherClient`/controladores/QML | No tocar `Dispatcher`/`Project`/motor directamente; no usar `BlockingQueuedConnection` GUI→worker |

### 3.2 Modelo de hilos y propiedad (invariantes)

```text
Conexiones IPC (I/O threads)
  --(RequestEnvelope)-->  cola de la sesión  -->  Hilo de control de ProjectSession
                                                   ├─ Dispatcher (dueño único)
                                                   ├─ Project / undo / revisiones / EventJournal
                                                   ├─ publica RenderGraphSnapshot (inmutable) --> hilo RT (solo lectura)
                                                   ├─ despacha jobs a JobManager (hilos worker con copia/snapshot)
                                                   └─ encola eventos/respuestas a conexiones (no bloquea)
```

- **Hilo de control por sesión:** todas las peticiones (incluidas las de extensión/tutor/batch) se resuelven en orden total en este hilo. Se prohíben llamadas recursivas a `Dispatcher::execute` desde dentro de un handler; se sustituyen por helpers internos o transacciones anidadas explícitas.
- **Hilo RT:** solo `GraphRuntime::process(block)` sobre un snapshot compilado inmutable; sin locks (`std::mutex`), sin malloc/new/delete, sin `std::string`/JSON/archivos/IPC, sin destruir plugins/objetos. Parámetros/automatización se entregan por un ring SPSC preasignado o se leen de un snapshot de parámetros; los snapshots retirados se reclaman en el hilo de control tras un handshake de epoch.
- **Editores de plugins:** se abren/cierran en el hilo que creó la ventana (GUI o un hilo UI dedicado del host); `publish` nunca llama `closeAllEditors()` sobre el snapshot vivo. El daemon headless no promete editores nativos en 2B.1; estrategia en 2B.6/2B.10.
- **Jobs:** pool acotado; cada job toma copia inmutable del proyecto/plan; escribe estado bajo mutex o mediante estructura publicada; `jobs.status/list/cancel` siempre seguros; reaping de hilos terminados; retención configurable.
- **Meters/analizadores:** solo datos reales del motor; snapshots/atómicos/SPSC ring; sin bloqueos de control en RT; telemetría IPC coalescida (transporte 30 Hz; progreso de jobs 10 Hz; analizadores bajo demanda).

### 3.3 Protocolo IPC propuesto (borrador para `IPC_PROTOCOL.md` de 2B.1/2B.2)

- **Transporte Windows:** named pipe `\\.\pipe\dawai-core-v1-<hash>` (nombre configurable para tests/desarrollo), `PIPE_TYPE_BYTE`, `PIPE_READMODE_BYTE`, `PIPE_WAIT`, `PIPE_REJECT_REMOTE_CLIENTS`, `FILE_FLAG_FIRST_PIPE_INSTANCE`; DACL con el SID del usuario actual (+ SYSTEM opcional); verificación de identidad de proceso cliente (`GetNamedPipeClientProcessId` + token SID) cuando sea viable; sin puertos de red. Abstracción `ITransportServer`/`IConnection` para Unix domain sockets futura.
- **Framing:** `uint32_le length` + payload JSON UTF-8; `length` máximo configurable (p. ej. 8 MiB, rechazar con `FRAME_TOO_LARGE`); una conexión = una secuencia de mensajes; timeout de handshake; límites de peticiones en vuelo y bytes de salida por conexión.
- **Handshake:**
  - Cliente → `{"type":"hello","protocol":1,"client":{"name":"dawai-studio","version":"0.1.0","resumeToken":"..."},"capabilities":["events.v1","telemetry.v1","idempotency.v1"]}`
  - Servidor → `{"type":"welcome","protocol":1,"daemonVersion":"...","sessionSupport":true,"maxFrameBytes":...,"clientId":"cli_...","clientToken":"..."}` o `{"type":"error","code":"PROTOCOL_VERSION_UNSUPPORTED",...}`.
  - Sesiones: `session.list`, `session.create` (proyecto o vacío), `session.open` (ruta; si ya está abierta devuelve la sesión existente salvo `newInstance:true`), `session.attach`, `session.detach`, `session.close`, `session.snapshot`. Respuesta de attach: `sessionId`, `revision`, `eventSeq`, `permissions`, `mode`, `resumeToken`.
- **Petición:** `{"type":"request","id":<u64>,"sessionId":"...","command":"track.create","params":{...},"expectedRevision":<n|null>,"opId":"<uuid|null>","simulate":false,"options":{...}}`. **No se aceptan `permissions`, `actor`, `confirm` auto-declarados** en modo daemon: se derivan de la sesión/cliente/política; las confirmaciones sensibles se gestionan con propuestas/aprobaciones/tokens del servidor. Las fachadas standalone conservan su contrato actual (con la corrección de seguridad de `serve`).
- **Respuesta:** `{"type":"response","id":...,"sessionId":"...","ok":true,"result":..., "revision":<n>,"stateVersion":<n>,"eventSeq":<n>,"durationMs":...,"idempotentReplay":false}`; error: `{"ok":false,"error":{"code":"...","message":"...","field":"...","retryable":false,"details":{...}},"revision":<n>,"stateVersion":<n>,"eventSeq":<n>}`.
- **Errores nuevos propuestos:** `SESSION_NOT_FOUND`, `SESSION_CLOSED`, `SESSION_BUSY`, `AUTH_FAILED`, `PROTOCOL_VERSION_UNSUPPORTED`, `PROTOCOL_ERROR`, `FRAME_TOO_LARGE`, `QUEUE_FULL`, `LIMIT_EXCEEDED`, `STALE_REVISION`, `APPROVAL_REQUIRED`, `APPROVAL_EXPIRED`, `CONTROL_MANUAL`, `OPERATION_CANCELLED`, `IDEMPOTENCY_CONFLICT`, `RESYNC_REQUIRED`, `UNSUPPORTED_IN_DAEMON`. Se conservan los códigos actuales (`UNSUPPORTED`, `VALIDATION_*`, `PERMISSION_DENIED`, `CONFIRMATION_REQUIRED`, `NOT_FOUND`, `CONFLICT`, `INVALID_OPERATION`, `IO_ERROR`, `TRANSPORT_ERROR`, `PARSE_ERROR`, `CANCELLED`, `INTERNAL_ERROR`).
- **Suscripción/eventos:** `{"type":"subscribe","id":,"sessionId":,"topics":["*"],"sinceSeq":<n>}` → respuesta con `subscriptionId`, `revision`, `eventSeq`; después `{"type":"event","sessionId":,"revision":n,"seq":n,"topic":"notes","kind":"patch|reset","payload":{...},"actor":{"sessionId":,"clientId":,"label":},"opId":...,"timestampMs":...}`. Si `sinceSeq` es anterior al inicio del journal → `resyncRequired:true` + motivo; el cliente pide snapshot y reanuda desde el `eventSeq` del snapshot. Heartbeat/ping y cierre por inactividad.
- **Telemetría:** `telemetry.subscribe` con tópicos `transport`, `meters`, `jobs`, `analyzers.<graphId>`; primero un snapshot, luego actualizaciones coalescidas (máx. 30 Hz transporte/meters, 10 Hz progreso jobs); sin eventos por muestra.

### 3.4 Tópicos de eventos propuestos y semántica

| Tópico | Cambios incluidos | Notas |
|---|---|---|
| `project` | `reset`/`loaded`/`created`/`saved` (metadatos de proyecto, `filePath`, BPM, timeSignature, masterGain, pdcEnabled…) | `reset` implica pedir snapshot o refrescar modelos |
| `track` | alta/baja/actualización de pistas (id, kind, name, gain, pan, mute, solo, color, instrumento, effects resumen, sends) | orden estable |
| `clip` | clips MIDI/audio: alta/baja/mover/resize/split/duplicate/fades/nombre | incluye `trackId`, `clipId`, `kind` |
| `notes` | cambios de notas por clip (added/updated/deleted con ids y campos) | lotes grandes agrupados por `opId`; permitir snapshot de clip si se prefiere |
| `mixer` | master, canales, sends; resúmenes de inserts/plugins | cambios reales de mezcla |
| `automation` | lanes y puntos | target/effectId/paramId |
| `instrument`/`effects` | cambio de instrumento/cadena/parámetros/estado plugin | `effects`/`devices` si se separa |
| `routing`/`fxgraph`/`soundgraph` | nodos/edges/parámetros de grafos (topic por tipo o `graph.<id>`) | añadido en 2B.5–2B.7 |
| `transport` | play/stop/tempo/seek/posición lógica (no alta frecuencia) | telemetría de posición/picos va por `telemetry` |
| `library` | invalidación/actualización de biblioteca/colecciones/plugin.scan | cambios de DB no entran en undo del proyecto |
| `jobs` | job creado/progreso/estado/resultado/error/cancelado | progreso coalescido |
| `activity` | entradas de auditoría/bitácora relevantes | puede derivar de log/seq |
| `session` | clientes conectados/desconectados, permisos, modo de control, aprobaciones, cierre | estado compartido AI Producer |
| `engine` | dispositivo/audio ready/error/cambio de configuración | telemetría separada |

**Reglas:** cada evento lleva `revision` del commit y `seq` global monótono de sesión; varias entradas pueden compartir `revision`; los clientes aplican en orden y piden resync si detectan gap; los cambios de `system.batch` generan **un** `ChangeSet`/revisión con todos los diffs y un solo `afterMutation`; `simulate` no emite cambios ni incrementa revisión.

### 3.5 Revisiones, conflictos e idempotencia

- `revision` de sesión (entero 64-bit) comienza en 0 al crear/cargar sesión; se incrementa **una vez** por operación confirmada que cambia estado observable (proyecto o estado de sesión según clasificación); `stateVersion` se mantiene como alias compatible en respuestas/logs existentes.
- `expectedRevision` opcional en peticiones y en aprobaciones: si no coincide con la revisión actual antes de ejecutar → `STALE_REVISION` sin efectos (se registra intento fallido en bitácora con revisión actual); la respuesta incluye `revision` actual y `currentRevision` en `error.details`.
- `simulate` devuelve el resultado y la `baseRevision`; una propuesta aprobada se aplica con `expectedRevision = baseRevision` para no aplicarse a ciegas si el usuario editó mientras tanto.
- `opId` opcional por petición; cache acotada LRU/TTL por sesión (p. ej. 1024 entradas / 5 min) con hash de comando+params; reintento con mismo `opId` y misma carga devuelve la respuesta original marcada `idempotentReplay`; misma clave con carga distinta → `IDEMPOTENCY_CONFLICT`. Solo para operaciones mutantes; jobs usan su `jobId` como identidad.
- **Clasificación de comandos:** revisar `CommandSpec.mutating/destructive` y separar “cambia proyecto” de “cambia sesión/archivo/biblioteca”; `transport.set_position` no debe reconstruir el renderer ni entrar en undo del proyecto; `library.*` no debe ensuciar historial del proyecto; los cambios de flags se acompañan de tests de compatibilidad.

### 3.6 Seguridad, permisos y control compartido (base para 2B.9)

- **Identidad:** cada conexión recibe `clientId`; en handshake declara nombre/versión y puede presentar `resumeToken` de una sesión/cliente previo; el daemon asigna `sessionId`/`clientId` y emite tokens aleatorios (no secretos de red; el named pipe ya está limitado al usuario). `actor` mostrado/auditado combina etiqueta del cliente + `clientId`/`sessionId`; no se confía en `actor` del payload.
- **Permisos efectivos:** perfil por cliente/sesión (`advisor` solo lectura; `copilot` lectura+edición con aprobación/confirmación para destructivos; `autopilot` ejecución dentro de límites preautorizados; `custom`). Permisos atómicos (`read/edit/delete/export/file`) + grants de directorios con `grantId`, ruta canónica, derechos y expiración/revocación (`session.grant_path`, `session.revoke_path`); el daemon revalida también rutas almacenadas en biblioteca/extensiones. Límites: tamaño de frame/params, peticiones en vuelo, comandos por minuto, jobs concurrentes, tamaño de proyecto/grafo.
- **Confirmaciones/aprobaciones:** en modo Copilot/Manual las operaciones destructivas o sensibles se convierten en propuestas (`proposal.submit` con `commands` + `expectedRevision`); el servidor hace dry-run (`simulate` real, sin side effects), calcula diff/riesgo, guarda la propuesta y emite evento `approval.requested`. `approval.decide(approve/reject)` por un cliente autorizado ejecuta un único `system.batch` atómico con `expectedRevision` y actor original+aprobador; si la revisión cambió → `STALE_REVISION`/expirada sin efectos. No se acepta `confirm:true` auto-declarado en daemon.
- **Modos y Take Control:** estado compartido en sesión (`Manual`, `Copilot`, `Autopilot`), con `control.set_mode`, `control.take_control`, `control.resume_agent`. En Manual las mutaciones de agentes se rechazan (`CONTROL_MANUAL`) o quedan suspendidas como propuestas según política; operaciones ya iniciadas terminan de forma atómica o se cancelan cooperativamente si son jobs. Take Control no puede detener el razonamiento interno de un cliente MCP externo; solo controla lo que DAWAI recibe/ejecuta. Límites de operaciones y presupuesto por sesión/agente; revocación inmediata de permisos invalida peticiones pendientes y corta nuevas.
- **Auditoría:** entradas con `sessionId`, `clientId`, `actor`, `opId`, comando, resumen de parámetros (sin secretos), `revisionBefore/After`, resultado/error, duración, `jobId`; bitácora existente (`activity.*`) se mantiene y se enriquece aditivamente; historial undo/redo asocia metadatos de actor/operación.
- **Extensiones/LLM:** el puente de extensiones deja de usar loopback sin autenticación: usará el mismo protocolo/pipe con token de sesión y permisos efectivos de la extensión, y las llamadas se serializan en el hilo de control (la extensión no reentra directamente el `Dispatcher`). La integración LLM sigue siendo opcional, fuera de 2B; el tutor local por reglas se mantiene etiquetado como tal.

### 3.7 Motor de grafos `dawgraph` (diseño detallado)

- **Independencia:** librería C++20 sin Qt ni conocimiento de QML; puede incluir `daw::json` para serialización, pero el runtime no hace JSON/IO en audio.
- **Tipos de señal:** `AudioMono`, `AudioStereo`, `AudioMulti(channels)`, `Midi`, `MusicalEvent`, `Gate`, `Trigger`, `Pitch`, `Modulation`, `Control`. Cada puerto declara dirección (`input|output`), tipo, canales, unidad/rango si aplica y si es opcional. Matriz de compatibilidad explícita; no hay conversiones implícitas salvo las declaradas (p. ej. `Pitch`/`Control` → entrada de modulación con rango y escala definidos por el nodo); conexiones incompatibles → error estructurado `GRAPH_INCOMPATIBLE_PORTS` con puerto origen/destino.
- **Descriptor de nodo:** `typeId` estable + `typeVersion`, nombre/categoría/descripción, puertos, parámetros (`id`, tipo, unidad, rango, defecto, paso/enum, automatizable/modulable), capacidades (polifónico/global, tiempo real/offline, soporta bypass, estado opaco, latencia declarada), versión de estado y documentación accesible por API (`graph.describe`, `graph.list_node_types`).
- **Instancia de nodo:** `nodeId` estable (global del proyecto vía `Project::allocId()`), `typeId`, nombre, params tipados validados, estado serializable opcional, bypass, metadatos UI opcionales (posición/color/notas) separables del estado musical.
- **Grafo:** `graphId`, `kind` (`routing|fx|sound`), `name`, `graphVersion`, nodos, edges (`edgeId`, `from{nodeId,port}`, `to{nodeId,port}`, opciones de feedback/ganancia), grupos visuales, subgrafos definidos/reutilizables y referencias a presets. Validación: ids únicos, tipos/puertos existentes, dirección/tipo compatibles, referencias válidas, límites de recursos (nodos, edges, canales, puertos por nodo, profundidad de subgrafos), parámetros en rango, ciclos prohibidos salvo aristas de feedback explícitas hacia nodos/entradas que lo permitan (con retardo/limitación de ganancia), grafos corruptos/versiones no soportadas. Errores estructurados con código, nodo/edge/puerto y mensaje.
- **Compilación:** expansión de subgrafos con namespacing → validación → orden topológico (SCC/feedback explícito) → asignación de buffers/plan de recursos → propagación de latencia y PDC (incluyendo nodos de plugin con latencia declarada) → `CompiledGraph` inmutable con programa de procesamiento por bloques y datos de automatización/modulación. El grafo compilado no referencia objetos mutables del `Project`.
- **Runtime RT-safe:** `GraphRuntime::prepare(compiled, sr, maxBlockFrames, channels)` preasigna todo; `process(blockCtx)` sin locks/allocs/strings/IO/JSON; eventos musicales por bloque (MIDI/notas/gates sample-accurate dentro del bloque), automatización/modulación a control-rate (subbloques) o sample-accurate cuando el nodo lo declare; parámetros suavizados para evitar clics; cola SPSC de cambios de parámetros del hilo de control al audio (si aplica) o snapshot de parámetros por bloque; sin feedback no permitido.
- **Sustitución segura durante reproducción:** el control compila el nuevo grafo fuera del hilo RT; publica un puntero/índice atómico en un double-buffer con handshake de epoch; el hilo RT adopta el snapshot en frontera de bloque, aplica rampa/crossfade corta y comunica el epoch retirado; el hilo de control libera el grafo antiguo y sus recursos (nunca el hilo RT). Se preserva posición de transporte; el estado de voces/efectos puede resetearse o transferirse según compatibilidad de nodos; PDC se recalcula y se documenta el comportamiento en cambios de latencia (fade/ramp). Pruebas con reproducción real y sin xruns/allocaciones en callback.
- **Serialización/presets/subgrafos:** JSON versionado con `graphVersion`, `graphId`, tipo, nodos/edges/subgrafos; load valida y migra; presets (`GraphPreset`) guardan tipo, params/estado y subgrafos referenciados; aplicar preset valida compatibilidad y no rompe conexiones; ejemplos exportables; IDs estables para diff/eventos/undo.
- **Procesamiento paralelo:** fase inicial determinista en un solo hilo RT; se evaluará paralelismo por capas solo con presupuesto de latencia/mediciones y sin romper orden de suma; no se introduce prematuramente.

### 3.8 Routing Grid, FX Grid y Sound Grid (arquitectura funcional)

- **Routing Grid (2B.5):** modelo de routing explícito en `Project` v8 (nodos: entradas de pista/instrumento, salidas de pista, buses, returns, master, sidechain, salida de hardware si existe; edges con tipo de conexión: audio directo, send pre/post-fader, sidechain, etc.). Migración desde v7: `routingGraph` derivado de `tracks[].sends` y `sidechainTrackId`; si el proyecto no usa routing avanzado, el escritor puede seguir emitiendo v7 (recomendado) o v8; una única fuente de verdad en runtime: el compilador de routing produce el plan de mezcla/PDC que ejecuta el motor. Los envíos bus→bus y sidechain general dejan de ser casos especiales; los nodos/atributos no soportados por el motor (p. ej. E/S de hardware multicanal) se muestran como no disponibles, nunca simulados. Comandos `graph.*`/`routing.*` para crear/borrar nodos y edges, validar, consultar niveles reales de pistas/buses desde telemetría.
- **FX Grid (2B.6):** nodos que envuelven los 18 efectos internos (extraídos a `dawdsp`) + nodos estructurales `Input`, `Output`, `Splitter`, `Mixer`, `Gain`, `Bypass`, `WetDry`, `Sidechain` y `LFO`/`Modulation`; soporte de cadenas y rutas paralelas, suma, sidechain, latencia/PDC por edge, bypass/wet-dry, automatización/modulación, presets de efectos reutilizables. Integración con plugins VST3/CLAP como nodos encapsulados solo tras validar capacidades/estabilidad con fixtures propios; no declarar soporte universal de plugins comerciales. La cadena lineal antigua (`Track.effects`) se conserva como compatibilidad y se compila internamente al mismo runtime (o camino legacy equivalente con tests de paridad). 
- **Sound Grid (2B.7):** nodos de síntesis priorizados y realmente funcionales: `MidiInput`, `Pitch`, `Gate`, `OscSine`, `OscTri`, `OscSaw`, `OscSquare`, `Noise`, `Sampler`, `Mixer`, `Gain`, `FilterLP/HP/BP`, `ADSR`, `LFO`, `VCA`, `Modulation`, `AudioOutput`, `Oscilloscope`, `SpectrumAnalyzer`. Gestión de voces/polifonía (pool configurable, voice stealing con release, modos mono/poly, afinación, modulación por voz/global, suavizado de parámetros, anti-aliasing PolyBLEP/oversampling en osciladores, límites seguros de feedback). Analizadores con datos reales del motor vía ring SPSC/telemetría. Permitir guardar el instrumento de grafo como dispositivo en Device Rack (`InstrumentRef`/campo de grafo en pista; comandos `instrument.set_graph`/`graph.*`; presets reproducibles) y renderizarlo offline/online con la misma pila. Priorizar pocos módulos sólidos y extensibles sobre muchos superficiales.
- **Editores visuales modulares (2B.5–2B.7):** `GraphCanvasItem` Qt Quick Scene Graph (un item C++ dibuja rejilla, nodos, puertos, cables agrupados por tipo de señal, selección, marquee, zoom/pan, minimapa opcional, resaltados de agente; sin un objeto QML por cable/muestra), inspirado en patcher/modular sin copiar interfaces; inspector de parámetros en QML con binds reales a comandos; búsqueda/añadido/drag de módulos, menús contextuales, selección múltiple, agrupación, copiar/pegar/duplicar, undo/redo (comandos Dispatcher); osciloscopio/espectro con datos reales; indicadores de actividad; resaltado de cambios de agente desde eventos. Usar tokens A1/Inter/Lucide del sistema v3 sin rediseñar el resto; no introducir controles falsos. Los editores se construyen como módulo `Dawai.Modular`/target controlado, no como vistas definitivas de Fase 3.

### 3.9 Formato de proyecto v8 (borrador)

- `kFormatVersion` pasaría a 8; lector acepta 1..8 con migraciones explícitas puras y tests por versión (fixtures v1..v7 versionados + v8).
- Campos opcionales nuevos en `Project`: `graphs: [GraphDocument]`, `routingGraphId`/`fxGraphId`/`soundGraphId` donde aplique, referencias de pista/instrumento/efecto a grafos; los campos v7 existentes (`tracks`, `effects`, `sends`, `automationLanes`, etc.) se mantienen y se derivan/validan de forma coherente cuando hay grafo. Validación de IDs únicos (incluidos nodos/edges/puntos) y `nextId` actualizado.
- Política de escritura recomendada: emitir v7 si el documento no contiene entidades v8; v8 si contiene grafos/routing nuevo. El lector nuevo abre ambos; un build v7 antiguo rechaza v8 con `UNSUPPORTED` (fallo limpio, nunca corrupción). Documentar en `PHASE_2B_AUDIT`/`IPC_PROTOCOL`/formato.
- Serialización de grafos separada (`GraphDocument` con `graphVersion`), validación en carga y al aplicar comandos; snapshots de undo/rollback usan el mismo formato; jobs/render copian `Project` o snapshot compilado de forma consistente.

### 3.10 Biblioteca DSP compartida (`dawdsp`)

- Extraer de `Effects.cpp`/`Effects.hpp` los procesadores y utilidades reutilizables (biquads RBJ, dinámica/compresor/limitador/gate/multibanda, delay/reverb, modulación, saturación/tape, FFT/ventanas, medidores de loudness) a una librería sin dependencia de `EffectDef`/`Project`, con descriptores de parámetros (unidades, rangos, defaults, documentación, automatizable/modulable) y estado/preparación RT-safe (sin allocs en `process`, buffers preasignados en `prepare`).
- Adaptadores: `EffectChain` actual y nodos de FX Grid/Sound Grid; futura Native Plugin Suite reutilizará los mismos algoritmos; no se duplican implementaciones. Los tests existentes de efectos/PDC deben seguir verdes y añadirse tests de equivalencia numérica/paridad.

---

## 4. Plan detallado por subfases

> **Estado tras 2B.6:** 2B.5 - Routing Grid y 2B.6 - FX Grid estan **ejecutadas (2026-12-18 / 2026-12-19) y pendientes de aprobacion explicita**; las subfases 2B.7-2B.10 y Fase 3 siguen sin iniciar y conservan caracter de propuesta. Ver `PHASE_2B5_REPORT.md`, `ROUTING_*_*.md`, `phase2b5/`, `PHASE_2B6_REPORT.md`, `FX_GRID_*.md`, `PLUGIN_GRID_INTEGRATION.md` y `phase2b6/`.

> **Estado tras 2B.5:** 2B.5 - Routing Grid esta **ejecutada (2026-12-18) y pendiente de aprobacion explicita**; las subfases 2B.6-2B.10 y Fase 3 siguen sin iniciar y conservan caracter de propuesta. Ver `PHASE_2B5_REPORT.md`, `ROUTING_*_*.md` y `phase2b5/`.

> **Estado tras 2B.4:** 2B.0, 2B.1, 2B.2 y 2B.3 están ejecutadas y aprobadas; **2B.4 — Modular Graph Engine está ejecutada (2026-12-18) y pendiente de aprobación explícita** (ver `PHASE_2B4_REPORT.md` y `phase2b4/`). Las secciones de 2B.5 a 2B.10 y Fase 3 que siguen conservan su carácter de propuesta pendiente de aprobación; no se ha iniciado ninguna. Cada subfase termina con su propio commit. Roadmap futuro actualizado en `MIGRATION_PLAN.md` (Fases 3–8 interfaz/herramientas, Fase 9 Musical/Sound & Vocal Intelligence, Fase 10 Native Plugin Suite y procesamiento vocal, Fase 11 extensibilidad/SDK, Fase 12 optimización/estabilidad/distribución; ampliaciones futuras registradas: Vocal Pitch Editor, Vocal Alignment, restauración espectral avanzada, comping avanzado, exportación de dispositivos personalizados como plugins).

### 2B.0 — Auditoría técnica (EJECUTADA — pendiente de aprobación)

- **Entregables:** `PHASE_2B_AUDIT.md`, `PHASE_2B_IMPLEMENTATION_PLAN.md`, `LEARNING_GUIDE_PHASE_2B0.md`, actualización de `MIGRATION_PLAN.md` (roadmap y fases 9–12), notas de estado en documentos estratégicos, logs de línea base en `docs/qt6-migration/phase2b0/logs/`.
- **Criterios de aceptación:** baseline Release/Debug/core-only y 516 checks verificado; hallazgos con evidencia archivo:línea; alternativas/riesgos/dependencias/criterios por subfase; decisiones abiertas explícitas; sin cambios de código; commit independiente.

### 2B.1 — Shared Core Daemon

- **Objetivo:** daemon local headless C++20 sin Qt que sea autoridad de sesiones/proyectos y motor; IPC segura por named pipe; ciclo de vida configurable; clientes C++ de prueba; sin migrar aún la GUI ni MCP/API (eso es 2B.2), pero dejando el contrato listo.
- **Dependencias:** aprobación 2B.0; decisiones §7 de auditoría (lifecycle, pipe, seguridad).
- **Entregables:** `src/core/session/*`, `src/ipc/*`, `src/daemon/main.cpp`, target `dawai-core`, librería `dawgraph` aún no; tests de daemon en proceso real con pipe; `SHARED_CORE_ARCHITECTURE.md`, `IPC_PROTOCOL.md` (v1 inicial), `PHASE_2B1_REPORT.md`, `LEARNING_GUIDE_PHASE_2B1.md`.
- **Trabajo:**
  1. `SessionTypes`: `SessionId` (UUID/ulid), `ClientId`, `OperationId`, `Revision` (int64), `SessionConfig` (audio on/off, project path, allowed grants, lifecycle), `Error` extendido con `details`.
  2. `SessionManager`: crear/abrir/adjuntar/listar/cerrar sesiones; bloqueo por ruta canónica para evitar dos sesiones activas del mismo proyecto dentro del daemon (y named mutex por proyecto para múltiples daemons/standalone opt-in); límites de sesiones/clientes; tokens de cliente.
  3. `ProjectSession`: hilo de control con cola FIFO priorizable; dueño de `Dispatcher`; wrapper de ejecución serial; integración de `WasapiEngine` (o backend nulo `--no-audio`); telemetría básica; apagado limpio (dejar de aceptar, cancelar pendientes, cerrar jobs, parar motor, join).
  4. **Refactor transaccional mínimo del `Dispatcher` (estructural):** método interno de ejecución sin reentrada para el pipeline; corregir `executeBatch` para una sola publicación/revisión/entrada de undo y republicar en fallo; eliminar llamadas recursivas `execute()` en `tutor.apply`/`library.preview`; devolver error de publicación o política definida; evitar snapshot/copia de undo en lecturas; snapshot lazy para rollback; preservar todos los códigos/resultados de comandos existentes y los 516 tests.
  5. `NamedPipeTransport` Windows con DACL de usuario, `PIPE_REJECT_REMOTE_CLIENTS`, framing JSON con longitud máxima, handshake/versión, límites por conexión, cierre limpio; `JsonLineTransport`/in-process para tests y standalone.
  6. Protocolo mínimo: `hello/welcome`, `session.create/open/attach/list/snapshot/close`, `request/response` con `revision`/`stateVersion`, errores estructurados; autenticación local y permisos por sesión (base para 2B.2/2B.9; en 2B.1 perfiles básicos y grants de directorios con revocación).
  7. `CoreClient` C++ (síncrono y callback) usado por tests; `dawai-core` CLI/flags y logs; smoke con `daw.exe` standalone intacto y build core-only.
  8. Seguridad: no aceptar `permissions/actor/confirm` auto-declarados en daemon; corregir en la misma subfase (o en 2B.2 si se decide separar) el override de permisos de `serve` y el puente de extensiones para que no quede una brecha abierta mientras el daemon ya existe; documentar cambio.
  9. Tests: arranque/parada del daemon real; handshake/versión/framing/límites; conexión de dos clientes a la misma sesión y serialización de comandos; cierre de cliente mientras sigue un job/otro cliente; seguridad ACL/permisos/rutas; corrupción de frames; build Debug/Release/core-only; suite 516+ verde.
- **DoD:** `dawai-core.exe` arranca sin Qt, crea/abre una sesión, ejecuta comandos reales de `Dispatcher` a través de named pipe desde dos clientes concurrentes sin pérdida y con `revision` monotónica; permisos y rutas aplicados en servidor; cierre limpio sin hilos colgados; tests y documentación; `daw mcp`/`serve`/GUI standalone siguen funcionando; commit independiente.
- **Riesgos:** refactor del `Dispatcher` rompe semántica de tests → mitigar con tests por comando y ejecución de 516 checks; concurrencia/lifecycle del motor → mantenerlo en hilo de control y no tocar aún RT salvo base; Windows named pipes/ACL → tests de denegación entre usuarios no viable en una sola máquina (documentar y probar ACL/atributos).

### 2B.2 — Sincronización entre clientes

- **Objetivo:** GUI Qt, MCP, API, CLI y SDK operan sobre la misma sesión activa con revisiones, eventos incrementales, reconexión, conflictos, idempotencia, batches y backpressure.
- **Dependencias:** 2B.1.
- **Entregables:** `SESSION_AND_EVENT_MODEL.md`, `IPC_PROTOCOL.md` v1 completa, `PHASE_2B2_REPORT.md`, `LEARNING_GUIDE_PHASE_2B2.md`; `CommandTransport`/`InProcessTransport`/`IpcTransport`; eventos y modelos Qt incrementales; fachadas MCP/API/CLI/SDK.
- **Trabajo:**
  1. `Revision`/`Transaction` por sesión: incremento único por operación confirmada; `expectedRevision` → `STALE_REVISION`; `simulate` con `baseRevision`; `system.batch` un commit/revisión/publicación/evento; clasificación de comandos (proyecto vs sesión/biblioteca/transporte) y compatibilidad `stateVersion`.
  2. `ProjectDiff`/`ChangeSet`: diffs por dominio (`project`, `track`, `clip`, `notes`, `mixer`, `automation`, `transport`, `library`, `jobs`, `session`, `engine`, futuros grafos); eventos por tema con `revision/seq/topic/kind/payload/actor/opId`; `EventJournal` acotado con replay por `sinceSeq`, detección de gap y `resyncRequired`; snapshots atómicos con `revision`+`eventSeq`; push a suscriptores con cola por conexión y límites; cliente lento → `resyncRequired`/desconexión controlada, nunca bloqueo del hilo de control.
  3. Idempotencia (`opId` + cache LRU/TTL), cancelación de peticiones pendientes por id y jobs con ownership/cancel; límites de cola/backpressure; errores estructurados adicionales; `telemetry.subscribe` (transporte/picos reales) para GUI; telemetría de `trackPeaksSnapshot` solo en hilo control/ritmo acotado.
  4. **GUI Qt:** introducir interfaz `CommandTransport` y adaptar `DispatcherClient` para usarla (conservar API/callbacks actuales y QML); `InProcessTransport` envuelve el `ControlWorker` actual (modo standalone/pruebas existentes sin cambios de comportamiento); `IpcTransport` conecta al named pipe con hilo lector/escritor, handshake, reconexión con token, resincronización por snapshot, suscripción a eventos/telemetría; `ProjectController`/modelos aplican patches incrementales por dominio (con fallback a `project.get`/reset) y descartan eventos obsoletos por generación; `WorkspaceState` sigue igual; sin `BlockingQueuedConnection` GUI→worker; nuevo `--connect`/modo daemon opt-in (standalone por defecto hasta Fase 3).
  5. **Clientes:** `daw.exe mcp --connect` y `daw.exe serve --connect` como proxys sobre IPC (tiempo real, eventos/notificaciones MCP cuando el cliente se suscribe; sin bloquear stdin en comandos largos usando job/worker o hilo lector); `DawClient`/SDK puede conectar a pipe/sesión y mantiene compatibilidad de spawning standalone; CLI/SDK reciben `revision`, eventos y `sessionId`; actor/perfil viene de la sesión (no del payload).
  6. Seguridad/compat: corregir `serve` para que los permisos del proceso/sesión sean techo y no se reemplacen por el sobre; fachadas deniegan/intersecan permisos; `confirm` sigue siendo explícito; `allowDir` por sesión con revocación; MCP `tools/call` añade `_meta` con `revision/stateVersion/sessionId` sin romper contenido; MCP tools para sesión/control/eventos.
  7. Tests: dos clientes (GUI/ControlWorker real + cliente IPC/MCP) mutando el mismo proyecto y convergiendo; eventos idénticos/ordenados en ambos; reconexión con `sinceSeq` sin pérdida/duplicado; gap → resync por snapshot; `expectedRevision` obsoleto rechazado sin efectos; propuesta dry-run+aplicar; batch atómico; cancelación; idempotencia; límites/backpressure cliente lento; cierre de GUI y continuidad del daemon; fallback standalone y 516 tests; CTest Qt Release/Debug.
- **DoD:** una sesión activa en `dawai-core` es compartida por GUI Qt (vía `IpcTransport`) y un cliente MCP/API simultáneamente con estado/revisión convergentes; reconexión y eventos incrementales verificados; clientes antiguos standalone siguen funcionando; documentación y tests; commit independiente.

### 2B.3 — Live Agent Follow

- **Objetivo:** infraestructura y superficie de validación real para observar cómo un agente externo construye/edita una canción en directo, con eventos reales del daemon (no simulados).
- **Dependencias:** 2B.2 (eventos/revisiones/sesiones); puede desarrollarse en paralelo a 2B.4 si hay recursos.
- **Entregables:** `AGENT_LIVE_FOLLOW_ARCHITECTURE.md`, `AgentActivityController.{hpp,cpp}`, modelo/eventos de actividad y agrupación por operación, `FollowValidationSurface.qml` (etiquetada como superficie de validación, no vista definitiva), tests Qt/daemon, `PHASE_2B3_REPORT.md`, `LEARNING_GUIDE_PHASE_2B3.md`.
- **Diseño:**
  - `AgentActivityController` (Qt GUI) se suscribe a eventos de sesión y construye un stream semántico de operaciones/actividad: agrupa por `opId`/`batch`/revisión, identifica `actor`/cliente/agente, tópicos y entidades afectadas, progreso real de jobs, y descarta ruido de alta frecuencia (telemetría/progreso coalescido). No usa ratón simulado ni animaciones artificiales; no ralentiza al agente; no cambia de editor por cada comando.
  - **Modos de navegación:** `Live Follow` (la GUI sigue la actividad musical relevante; selecciona pista/clip/nota/dispositivo/nodo afectado y cambia de editor solo en transiciones semánticas de dominio, agrupando lotes; resalta temporalmente entidades modificadas; respeta prioridad de navegación manual: cualquier interacción del usuario suspende el seguimiento y muestra indicador; reanudación explícita o tras condición configurable; guarda vista anterior y la restaura cuando proceda), `Overview` (permanece en vista general con actividad/highlights/progreso), `Free Navigation` (no mueve selección/vista; solo badges/actividad). Suspensión manual del seguimiento; compatibilidad con paneles inferiores contextuales (el panel refleja la selección/actividad sin saltar de editor innecesariamente).
  - **Datos reales:** los highlights y selecciones se derivan de `ChangeSet`/jobs del daemon; la superficie de validación muestra pistas/clips/notas reales del proyecto (modelos Qt/CommandTransport) + panel de actividad/agentes/progreso/modo; puede usarse con el fixture real o un proyecto generado por un cliente MCP de prueba.
  - **Honestidad de alcance:** las vistas definitivas (Arrangement/Piano Roll/Channel Rack/Device Rack/Mixer con edición completa) llegan en Fases 3–8; 2B.3 entrega la infraestructura y una superficie de validación claramente identificada, sin declarar implementados los editores finales. Se integra después en ellos.
  - Tests: un cliente agente real conectado al daemon ejecuta lotes (crear pistas/clips/notas, cambiar parámetros, volumen/envíos, nodos futuros); verificar agrupación, selección/highlight por ids, no saltar por cada comando, suspensión por interacción manual, restauración de vista, modos, progreso real de jobs, cierre/desconexión del agente y ausencia de warnings QML.

### 2B.4 — Modular Graph Engine (EJECUTADA 2026-12-18; pendiente de aprobación)

- **Estado real:** implementada en `src/graph/` (`dawgraph`) y `src/dsp/` (`dawdsp` mínimo), C++20 sin Qt, con `tests/tst_graph.cpp` (309 checks), `dawgraph-demo` y evidencia en `docs/qt6-migration/phase2b4/`. Diferencias respecto al borrador: no se publican comandos `graph.*` mutantes en el Dispatcher (solo contratos/API de lectura real y mutantes preparadas no expuestas); no se integra aún en `Project` v8, `BlockRenderer`/WASAPI ni MCP/API; el feedback soportado es solo audio con retardo de bloque; no hay crossfade ni transferencia automática de estado entre planes; los 18 efectos internos no se migraron a `dawdsp` (2B.6/Fase 10). Detalle en `PHASE_2B4_REPORT.md`, `MODULAR_GRAPH_ARCHITECTURE.md`, `GRAPH_RUNTIME_AND_LATENCY.md` y `MODULAR_DSP_ARCHITECTURE.md`.
- **Objetivo:** librería `dawgraph` reutilizable, independiente de Qt/QML/GUI, para computación musical/audio modular; base de Routing/FX/Sound Grids y de la API de grafos.
- **Dependencias:** puede comenzar tras 2B.2 (o en paralelo a 2B.3); para persistencia/integración en `Project` coordinarse con 2B.5.
- **Entregables:** `MODULAR_GRAPH_ARCHITECTURE.md`, `MODULAR_DSP_ARCHITECTURE.md`, librería `dawgraph` + tests headless, serialización/presets, comandos base `graph.*` (o preparación de specs para 2B.8), `PHASE_2B4_REPORT.md`, `LEARNING_GUIDE_PHASE_2B4.md`.
- **Trabajo:**
  1. Tipos de señal y puertos (§3.7), descriptor de nodos y registro con capacidades/documentación/versión; node types de prueba (ganancia, suma, delay, fuente/consumidor de eventos, analyzer passthrough) para validar el motor.
  2. `Graph`/validación completa (ids, puertos, tipos, referencias, ciclos/feedback explícito, límites, parámetros, grafos corruptos) con errores estructurados y tests negativos.
  3. Compilador: expansión de subgrafos, orden topológico/SCC, feedback controlado, plan de buffers/recursos, latencia/PDC, parámetros/automatización/modulación, `CompiledGraph` inmutable.
  4. Runtime RT-safe: buffers preasignados, sin locks/allocs/strings/IO/JSON/llamadas IPC en audio; procesamiento por bloques; eventos musicales/midi/gate; modulación/automatización; parámetros suavizados; soporte offline/render; instrumentación de allocs/mutex para tests.
  5. Publicación/swap lock-free con reclamación diferida/epoch; prueba de cambio de topología durante procesamiento continuo (hilo simulado/real) sin destruir en RT ni bloquear; crossfade/ramp de transición; política de estado de voces.
  6. Serialización versionada, migración, presets, subgrafos reutilizables, agrupación lógica de nodos; límites de tamaño/profundidad; ejemplos JSON/documentación.
  7. Tests: grafo válido/inválido, conexión incompatible/puerto inexistente/referencia inválida, ciclos permitidos vs prohibidos, feedback seguro, límites, corrupción, procesamiento determinista offline, topologías paralelas/suma, PDC en DAG, automatización/modulación, swap bajo carga, no allocs en RT (contadores), serialización round-trip/presets/subgrafos; Release/Debug/core-only.
- **DoD:** `dawgraph` compila y pasa tests sin Qt; un grafo de prueba procesa audio/eventos offline y en runtime simulado con rendimiento y sin allocs en el callback; validación/errores documentados; base lista para 2B.5/2B.6/2B.7/2B.8; commit independiente.

### 2B.5 — Routing Grid
### 2B.5 - Routing Grid (EJECUTADA 2026-12-18 - pendiente de aprobacion explicita)

- **Resultado:** RoutingGraph autoritativo en `Project` v8, compilado via `dawgraph` y ejecutado en `BlockRenderer` (playback/offline) con buses/Returns/sends pre-post/sidechain/PDC por arista, hot params SPSC + crossfade 10 ms, 16 comandos `routing.*`, Routing Grid Qt/Scene Graph + Live Follow. Pruebas: `tst_routing` 509, `tst_routing_live` 43, `tst_routing_ui` 5, `test_routing_sdk.py` 44; suites previas preservadas; CTest Release/Debug core 9/9 y Qt 21/21. Evidencia: `PHASE_2B5_REPORT.md`, `LEARNING_GUIDE_PHASE_2B5.md`, `PROJECT_FORMAT_V8_SPECIFICATION.md`, `PROJECT_V7_TO_V8_MIGRATION.md`, `ROUTING_*_*.md` y `phase2b5/`. No iniciar 2B.6 sin aprobacion.



- **Objetivo:** routing real del proyecto como grafo editable (pistas, instrumentos, buses, sends, returns, sidechain, master, entradas/salidas disponibles) reflejando el motor, no un grafo decorativo.
- **Dependencias:** 2B.4; `Project` v8/migraciones; 2B.2 para eventos/UI; 2B.1/2B.2 para engine snapshot.
- **Entregables:** `ROUTING_GRAPH_ARCHITECTURE.md`, modelo `RoutingGraph`/integración `Project` v8 + migración v7→v8, compilador de routing en motor, comandos (`graph.*`/`routing.*`) para nodos/edges/validación/niveles, editor visual `GraphCanvas`/`RoutingGrid` sobre A1, tests de paridad/audio, `PHASE_2B5_REPORT.md`, `LEARNING_GUIDE_PHASE_2B5.md`.
- **Trabajo:**
  1. Definir y validar el modelo de routing: nodos de pista/instrumento/bus/return/master/sidechain/salida; edges tipadas (directo, send pre/post, sidechain, etc.); atributos; compatibilidad con `tracks[].sends`/sidechain legacy; política de fuente de verdad única y emisión v7/v8.
  2. Compilador de routing a plan de mezcla/PDC; integrar en `GraphRuntime`/motor; conservar camino legacy para v7 sin grafo y verificar paridad numérica/audio (suma, ganancia, pan, mute/solo, buses, envíos, sidechain, PDC, automatización).
  3. Soportar realmente las capacidades nuevas que se habiliten (p. ej. bus→bus, sidechain general, returns); lo que el motor no soporte (E/S hardware múltiple, etc.) se marca no disponible con motivo, sin controles falsos.
  4. Comandos y eventos: crear/eliminar nodos/edges, validar, inspeccionar, batch atómico, undo/redo, niveles reales de pista/bus vía telemetría; `graph.validate`/`graph.describe` aplicables; integración con API/MCP (se documenta en 2B.8).
  5. Editor visual: `GraphCanvasItem` Scene Graph (culling, zoom/pan, cables por tipo de señal, puertos con nombre, selección/marquee, mover nodos, arrastrar conexiones, minimapa si aporta, búsqueda, drag desde navegador, menús contextuales, copiar/pegar/duplicar, agrupación, undo/redo), inspector de parámetros/propiedades, indicadores de nivel/actividad reales, resaltado de cambios de agente (2B.3). Compacto, legible y coherente con A1/Inter/Lucide; sin un objeto QML por cable; sin visualizaciones falsas.
  6. Tests: routing v7 legacy idéntico; creación/eliminación de rutas reflejada en render offline; suma/mute/solo/envíos/PDC; detección de rutas inválidas/ciclos no permitidos; UI tests de crear/conectar/deshacer/zoom; rendimiento con grafo grande (presupuesto de frame); sesión multi-cliente con Routing Grid abierto y cambios de agente.
- **DoD:** el grafo de routing es el routing real del motor (verificado por render y por eventos); editor funcional conectado al daemon con undo/redo; migración v7 compatible; tests y documentación; commit independiente.

### 2B.6 — FX Grid

- **Objetivo:** procesamiento modular de efectos real (cadenas, rutas paralelas, sidechain, modulación, wet/dry, bypass, PDC) reutilizando DSP nativo; presets de efectos; evaluación de plugins como nodos encapsulados.
- **Dependencias:** 2B.4, 2B.5 (convenciones/engine), `dawdsp` (puede iniciarse aquí y consolidarse en 2B.7); 2B.8 para exposición de comandos (se implementan junto al motor y se documentan en 2B.8).
- **Entregables:** `FX_GRID_ARCHITECTURE.md`, `src/dsp`/`dawdsp`, nodos FX (`Input/Output/Splitter/Mixer/Gain/WetDry/Bypass/Sidechain/LFO/Modulation` + 18 efectos + wrappers plugin evaluados), runtime/integración con `Project` v8 y cadenas legacy, editor `FxGrid` en `Dawai.Modular`, presets, tests, `PHASE_2B6_REPORT.md`, `LEARNING_GUIDE_PHASE_2B6.md`.
- **Trabajo:**
  1. Extraer/estabilizar `dawdsp` con parámetros/unidades/rangos/documentación/capacidades y `prepare/process/reset` RT-safe (buffers preasignados); adaptar `EffectChain` y mantener paridad/audio de los tests actuales.
  2. Nodos FX y compilación: cadenas y paralelos, splitter/mixer con suma determinista, wet/dry, bypass con crossfade suave, sidechain como puerto/edge tipado, LFO/modulación a parámetros, latencia declarada por nodo → PDC por edge/DAG, automatización.
  3. Integración con `Project`: grafo FX por pista/bus/master o reemplazo progresivo de cadenas; migración de `Track.effects` lineal a nodo/grafo equivalente; render offline/online; comandos `graph.*` para FX; presets reutilizables; eventos de cambios; undo/redo.
  4. Plugins VST3/CLAP como nodos: definir contrato de capacidades, latencia, estado, parámetros, editor; probar con fixtures propios y documentar límites; no prometer plugins comerciales ni aislamiento universal; no editor nativo en daemon headless sin estrategia validada.
  5. Editor FX Grid real sobre `GraphCanvas` (módulos, cables, inspector de parámetros, búsqueda, bypass/wet-dry, medidores reales si existen, resaltado de agente); sin controles falsos; rendimiento Scene Graph.
  6. Tests: `Input→EQ→Compressor→Output`; paralelo `Splitter→Saturation/Reverb→Mixer→Output`; sidechain `Detector→Compressor`; `LFO→cutoff`; PDC con cadenas paralelas/latencias; bypass/wet-dry; automatización; presets round-trip; paridad con render legacy; swap durante reproducción; UI tests; fixture plugins propios; estrés de grafo.
- **DoD:** FX Grid ejecuta grafos reales en render offline y en vivo con PDC correcto; presets y comandos funcionan; editor conectado al daemon; cadenas legacy preservadas; tests/documentación; commit independiente.
- **Resultado (2026-12-19):** FX Grid real insertable con grafo `dawgraph` dominio Fx, 80 tipos de nodo con runtime, 18 efectos migrados a `dawdsp` con paridad numérica, paralelo/serie/dry-wet/sidechain/PDC, hot params SPSC, macros/automatización, presets v1, 26 comandos `fxgrid.*` (206 totales), persistencia v8 y rechazo v7 lossy `UNSUPPORTED`, UI Qt reutilizando `GraphCanvas`, Live Follow `EditorTarget::FxGrid`, 8 presets demo, 21 capturas reales y validación Release/Debug. Pruebas: `tst_fxgrid` 592, `tst_fxgrid_ui` 6, `test_fxgrid_sdk.py` 70; suites históricas preservadas. Evidencia: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_RT_SAFETY.md`, `FX_GRID_UX.md`, `FX_GRID_TESTING_AND_EVIDENCE.md`, `PLUGIN_GRID_INTEGRATION.md` y `phase2b6/`. No iniciar 2B.7 sin aprobación.

### 2B.7 — Sound Grid

- **Objetivo:** síntesis modular real orientada a humanos y agentes, con módulos funcionales mínimos, polifonía y guardado como dispositivo de Device Rack.
- **Dependencias:** 2B.4, 2B.5/2B.6 (runtime/nodos/DSP/format), `dawdsp`; 2B.2 para eventos/editor.
- **Entregables:** `SOUND_GRID_ARCHITECTURE.md`, nodos Sound Grid (lista priorizada), runtime polifónico/voice manager, instrumento de grafo en `Project` v8/Device Rack, analizadores reales, editor `SoundGrid` en `Dawai.Modular`, presets, tests de audio, `PHASE_2B7_REPORT.md`, `LEARNING_GUIDE_PHASE_2B7.md`.
- **Trabajo:**
  1. Definir e implementar nodos priorizados (empezar por un conjunto pequeño realmente funcional): `MidiInput`, `Pitch`, `Gate`, `OscSine/Tri/Saw/Square` (PolyBLEP/anti-aliasing), `Noise`, `Sampler`, `Mixer`, `Gain`, `FilterLP/HP/BP`, `ADSR`, `LFO`, `VCA`, `Modulation`, `AudioOutput`, `Oscilloscope`, `SpectrumAnalyzer`. Cada uno con params/unidades/rangos/estado, documentación y tests.
  2. Motor de voces/polifonía: pool configurable, note-on/off, asignación/robo de voces con release/fade, mono/poly, tuning, modulación por voz/global, suavizado de parámetros (sin clics), límites seguros de feedback (solo aristas explícitas con retardo/limitación), comportamiento determinista offline.
  3. Instrumento de grafo: guardar/cargar como dispositivo en Device Rack (`InstrumentRef`/referencia a grafo, `instrument.set_graph`/`graph.*`), presets reproducibles, parámetros expuestos/automatizables; render online/offline con misma pila; selección en `instruments.list`/eventos.
  4. Analizadores reales: osciloscopio y espectro desde datos reales del grafo vía ring SPSC/telemetría (sin dibujar señales falsas); offline analysis determinista; UI solo consume snapshots reales.
  5. Editor Sound Grid: cables/puertos claros, polifonía/voice settings, búsqueda/drag de módulos, selección múltiple/agrupación/copiar/pegar/duplicar, inspector, undo/redo, zoom/pan, minimapa si útil, indicadores de actividad, resaltado de cambios de agente, Scene Graph; A1/Inter/Lucide.
  6. Tests: oscilador → filtro → ADSR/VCA → output con FFT/frecuencia/envolvente; sampler; polifonía y voice stealing; afinación; anti-aliasing (energía de alias bajo umbral); suavizado de parámetros/sin clics; feedback seguro; guardar/cargar preset/instrumento y render; swap de topología en reproducción sin allocs en RT; UI tests; rendimiento.
- **DoD:** un instrumento construido con nodos (p. ej. MIDI→Osc→Filter→ADSR→Output) se guarda, se carga como dispositivo en una pista y suena/renderiza correctamente; analizadores muestran señal real; editor funcional; tests/documentación; commit independiente.

### 2B.8 — Modular MCP/API

- **Objetivo:** todas las capacidades modulares y de sesión/control expuestas por el contrato programático (MCP, API JSONL, CLI, SDK) con esquemas, unidades, rangos, ejemplos, permisos, capacidades, reversibilidad y bajo consumo de tokens.
- **Dependencias:** 2B.1/2B.2 (protocolo/comandos), 2B.4–2B.7 (grafos reales); puede adelantar el diseño de metadatos en 2B.1/2B.4.
- **Entregables:** comandos y specs ampliadas; `AI_API_SPEC.md` actualizado; documentación de herramientas modulares con JSON Schema/ejemplos; tests de contrato en todas las vías; `PHASE_2B8_REPORT.md`, `LEARNING_GUIDE_PHASE_2B8.md`.
- **Trabajo:**
  1. Ampliar `ParamSpec`/`CommandSpec` (aditivo, compatible): tipos ricos (enum/objeto/array con elementos), unidad, mínimo/máximo/paso/defecto, descripción clara, ejemplos, notas de permisos, capacidades, reversibilidad, coste/effort; `specToInputSchema` genera JSON Schema útil; `system.capabilities`/`tools/list` los exponen sin romper clientes antiguos.
  2. Comandos propuestos (adaptar nombres a convenciones reales; evaluar alias `routing.*`/`fx.*`/`sound.*` si aportan claridad): `graph.create`, `graph.get`, `graph.list`, `graph.validate`, `graph.describe`, `graph.list_node_types`, `graph.add_node`, `graph.remove_node`, `graph.connect`, `graph.disconnect`, `graph.set_parameter`, `graph.set_parameters`, `graph.batch` (o `system.batch` documentado), `graph.save_preset`, `graph.load_preset`, `graph.list_presets`, `graph.render`, `graph.analyze`, `graph.assign_instrument`/`instrument.set_graph`, y comandos de sesión/control definidos en 2B.9. Cada uno con esquema, errores estructurados, dry-run cuando aplique, validación de límites, permisos y reversibilidad.
  3. Operaciones de alto nivel y por lotes que eviten cientos de llamadas (crear grafo completo en `graph.create` con definición JSON, `graph.batch` atómico, `set_parameters` masivo); resultados compactos, paginación/cursors en listas, filtros selectivos, `graph.describe` solo bajo demanda; ejemplos de prompts/llamadas en docs.
  4. Exposición coherente: `daw.exe mcp` (stdio, con `tools/list`/`tools/call`, anotaciones, `_meta` revisión, notificaciones de eventos si suscrito), API JSONL, CLI (subcomandos/`daw call` si se aprueba), SDK Python (helpers tipados/eventos), daemon y modo standalone (comandos graph devuelven `UNSUPPORTED`/`INVALID_OPERATION` claro si no hay grafo/sesión).
  5. Permisos/reversibilidad: mapa comando→permiso/capability; `graph.edit` bajo `edit`, borrado de grafo/nodos con confirmación/aprobación; render/export con `export+file`; `graph.analyze` read; auditoría con `opId`/revisión.
  6. Tests de contrato: esquemas válidos, ejemplos ejecutables, errores estructurados, batches, dry-run, undo/redo, paginación/tokens, paridad MCP/API/CLI/SDK, permisos/revocación, compatibilidad de respuestas existentes; suite 516+ verde.
- **DoD:** un agente externo puede construir un Routing/FX/Sound Graph completo, validarlo, renderizarlo y analizarlo usando solo MCP/API con pocas llamadas y resultados compactos; documentación/ejemplos verificados; tests verdes; commit independiente.

### 2B.9 — Interacción humana y agentes

- **Objetivo:** infraestructura común de control Manual/Copilot/Autopilot, Take Control, aprobaciones, permisos/revocación, límites, auditoría, undo/redo atribuido, conflictos, timeline/replay visual, y UX AI Producer alimentada por estado real.
- **Dependencias:** 2B.2 (sesión/eventos/permisos), 2B.8 (comandos), 2B.3 (actividad/follow); puede requerir 2B.1 refactor de historial.
- **Entregables:** `AGENT_CONTROL_AND_PERMISSIONS.md`, `PHASE_2B9_REPORT.md`, `LEARNING_GUIDE_PHASE_2B9.md`, actualización `AI_PRODUCER_UX.md`, comandos `control.*`/`session.*`/`approval.*`/`history.*` ampliados, UI AI Producer/Actividad/Trabajos/Historial con estado real (sobre Phase 2/2A aprobada, sin rediseño), tests.
- **Trabajo:**
  1. Estado de control compartido en sesión: `Manual | Copilot | Autopilot`, `ownerClientId`, suspensión de agentes, límites; comandos/servicio `control.get/set_mode/take_control/resume_agent` y eventos `session.control`; sincronización AI Producer (consola/panel derecho) sin estados locales divergentes.
  2. Semántica: Manual rechaza/suspende mutaciones de agentes (`CONTROL_MANUAL`) manteniendo lecturas; operaciones en curso terminan atómicamente o cancelan si son jobs; Take Control y Resume; aclarar que no se puede detener el razonamiento de un MCP externo, solo lo que DAWAI recibe/ejecuta.
  3. Permisos por agente/sesión: perfiles, grants de herramientas/dominios, `allowDir` revocable, approval de operaciones sensibles, límites de operaciones/tamaño/frecuencia/presupuesto, revocación inmediata y limpieza de colas; tests de elevación/denegación.
  4. Aprobaciones: `proposal.submit` (dry-run real + diff + riesgo + `expectedRevision`), bandeja de aprobaciones, `approval.decide` (aprob/rechazar/expirar), aplicación como `system.batch` atómico con `expectedRevision` y atribución; propuesta obsoleta → rechazo limpio; journal/auditoría.
  5. Historial/undo/redo compartido: entradas con metadatos (actor, sessionId, clientId, opId, comando, revisión, timestamp), tope configurable, undo global recomendado (evaluar selectivo), acciones de agente como lote deshacible por humano; auditoría persistente opcional; tests de undo de agente y conflicto con ediciones manuales.
  6. Conflictos/recuperación: `expectedRevision` en todas las mutaciones/propuestas; rechazo limpio; reconexión de cliente con token recupera permisos/estado; operaciones en vuelo tras desconexión se completan o marcan `interrupted/unknown` sin simular éxito.
  7. Activity Timeline y Replay: registro de eventos/operaciones; reproducción **visual** paso a paso (resaltar entidades/cambios, avanzar/retroceder, filtrar por actor/dominio) claramente etiquetada sin reejecutar comandos ni efectos secundarios; distinguir de “reejecutar” (si se ofrece, solo como comando nuevo autorizado, nunca automático); tests de que replay no muta proyecto ni lanza jobs.
  8. UI AI Producer (consola + panel derecho + Actividad + Trabajos + Historial) conectada a estado real: conexiones/agentes reales, modo real, objetivo/plan/operaciones/propuestas reales (cuando existan agentes), aprobaciones reales, jobs con progreso/cancel, historial/undo real, errores con código; mantener identidad A1/Inter/Lucide y etiquetas honestas (tutor local por reglas ≠ LLM, proveedor LLM opcional).
  9. Tests: modos compartidos entre GUI y MCP; Take Control bloquea mutaciones de agente; Resume; revocación de permisos; aprobación aplicada/rechazada/expirada/obsoleta; límites; undo de lote de agente; conflicto de revisión; cancelación de jobs; reconexión; replay visual no mutante; UI tests; Release/Debug/core-only/516+.
- **DoD:** todos los clientes observan y comparten el mismo modo/permisos/aprobaciones; un agente en Copilot propone y un humano aprueba aplicando atómicamente con undo atribuido; Take Control impide nuevas mutaciones de agente; timeline/replay visual funciona sin efectos; AI Producer muestra estado real; commit independiente.

### 2B.10 — Validación y estabilidad

- **Objetivo:** cerrar la Fase 2B con evidencia completa, rendimiento, accesibilidad de las nuevas superficies, documentación final y base para Fase 3; actualizar arquitecturas futuras (Native Plugin Suite, Sound Intelligence, On-Demand Preset, Sound Compatibility) y roadmap.
- **Dependencias:** 2B.1–2B.9.
- **Entregables:** `PHASE_2B10_REPORT.md`, `LEARNING_GUIDE_PHASE_2B10.md`, `NATIVE_PLUGIN_SUITE_FUTURE.md`, `SOUND_INTELLIGENCE_ARCHITECTURE.md`, `ON_DEMAND_PRESET_INTELLIGENCE.md`, `SOUND_COMPATIBILITY_ARCHITECTURE.md`, actualización de `RESOURCE_INTELLIGENCE_ARCHITECTURE.md`, `PRODUCT_ARCHITECTURE_PRINCIPLES.md`, `COMMUNICATION_DIAGRAM.md`, `AI_PRODUCER_UX.md`, `MIGRATION_PLAN.md`; informes de rendimiento, seguridad y compatibilidad; logs/capturas reales.
- **Trabajo:**
  1. **Matriz de validación:** Release, Debug, core-only; suite núcleo 516+; CTest Qt; tests de daemon IPC; multicliente GUI+MCP/API; reconexión; cierre GUI con operación headless; eventos incrementales/orden/pérdida/resync; revisiones obsoletas/conflictos; revocación; cancelación; undo de agente; grafos inválidos/incompatibles/feedback; procesamiento modular; cambio de grafo en reproducción; ausencia de regresiones de audio; persistencia/recuperación.
  2. **Audio real y rendimiento:** pruebas con backend de audio inyectable/fake + pruebas reales cuando el entorno tenga dispositivo; medir latencia de comandos/IPC, throughput de eventos, frame time de editores modulares con grafo grande, uso de CPU/memoria, arranque del daemon; instrumentar allocs/locks en callback RT (debe ser 0 en steady state); documentar desviaciones.
  3. **Estabilidad/recuperación:** crash/kill del daemon y de clientes, archivos `.tmp/.bak`, journal/autosave si se aprueba, arranque con sesión huérfana, límites de recursos, fuzz básico de framing JSON/grafos, cierre ordenado de hilos/plugins; seguridad (permisos, ACL, rutas, extensión, payload malicioso, plugins que crashean/timeout).
  4. **Accesibilidad/UX de las superficies nuevas:** teclado/foco/contraste/`Accessible` en GraphCanvas e inspector/AI Producer; zoom/escala; revisión visual A1/A2/A3; documentar límites.
  5. **Documentación futura:** redactar/actualizar los documentos de arquitectura futura con los contenidos de §5 (Sound Intelligence, presets on-demand Nexus/FXP/FXB, compatibilidad sonora, Native Plugin Suite); actualizar documentos raíz obsoletos detectados (formato, arquitectura, API spec, licencias) o abrir tareas concretas; actualizar MIGRATION_PLAN y estado.
  6. **Compatibilidad/regresión:** 516+ checks, clientes standalone MCP/API/SDK/CLI, GUI Win32 compilando, proyectos v1–v7 abren y v8 round-trip; fixtures versionados; prueba de migración/rollback; CI actualizada (idealmente Debug y daemon en CI; si no se ejecuta en GitHub, documentar).
- **DoD:** todos los criterios de aceptación de 2B.1–2B.9 verificados; evidencia reproducible (logs, capturas, métricas); riesgos residuales y limitaciones documentados con honestidad; roadmap actualizado; commit independiente y **detenerse a esperar aprobación antes de Fase 3**.

---

## 5. Líneas futuras y requisitos de roadmap (documentar/actualizar en 2B.10; no implementar completas en 2B)

### 5.1 Native Plugin Suite (futura; `NATIVE_PLUGIN_SUITE_FUTURE.md`)

- Inspiración en calidad/usabilidad de FabFilter sin copiar código, marca ni interfaz.
- Dispositivos candidatos: EQ paramétrico, EQ dinámico, compresor, compresor multibanda, limiter true peak, saturador, reverb, delay, de-esser, gate, analizador espectral, osciloscopio, medidor LUFS, analizador estéreo, sintetizadores, samplers.
- Base: `dawdsp` con parámetros semánticos (unidades, rangos, documentación, automatización, presets, capacidades de análisis) reutilizada por plugins nativos, Sound Grid, FX Grid, motor y análisis/MCP.
- Evaluar en el futuro exportación de dispositivos como VST3/CLAP independientes (reutilizando SDKs vendorizados) sin implementarla en 2B; revisar licencias antes de cualquier empaquetado.

### 5.2 Sound Intelligence Engine (futura; actualizar `RESOURCE_INTELLIGENCE_ARCHITECTURE.md` y crear `SOUND_INTELLIGENCE_ARCHITECTURE.md`)

- Ampliar el `ResourceDescriptor`/índice local con inteligencia acústica sobre samples, loops, instrumentos, presets, plugins externos, instrumentos nativos y grafos modulares.
- Descriptores JSON versionados con: identificador, nombre, origen, plugin, formato, categoría, función musical, características tímbricas, espectro, energía por bandas, brillo, harmonicidad, roughness, transitorios, envolvente, dinámica, estéreo, afinación, estabilidad tonal, rango MIDI, sensibilidad a velocity, polifonía, comportamiento temporal, compatibilidad musical, método de análisis, nivel de confianza, versión del extractor.
- Distinguir **medido / estimado (confianza) / inferido (etiqueta)**; no inventar valores. Evaluar SQLite (dominio público) como almacén interno y JSON como formato de intercambio; exportación JSON detallada; consultas selectivas, top-K, paginación y resultados compactos; nunca enviar bibliotecas completas a un LLM; no crear KB obligatorias por género.
- Reutilizar `sound.analyze_samples`, `Loudness`, `Analysis`, FFT/ventanas y trabajos con progreso/cancelación; añadir extracción en background y caché incremental por hash/mtime/versión de extractor.

### 5.3 On-Demand Preset Intelligence (futura; `ON_DEMAND_PRESET_INTELLIGENCE.md`)

- Caso de referencia: Nexus 2 y presets FXP/FXB. Evaluar compatibilidad VST2, restricciones legales/licencias, 32/64 bits, bridges, enumeración/carga de presets, formatos propietarios, navegadores internos, autorización, render offline, aislamiento de procesos y recuperación de fallos.
- **No descargar SDK propietarios de fuentes no autorizadas ni eludir protecciones/licencias.** La IA no necesita interpretar formatos propietarios: puede usar un adaptador compatible para cargar el preset y analizar el audio generado.
- Análisis progresivo bajo demanda: (1) filtrado por metadatos; (2) selección de candidatos; (3) render de notas de prueba; (4) extracción acústica rápida; (5) análisis detallado de candidatos prometedores; (6) evaluación en contexto musical; (7) selección final. No analizar miles de presets antes de empezar.
- Tres políticas de caché: temporal por proyecto (eliminable con el proyecto; prioridad usuario), persistente global opcional, híbrida opcional. Conservar estados/referencias de plugins usados en el proyecto; **borrar un proyecto nunca elimina presets originales, librerías externas, instalaciones de plugins ni samples compartidos**.
- No implementar soporte completo Nexus 2 en 2B; documentar viabilidad y límites.

### 5.4 Sound Compatibility (futura; `SOUND_COMPATIBILITY_ARCHITECTURE.md`)

- Análisis de compatibilidad tonal, solapamiento espectral, enmascaramiento, transitorios, envolventes, densidad del arreglo, espacio estéreo, dinámica, función musical y contraste tímbrico.
- No asumir que todo solapamiento de frecuencias es negativo; permitir comparar alternativas con renders reales y métricas acústicas; separar evaluación técnica de valoración artística; no presentar una puntuación heurística como garantía de calidad musical.

### 5.5 Requisitos futuros de editores definitivos (actualizar `MIGRATION_PLAN.md` Fases 3–8)

- **Piano Roll (Fase 5):** teclado lateral con preescucha real del instrumento seleccionado, note-on al pulsar/note-off al soltar, pulsar una tecla **no** crea una nota; introducción/edición de notas, velocity, selección múltiple, copiar/pegar/duplicar, snap, cuantización, zoom, undo/redo.
- **Paneles contextuales inferiores:** Piano Roll editable, Device Rack, Mixer compacto, Automatización, Sound Grid, FX Grid, Analizadores, Actividad del agente; no una decoración: editores funcionales reales cuando estén disponibles.
- **Rutas:** el roadmap actualizado debe distinguir Fase 2B (shared core/grafos/infraestructura) de Fases 3–8 (GUI definitiva), Fase 9 (Producción universal y Resource Intelligence), Fase 10 (Native Plugin Suite), Fase 11 (SDK de dispositivos/extensiones), Fase 12 (Optimización, estabilidad y distribución); numeración provisional ajustable con justificación.

---

## 6. Compatibilidad y migración

1. **Comandos/responses:** los 164 comandos y sus campos actuales se mantienen; nuevos parámetros/campos son opcionales; `stateVersion` sigue presente; se añade `revision`/`eventSeq`/`opId`/`sessionId` de forma aditiva. Los cambios de clasificación `mutating` se hacen con cuidado y tests de compatibilidad.
2. **Clientes:** `daw mcp`, `daw serve`, `daw render`, `daw info`, `daw script`, SDK y GUI Win32 siguen compilando y funcionando sin daemon (modo embebido); conectarse al daemon es opt-in en 2B.2 y podrá ser preferente en Fase 3.
3. **Correcciones de seguridad:** quitar el override de permisos de `serve` y las sobrescrituras `actor/confirm` de MCP/extensiones puede afectar a scripts que dependían de ellos; se documentará en `sdk/README.md`, `CHANGELOG`/informe de 2B.1/2B.2 y pruebas; el SDK actualizará su API.
4. **Formato:** lector 1..8; migraciones explícitas puras `v1→…→v8`; escritor v7 si no hay entidades v8 (recomendado) o v8 siempre (documentar); fixtures versionados; test de que un build nuevo abre v1–v7 y que un v8 corrupto/futuro falla limpiamente sin tocar el archivo; `.bak` preservado.
5. **Protocolo:** `protocolVersion` negociada; capacidades declaradas en `hello`/`welcome`; mensajes desconocidos → error estructurado sin cerrar abruptamente si es compatible; clientes antiguos del daemon no soportados (el protocolo nace en 2B.1/2B.2, versionado desde el inicio).
6. **Plugins/proyectos:** estado opaco de VST3 se preserva; propiedades base64/formatos de plugin se mantienen; no cambiar contratos de CLAP/VST3 SDK vendorizados; no prometer plugins comerciales no testeados.
7. **Rollback de subfases:** cada refactor del núcleo debe poder revertirse por commit; los cambios de formato/renderer conviven con camino legacy hasta validar paridad.

---

## 7. Dependencias y licencias

- **Existentes:** Qt 6.12.1 LGPLv3 dinámico (Core/Gui/Qml/Quick/QuickControls2/QuickLayouts/QuickDialogs2/Svg/Test/QuickTest), Inter OFL 1.1, Lucide ISC/MIT, VST3 SDK vendorizado (MIT según `third_party/vst3sdk/LICENSE.txt`; corregir `licenses/NOTICE.md`), CLAP 1.2.11 headers MIT, MSVC/CMake/Python estándar, Windows SDK (named pipes/WASAPI/Media Foundation).
- **Nuevas:** idealmente **ninguna dependencia de terceros obligatoria** para 2B.1–2B.9 (JSON, IPC, framing, grafs propio en C++20; Win32 API nativa; Qt Core/Gui/Quick existentes). No añadir `QtNetwork` si el cliente IPC puede usar Win32 pipe en un hilo propio + Qt Core; si se decide usarlo, es LGPL/comercial permitido pero revisar empaquetado. SQLite (dominio público) solo se evaluará para Sound Intelligence/Fase 9 y será opcional/reconstruible; si se adopta, revisar empaquetado/licencia y no meterla en el daemon si no se usa.
- **No permitido:** SDK propietario VST2/Nexus descargado sin autorización, elusión de licencias/protecciones, módulos Qt GPL-only, servicios de red obligatorios, proveedores LLM obligatorios.
- **Documentación:** actualizar `licenses/NOTICE.md` (VST3 MIT) y revisar licencias antes de cada nueva dependencia.

---

## 8. Matriz de documentación por subfase

| Documento | Acción / subfase |
|---|---|
| `PHASE_2B_AUDIT.md`, `PHASE_2B_IMPLEMENTATION_PLAN.md`, `LEARNING_GUIDE_PHASE_2B0.md` | Creados en 2B.0 |
| `MIGRATION_PLAN.md` | Actualizado en 2B.0 (roadmap 2B y fases 9–12, estado) y al cerrar cada subfase |
| `PRODUCT_ARCHITECTURE_PRINCIPLES.md`, `COMMUNICATION_DIAGRAM.md` | Nota de estado/2B.0 ahora; actualización de arquitectura en 2B.1/2B.2 y cierre 2B.10 |
| `AI_PRODUCER_UX.md` | Nota de estado 2B.0; actualización de estados reales/conexiones/aprobaciones en 2B.3/2B.9/2B.10 |
| `RESOURCE_INTELLIGENCE_ARCHITECTURE.md` | Ampliación acústica/Sound Intelligence en 2B.0/2B.10; docs futuros en 2B.10 |
| `SHARED_CORE_ARCHITECTURE.md`, `IPC_PROTOCOL.md` | Crear en 2B.1 (v1) y completar en 2B.2 |
| `SESSION_AND_EVENT_MODEL.md` | Crear en 2B.2 |
| `AGENT_LIVE_FOLLOW_ARCHITECTURE.md` | Crear en 2B.3 |
| `MODULAR_GRAPH_ARCHITECTURE.md`, `MODULAR_DSP_ARCHITECTURE.md` | Crear en 2B.4/2B.6 |
| `ROUTING_GRID_ARCHITECTURE.md` | Crear en 2B.5 |
| `FX_GRID_ARCHITECTURE.md` | Crear en 2B.6 |
| `SOUND_GRID_ARCHITECTURE.md` | Crear en 2B.7 |
| `AGENT_CONTROL_AND_PERMISSIONS.md` | Crear en 2B.9 |
| `NATIVE_PLUGIN_SUITE_FUTURE.md`, `SOUND_INTELLIGENCE_ARCHITECTURE.md`, `ON_DEMAND_PRESET_INTELLIGENCE.md`, `SOUND_COMPATIBILITY_ARCHITECTURE.md` | Crear/actualizar en 2B.10 (diseño futuro, sin implementar suites completas) |
| `PHASE_2Bn_REPORT.md`, `LEARNING_GUIDE_PHASE_2Bn.md`, logs/capturas | Por cada subfase ejecutada; `phase2b0/` ya creado |
| Corrección de docs obsoletas (formato v7, arquitectura, API spec, NOTICE) | Planificar en 2B.1/2B.10; no bloquea 2B.0 |

---

## 9. Orden recomendado, gates y criterios globales de aceptación

1. **Gate 0 (ahora):** aprobación del usuario de `PHASE_2B_AUDIT.md` y este plan + decisiones abiertas de §7 de la auditoría. Sin aprobación no se inicia 2B.1.
2. **2B.1 Shared Core Daemon** (incluye refactor transaccional mínimo del Dispatcher y endurecimiento de seguridad base). Revisión/aprobación al cerrar por tocar núcleo y seguridad.
3. **2B.2 Sincronización entre clientes** (revisiones/eventos/Qt transport/MCP/API/SDK). Revisión/aprobación al cerrar por cambio de arquitectura de clientes.
4. **2B.3 Live Agent Follow** y **2B.4 Modular Graph Engine**: pueden ejecutarse en paralelo si hay capacidad (ambos dependen de 2B.2; 2B.4 no depende de UI); si se secuencian, 2B.3 primero por prioridad de identidad del producto o 2B.4 primero si se quiere desbloquear 2B.5–2B.7 antes. Recomendación: **2B.3 → 2B.4** para validar el valor Live AI cuanto antes, o paralelo con dos commits.
5. **2B.5 Routing Grid → 2B.6 FX Grid → 2B.7 Sound Grid** (orden incremental: routing base, FX reutiliza DSP, Sound reutiliza runtime/PDC/DSP y añade voces/analizadores).
6. **2B.8 Modular MCP/API** después de que existan los grafos reales (metadatos/specs pueden prepararse durante 2B.4–2B.7).
7. **2B.9 Interacción humana y agentes** (requiere sesión/eventos/comandos; puede solaparse con documentación de 2B.8).
8. **2B.10 Validación y estabilidad**, cierre documental y gate para Fase 3. Fase 3 no comienza hasta aprobación explícita posterior.

**Criterios globales de aceptación de Fase 2B (2B.10):**

- `windows-core-release` y `windows-core-debug` compilan sin Qt; `windows-qt-release` y `windows-qt-debug` compilan; `dawai-core` y `daw`/`daw-gui`/`dawai-studio` presentes según modo.
- 516 checks originales + nuevas suites de daemon/IPC/eventos/control/grafos en verde; CTest Qt en verde; CI actualizada (y ejecutada si el entorno lo permite; documentar si no).
- GUI Qt y cliente MCP/API real operan la misma sesión: mutaciones concurrentes serializadas, misma revisión/estado, eventos ordenados/completos, reconexión sin pérdida, conflicto obsoleto rechazado sin efectos, aprobación/undo atribuido.
- Cierre de GUI deja sesión/trabajo headless vivo según política; reconexión recupera estado; cierre del daemon es limpio (hilos RT/jobs/plugins/sockets).
- Routing/FX/Sound Grids reflejan y controlan el motor real (verificado por render/audio/análisis), con PDC/latencia, undo/redo y presets; editores funcionales sin visualizaciones falsas; rendimiento dentro de presupuestos medidos o desviaciones justificadas.
- Sin locks/asignaciones/IO/JSON/IPC/destrucción de plugins en el callback RT en steady state (instrumentado); sin regresiones de audio en suites/mediciones; `outputPeak`/tail corregido; pruebas de swap durante reproducción.
- Seguridad: sin auto-elevación de permisos en `serve`/MCP/extensiones; named pipe con ACL; grants/revocación; rutas y extensiones validadas; auditoría completa por actor/sesión/operación; secretos/LLM fuera de proyecto/logs.
- Documentación completa, honesta y coherente; límites y pruebas no ejecutadas declarados; `MIGRATION_PLAN` actualizado; commit final de 2B.10 independiente.

---

## 10. Resumen de riesgos críticos y dependencias entre subfases

- **Cadena crítica:** 2B.1 (daemon + transacción + transporte) → 2B.2 (revisión/eventos/clientes) → 2B.4 (grafos) → 2B.5/2B.6/2B.7 (routing/FX/sound) → 2B.8 (MCP/API grafos) → 2B.9 (control/aprobaciones) → 2B.10.
- **2B.3** depende de 2B.2 y puede ir en paralelo con 2B.4.
- **Riesgo de bloqueo:** si 2B.4 no resuelve el swap RT-safe/reclamación diferida, 2B.6/2B.7 no deben integrarse en el motor en vivo; mantener render offline/validación hasta resolverlo.
- **Riesgo de alcance:** los editores modulares visuales no deben retrasar el motor/API; cada editor se entrega con el motor de su subfase y tests de Scene Graph/UI, sin adornos.
- **Riesgo de seguridad:** las correcciones de permisos deben entrar en 2B.1/2B.2 antes de exponer sesiones compartidas; el puente de extensiones no debe quedar abierto más tiempo del necesario.
- **Riesgo de compatibilidad:** cada cambio de formato/pipeline debe tener test de proyecto v7 y cliente standalone; el camino legacy del renderer se conserva hasta paridad comprobada.
- **Riesgo de pruebas:** usar backend de audio inyectable/fake para swap/RT y tests deterministas; pruebas con hardware real como complemento opcional, no como único criterio.

---

## Actualizacion Fase 2B.6 (2026-12-19)

Plan de implementacion: 2B.6 ejecutada. Entregables reales: `dawdsp` compartido, `FxNodes`, `FxGridModel`, `FxGridRuntime`, `fxgrid.*`, `FxGridController`/`FxGridSurface`, 8 presets demo y evidencia en `docs/qt6-migration/phase2b6/`.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
