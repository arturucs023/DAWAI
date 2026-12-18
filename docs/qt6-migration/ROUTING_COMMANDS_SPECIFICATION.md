# Especificación de comandos `routing.*` (Fase 2B.5)

- **Catálogo:** 16 comandos nuevos; total **180** (`164` históricos + `16` routing).
- **Implementación:** `src/core/Commands.cpp` (`Dispatcher::handleRouting`), registro en `defaultSpecs()`.
- **Superficies:** Dispatcher standalone, `daw serve`, `daw mcp`, `daw mcp --connect`, `daw serve --connect`, SDK Python `SharedSessionClient`, CLI/MCP de sesión compartida y `ControlWorker`/Qt.
- **Contrato común:** todos los comandos pasan por `Dispatcher::execute`/`system.batch`; las mutaciones son transaccionales (rollback de proyecto/revisión/undo si la validación o publicación falla), entran en undo/redo, emiten ChangeSet (salvo `simulate`) y respetan permisos del servidor (`confirm=false`, sin permisos autodeclarados en daemon).
- **Errores estructurados:** código + mensaje + `field` + `details` (propagados por CoreClient, daemon, MCP, `IpcTransport`, `ControlWorker` y `src/main.cpp`). `details` incluye `projectChanged:false` en rechazos de routing y datos de diagnóstico (`cyclePath`, `sourceNodeId`, `targetNodeId`, `edgeId`, `connectionId`, `nodeId`).

## 1. Convenciones de sesión compartida

Aplican a las 16 herramientas (el envelope puede llevar además `expectedRevision`, `opId`, `simulate`):

| Campo envelope | Efecto |
|---|---|
| `expectedRevision` | Si no coincide con la revisión actual → `STALE_REVISION` sin efectos; `error.details` incluye revisión actual. |
| `opId` | Idempotencia por sesión (cache acotada). Mismo `opId` + mismo comando/params devuelve la respuesta original marcada `idempotentReplay:true` y **no** incrementa revisión ni emite ChangeSet. Mismo `opId` con carga distinta → `IDEMPOTENCY_CONFLICT`. |
| `simulate:true` | Ejecuta validaciones y devuelve el resultado con `simulated:true`; hace rollback completo (sin revisión, undo, publicación ni ChangeSet). Los comandos que requieren control directo del motor devuelven resultado honesto/simulado según su handler. |
| `system.batch` | Atómico: un `results[]`, una revisión, un undo, un ChangeSet (si hay mutaciones no visuales), rollback completo al primer fallo. No anidable. |

Los errores de sesión (`STALE_REVISION`, `IDEMPOTENCY_CONFLICT`, `PERMISSION_DENIED`, etc.) se conservan con el contrato 2B.1–2B.4. `daw.exe info` devuelve `capabilities.tools` con 180 entradas (16 con prefijo `routing.`) y `info.formatVersion = 8`.

## 2. Catálogo

### 2.1 Lectura (no mutan, no normalizan, no publican)

#### `routing.describe`
Describe el RoutingGraph autoritativo con paginación e introspección. Permiso `read`.

| Parámetro | Tipo | Defecto | Reglas |
|---|---|---|---|
| `includeMetadata` | boolean | `true` | Omite `metadata` de nodos si `false`. |
| `nodeId` | string | `""` | Filtra un nodo concreto en `nodes` (y `pagination.nodeTotal` refleja coincidencias). |
| `nodeOffset` | integer | `0` | `0..2048`. |
| `nodeLimit` | integer | `256` | `1..500`. |
| `connectionOffset` | integer | `0` | `0..8192`. |
| `connectionLimit` | integer | `512` | `1..1000`. |

Resultado: `schemaVersion`, `projectRevision`, `stateVersion`, `sampleRate`, `valid`, `errors[]`, `pagination {nodeOffset,nodeLimit,nodeTotal,nextNodeOffset,connectionOffset,connectionLimit,connectionTotal,nextConnectionOffset}` y `routing {schemaVersion,graphId,valid,nodeCount,connectionCount,caps,nodes[],connections[]}`.

