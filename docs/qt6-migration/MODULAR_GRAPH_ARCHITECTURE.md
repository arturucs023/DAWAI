# MODULAR_GRAPH_ARCHITECTURE — Motor modular `dawgraph` (Fase 2B.4)

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Fecha:** 2026-12-18
- **Rama:** `feature/qt6-migration`
- **Estado:** **Fase 2B.4 ejecutada, pendiente de aprobación explícita.** Entrega la librería C++20 `dawgraph` y la base mínima `dawdsp`, independientes de Qt, QML, LLM y dispositivos de audio concretos. **No** implementa 2B.5 Routing Grid, 2B.6 FX Grid, 2B.7 Sound Grid, 2B.8 MCP/API modular, 2B.9 control humano/agente, 2B.10 validación global ni Fase 3.
- **Formato de proyecto:** **v7 sin cambios**. Los documentos de grafo usan un esquema JSON independiente (`schemaVersion: 1`); no se guardan de forma oculta en `.daw.json` ni se introduce v8.
- **Documentos relacionados:** `PHASE_2B4_REPORT.md`, `LEARNING_GUIDE_PHASE_2B4.md`, `MODULAR_DSP_ARCHITECTURE.md`, `GRAPH_NODE_DESCRIPTOR_SPECIFICATION.md`, `GRAPH_SERIALIZATION_SPECIFICATION.md`, `GRAPH_RUNTIME_AND_LATENCY.md`, `MUSICAL_INTELLIGENCE_ARCHITECTURE.md`, `VOCAL_PRODUCTION_ARCHITECTURE.md`, `VOCAL_INTELLIGENCE_ARCHITECTURE.md`, `NATIVE_PLUGIN_SUITE_FUTURE.md`.

---

## 1. Resumen y límites de alcance

`dawgraph` es una infraestructura de computación musical/audio modular reutilizable. Separa de forma estricta:

1. **Modelo editable** (`GraphDocument`): nodos, puertos, conexiones, parámetros, automatización, subgrafos, recursos, metadatos y configuración de procesamiento.
2. **Plan compilado inmutable** (`CompiledGraph`): nodos expandidos en orden topológico determinista, bindings de entrada, plan de buffers/slots, eventos, retardos de feedback, líneas de compensación de latencia, automatización resuelta y diagnóstico de memoria.
3. **Estado mutable del runtime** (`GraphRuntime`): buffers preasignados, líneas de retardo, estado DSP, parámetros base/suavizados, cola SPSC de cambios, métricas de analizadores y telemetría.
4. **Metadatos visuales** (`NodeInstance::metadata`, `Connection::metadata`, `GraphDocument::metadata`): posición/color/notas; no se pasan al plan compilado ni cambian el resultado acústico ni el fingerprint.

Implementado en 2B.4:

- Librería `dawgraph` sin Qt (`GraphTypes`, `NodeRegistry`, validación, compilador, runtime, serialización, presets, subgrafos, publicación y API de introspección).
- Librería `dawdsp` mínima (primitivas DSP preasignadas y medidor de bloque).
- 23 tipos de nodo nativos reales con runtime C++ (sección 6).
- Tipos de puerto/señal, parámetros universales, normalización, unidades, suavizado, automatización y modulación.
- Publicación de planes en caliente reutilizando `daw::audio::SnapshotChannel` (handoff SPSC lock-free) con retirada/reclamación diferida fuera del hilo RT.
- Serialización JSON versionada, carga estricta, ficheros, presets y contratos de herramientas para agentes (solo lectura expuestas; mutantes preparadas y **no** registradas).
- Demo headless reproducible, benchmarks, instrumentación RT, WAV y análisis real en `docs/qt6-migration/phase2b4/`.

No implementado (explícitamente fuera de alcance):

- Persistencia de grafos dentro de `Project` v8, migración v7→v8 y comandos `graph.*` mutantes en el `Dispatcher`/MCP/API (2B.5–2B.8).
- Routing/FX/Sound Grid y editores visuales (2B.5–2B.7 / Fase 3).
- Migración de los 18 efectos internos/instrumentos a `dawdsp` (2B.6/2B.7/Fase 10).
- Plugins VST3/CLAP como nodos de grafo, polifonía/voice manager, sampler, anti-aliasing PolyBLEP, sidechain general.
- Feedback sample-accurate o de modulación; en 2B.4 solo existe feedback de audio con retardo de un bloque.
- Crossfade/rampa de transición entre planes publicados y transferencia automática de estado DSP entre planes.
- Musical Intelligence Engine, Vocal Tune, suite vocal, Native Plugin Suite completa, herramientas `analysis.*`/`graph.analyze` registradas.

