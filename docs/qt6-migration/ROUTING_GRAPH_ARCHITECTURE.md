# Arquitectura del Routing Graph (Fase 2B.5)

- **Modelo:** `src/core/RoutingGraphModel.hpp`, `src/core/RoutingGraph.hpp/.cpp`
- **Plan/compilación:** `src/audio/RoutingPlan.hpp/.cpp`
- **Nodos de dominio en `dawgraph`:** `src/graph/RoutingNodes.cpp`, `BuiltinNodes.cpp`, `NodeRegistry.cpp`, `GraphCompiler.cpp`, `GraphValidation.cpp`
- **Integración en `Project`:** `src/core/Project.hpp/.cpp`
- **Comandos:** `src/core/Commands.cpp` (`handleRouting`)
- **Runtime:** `src/audio/Render.cpp`, `src/audio/Wasapi.cpp`

## 1. Fuente única de verdad

`Project.routing` es el único estado editable autoritativo del enrutamiento. En memoria:

```text
Project
├── tracks[]  (TrackKind: Midi | Audio | Bus; los Return usan TrackKind::Bus + nodo RoutingNodeKind::Return)
│   ├── sends[]              <- PROYECCIÓN derivada (no persistida en v8)
│   ├── effects[]            <- params.sidechainTrackId es PROYECCIÓN derivada (no persistida en v8)
│   └── midiClips/audioClips/instrument
├── automationLanes[]        <- automatización gainDb/pan/sendDb/fxParam/masterGainDb
├── masterGainDb, pdcEnabled, sampleRate, tempoBpm...
└── routing: RoutingGraph    <- ÚNICA FUENTE de topología/enrutamiento
    ├── schemaVersion = 1, graphId = "project.routing"
    ├── nodes[]: RoutingNode { id, kind: Track|Bus|Return|Master, trackId, metadata }
    └── connections[]: RoutingConnection { id, sourceNodeId, targetNodeId, kind: Direct|Send|Sidechain,
                                           gainDb, enabled, sendMode, targetEffectId, metadata }
```

- **Mixer, Routing Grid, MCP, API, CLI, SDK y render** convergen desde el `Dispatcher` y sus ChangeSets/revisiones; no existe un segundo grafo ni lógica musical en QML.
- Las proyecciones legacy se recalculan determinísticamente con `syncLegacyProjectionsFromRouting(Project&)` tras cada mutación y tras cargar v8. `Track.sends` solo contiene conexiones `send` activas hacia pistas `bus`; `sidechainTrackId` solo se escribe en compresores destino de conexiones `sidechain` activas.
- Los comandos históricos (`mixer.create_send/update_send/delete_send`, `effects.update sidechainTrackId`, `track.create/delete/duplicate`, `effects.remove`) modifican `routing` y el `Dispatcher` valida el invariante central tras cada handler (incluidos subcomandos de `system.batch`).

## 2. Modelo (`RoutingGraph`)

### 2.1 Nodos

| `kind` | ID canónico | Pista | Notas |
|---|---|---|---|
| `Track` | `track.<trackId>` | `Midi`/`Audio` | Fuente con instrumento + cadena de efectos; fader/pan/mute/solo y automatización. |
| `Bus` | `bus.<trackId>` | `Bus` | Suma entradas (`in` multi-conexión), cadena de efectos, fader/pan y salida. |
| `Return` | `return.<trackId>` | `Bus` | Igual que Bus pero distinguido semánticamente (retornos de envío); v7 no lo representa. |
| `Master` | `master` | — | Sumidero único; salida al dispositivo/WASAPI o WAV offline. |

Límites: `kMaxRoutingNodes = 2048`, `kMaxRoutingConnections = 8192`. Metadata `json::Value` validada con `isMetadataJsonAllowed` (visual, sin NaN/Inf, tamaño/profundidad cotas, sin secretos/código).

### 2.2 Conexiones

| `kind` | Origen → Destino | `gainDb` | `sendMode` | `targetEffectId` |
|---|---|---|---|---|
| `direct` | nodo no master → `bus`/`return`/`master` | `-60..12` | `post_fader` obligatorio | `0` |
| `send` | nodo no master → `bus`/`return` | `-60..12` | `post_fader`/`pre_fader` | `0` |
| `sidechain` | nodo no master → nodo con pista destino (`track`/`bus`/`return`) | `0` (se ignora para señal) | `post_fader` obligatorio (extracción fija post-FX/pre-fader) | id de efecto `compressor` existente en la pista destino |