- Nodo (`nodeApiJson`): `id`, `type` (`midi_track|audio_track|bus|return|master`), `kind` (`track|bus|return|master`), `trackId`, `name`, `trackKind` (si aplica), `color`, `gainDb`, `pan`, `mute`, `solo`, `instrument {kind,preset}` (si aplica), `chainLatencySamples`, `effectCount`, `effects[]` (máx. 16), `compressorEffectIds[]`, `inputs[]` (`in` solo buses/returns, `sidechain` nodos no master), `outputs[]` (`out`), `metadata`.
- Conexión (`connApiJson`): `id`, `source`, `target`, `type`, `kind`, `gainDb`, `enabled`, `sendMode`, `targetEffectId`, `sourceTrackId`, `targetTrackId`, `metadata` (si no vacía).
- `capabilities`: `busToBus:true`, `returns:true`, `preFaderSends:true`, `postFaderSends:true`, `sidechainCompressor:true`, `sidechainTargets:["compressor"]`, `audioFeedback:false`, `hardwareInputs:false`, `hardwareOutputs:false`, `multichannelIo:false`, `notes`.

#### `routing.validate`
Valida el grafo y devuelve `{schemaVersion, projectRevision, valid, errorCount, errors[], warnings[]}`. Permiso `read`. Cada issue: `{code,message,nodeId?,connectionId?,field?,details?}` (issues de dawgraph: `code:"GRAPH_<CODE>"`, `details.graphCode`).

#### `routing.list_nodes`
Paginado. Permiso `read`. Parámetros: `offset` (0..2048), `limit` (1..500), `kind` opcional (`track|bus|return|master`). Resultado: `{schemaVersion, offset, limit, total, nodes[], nextOffset}` (`-1` si no hay más). Los nodos usan `nodeApiJson` con metadata.

#### `routing.list_connections`
Paginado. Permiso `read`. Parámetros: `offset` (0..8192), `limit` (1..1000), `sourceNodeId`, `targetNodeId`, `kind` (`direct|send|sidechain`) opcionales. Resultado: `{schemaVersion, offset, limit, total, connections[], nextOffset}`.

#### `routing.inspect`
Compila el plan de routing con `compileRoutingPlan(p, p.sampleRate, 512)` y valida. Permiso `read`. Devuelve `{schemaVersion, projectRevision, stateVersion, sampleRate, valid, nodeCount, connectionCount, errors[], outputLatencySamples?, outputLatencyMs?, plan? (diagnóstico de CompiledGraph: orden, nodos, aristas, PDC, memoria, fingerprint), engine {available, ...}}`. `engine` proviene de telemetría real del motor en vivo (`routingEngineInfo`) o `{available:false, reason}` honesto si no hay motor.

#### `routing.get_latency`
Compila el plan con `sampleRate` opcional (`8000..384000`, defecto `project.sampleRate`). Permiso `read`. Devuelve `{schemaVersion, sampleRate, pdcEnabled, outputLatencySamples, outputLatencyMs, nodes[{order,nodeId,typeId,latencySamples,inputArrivalSamples,outputArrivalSamples,kind?,trackId?}], connections[{id,source,target,compensationDelaySamples}], notes[]}`. Si el grafo no compila devuelve `GRAPH_*` con `details.projectChanged=false`.

#### `routing.get_levels`
Lee telemetría real de niveles por nodo (`transport.routingLevels()`). Permiso `read`. Si hay motor activo: `{schemaVersion, projectRevision, available:true, playing, sampleRate, device?, levels:[{nodeId,trackId,isMaster,available,peakL,peakR,rms,peakLDb,peakRDb,rmsDb,clipped}]}`. Si no hay motor en vivo: `{schemaVersion, projectRevision, available:false, playing:false, reason:"sin motor de audio en vivo...", levels:[]}`. **No** usa datos falsos ni genera animación.

### 2.2 Mutación (`edit`; `mutating=true`)