---

## 2. Auditoría del estado real y reutilización

Antes de implementar se revisaron `BlockRenderer`, `WasapiEngine`, `SnapshotChannel`, `EffectChain`, instrumentos/efectos nativos, automatización, PDC, hosts VST3/CLAP, analizadores, `Dispatcher`, `ProjectSession`, formato v7, undo/redo y render offline.

| Componente existente | Decisión 2B.4 | Detalle |
|---|---|---|
| `SnapshotChannel<T>` (`src/audio/SnapshotChannel.hpp`) | **Reutilizado** | `dawgraph` lo incluye (header-only, sin enlazar `dawlib`) para la publicación SPSC de `PublishedGraph`. No se duplica el canal. |
| `Project`/formato v7 | **Preservado intacto** | `kFormatVersion = 7`; no se añaden claves al proyecto; los grafos viven en documentos/presets independientes. |
| `Dispatcher`, 164 comandos, sesiones, permisos, revisiones | **Preservados intactos** | No se registran comandos nuevos en 2B.4; las herramientas mutantes de grafo quedan como contrato futuro. |
| `BlockRenderer`/`WasapiEngine` | **No modificados** | El runtime de grafos se valida con callback simulado; la integración con WASAPI/mezclador legacy corresponde a 2B.5+. |
| `EffectChain` y 18 efectos internos | **No migrados** | Se documenta como deuda para 2B.6/Fase 10; 2B.4 implementa solo las primitivas necesarias (`dawdsp`). |
| Instrumentos nativos / polifonía legacy | **No reutilizados como nodos** | Sound Grid/voice manager queda para 2B.7. |
| Automatización legacy (`AutomationLane` por ticks, evaluación por bloque) | **Referencia de diseño, no compartida** | `dawgraph` tiene su propia automatización en ms convertida a muestras al `prepare`, con evaluación por muestra en parámetros consumidos por muestra. |
| PDC legacy (`Pdc.cpp`, un nivel pista/envío/bus) | **No modificado** | El compilador de grafos implementa PDC propio por arista para DAG; no se duplica la compensación legacy dentro del mismo proyecto. |
| `Analysis`/`Loudness`/`Wav` | **Reutilizados en la demo/evidencia** | El demo enlaza `dawlib` solo para exportar/analizar WAV real; `dawgraph` no depende de `dawlib`. |
| VST3/CLAP | **No integrados como nodos** | Contratos futuros; 2B.4 no afirma aislamiento ni compatibilidad de plugins comerciales. |
| `daw::json` | **Extraído a `dawjson`** | `Json.cpp` pasa a librería estática `dawjson`; `dawlib` y `dawgraph` la enlazan. Sin cambio funcional ni dependencia Qt. |

Diferencias respecto al plan 2B.0:

- El plan proponía nombres como `GraphGraph.cpp/GraphCommands.cpp`; la implementación usa archivos más cohesionados (`GraphTypes`, `NodeRegistry`, `BuiltinNodes`, `GraphValidation`, `GraphCompiler`, `GraphRuntime`, `GraphSerialization`, `GraphPublication`, `GraphApi`).
- No se usa un algoritmo SCC/paralelismo de capas en el runtime: se aplica orden topológico determinista secuencial y análisis de ciclos mediante Kahn + validación de aristas `feedback` explícitas. El feedback soportado es **retardo de un bloque**, no sample-accurate.
- No se ha añadido `GraphCommands.cpp` al Dispatcher para no alterar el contrato de 164 comandos ni publicar mutantes sin grafo autoritativo de proyecto.
- Las herramientas de lectura (`list_types`, `describe_type`, `describe`, `validate`, `compile`, `inspect`) funcionan en la librería/API C++; no se registran como herramientas MCP/API/CLI nuevas en 2B.4.

---

## 3. Arquitectura de componentes

