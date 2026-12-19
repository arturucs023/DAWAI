# COMMUNICATION_DIAGRAM — Comunicación GUI, MCP, API y motor; evaluación del proyecto compartido

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Estado (actualizado tras 2B.5, 2026-12-18):** el proyecto compartido en vivo existe; **2B.1 (`ae68003`), 2B.2 (`9624806`), 2B.3 (`67e5e0f`, + `20b9872`) y 2B.4 (`00817f9`) estan aprobadas/ejecutadas** y **2B.5 (Routing Grid) esta ejecutada y pendiente de aprobacion explicita**: `Project.routing` es la fuente unica de enrutamiento (v8; v7 si no hay perdida), `dawgraph` se integra via `compileRoutingPlan` y el motor lo ejecuta en `BlockRenderer`/WASAPI con PDC, sidechain y niveles reales; 180 comandos (`164` + `16` `routing.*`) y errores con `details` en todas las superficies; Routing Grid Qt sobre Scene Graph y Live Follow con `EditorTarget::RoutingGrid`. **No implementadas:** 2B.6 FX Grid, 2B.7 Sound Grid, 2B.8 MCP/API modular completo, 2B.9 Human & Agent Control, 2B.10 ni Fase 3. Evidencia 2B.5 en `PHASE_2B5_REPORT.md`, `ROUTING_GRAPH_ARCHITECTURE.md`, `ROUTING_GRID_ARCHITECTURE.md`, `ROUTING_RUNTIME_AND_LATENCY.md` y `phase2b5/`.
- **Regla:** un solo núcleo musical (`dawlib`), un solo `Dispatcher` como única vía de mutación por proyecto, ningún segundo motor ni lógica musical en QML.

---

## 1. Arquitectura Fase 2 standalone (historica; superada en modo conectado por la seccion 4B)

```mermaid
flowchart LR
    subgraph GUI["Proceso GUI Qt (dawai-studio.exe)"]
        QML["QML (hilo GUI)<br/>Main.qml, componentes, Theme"]
        CTRL["Controladores y modelos (hilo GUI)<br/>AppController · ProjectController · TransportController<br/>TrackListModel · ClipListModel · MidiNoteModel · ToastModel<br/>MeterBridge · WorkspaceState · PluginEditorBridge"]
        CLIENT["DispatcherClient (hilo GUI)<br/>cola priorizada · coalescencia · epoch · callbacks"]
        WORKER["ControlWorker (QThread de control)<br/>Dispatcher unico · PermissionPolicy · hooks<br/>WasapiEngine principal + preview"]
        RT["Hilo RT WASAPI (MMCSS Pro Audio)<br/>BlockRenderer · renderBlock · picos atomicos"]
        QML -- "properties/signals/slots<br/>(nunca Dispatcher)" --> CTRL
        CTRL -- "DispatcherClient::request<br/>(command, params JSON, opciones)" --> CLIENT
        CLIENT -- "CommandEvent (postEvent priorizado)<br/>AllowDirEvent" --> WORKER
        WORKER -- "replyReady / telemetryUpdated<br/>(queued signals al hilo GUI)" --> CLIENT
        WORKER -- "publish(snapshot) · play/stop/seek<br/>atomicos de posicion/pico" --> RT
        RT -- "telemetria atomica (20-30 Hz)" --> WORKER
        WORKER -- "openEditor/closeEditor<br/>invokeMethod encolado + timeout (gate)" --> CTRL
    end

    subgraph MCP["Proceso daw.exe mcp"]
        MCPD["Dispatcher propio + Project propio"]
        MCPS["McpServer stdio (JSON-RPC)"]
        MCPS --> MCPD
    end

    subgraph API["Proceso daw.exe serve"]
        APID["Dispatcher propio + Project propio"]
        APIS["API JSONL stdin/stdout"]
        APIS --> APID
    end

    subgraph CLI["Proceso daw.exe render/info/script"]
        CLID["Dispatcher propio + Project propio"]
    end

    subgraph SDK["Proceso script/SDK Python o extension"]
        SDKC["JSONL/MCP hacia daw.exe"]
    end

    DISK[(".daw.json en disco<br/>(unica comunicacion entre procesos)")]
    GUI -. "guardar/cargar" .-> DISK
    MCP -. "guardar/cargar" .-> DISK
    API -. "guardar/cargar" .-> DISK
    CLI -. "render/load" .-> DISK
    SDK --> API
    SDK --> MCP
    MCP ~~~ DISK
    API ~~~ DISK
```