Todas validan el grafo completo tras aplicar el cambio; si falla, restauran el grafo anterior y devuelven error estructurado sin incrementar revisión/undo.

#### `routing.connect`
| Parámetro | Tipo | Requerido | Defecto | Reglas |
|---|---|---|---|---|
| `sourceNodeId` | string | sí | — | Nodo existente no master. |
| `targetNodeId` | string | sí | — | Nodo existente distinto al origen. |
| `connectionId` | string | no | `route.<nextConnectionSeq>` | Identificador válido único; duplicado → `CONFLICT`. |
| `kind` | string | no | `direct` | `direct|send|sidechain`. |
| `gainDb` | number | no | `0` | Finito, `-60..12`. |
| `enabled` | boolean | no | `true` | |
| `sendMode` | string | no | `post_fader` | `post_fader|pre_fader` (solo `send`). |
| `targetEffectId` | integer | no | `0` | `>=0`; requerido para `sidechain` (compressor destino). |
| `replaceDirect` | boolean | no | `false` | Si `kind=direct` y `true`, elimina la salida direct existente del origen antes de crear la nueva. |

Resultado: `{schemaVersion, valid:true, connection, nodeCount, connectionCount}`. Errores típicos: `ROUTING_CYCLE_DETECTED`, `ROUTING_DIRECT_OUTPUT_EXISTS`, `ROUTING_INVALID_TARGET`, `ROUTING_SELF_CONNECTION`, `ROUTING_SIDECHAIN_*`, `ROUTING_GAIN_OUT_OF_RANGE`, `NOT_FOUND`, `CONFLICT`.

#### `routing.disconnect`
Parámetro `connectionId` (requerido). Elimina la conexión y limpia proyecciones legacy; valida el resultado. Resultado: `{deletedConnectionId, valid:true, connectionCount}`. Conexión inexistente → `NOT_FOUND`.

#### `routing.update_connection`
Parámetros: `connectionId` (requerido), `gainDb?` (`-60..12`), `enabled?` (boolean), `sendMode?` (`post_fader|pre_fader`). Aplica solo los campos presentes, valida grafo completo; rollback si inválido. Resultado: `{schemaVersion, connection, valid:true}`.

#### `routing.set_send_gain`
Parámetros: `connectionId` (requerido), `gainDb` (requerido, `-60..12`). Solo conexiones `kind=send` (otro tipo → `ROUTING_INVALID_FIELD`). Resultado `{schemaVersion, connection, valid}`.

#### `routing.set_send_mode`
Parámetros: `connectionId` (requerido), `sendMode` (requerido). Solo `send`. Resultado `{schemaVersion, connection, valid}`.

#### `routing.set_connection_enabled`
Parámetros: `connectionId` (requerido), `enabled` (requerido). Activa/desactiva (recompila topología; puede desbloquear un ciclo al desactivar). Resultado `{schemaVersion, connection, valid}`.

#### `routing.create_bus`
Crea una pista `TrackKind::Bus`, nodo `bus.<id>` y conexión `busmaster.<id>` direct al master. Parámetros opcionales: `name` (defecto `"Bus"`, `<=128`), `gainDb` (`-60..24`, defecto 0), `pan` (`-1..1`, defecto 0). Resultado: resumen de pista (`trackSummaryJson`) + `nodeId`, `routingType:"bus"`, `schemaVersion:1`.

#### `routing.create_return`
Igual que `create_bus` pero con nombre por defecto `"Return"`, nodo `return.<id>` (`RoutingNodeKind::Return`) y `routingType:"return"`. La pista es `TrackKind::Bus` (sin cambios en el enum de pistas).

#### `routing.update_node_metadata`
Parámetros: `nodeId` (requerido), `x?`, `y?` (números finitos), `color?`, `group?` (strings), `collapsed?` (boolean). Escribe `node.metadata.ui` y valida `isMetadataJsonAllowed`. Resultado: `{schemaVersion, node, visualOnly:true}`. **Solo visual:** un `routing.update_node_metadata` o un `system.batch` compuesto solo por estos comandos incrementa revisión/undo/ChangeSet pero **no publica/compila DSP** ni cambia fingerprint.