Reglas: máx. un `direct` habilitado por origen; un `send` por par origen→destino; una fuente `sidechain` activa por efecto destino; sin ciclos de audio con aristas activas; sin self-conexiones; master no puede ser origen.

### 2.3 Normalización y migración

- `normalizeRoutingGraph(Project&)` garantiza master único + un nodo por pista preservando todos los nodos existentes (`Return` incluido), tipos, metadata y remapeando IDs inválidos/duplicados con actualización de referencias en conexiones; nunca se llama desde handlers de lectura.
- `buildRoutingGraphFromLegacy(Project&)` deriva el grafo determinista desde `sends`/`sidechainTrackId` (detalle en `PROJECT_V7_TO_V8_MIGRATION.md`).
- `routingIsV7Representable` / `projectFormatVersionFor` deciden la versión de escritura (v7 sin pérdida o v8).

## 3. Validación de dominio

`validateRoutingGraph(const Project&)` devuelve `RoutingValidationResult { valid, errors[], warnings[] }`:

1. `schemaVersion`, `graphId`, límites de nodos/conexiones.
2. IDs de nodo válidos/únicos y metadata segura.
3. Master único con id `"master"` y `trackId=0`.
4. Referencias de nodos a pistas existentes, coherencia `kind` ↔ `TrackKind` y unicidad por pista; toda pista con nodo.
5. Conexiones: IDs únicos/válidos, `gainDb` finito en rango, metadata segura, referencias existentes, self-connection, master origen, reglas por tipo, sidechain a compresor existente, unicidad de destinos sidechain y direct activos.
6. Detección de ciclos con **DFS iterativo explícito** (sin recursión; soporta cadenas de 1024 nodos sin stack overflow) y reconstrucción de `cyclePath`.
7. Conversión a `dawgraph::GraphDocument` dominio `Routing` y `dawgraph::validateGraphDocument` con el `NodeRegistry` nativo: errores estructurales se exponen como `GRAPH_<code>` con `details.graphCode`.
8. Índices locales `map<nodeId, *Node>` / `map<trackId, *Track>` en validación y proyecciones para evitar búsquedas cuadráticas.

`routingInvariantError` envuelve el primer error en `core::Error` con `details` (`nodeId`, `edgeId`, `cyclePath`, `projectChanged:false`) y se invoca tras cada comando exitoso; si falla, `Dispatcher` hace rollback de la transacción.

## 4. Adaptador `RoutingGraph` → `dawgraph::GraphDocument`

`routingGraphToGraphDocument(p, sampleRate, maxBlockFrames, issues, includeDisabled=false)`:

- Crea un `GraphDocument` con `graphId: "project.routing"`, dominio `GraphDomain::Routing`, `pdcEnabled = p.pdcEnabled`, `maxBlockFrames` acotado `1..8192`.
- Por cada nodo de routing crea un `NodeInstance`:
  - `typeId`: `routing.track`, `routing.bus`, `routing.return`, `routing.master` (4 tipos nativos nuevos; total **27** en `NodeRegistry`);
  - parámetro `latencySamples` = `trackLatencySamples(*track, sampleRate)` (lookahead de compresores + latencia de plugins VST3/CLAP del instrumento/cadena; 0 para master y pistas sin latencia).
- Por cada conexión habilitada (o todas si `includeDisabled=true`):
  - `edgeId = connection.id`;
  - `from = {source, "out"}`; `to = {target, "in"}` o `{target, "sidechain"}` para `kind=sidechain`;
  - `feedback=false` (feedback libre prohibido en routing de proyecto).
- Los descriptores `routing.*` (`RoutingNodes.cpp`) declaran puertos `in`/`sidechain` (entrada estéreo multi-conexión), `out` (salida estéreo), parámetro `latencySamples` con `requiresRecompile=true`, capacidades `audio/routing/realtime/offline/pdc/latency`, sin bypass.
- `GraphCompiler` reconoce `routing.master` como salida de audio (`isAudioOutput`), calcula orden topológico determinista, `inputArrivalSamples`/`outputArrivalSamples`, `compensationDelaySamples` por arista, fingerprint acústico y diagnóstico.

## 5. Compilación del plan (`compileRoutingPlan`)

`audio::compileRoutingPlan(project, sampleRate, maxBlockFrames=512)`:

1. Copia normalizada del proyecto (`normalizeRoutingGraph`) para no mutar el proyecto real.
2. `validateRoutingGraph` → errores de dominio en `routingErrors`.
3. Convierte a `GraphDocument` (solo conexiones habilitadas).
4. Registra el `NodeRegistry` completo (27 tipos) y compila con:
   - `CompileOptions`: `sampleRate`, `maxBlockFrames`, `maxChannels=8`, `maxNodes=2048`, `maxConnections=8192`, `enableFeedback=false`, `applyPdc=p.pdcEnabled`, `maxMemoryBytes=128 MiB`, `maxLatencySamples=192000`.
5. Devuelve `RoutingPlanResult { ok, graph (shared_ptr<const CompiledGraph>), routingErrors, compileErrors, message, nodeTrackIndex[], masterNodeIndex, outputLatencySamples }`.
   - `nodeTrackIndex[i]` mapea índice topológico → índice en `Project.tracks` (−1 para master).
   - `outputLatencySamples` = `outputArrivalSamples` del nodo master (o `graph->outputLatencySamples`).

### 5.1 PDC en el compilador (reutilizado de 2B.4)

- `declaredLatencySamples` por nodo = valor de `latencySamples` (latencia de cadena).
- Para cada nodo en orden topológico: `inputArrival = max(outputArrival` de fuentes por puertos de audio conectados`)`; `outputArrival = inputArrival + declaredLatencySamples`.
- Para cada conexión de audio no-feedback: `delay = inputArrival(destino) - outputArrival(origen)`; si `pdcEnabled && delay > 0`, se crea `CompensationDelayPlan` y se registra `compensationDelaySamples` en la arista.
- La latencia de salida es el máximo `outputArrival` de nodos `isAudioOutput` (`routing.master`).
- Los delays creativos (efectos delay) no se compensan; la latencia del dispositivo WASAPI/monitorización es independiente del plan.

## 6. Runtime de mezcla (`BlockRenderer`)

`BlockRenderer::init(project, sr, ch, baseDir, error, onlyTrackId)` compila el plan y construye el runtime:

1. `compileRoutingPlan`; si falla, `init` falla y **no** se sustituye el motor activo.
2. `routingNodes_` en orden topológico: id, kind, trackIdx, `inputArrivalSamples`, `declaredLatencySamples`, `inputDelay` (solo nodos `Track` con PDC y `inputArrival > 0` para alinear la fuente de sidechain con la llegada máxima), `chainSidechainEdge[]` por efecto de la cadena.
3. `routingEdges_`: id, kind, sendMode, gainDb, enabled, targetEffectId, source/target node & track, `compDelay` si `compensationDelaySamples>0`, `gainRamp` (target/current), `sidechainBuffer` preasignado para aristas sidechain.
4. Buffers preasignados (`preallocFrames = max(8192, 64)`): `trackScratch`, `preFaderScratch_`, `masterMix_`, `edgeTmp_`, `liveScratch_`, rampas de ganancia/pan por pista y master, cola SPSC de `LiveParamOp` (capacidad 1024), buffers de niveles atómicos por nodo.
5. `outputLatencySamples_` del plan se expone en telemetría.

### 6.1 Orden de procesamiento por bloque

Para cada bloque (en `renderBlock`, sin distinción entre WASAPI y `renderProject` offline):

1. `drainLiveOps()` (aplica ops SPSC con rampas de 5 ms).
2. Genera fuentes (voces nativas, plugins CLAP/VST3, clips de audio, monitor) en `trackScratch` por pista.
3. Recorre `routingNodes_` en orden topológico:
   - **Entrada PDC de pista:** si `Track` con `inputDelaySamples>0`, retrasa su buffer antes de la cadena de efectos (alineación de fuentes de sidechain).
   - **Cadena de efectos/instrumento:** ejecuta los efectos existentes de la pista (EQ, compresor, delay, plugins); para compresores con arista sidechain conectada llama `setSidechainBuffer(sidechainBuffer, frames)`; aplica automatización `fxParam`.
   - Copia la señal post-FX a `preFaderScratch`.
   - **Audibilidad:** mute/solo; si hay solos de pistas fuente, solo suenan esas; si hay solos de buses, los buses se filtran por solo; buses/returns siguen transportando señal de fuentes solo si no están muteados. `onlyTrackId` (stems/export) restringe fuentes.
   - **Fader + pan + automatización:** ganancia/pan de pista (constante de potencia: `L=cos((pan+1)·π/4)`, `R=sin(...)`; centro = `1/√2 ≈ -3.01 dB`), con rampa de 5 ms en hot params o automatización `gainDb`/`pan`.
   - **Niveles reales:** `updateLevels(levelIndex, work, frames)` guarda peak L/R, RMS, clipped del nodo (atómico, sin locks).
   - **Aristas salientes** (`direct`/`send`/`sidechain`):
     - fuente = `preFaderScratch` si `send` pre-fader o `sidechain` (post-FX/pre-fader); si no `work` post-fader;
     - ganancia de arista (automatización `sendDb` o rampa/constante);
     - retardo de compensación PDC de la arista si existe;
     - `sidechain`: copia la señal (ya con PDC) a `sidechainBuffer` (preasignado) y termina;
     - `master`: suma a `masterMix_`; `bus`/`return`: suma a `trackScratch[destino]`.