**Hechos verificados de esta arquitectura (Fase 2):**

- Cada proceso construye su propia instancia de `daw::core::Dispatcher` y su propio `Project` en memoria. No hay pieza servidor compartida entre `dawai-studio.exe`, `daw.exe mcp` y `daw.exe serve`.
- La GUI Qt ejecuta **todo** comando en el hilo de control (`ControlWorker`); QML solo consume controladores/modelos. El hilo RT de WASAPI nunca recibe QML ni ejecuta el dispatcher.
- Las respuestas del puente llevan `stateVersion`; los controladores descartan refrescos obsoletos por generación/epoch y aplican coalescencia/cancelación a solicitudes pendientes.
- El motor y el dispatcher se pueden compilar y operar sin Qt (`core-only`), y MCP/API/CLI/SDK siguen funcionando sin la GUI.
- **No existe** transporte IPC entre la GUI y procesos externos, ni notificaciones incrementales entre procesos, ni historial compartido, ni control de concurrencia entre procesos.

**Estado tras la auditoría 2B.0 (2026-12-17):** el código confirma punto por punto los hechos anteriores y añade riesgos concretos a corregir durante 2B.1–2B.2: `Dispatcher` no es thread-safe y recibe llamadas reentrantes (puente de extensiones, `system.batch`, `tutor.apply`); `stateVersion` no sirve como revisión con `expectedRevision`; `jobs.*` tiene data races; `daw serve` permite auto-conceder permisos vía sobre JSON y MCP acepta `actor/confirm/simulate` del cliente; `ExtensionBridge` usa TCP loopback sin autenticación; el hilo RT de audio usa `mutex_`, puede destruir plugins/renderer o cerrar editores en hilo incorrecto y hace allocs; el renderer se reconstruye completo por mutación; el formato v7 no admite grafos; el puente Qt carece de `CommandTransport`/reconexión/eventos. La arquitectura objetivo de §4 se refina en el plan 2B con **named pipe local Windows con ACL de usuario actual**, sesiones aisladas con hilo de control único, revisiones/ChangeSets/EventJournal con resync, permisos y aprobaciones de servidor, snapshots de audio inmutables, `CommandTransport` in-process/IPC y motor de grafos `dawgraph` + DSP compartido. Ver `PHASE_2B_AUDIT.md` y `PHASE_2B_IMPLEMENTATION_PLAN.md`.

---

## 2. Respuesta a la pregunta clave: un cliente MCP externo y la GUI pueden operar sobre el mismo proyecto activo?

**Estado tras Fase 2B.2: SI, en modo conectado.** `dawai-core` posee la sesion viva; DAWAI Studio, `daw.exe mcp --connect`, `daw.exe serve --connect`, `dawai-client` y el SDK Python se adjuntan a la misma sesion con perfiles/tokens emitidos por el servidor. Un agente MCP puede crear pistas/clips/notas y la GUI los recibe por ChangeSets push sin recarga manual; la GUI puede renombrar/editar y el agente ve el estado/revision actualizados; ambos comparten revision, `expectedRevision`, idempotencia (`opId`), undo/redo de sesion, permisos y telemetria. El propio proceso MCP/API conectado **no** crea `Dispatcher`/`Project` local.

**Ampliacion 2B.3 (Live Follow):** Studio no solo refleja el proyecto; tambien identifica que cliente externo hizo cada operacion, agrupa rafagas, resalta entidades temporales y puede seguir semanticamente su contexto sin ejecutar comandos ni simular raton/teclado. El daemon sigue siendo la unica autoridad y los modelos Qt aplican primero; ver seccion 4C y `AGENT_LIVE_FOLLOW_ARCHITECTURE.md`.