## 3. Semántica transaccional, historial y ChangeSets

- **Rollback:** `routing.connect`, `disconnect`, `update_connection`, `set_*`, `set_connection_enabled` guardan/restauran el `RoutingGraph`; el `Dispatcher` además valida el invariante de routing tras **cada** handler exitoso (también dentro de `system.batch`) y hace rollback de la transacción completa (proyecto, revisión, undo) si se viola.
- **Undo/redo:** toda mutación `routing.*` (excepto lecturas y `simulate`) apila snapshot undo; `history.undo`/`history.redo` restauran proyecto, `routing` y proyecciones legacy; la convergencia de Mixer/UI llega por ChangeSet.
- **`simulate`:** valida, aplica temporalmente y hace rollback; devuelve resultado con `simulated:true`; no incrementa revisión, no crea undo ni ChangeSet, no publica.
- **`system.batch`:** una única transacción/revisión/undo/ChangeSet; el primer fallo revierte también los comandos previos del lote.
- **ChangeSets:** `diffRoutingGraph` añade cambios con `topic:"routing"`:
  - `entity:"routing_node"` (`kind:"created"|"updated"|"deleted"`, `routingId`, `data: routingNodeToJson`), incluye alta/baja de nodos y cambios de metadata visual;
  - `entity:"routing_connection"` (`created|updated|deleted`, `routingId`, `data`), incluye gain/mode/enabled/topología;
  - `entity:"routing"` si cambia `graphId`;
  - `trackId` se propaga al ChangeSet para Activity/Follow cuando aplica.
- **Snapshot:** `session.snapshot` incluye el proyecto con `routing` canónico y proyecciones legacy derivadas (`project.get`/snapshot son vistas de API); los metadatos canónicos (incluido `routing`) se envían en la primera página (`trackOffset == 0`) para no romper paginaciones históricas.
- **Permisos:** lectura → `read`; mutaciones → `edit`; no hay comandos destructivos nuevos. En daemon el perfil/permisos los deriva el servidor; `confirm=false` se respeta (ninguno de routing requiere confirmación).

## 4. Convergencia con comandos históricos

| Comando histórico | Efecto en RoutingGraph |
|---|---|
| `track.create` (midi/audio/bus) | Añade nodo `track.<id>`/`bus.<id>` y `direct.<id>`/`busmaster.<id>` al master; normaliza. |
| `track.delete` | Elimina nodo y conexiones del grafo; revalida. |
| `track.duplicate` | Crea nodo y copia conexiones salientes (direct/send/sidechain) con IDs únicos; el duplicado conserva sends/sidechain como proyecciones. |
| `mixer.create_send` | Crea conexión `send.<src>.<bus>` post-fader en routing (no duplica en `Track.sends` persistente). |
| `mixer.update_send` | Actualiza `gainDb` de la conexión send canónica. |
| `mixer.delete_send` | Elimina la conexión send canónica. |
| `effects.update` con `params.sidechainTrackId` | Crea/actualiza conexión `sidechain.<src>.<dst>.<effectId>` (solo compresor). `sidechainTrackId=0` la elimina. |
| `effects.remove` | Elimina conexiones sidechain cuyo `targetEffectId` sea el efecto. |
| `mixer.set_gain_db/pan/mute/solo`, `mixer.set_master_gain` | Actualizan pista/master y se reflejan en `routing.describe` y en el plan/hot params. |
| `effects.add` | No crea nodos de routing (los efectos siguen siendo la cadena de pista/bus); habilita `compressorEffectIds` para sidechain. |

La fuente de verdad es siempre `Project.routing`; `Track.sends` y `sidechainTrackId` son proyecciones en memoria actualizadas por `syncLegacyProjectionsFromRouting`.

## 5. UI / presentación