```mermaid
flowchart TB
    subgraph MODEL["Modelo editable (datos puros)"]
        GD["GraphDocument<br/>graphId, schemaVersion, domain, processing<br/>nodes, connections, automation, subgraphs, resources, metadata"]
    end
    subgraph REG["Node Registry"]
        ND["NodeDescriptor + PortDescriptor + ParamDescriptor<br/>JSON versionado consultable"]
        RTYPES["23 tipos nativos con runtime real"]
        ND --> RTYPES
    end
    subgraph COMP["Validación + Compilación (fuera de RT)"]
        VAL["validateGraphDocument<br/>estructura, puertos, params, cycles/feedback, limits, resources"]
        EXP["Expansión de subgrafos<br/>namespacing + overrides de params expuestos"]
        VAL2["Validación del grafo expandido"]
        TOPO["Orden topológico determinista<br/>aristas feedback eliminadas del DAG"]
        PLAN["Buffer Planner (liveness + 64B)<br/>Latency/PDC Planner<br/>Event/Feedback Planner"]
        VAL --> EXP --> VAL2 --> TOPO --> PLAN
    end
    subgraph COMPILED["Plan compilado inmutable"]
        CG["CompiledGraph<br/>nodos topo, bindings, slots, delays, automation, diagnostics"]
    end
    subgraph RUNTIME["Runtime mutable (callback RT)"]
        GR["GraphRuntime<br/>prepare()/process()/reset()<br/>buffers preasignados, SPSC params, eventos, analyzer, telemetry"]
        NODES["NodeRuntime nativos<br/>Gain, Delay, Mixer, LFO, Events..."]
        GR --> NODES
    end
    subgraph PUB["Publicación en caliente"]
        PM["GraphPublicationManager (control)<br/>prepare PublishedGraph + publish"]
        SC["daw::audio::SnapshotChannel&lt;PublishedGraph&gt;<br/>SPSC lock-free"]
        RP["GraphRenderPort (RT)<br/>poll() frontera de bloque + processBlock()"]
        PM --> SC --> RP
    end
    subgraph IO["Serialización / API"]
        SER["GraphSerialization<br/>JSON estricto, ficheros, presets, migración v1"]
        API["GraphApi<br/>validate/describe/compile/inspect/contracts"]
    end
    GD --> VAL
    REG --> VAL
    GD --> SER
    GD --> API
    PLAN --> CG --> GR
    GR --> PM
    RTYPES --> NODES
```

### 3.1 Archivos y responsabilidades

| Archivo | Responsabilidad |
|---|---|
| `src/graph/GraphTypes.hpp/.cpp` | Enums, `ParamValue`, `NodeInstance`, `Connection`, `AutomationLane`, `SubgraphDefinition`, `GraphDocument`, `GraphError`, helpers de IDs/metadatos y edición pura del modelo. |
| `src/graph/NodeRegistry.hpp/.cpp` | Tipos de señal/puerto, `ParamDescriptor`, normalización/validación de parámetros, `NodeDescriptor`, `NodeRegistry` (catálogo JSON paginado, registro C++). |
| `src/graph/BuiltinNodes.hpp/.cpp` | 23 descriptores nativos y sus implementaciones `NodeRuntime`; estimación de memoria de estado. |
| `src/graph/GraphValidation.hpp/.cpp` | Validación estricta del documento, resolución de descriptores de subgrafos, recursión/profundidad, errores estructurados. |
| `src/graph/GraphCompiler.hpp/.cpp` | Expansión, validación expandida, orden topológico, PDC, plan de buffers/eventos/feedback, fingerprint acústico y diagnóstico JSON. |
| `src/graph/GraphRuntime.hpp/.cpp` | `prepare/process/reset`, contexto de nodo, cola SPSC de parámetros, automatización/suavizado, eventos, telemetría, métricas Peak/RMS. |
| `src/graph/GraphSerialization.hpp/.cpp` | Serialización/parseo estricto, carga con validación, ficheros con límite de bytes, presets, migración v1. |
| `src/graph/GraphPublication.hpp/.cpp` | `PublishedGraph`, `GraphRenderPort`, `GraphPublicationManager`; propiedad y reclamación diferida. |
| `src/graph/GraphApi.hpp/.cpp` | JSON de validación/descripción/compilación/inspección, contrato de herramientas, hash acústico del modelo. |
| `src/graph/NodeRuntimeInternal.hpp` | Interfaz interna nodo↔runtime (no API estable, no serializada). |
| `src/dsp/DspPrimitives.hpp/.cpp` | `dbToLinear`, `sanitizeSample`, `DelayLine`, `SineOscillator`, `SmoothedValue`, `measureBlock`. |
| `src/graph/GraphDemoMain.cpp` | Binario `dawgraph-demo` de demo/benchmarks/evidencia. |
| `tests/tst_graph.cpp` | Suite headless de 309 checks con detector global de asignaciones por hilo. |