**Contexto historico (Fase 2, previo a 2B.1/2B.2):** con la arquitectura standalone cada proceso tenia su propio `Dispatcher`/`Project`; lo unico compartido era el archivo `.daw.json` (ultima escritura gana, sin notificaciones ni concurrencia). Ese modo standalone se conserva explicitamente (sin `--connect` / sin flags de daemon en Studio), pero ya no es la unica opcion ni la recomendada para trabajo multi-cliente. No existe ningun "MCP dentro de QML" ni servidor simulado: el proyecto compartido es el daemon real por named pipes locales.

---

## 3. Alternativas para el proyecto compartido en vivo

| | Alternativa | Descripción | Ventajas | Inconvenientes / coste |
|---|---|---|---|---|
| **A** | **Daemon local headless (`dawai-core`) como núcleo compartido** *(recomendado)* | Un proceso de servicio local, sin GUI, posee uno o más `Dispatcher` por proyecto abierto y los motores de audio/plugins. GUI Qt, MCP, API JSONL, CLI y SDK se conectan a él por IPC local (named pipe Windows con ACL de usuario; opcionalmente loopback autenticado) usando el mismo sobre `(command, params, ctx, opciones)` + un flujo de eventos por suscripción. La GUI conserva un modo embebido in-process para uso offline/standalone sin daemon. `daw serve`/`daw mcp` pueden ser fachadas del daemon o clientes del mismo protocolo. | Coherente con AI-Native, Headless-First y Model-Agnostic; sesión viva compartida real; un solo hilo de control por proyecto; eventos incrementales, revisión base, undo/redo y permisos centralizados; la GUI es un cliente más; el motor puede seguir activo sin GUI. | Trabajo de núcleo importante: protocolo IPC, servidor/daemon, sesiones y permisos, flujo de eventos/parches, precondiciones de revisión, política de undo compartido, migración de MCP/API/SDK a clientes; requiere aprobación y tests de contrato exhaustivos. |
| **B** | **Servidor embebido en la GUI con attach de agentes** | La GUI hospeda el `Dispatcher` y abre un endpoint IPC local al que `daw mcp/serve` o agentes se conectan mientras la GUI está abierta; sin GUI no hay sesión compartida (se cae al modo aislado). | Menor latencia para la UI; reutiliza el `ControlWorker`; paso intermedio más pequeño hacia A. | Subordina la sesión compartida a que la GUI esté abierta (choca con Headless-First); si la GUI se cierra/crashea se pierde la sesión y los agentes conectados; dos modos de propiedad (GUI/daemon) que mantener y testear; no recomendado como arquitectura definitiva. |
| **C** | **Sincronización por archivo / eventos del sistema** | La GUI observa `.daw.json` (watch) y recarga; los agentes guardan; resolución de conflictos por última escritura o merge manual. | No requiere protocolo IPC. | Sin atomicidad entre ediciones, sin notificaciones semánticas ni revisión base, sin undo compartido, sin permisos/confirmación entre clientes, riesgo alto de pérdida de datos y de estados inconsistentes; solo válido como intercambio secuencial offline. |
| **D** | **Statu quo (procesos independientes)** | Cada cliente trabaja sobre su copia; la colaboración es secuencial vía guardar/cargar. | Cero cambios de núcleo; ya funciona y está probado. | No cumple el objetivo de agentes externos operando el mismo proyecto activo que la GUI; limitación permanente. |

### Recomendación

Adoptar **A** por fases,previo visto bueno explícito al plan de núcleo. Secuencia propuesta, cada paso aditivo y con pruebas de contrato MCP/API/SDK/GUI:

1. **Contrato de sesión y eventos en el núcleo:** definir sobre de solicitud/respuesta versionado (reutiliza el de `daw serve`/MCP), `revision` explícita por proyecto, `ChangeSet`/tópicos con `seq` y reanudación, opción `expectedRevision` en comandos/lotes y errores nuevos (`STALE_REVISION`, `SESSION_DENIED`, etc.), todo compatible hacia atrás con los clientes actuales.
2. **Daemon local headless C++20 sin Qt:** propietario de `Dispatcher`(s) y motores; hilo de control por proyecto; hilo RT aislado; transporte named pipe (Windows) con ACL de usuario actual; autenticación de sesión y perfiles de permisos; API de suscripción a eventos; `jobs.*` con cancelación por id; telemetría acotada para medidores.
3. **Adaptador de transporte en la GUI Qt:** abstraer `DispatcherClient` sobre una interfaz (`CommandTransport`: in-process / IPC) manteniendo controladores, modelos y QML sin cambios; los eventos incrementales alimentan actualizaciones por dominio (sustituyendo refrescos completos donde aplique); modo embebido in-process conservado como fallback.
4. **Clientes externos:** `daw mcp`/`daw serve`/SDK pasan a poder conectarse al daemon (o siguen embebidos si no hay daemon), con `actor`/sesión, permisos y confirmación explícita; pruebas de paridad y concurrencia entre clientes.
5. **Undo/redo y conflictos compartidos:** política de historial único con atribución por actor/sesión, lotes atómicos de agentes deshacibles por el usuario, precondición de revisión para propuestas de agentes (dry-run sobre revisión N → aplicar solo si sigue en N o re-evaluar), rechazo limpio de ediciones manuales obsoletas.

**Solicitud de aprobación:** cualquier modificación del núcleo para A (o B) requiere aprobación separada; la Fase 2 se limita al puente en proceso y no altera `dawlib`.

---

## 4. Arquitectura objetivo con daemon local (alternativa A, propuesta)

```mermaid
flowchart TB
    subgraph GUI["GUI Qt (cliente de presentacion)"]
        QML["QML + controladores + modelos"]
        TRANSPORT["CommandTransport (interfaz)<br/>InProcessTransport | IpcTransport"]
        QML --> TRANSPORT
    end

    subgraph EXT["Otros clientes"]
        MCP["Agente MCP<br/>(daw mcp o cliente externo)"]
        API["API JSONL / SDK / CLI"]
        AI["Proveedor LLM opcional<br/>(propuestas / tool calling)"]
    end

    subgraph DAEMON["Daemon local headless dawai-core (C++20, sin Qt)"]
        IPC["Servidor IPC local (named pipe, ACL usuario)<br/>sesiones · auth · permisos · rate-limit"]
        CTL["Hilo de control por proyecto (serial)<br/>Dispatcher unico + PermissionPolicy + Jobs"]
        EVT["Bus de eventos / ChangeSet<br/>revision + topicos + seq reanudable"]
        ENGINE["WasapiEngine + hosts CLAP/VST3<br/>(publicacion de snapshots)"]
        RT["Hilo RT de audio (aislado)"]
        STORE["Persistencia atomica .daw.json + bibliotecas"]
        IPC --> CTL
        CTL --> EVT
        CTL --> ENGINE
        ENGINE --> RT
        CTL --> STORE
    end

    TRANSPORT -- "solicitudes/respuestas + suscripcion eventos" --> IPC
    MCP -- "JSON-RPC/MCP o protocolo comun" --> IPC
    API -- "comandos JSONL" --> IPC
    AI -- "solo si el usuario configura proveedor" --> MCP
    EVT -- "notificaciones incrementales (push)" --> TRANSPORT
    EVT -- "eventos/tools" --> MCP
```

**Propiedades de diseño del daemon:**