4. **Master:** suma ya alineada por PDC; aplica automatización/rampa de `masterGainDb`; actualiza niveles del nodo master.
5. Escribe la salida (estéreo; mono = promedio L/R) en `out`.

### 6.2 Semántica de solo/mute y buses

- Se calcula `anySourceSolo` (pistas `midi`/`audio` con solo y no mute) y `anyBusSolo` (pistas `bus`/`return` con solo y no mute).
- `audibleAt(ti)`: `false` si `mute` o `onlyTrackId` no coincide; para `bus`/`return`: si `anyBusSolo` entonces `solo`; para fuentes: si `anySourceSolo` entonces `solo`, si no `true`.
- Las pistas/buses/returns procesan su cadena aunque estén inaudibles? Solo se actualizan niveles si audibles; las fuentes inaudibles se ponen a cero antes del fader.
- Un bus/return sin señal de entrada puede seguir sonando con sus propias fuentes solo si existen; no se inventa señal.

### 6.3 Sidechain

- Solo `compressor` admite sidechain (`ROUTING_SIDECHAIN_UNSUPPORTED_TARGET` para otros efectos).
- La señal de sidechain se toma **post-FX/pre-fader** de la fuente (constante documentada y verificada en `t12SidechainCompressionPreFaderAudio`).
- El compresor consume `sidechainBuffer` en su propio procesamiento (`CompressorProcessor::setSidechainBuffer`), con buffer preasignado y copia sin asignaciones en RT.
- PDC de sidechain: si la fuente tiene latencia, `GraphCompiler` calcula `inputArrival` del destino incluyendo la llegada de la fuente sidechain y compensa la arista o retrasa la entrada de la pista (`inputDelay`) para alinear; verificado en `t15SidechainPdcArrivalAlignment`.

### 6.4 Automatización

Se preservan las lanes existentes:
- `gainDb`/`pan` por pista (evaluadas a inicio de bloque con `automationLaneValueAt`, o rampa por muestra si es automatización de bloque).
- `masterGainDb` global (canal master).
- `sendDb` por par pista fuente → pista destino bus (se busca lane `target=="sendDb"`, `trackId=origen`, `effectId=busTrackId`).
- `fxParam` por efecto/instrumento (aplicada en la cadena; selecciona parámetro normalizado/real según efecto nativo/plugin).
Cualquier cambio de automatización no es hot param: fuerza publicación completa del renderer (ver `ROUTING_RUNTIME_AND_LATENCY.md`).

## 7. Preservación de instrumentos/efectos/plugins

- Los instrumentos (`InstrumentRef`: nativo/CLAP/VST3 con `pluginStateBase64`, `pluginClassId`, `params`), efectos (`EffectDef`: eq, compressor, delay, vst3, clap con `pluginStateBase64`, `pluginParams`, `params`) y automatización se conservan intactos en `Project` y en la serialización v8 (`t20PreservesInstrumentEffectsPluginsThroughV8`).
- `routingGraphToGraphDocument` incluye la latencia declarada de plugins (`pluginLatencyCached` vía escaneo VST3/CLAP) para PDC; el runtime sigue usando los mismos procesadores/plugins existentes (no hay doble DSP ni un segundo motor).
- Limitación honesta: la ruta de plugins VST3/CLAP conserva la implementación legacy y puede contener asignaciones internas (p. ej. vectores de eventos/params por bloque en `Render.cpp`); el test de 0 allocs/frees aplica a la ruta nativa sin plugins.

## 8. Límites y no-objetivos de 2B.5

- Sin E/S hardware multicanal ni nodos de hardware (capabilities `hardwareInputs/hardwareOutputs/multichannelIo=false`; honesto en `routing.describe`).
- Sin feedback de audio en routing de proyecto (a diferencia de `GraphDocument` general de 2B.4, aquí los ciclos se rechazan).
- Sin sidechain a efectos distintos de compresor.
- Sin routing de clips/patrones por escena ni buses de envío a hardware.
- Sin transferencia de estado entre planes al cambiar topología (ver documento de runtime).