---

## 4. Modelo de grafo

### 4.1 Identidad y separación de estados

- `graphId`, `nodeId`, `portId`, `edgeId`, `paramId`, `laneId` y `subgraphId` son **identificadores estables** (strings validados, sin índices de array como identidad persistente).
- Los IDs locales cumplen `[A-Za-z_][A-Za-z0-9_.-]{0,79}`. El separador `/` se reserva para el namespacing de expansión de subgrafos (`instancia/nodoInterno`); el validador del grafo expandido acepta IDs namespaced solo en esa fase interna.
- `GraphDocument` es editable y no tiene estado global ni referencias a `Dispatcher`/`Project`.
- `CompiledGraph` se construye una vez y no referencia objetos mutables del documento ni del proyecto. El orden de `nodes` es el orden de proceso topológico.
- `GraphRuntime` es el único dueño del estado mutable DSP; su `prepare()` asigna todo fuera de RT.
- La posición visual (o cualquier `metadata`) queda fuera del plan y del hash acústico. `graphAcousticModelHash()` permite a un host comparar antes/después de mover nodos y no recompilar si no cambió nada acústico; `CompileResult` también expone `acousticFingerprint` sobre el plan.

### 4.2 Dominios y configuración

- `GraphDomain`: `generic`, `routing`, `fx`, `sound`. En 2B.4 es una etiqueta de dominio/contexto; **no** activa ningún editor ni grafo de proyecto.
- `ProcessingConfig`: `pdcEnabled` (bool), `maxBlockFrames` (1..8192), `maxEventsPerBlock` (1..65536). En compilación, `CompileOptions.maxBlockFrames/maxEventsPerBlock > 0` imponen el límite de ejecución; si son 0 se usan los del documento.
- `AutomationLane` usa tiempo en milisegundos (`timeMs`) y valor físico real, independiente de tempo/PPQ; el runtime convierte a posición de muestra con el `sampleRate` de `prepare`. Curvas `linear` (interpolación lineal en valor real) o `step` (mantiene el valor hasta el siguiente punto).
- `resources` es una lista declarativa (`resourceId`, `kind`, `uri`, `authorized`). En 2B.4 ningún nodo nativo carga recursos; cualquier recurso debe estar autorizado explícitamente en `ValidationOptions.authorizedResourceIds` o la validación devuelve `GRAPH_RESOURCE_NOT_AUTHORIZED`. No se ejecuta código ni se cargan plugins/librerías desde JSON.
- `NodeInstance::state` es un objeto JSON opaco opcional que se conserva en el round-trip; los nodos nativos 2B.4 no lo usan para ocultar estado DSP transitorio (que no se serializa).

### 4.3 Subgrafos reutilizables

`SubgraphDefinition` contiene:

- `subgraphId`, `subgraphVersion`, `name`, `description`, `metadata`.
- `graph` interno (`nodes`, `connections`, `automation`).
- `publicInputs` / `publicOutputs`: mapean un `portId` público a `innerNodeId` + `innerPortId` de un puerto interno (la dirección debe coincidir; el tipo/canales se derivan del descriptor interno).
- `exposedParameters`: mapean `paramId` público a `innerNodeId` + `innerParameterId` (el descriptor del parámetro se hereda del interno).

Una instancia es un `NodeInstance` con `typeId = "subgraph:<subgraphId>"` y `typeVersion = subgraphVersion`; sus `parameters` sobrescriben parámetros expuestos. El compilador:

1. Resuelve el descriptor sintético del subgrafo para validar puertos/parámetros externos.
2. Expande recursivamente con prefijo `instanciaId/`.
3. Aplica overrides de parámetros a través de cadenas de parámetros expuestos anidados.
4. Resuelve conexiones externas a través de fronteras de subgrafos (incluidas instancias anidadas).
5. Resuelve automatización sobre parámetros expuestos al nodo interno final.
6. Valida el grafo plano resultante (detecta, por ejemplo, doble excitación de una entrada interna desde dentro y desde fuera del subgrafo).