- **Propiedad única:** un `Dispatcher` por proyecto abierto, creado y destruido en su hilo de control; `Project` nunca se comparte entre hilos; los clientes solo envían comandos/consultan eventos.
- **Serialización:** todas las conexiones encolan solicitudes en el hilo de control del proyecto; orden total; prioridades/coalescencia configurables; el hilo RT permanece aislado.
- **Eventos incrementales y revisiones:** cada mutación aplicada produce una nueva `revision` y un `ChangeSet` por tópicos; los suscriptores reciben `(revision, seq, cambios)`; al reconectar envían su último `seq` para recibir sólo lo perdido (con fallback a snapshot si el buffer se desbordó). La GUI aplica parches a modelos; los agentes pueden reaccionar a cambios sin polling.
- **Conflictos manual vs automático:** una mutación o lote puede llevar `expectedRevision`; si la revisión actual difiere, se rechaza con error estable y sin efectos (el cliente recarga y reintenta o re-ejecuta dry-run). Para propuestas de agentes: `simulate` sobre revisión N → aprobación del usuario → `system.batch` con `expectedRevision=N`; si el usuario editó mientras tanto, la propuesta no se aplica a ciegas.
- **Undo/redo compartido:** pila única en el daemon; cada entrada registra `actor`, `sessionId`, comando(s) y revisión; las acciones de IA se aplican como lote atómico (una entrada) y el usuario puede deshacerlas; política de undo global con atribución (recomendada) o selectiva por actor (evaluar en diseño de núcleo, mayor complejidad).
- **Cancelación:** cada solicitud lleva id; las pendientes en cola pueden cancelarse cooperativamente antes de ejecutarse; los trabajos largos (`jobs.*`) reportan progreso y aceptan `jobs.cancel` desde cualquier sesión autorizada según permisos; los comandos síncronos largos deberían migrar a kinds de `jobs.*` (aditivo).
- **Seguridad y permisos:** named pipe local con ACL del usuario actual y verificación de identidad del proceso cliente; perfiles de permisos por sesión/agente (`read`, `edit`, `delete`, `file`, `export`), `actor` y `sessionId` en bitácora; operaciones destructivas exigen confirmación explícita (token/acción del usuario o política de sesión); rutas `allowDir` concedidas y revocables por sesión; límites de frecuencia/tamaño; sin abrir red por defecto (loopback/TLS solo opt-in explícito).
- **Compatibilidad:** el sobre de comandos/errores sigue el contrato actual (ampliado de forma aditiva); MCP/API/SDK/CLI usan las mismas herramientas y respuestas; clientes antiguos embebidos siguen funcionando sin daemon.

---

## 5. Criterios de aceptación futuros para el proyecto compartido (cuando se apruebe)

1. Dos clientes (GUI Qt + agente MCP) conectados al mismo proyecto: mutaciones concurrentes serializadas sin pérdida; ambos convergen al mismo estado y `revision`.
2. Un agente propone un `system.batch` con `expectedRevision`; si la GUI editó antes, se rechaza limpiamente (`STALE_REVISION`) y no altera nada; si se aprueba a tiempo, aparece como una única entrada de undo atribuida al agente y la GUI la deshace.
3. Notificaciones incrementales: la GUI y un agente suscrito reciben los mismos cambios en orden; reconexión con `seq` no duplica ni pierde cambios (o recibe snapshot consistente).
4. Cierre/caída de la GUI no afecta a la sesión del daemon ni a los agentes; cierre del daemon detiene el motor limpiamente (join del hilo RT) y no deja archivos temporales.
5. `daw mcp`, `daw serve`, CLI y SDK conservan compatibilidad y suites verdes; `core-only` sin Qt sigue compilando y testeando.
6. Pruebas de seguridad: acceso denegado a otro usuario del sistema, permisos insuficientes, rutas no concedidas, confirmación destructiva ausente, límites de carga.
7. Sin regresiones de audio: el hilo RT no toma locks nuevos ni ejecuta código de clientes; los medidores/telemetría son lecturas atómicas/publicaciones acotadas.

---

## 6. Estado tras la Fase 2B.1 (implementado y verificado)

La Fase 2B.1 materializa la primera pieza de la alternativa A sin migrar todav?a a los clientes existentes:

```mermaid
flowchart LR
    subgraph CORE["Proceso dawai-core (C++20, sin Qt)"]
        PIPE["NamedPipeServer (ACL usuario+SYSTEM, reject remote)<br/>frames 4B len + JSON UTF-8, max 8 MiB"]
        SM["SessionManager<br/>sesiones/tokens/perfiles"]
        PS["ProjectSession (hilo de control unico por sesion)<br/>cola 256 ? Dispatcher ? revision ? idempotencia ? journal ? grants"]
        EXT["Puente extensiones local autenticado<br/>(pipe + token unico, pump en hilo control)"]
        RT["WasapiEngine / hilo RT<br/>SnapshotChannel (adopcion en frontera de bloque)"]
        STORE["ProjectFileLease + FileStamp<br/>writeTextAtomic (.tmp/.bak/MoveFileEx)"]
        PIPE --> SM --> PS
        PS --> EXT
        PS --> RT
        PS --> STORE
    end

    subgraph CLIENT["Clientes actuales de 2B.1"]
        CLI["dawai-client / CoreClient C++"]
        A["Cliente A owner"]
        B["Cliente B editor/restricted"]
        RAW["tests raw protocolo/seguridad"]
    end

    CLI -- "hello + token daemon<br/>session.create/attach + request/events" --> PIPE
    A --> PIPE
    B --> PIPE
    RAW --> PIPE

    subgraph LEGACY["Modo standalone conservado (sin daemon)"]
        QTGUI["dawai-studio (Qt in-process)"]
        W32["daw-gui (Win32)"]
        SERVE["daw serve/mcp/script"]
        CLI2["daw render/info"]
    end
    QTGUI --> STORE
    W32 --> STORE
    SERVE --> STORE
    CLI2 --> STORE
```