`RoutingController` invoca estos comandos vía `DispatcherClient` (nunca muta el proyecto directamente):
- selección/inspección leen `routing.describe`/`routing.get_latency`/`routing.inspect`/`routing.get_levels`;
- editar ganancia/pan/mute/solo usa `mixer.*` (hot params);
- crear conexión/desconectar/modo/ganancia/metadata/crear bus/return usan `routing.*`;
- `AgentActivityController` trata las lecturas de routing como no navegables y las mutaciones `routing.*` como dominio Routing Grid (ver `SEMANTIC_NAVIGATION_CONTRACT.md`).

## 6. Códigos de error de routing

`ROUTING_CYCLE_DETECTED`, `ROUTING_DIRECT_OUTPUT_EXISTS`, `ROUTING_INVALID`, `ROUTING_INVALID_FIELD`, `ROUTING_INVALID_ID`, `ROUTING_INVALID_METADATA`, `ROUTING_INVALID_REFERENCE`, `ROUTING_INVALID_SEND_MODE`, `ROUTING_INVALID_SOURCE`, `ROUTING_INVALID_TARGET`, `ROUTING_GAIN_OUT_OF_RANGE`, `ROUTING_SELF_CONNECTION`, `ROUTING_DUPLICATE_ID`, `ROUTING_DUPLICATE_CONNECTION`, `ROUTING_DUPLICATE_REFERENCE`, `ROUTING_KIND_MISMATCH`, `ROUTING_MASTER_INVALID`, `ROUTING_MASTER_MISSING`, `ROUTING_TRACK_NODE_MISSING`, `ROUTING_LIMIT_NODES`, `ROUTING_LIMIT_CONNECTIONS`, `ROUTING_SIDECHAIN_DUPLICATE_TARGET`, `ROUTING_SIDECHAIN_TARGET_NOT_FOUND`, `ROUTING_SIDECHAIN_UNSUPPORTED_TARGET`, `ROUTING_UNSUPPORTED_SCHEMA`. Errores genéricos: `VALIDATION_OUT_OF_RANGE`, `VALIDATION_MISSING_FIELD`, `VALIDATION_INVALID_TYPE`, `VALIDATION_UNKNOWN_FIELD`, `NOT_FOUND`, `CONFLICT`, `UNSUPPORTED`, `STALE_REVISION`, `IDEMPOTENCY_CONFLICT`, `PERMISSION_DENIED`.

## 7. Ejemplos

```json
// routing.connect (MCP/SDK)
{"command":"routing.connect","params":{
  "sourceNodeId":"track.9","targetNodeId":"return.12","kind":"send",
  "sendMode":"pre_fader","gainDb":-6.0,"connectionId":"send.lead.return"}}
// → {"ok":true,"result":{"schemaVersion":1,"valid":true,
//      "connection":{"id":"send.lead.return","source":"track.9","target":"return.12",
//        "type":"send","kind":"send","gainDb":-6.0,"enabled":true,
//        "sendMode":"pre_fader","targetEffectId":0,"sourceTrackId":9,"targetTrackId":12},
//      "nodeCount":7,"connectionCount":8}}
```

```json
// routing.connect que introduce un ciclo
{"command":"routing.connect","params":{
  "sourceNodeId":"bus.12","targetNodeId":"bus.11","kind":"direct","replaceDirect":true}}
// → {"ok":false,"error":{"code":"ROUTING_CYCLE_DETECTED","field":"target",
//      "details":{"cyclePath":["bus.11","bus.12","bus.11"],
//        "sourceNodeId":"bus.12","targetNodeId":"bus.11",
//        "connectionId":"route.1","edgeId":"route.1","projectChanged":false}},
//      "revision":<sin cambios>}
```

```json
// Batch visual: una revisión, sin publicación DSP
{"command":"system.batch","params":{"commands":[
  {"command":"routing.update_node_metadata","params":{"nodeId":"track.9","x":40,"y":290,"color":"#A370E0"}},
  {"command":"routing.update_node_metadata","params":{"nodeId":"bus.11","x":350,"y":80}}
]}}
```