Límites: `maxSubgraphs=64`, `maxSubgraphDepth=8`, `maxExpandedNodes=4096`. La recursión (`A→B→A`) devuelve `GRAPH_SUBGRAPH_RECURSION`; exceder profundidad `GRAPH_SUBGRAPH_DEPTH_EXCEEDED`; interfaces corruptas `GRAPH_SUBGRAPH_INTERFACE_INVALID`.

---

## 5. Pipeline de validación y compilación

### 5.1 Validación (`validateGraphDocument`)

Se ejecuta antes de compilar o publicar y devuelve `ValidationResult { valid, errors, warnings }` con `GraphError { code, message, severity, graphId, nodeId, edgeId, portId, paramId, details }`.

Comprueba, entre otros:

- `schemaVersion` soportado (`GRAPH_UNSUPPORTED_SCHEMA`).
- Límites de nodos, conexiones, subgrafos, parámetros, puertos, metadata, recursos y tamaño de nodos expandidos.
- IDs inválidos/duplicados, tipos desconocidos, versiones no soportadas, descriptores sin runtime.
- Puertos inexistentes, dirección inválida, incompatibilidad de tipo/canales, conexiones duplicadas, múltiples conexiones en entradas no `multiConnection`, auto-conexiones.
- Parámetros desconocidos, tipo incorrecto, NaN/Inf, fuera de rango, enum inválido; bypass no soportado.
- Ciclos algebraicos (`GRAPH_CYCLE_NOT_ALLOWED`), aristas de feedback fuera de ciclo, feedback no-audio no soportado, `feedbackGain` fuera de `[-1,1]`.
- Automatización sobre parámetros no automatizables, curvas inválidas, tiempos no crecientes/negativos, valores fuera de rango, targets duplicados o vacíos.
- Recursos no autorizados.
- Estimación de memoria de estado de nodos nativos frente a `maxMemoryBytes`.
- Cancelación cooperativa mediante `cancelRequested` (`GRAPH_COMPILE_CANCELLED`).

Una validación fallida no produce plan ni sustituye el plan activo.

### 5.2 Compilación (`compileGraph`)

1. Valida el documento original con las opciones efectivas de ejecución.
2. Expande subgrafos y aplica overrides.
3. Valida el grafo plano expandido (tipos/puertos/parámetros/ciclos/fronteras).
4. Ordena topológicamente el DAG resultante de eliminar aristas `feedback`; desempate lexicográfico por `nodeId` para determinismo independiente del orden de edición.
5. Construye nodos compilados: todos los parámetros (defaults + explícitos), puertos de entrada/salida, bindings de entrada (fuentes ordenadas por orden de conexión), latencia efectiva (0 si bypass la elimina según política).
6. Planifica feedback (doble buffer por arista) y eventos (buffer por puerto de salida de evento).
7. Calcula PDC en DAG y líneas de compensación por arista; `outputLatencySamples`.
8. Planifica buffers float reutilizando slots por liveness; asigna alineación de 64 bytes.
9. Estima memoria exacta del plan (slots + eventos + feedback + compensación + estado de nodos); rechaza con `GRAPH_MEMORY_LIMIT_EXCEEDED` si excede.
10. Compila automatización resuelta a índices de nodo/parámetro.
11. Calcula `acousticFingerprint` FNV-1a del contenido acústico (excluye metadata y nombres).

Diagnóstico disponible con `compiledGraphDiagnosticsToJson()` / `graph.inspect`: nodos en orden, puertos/slots, conexiones, retardos de compensación, buffers de evento, feedback, automatización, memoria, reutilización y fingerprint.

### 5.3 Errores estructurados principales

