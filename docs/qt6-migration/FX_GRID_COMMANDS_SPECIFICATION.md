# FX Grid - Comandos `fxgrid.*` (Fase 2B.6)

Catalogo total: **206 herramientas** (180 previas + 26 `fxgrid.*`). Todos los comandos pasan por el Dispatcher (MCP, API JSONL, CLI/standalone, SDK Python, Shared Core y UI Qt); errores con `code`, `message`, `field` y `details` (`projectChanged=false` en errores).

## CRUD de dispositivos

| Comando | Permiso | Parametros | Notas |
|---|---|---|---|
| `fxgrid.create` | edit | `trackId` (0=Master), `name?`, `instanceId?` | Crea `FxGridInstance` con grafo passthrough `in->out` y lo adjunta como `EffectDef kind=fxgrid`. Id `fxgrid.<n>` si falta. |
| `fxgrid.update` | edit | `instanceId`, `name?`, `bypass?` | Cambios publican DSP. |
| `fxgrid.remove` | delete+confirm | `instanceId` | Elimina adjunto, instancia y automatizacion asociada. Devuelve `removedEffectIds`. |
| `fxgrid.list` | read | `offset?`, `limit?` (1..256) | Paginado con `total`, `nextOffset`, resumen (attached, scope, latencia, valid, macros). |
| `fxgrid.describe` | read | `instanceId`, `nodeId?`, `includeMetadata?`, `nodeOffset/nodeLimit?`, `connectionOffset/connectionLimit?` | Nodos con puertos, parametros reales/normalizados, unidades, rangos; conexiones, PDC, macros, errores. |
| `fxgrid.validate` | read | `instanceId?` (vacio=todos) | Resultado estructurado con `valid`, `errorCount`, `errors[]`. |
| `fxgrid.inspect` | read | `instanceId` | Plan compilado (`plan`: orden, PDC, memoria, fingerprint), validez y telemetria de motor vivo si existe. |

## Catalogo de nodos y edicion de grafo

| Comando | Permiso | Parametros | Notas |
|---|---|---|---|
| `fxgrid.list_node_types` | read | `category?`, `search?`, `offset?`, `limit?` | Solo descriptores con runtime real; 80 tipos. |
| `fxgrid.describe_node_type` | read | `typeId`, `typeVersion?` | Descriptor completo bajo `descriptor`. |
| `fxgrid.add_node` | edit | `instanceId`, `typeId`, `nodeId?`, `name?`, `params?`, `x?`, `y?`, `color?`; para `fx.plugin`: `pluginFormat`, `pluginPath`, `pluginClassId?` | Valida tipo/params; escanea plugin y fija `latencySamples`. |
| `fxgrid.remove_node` | edit | `instanceId`, `nodeId` | Elimina conexiones, lanes internas, mapeos de macro y lanes de proyecto del nodo. Valida grafo resultante. |
| `fxgrid.connect` | edit | `instanceId`, `fromNode`, `fromPort`, `toNode`, `toPort`, `edgeId?`, `feedback?`, `feedbackGain?` | Rechaza puertos incompatibles, duplicados y ciclos sin feedback. `feedbackGain` en `[-1,1]`. |
| `fxgrid.disconnect` | edit | `instanceId`, `edgeId` | Valida grafo resultante. |
| `fxgrid.set_parameter` | edit | `instanceId`, `nodeId`, `paramId`, `value` | Valida tipo/rango; devuelve `real`, `normalized`, `hotEligible`, `requiresRecompile`. |
| `fxgrid.get_parameter` | read | `instanceId`, `nodeId`, `paramId` | Devuelve valor real/normalizado, unidad, rango, defecto, `requiresRecompile`, etc. |
| `fxgrid.set_bypass` | edit | `instanceId`, `bypass` | Pass-through; latencia efectiva 0. |
| `fxgrid.set_node_bypass` | edit | `instanceId`, `nodeId`, `bypass` | Solo tipos con `supportsBypass`; si no `GRAPH_BYPASS_NOT_SUPPORTED`. |
| `fxgrid.update_node_metadata` | edit | `instanceId`, `nodeId`, `x?`, `y?`, `color?`, `group?`, `collapsed?` | Visual-only; `visualOnly=true`; no publica DSP (tambien en batch visual). |

## Macros y automatizacion

| Comando | Parametros | Notas |
|---|---|---|
| `fxgrid.create_macro` | `instanceId`, `macroId?`, `name?`, `minValue?`, `maxValue?`, `defaultValue?` | Maximo 32 macros. |
| `fxgrid.update_macro` | `instanceId`, `macroId`, `name?`, `defaultValue?` | Requiere al menos un campo. |
| `fxgrid.map_macro` | `instanceId`, `macroId`, `nodeId`, `paramId`, `minValue?`, `maxValue?`, `invert?`, `curve?` | Solo Float/Integer no estructurales; `curve` 0.05..8; aplica macros al grafo. |
| `fxgrid.set_macro` | `instanceId`, `macroId`, `value` | Valida rango real del macro y aplica mapeos. |

`automation.create` admite `target="fxgridParam"` (`key="nodeId/paramId"`) y `target="fxgridMacro"` (`key="macroId"`), con `effectId` del dispositivo y valores normalizados 0..1.

## Presets, telemetria y latencia

| Comando | Permiso | Notas |
|---|---|---|
| `fxgrid.save_preset` | file | `instanceId`, `path` (permitida), `presetId?`, `name?`, `description?`, `category?`, `tags?`, `overwrite?` (def false). Atomico, no sobrescribe sin flag; schema 1; dependencias de plugin. |
| `fxgrid.load_preset` | file | `path`, `instanceId?` (reemplaza conservando id) o `trackId` (crea nueva instancia). Verifica dependencias existentes. |
| `fxgrid.get_levels` | read | `instanceId?`. Devuelve telemetria real del motor vivo (`available=false` honesto si no hay motor): `peak`, `peakL`, `peakR`, `rms`, `clipped`, `gainReductionDb`, `active`, `samples` y `waveform[256]` solo en `fx.oscilloscope`. |
| `fxgrid.get_latency` | read | `instanceId`, `sampleRate?` (8000..384000). Devuelve latencia de salida, nodos, conexiones con `compensationDelaySamples` y `compensationDelays`. |

## Errores y ChangeSets

- Codigos relevantes: `FXGRID_UNKNOWN_NODE_TYPE`, `FXGRID_NODE_TYPE_NOT_ALLOWED`, `GRAPH_PARAMETER_OUT_OF_RANGE`, `GRAPH_INVALID_PARAMETER_TYPE`, `GRAPH_CYCLE_NOT_ALLOWED`, `GRAPH_FEEDBACK_GAIN_OUT_OF_RANGE`, `GRAPH_BYPASS_NOT_SUPPORTED`, `FXGRID_MACRO_OUT_OF_RANGE`, `FXGRID_INVALID_MAPPING`, `FXGRID_PLUGIN_DEPENDENCY_MISSING`, `FILE_EXISTS`, `PERMISSION_DENIED`, `CONFIRMATION_REQUIRED`, `STALE_REVISION`, `IDEMPOTENCY_CONFLICT`.
- ChangeSet topic `fxgrid` con entidades `fxgrid_device`, `fxgrid_node`, `fxgrid_connection`, `fxgrid_macro`, campos `instanceId`, `fxgridId` (id de entidad), `fxgridEntityType`, `nodeId`/`edgeId`/`macroId` y `data`. `requiresRefresh=false` salvo truncado.
- `system.batch` es atomico (un undo/revision, rollback completo si falla un subcomando); `simulate=true` no muta ni publica.