**Hechos verificados en 2B.1:**

- `dawai-core.exe` y `dawai-client.exe` se compilan en core-only sin Qt; el daemon enlaza `dawlib` y no importa DLLs de Qt.
- Dos clientes reales (`CoreClient`/proceso cliente independiente en `tst_daemon`) comparten la misma sesi?n: A crea pista MIDI, B la observa y crea clip, A consulta, ambos a?aden notas y convergen; lotes v?lidos/inv?lidos, revisi?n obsoleta, `opId` idempotente, permisos restringidos, reconexi?n y persistencia de sesi?n est?n cubiertos.
- La sesi?n tiene un hilo de control ?nico; las conexiones solo encolan/responden; los jobs trabajan sobre copias; el puente de extensiones ya no ejecuta en el socket ni reentra el Dispatcher.
- Las rutas se canonicalizan y los grants se revocan; el cwd y el padre del proyecto ya no se conceden impl?citamente. Las GUIs Win32/Qt conceden el directorio elegido expl?citamente por el usuario.
- La persistencia usa lease cooperativo por ruta (sesiones daemon persistentes, standalone transitorio) y huella de contenido; dos sesiones sobre la misma ruta -> `PROJECT_LOCKED`; modificaci?n externa -> `EXTERNAL_MODIFICATION`; archivo existente desconocido -> `FILE_EXISTS`.
- El hilo RT adopta snapshots inmutables sin destruir renderers/plugins ni cerrar editores; la reclamaci?n ocurre en el hilo de control/GUI; `outputPeak` se corrigi? y se valid? con salida WASAPI real cuando hay dispositivo.
- **Pendiente para 2B.2:** `ChangeSet`/eventos incrementales push con resync, backpressure por suscriptor, `CommandTransport`/`IpcTransport` en Qt, fachadas MCP/API/CLI/SDK conectadas al daemon, reconexi?n de UI. **Pendiente para fases posteriores:** grafos v8 (2B.4-2B.8), aprobaciones/modos (2B.9), validaci?n final y plugins RT-safe (2B.10). El modo standalone y los 164 comandos/516 checks previos se conservan.


---

## 4B. Arquitectura conectada tras Fase 2B.2

```mermaid
flowchart LR
    subgraph QA["DAWAI Studio (Qt 6)"]
        QML2["QML shell / controladores / modelos incrementales"]
        DC["DispatcherClient"]
        CT["CommandTransport<br/>InProcessTransport | IpcTransport"]
        IW["IpcWorker (QThread)<br/>CoreClient + SessionEventStream"]
        QML2 --> DC --> CT --> IW
    end
    subgraph MCPP["daw.exe mcp --connect"]
        CM["ConnectedMcpServer (stdio JSON-RPC)<br/>sin Project/Dispatcher local"]
    end
    subgraph APIP["daw.exe serve --connect / CLI / SDK Python"]
        CLI2["CoreClient / SharedSessionClient<br/>SessionEventStream"]
    end
    subgraph D["dawai-core (C++20, sin Qt)"]
        S["Named pipe servidor (RPC)<br/>hello -> session.attach/create -> request"]
        E["Named pipe dedicado eventos<br/>events.subscribe pump"]
        H["Hilo de control por sesion<br/>Dispatcher/Project/WasapiEngine/ChangeSet diff/Journal"]
        S --> H
        E --> H
    end
    IW -- "RPC pipe" --> S
    IW -- "event pipe" --> E
    CM -- RPC --> D
    CLI2 -- RPC + event pipe --> D
```


---

## 4C. Live Agent Follow (Fase 2B.3, implementado en presentacion)