| Código | Significado |
|---|---|
| `GRAPH_PARSE_ERROR`, `GRAPH_UNKNOWN_FIELD` | JSON mal formado o campo no permitido. |
| `GRAPH_UNSUPPORTED_SCHEMA` | `schemaVersion` desconocido/ausente. |
| `GRAPH_INVALID_ID`, `GRAPH_DUPLICATE_ID`, `GRAPH_LIMIT_*` | Identidad/duplicados/límites. |
| `GRAPH_UNKNOWN_NODE_TYPE`, `GRAPH_UNSUPPORTED_NODE_VERSION`, `GRAPH_RUNTIME_TYPE_UNSUPPORTED` | Tipo/versión/runtime. |
| `GRAPH_UNKNOWN_PARAMETER`, `GRAPH_INVALID_PARAMETER_TYPE`, `GRAPH_NON_FINITE_PARAMETER`, `GRAPH_PARAMETER_OUT_OF_RANGE`, `GRAPH_INVALID_ENUM_VALUE`, `GRAPH_PARAM_REQUIRES_RECOMPILE` | Parámetros. |
| `GRAPH_PORT_NOT_FOUND`, `GRAPH_INVALID_PORT_DIRECTION`, `GRAPH_INCOMPATIBLE_PORTS`, `GRAPH_DUPLICATE_CONNECTION`, `GRAPH_INPUT_MULTIPLE_CONNECTIONS` | Conexiones/puertos. |
| `GRAPH_CYCLE_NOT_ALLOWED`, `GRAPH_FEEDBACK_EDGE_NOT_IN_CYCLE`, `GRAPH_FEEDBACK_GAIN_OUT_OF_RANGE`, `GRAPH_UNSUPPORTED_FEEDBACK` | Ciclos/feedback. |
| `GRAPH_SUBGRAPH_NOT_FOUND`, `GRAPH_SUBGRAPH_UNSUPPORTED_VERSION`, `GRAPH_SUBGRAPH_INTERFACE_INVALID`, `GRAPH_SUBGRAPH_RECURSION`, `GRAPH_SUBGRAPH_DEPTH_EXCEEDED` | Subgrafos. |
| `GRAPH_MEMORY_LIMIT_EXCEEDED`, `GRAPH_LATENCY_LIMIT_EXCEEDED`, `GRAPH_CHANNEL_LIMIT_EXCEEDED` | Recursos del plan. |
| `GRAPH_RESOURCE_NOT_AUTHORIZED` | Recurso no autorizado/inexistente. |
| `GRAPH_PARAMETER_QUEUE_FULL` | Cola SPSC de parámetros llena. |
| `GRAPH_COMPILE_CANCELLED` | Cancelación cooperativa. |
| `GRAPH_IO_ERROR`, `GRAPH_FILE_TOO_LARGE` | Ficheros. |

---

## 6. Tipos de nodo nativos (23)

Todos tienen descriptor JSON y runtime C++ real; no hay descriptores decorativos sin implementación. Detalle de puertos/parámetros en `GRAPH_NODE_DESCRIPTOR_SPECIFICATION.md`.

| Categoría | Tipos |
|---|---|
| I/O | `io.audio_input` (estéreo), `io.audio_input_mono`, `io.audio_output` |
| Fuentes | `signal.sine`, `signal.constant` |
| DSP | `dsp.gain`, `dsp.gain_mono`, `dsp.mixer`, `dsp.mixer_mono`, `dsp.splitter`, `dsp.splitter_mono`, `dsp.delay`, `dsp.lookahead_gain` |
| Análisis | `analysis.passthrough` |
| Control/modulación | `control.source`, `control.lfo` |
| Adaptadores explícitos | `adapter.mono_to_stereo`, `adapter.stereo_to_mono`, `adapter.control_to_modulation` |
| Eventos | `event.midi_source`, `event.musical_source`, `event.midi_sink`, `event.musical_sink` |

No existen conversiones implícitas de tipo/canales: `AudioStereo→AudioMono`, `Control→Modulation`, etc. requieren un nodo adaptador explícito; cualquier otro par incompatible se rechaza. `AudioMulti` está representado en el modelo de tipos/puertos con `channels` explícito y validación de coincidencia; ningún nodo nativo 2B.4 lo usa todavía.

---

## 7. Runtime, publicación y estado