```mermaid
flowchart LR
    AG["Agente externo MCP / API / SDK / OpenCode"] -->|comandos| D["dawai-core: hilo de control unico<br/>Project/Dispatcher + revision + ChangeSet + journal"]
    D -->|ChangeSet / command / session| ST["SessionEventStream (named pipe eventos)"]
    D -->|session.clients| RPC["CoreClient RPC"]
    ST --> IW["IpcWorker (QThread)<br/>eventReceived / changeSetReceived / resync"]
    RPC --> IW
    IW -->|snapshotReceived/changeSetReceived| PC["ProjectController<br/>Track/Clip/MidiNoteModel"]
    PC -->|changeSetAppliedEvent / snapshotAppliedEvent (tras aplicar)| AC["AgentActivityController"]
    IW -->|eventReceived / resync / clients / history| AC
    AC --> CM["AgentClientModel"]
    AC --> AT["ActivityTimelineModel + Filter"]
    AC --> HL["HighlightListModel"]
    AC -->|SemanticNavigationRequest (ids, no coordenadas)| NAV["Navegacion semantica<br/>Arrangement/PianoRoll/DeviceRack/Mixer/Automation..."]
    NAV --> QML["QML validacion: FollowValidationSurface + Main<br/>(A1, Inter, Lucide; no UI final)"]
    CM --> QML
    AT --> QML
    HL --> QML
    WS["WorkspaceState (QSettings follow/*)"] <--> AC
```

Hechos clave:

- El ChangeSet se procesa en presentacion **solo despues** de aplicarse a los modelos (`changeSetAppliedEvent`); los eventos crudos `changeset` se ignoran para no duplicar trabajo.
- `simulate`, replay idempotente, error y conflicto se muestran con su resultado real en actividad y **nunca** generan highlights de modificacion falsos; un conflicto puede mostrar highlight `Conflict` sin tapar el proyecto.
- Los lotes (`batch`) son una transaccion de actividad; rafagas de actualizaciones de nota se fusionan en el ultimo grupo por ventana configurable (800 ms por defecto) y actualizan un highlight agregado sin animar por nota.
- Modos: Live Follow (navega en transiciones de dominio/seleccion), Overview (vista general sin conmutar editor/seleccion), Free Navigation (modelos si, contexto del usuario intacto). Pausa visual temporal por interaccion o manual persistente; **no existe boton/metodo de detener agente** (2B.9).
- La superficie QML de validacion no es UI final y no reutiliza datos DEMO de `PreviewController`.

---

## 4D. Modular Graph Engine `dawgraph` (Fase 2B.4; base integrada en 2B.5 para Routing, ver 4E)

```mermaid
flowchart LR
    GD["GraphDocument (modelo editable)<br/>schemaVersion=1 independiente de v7"] --> VAL["GraphValidation"]
    REG["NodeRegistry (23 tipos nativos)<br/>descriptores JSON versionados"] --> VAL
    VAL --> CMP["GraphCompiler<br/>subgrafos, topo, PDC, buffers, eventos"]
    CMP --> CG["CompiledGraph inmutable"]
    CG --> GPM["GraphPublicationManager (control)<br/>prepare fuera de RT"]
    SC["SnapshotChannel&lt;PublishedGraph&gt; SPSC"] --> GRP["GraphRenderPort (callback RT simulado)<br/>poll + processBlock"]
    GPM --> SC
    GD <--> SER["GraphSerialization / presets / ficheros estrictos"]
    GD --> API["GraphApi: validate/describe/compile/inspect/contracts<br/>(solo lectura real; mutantes NO expuestas)"]
    AG["Agentes externos / futuro MCP-API 2B.8"] -. "contratos preparados, no registrados" .-> API
```

- **Estado historico en 2B.4 (superado para routing en 2B.5):** entonces `dawai-core`, `Project` v7, `Dispatcher`, `WasapiEngine`/`BlockRenderer`, el render offline y los clientes MCP/API/SDK/CLI/Qt no usaban `dawgraph` como fuente de verdad y no habia comandos `graph.*`/`routing.*`. En 2B.5 `dawgraph` compila el RoutingGraph del proyecto (`routing.*`, 27 tipos nativos) mediante `compileRoutingPlan` y `BlockRenderer` lo ejecuta; ver seccion 4E. Las herramientas genericas `graph.*` mutantes siguen sin exponerse y el modo standalone/headless se conserva.
- **Base real reutilizable:** C++20 sin Qt (`dawgraph` enlaza `dawjson` y `dawdsp`, no `dawlib`), 23 nodos nativos con DSP real, validación con errores estructurados, compilación con subgrafos/PDC/plan de buffers, runtime RT-safe sin allocations medidas, serialización/presets independientes y publicación sobre `SnapshotChannel`.
- **Contratos futuros:** el grafo autoritativo en `Project` v8, la integración en el motor/daemon, los editores Routing/FX/Sound Grid y la exposición MCP/API/CLI/SDK corresponden a 2B.5–2B.8; las especificaciones futuras de Musical/Vocal Intelligence y Native Plugin Suite están en documentos separados y no implementadas.
- **Evidencia:** `phase2b4/` (grafo demo, WAV, `analysis/report.json`, benchmarks, instrumentación RT, contratos, diagramas) y `PHASE_2B4_REPORT.md`.

## 4E. Routing Graph autoritativo y Routing Grid (Fase 2B.5)

```mermaid
flowchart LR
    QML["RoutingGridSurface.qml + GraphCanvas.qml"]
    RC["RoutingController + GraphCanvasItem (Scene Graph)"]
    DC["DispatcherClient -> ControlWorker/IpcTransport"]
    DISP["Dispatcher: 16 routing.* + mixer.* + validacion invariante + undo/rev"]
    PR["Project v8: routing autoritativo<br/>proyecciones legacy derivadas"]
    PLAN["compileRoutingPlan -> GraphDocument Routing (dawgraph 27 tipos)"]
    BR["BlockRenderer: ejecucion topologica, PDC, sidechain, niveles reales"]
    WS["WasapiEngine: hot SPSC 1024/5 ms o crossfade 10 ms + retirada diferida"]
    CS["ChangeSet routing_node/routing_connection + snapshot"]
    MCP["daw.exe mcp --connect / serve --connect / SDK / CLI"]
    QML --> RC --> DC --> DISP
    DISP --> PR --> PLAN --> BR
    DISP --> WS --> BR
    BR -->|niveles reales atomicos| WS
    DISP --> CS --> RC
    MCP --> DISP
    LABEL["Eliminado: ruta legacy como fuente<br/>Project.routing = unica fuente"] --- DISP
```

- **Sin segundo grafo ni segundo motor:** Mixer, Routing Grid, MCP, API JSONL, CLI, SDK, snapshot y render offline convergen sobre `Project.routing` y el mismo `BlockRenderer`. `routing.update_node_metadata` (solo visual) no publica DSP; `diffHotRoutingParams` aplica ganancias/pan/mute/solo/master/modo sin recompilar; la topologia se prepara fuera de RT y entra con crossfade de 10 ms.
- **Proyecciones legacy:** `tracks[].sends` y `effects.params.sidechainTrackId` se derivan en memoria para comandos/clientes historicos; v8 no las persiste duplicadas y rechaza un archivo con ambas fuentes.
- **Errores estructurados:** `Error.details` viaja por CoreClient, daemon, MCP, IpcTransport, ControlWorker y `src/main.cpp` (p. ej. `ROUTING_CYCLE_DETECTED` con `cyclePath`, `projectChanged:false`).
- **Snapshot:** los metadatos canonicos (incluido `routing`) se envian en la primera pagina (`offset==0`) para preservar la paginacion historica y el presupuesto de bytes de `tst_sync`.
- **Evidencia de comunicacion real:** demo con `dawai-core` + `dawai-studio` (OpenGL) + `daw.exe mcp --connect` + SDK Python; 99 checks, capturas reales, estados convergentes, resync/reconnect; ver `phase2b5/demo_routing.json`.

---

## Actualizacion Fase 2B.6 (2026-12-19)

Catalogo actualizado a 206 comandos (180 + 26 `fxgrid.*`). Cambios FX Grid viajan como ChangeSets topic `fxgrid` (con `instanceId`, `fxgridId`, entidad y data) y la telemetria `fxgrid.get_levels/get_latency/inspect` se consulta fuera de ChangeSets.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