- `prepare()` preasigna buffers, líneas de retardo, estado de nodos, cola SPSC de parámetros y métricas de analizadores. `process()` no asigna, no libera, no usa mutex, no construye strings, no hace IO/JSON/IPC ni llama a `prepare`.
- La cola de parámetros es un anillo SPSC preasignado de 256 entradas; los cambios se aplican en la frontera del siguiente bloque. Los parámetros `requiresRecompile` o enum se rechazan para cambio en caliente.
- `reset()` reinicia estado DSP, delays, feedback, eventos, parámetros base al valor inicial, cola, métricas de analizadores y telemetría.
- Publicación: `GraphPublicationManager` (control) prepara `PublishedGraph` fuera de RT, lo ofrece por `SnapshotChannel` y espera adopción; `GraphRenderPort` (simulado/RT) hace `poll()` en frontera de bloque y procesa el activo. El plan retirado se devuelve al llamador (control) para destruirlo; nunca se destruye en RT. Una oferta que vence por timeout se retira y el llamador conserva ownership. Tras `exit()` del consumidor, `reclaimAfterConsumerExit()` entrega los handles pendientes para liberarlos fuera de RT.
- **Política de conservación de estado (2B.4):** cada nuevo plan se prepara desde cero; no se transfiere automáticamente estado DSP (fases, colas de delay, feedback, métricas). La identidad estable (`expanded nodeId` + `typeId` + `typeVersion`) queda registrada para futuras políticas opt-in; los parámetros se recompilan desde el modelo. No se implementa crossfade de transición ni se afirma que el cambio sea inaudible; puede producirse discontinuidad en la frontera de bloque. Detalle en `GRAPH_RUNTIME_AND_LATENCY.md`.

---

## 8. Contratos para agentes y fases futuras

`GraphApi` implementa realmente las operaciones de lectura sobre la librería:

- `graph.list_types` con paginación `offset`/`limit` (`NodeRegistry::listJson`).
- `graph.describe_type` con descriptor versionado y capacidades reales.
- `graph.describe`, `graph.validate`, `graph.compile`, `graph.inspect` con JSON estructurado.

`graphToolContractsJson()` expone los contratos de herramientas con JSON Schema de entrada, permisos propuestos, unidades, errores y estado: las de lectura figuran como `available_library`; las mutantes (`graph.create`, `add_node`, `remove_node`, `connect`, `disconnect`, `set_parameter`, `expose_parameter`, etc.) figuran como `prepared_future`, `exposed: false`, bloqueadas hasta 2B.5+ (grafo autoritativo en `Project`) y 2B.8 (exposición MCP/API/CLI/SDK). No se han registrado herramientas ficticias ni comandos mutantes en el `Dispatcher`. El contrato transaccional futuro (`expectedRevision`, `opId`, ChangeSet, permisos de servidor) está descrito en el JSON y en `PHASE_2B4_REPORT.md`.

Contratos semánticos preparados para Live Follow/futuras operaciones (sin emitir actividad ficticia en 2B.4): toda operación futura deberá poder identificar `graphId`, `nodeId`, `portId`, `edgeId`, `paramId`, `subgraphId` y `laneId` estables, además de `expectedRevision`/`opId`/ChangeSet cuando aplique. Quedan cubiertas por diseño las operaciones de creación/eliminación de nodos, conexión/desconexión de puertos, modificación de parámetros, carga/aplicación de presets, agrupación/desagrupación lógica de nodos (`group`/`ungroup` como metadatos o subgrafo) y creación/modificación de subgrafos (`expose_parameter`, `publicInputs/publicOutputs`, versión). Su exposición real y sus eventos/actividad corresponden a 2B.5–2B.9; en 2B.4 no hay editores activos ni herramientas mutantes registradas.

---

## 9. Límites y líneas futuras (no autorizadas por 2B.4)

1. Integración autoritativa en `Project` v8 y migración v7→v8: 2B.5.
2. Extracción/migración de efectos e instrumentos a `dawdsp` y FX/Sound Grid: 2B.6/2B.7.
3. Exposición MCP/API/CLI/SDK y autorización de presets/grafo: 2B.8.
4. Control humano/agente, aprobaciones, undo atribuido: 2B.9.
5. Validación global/cierre: 2B.10; Fase 3 no autorizada.
6. Musical Intelligence / Vocal Production / Vocal Intelligence / Native Plugin Suite: solo especificación preliminar en esta fase.

---

## Actualizacion Fase 2B.6 (2026-12-19)

El catalogo real de nodos FX (80 tipos con runtime) se registra en `NodeRegistry`; `GraphCompiler` reconoce `fx.audio_output` y latencias declaradas; `GraphRuntime` anade sidechain externo y telemetria stereo/GR/waveform para nodos `fx.*`.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
