# Guia didactica - Fase 2B.6: FX Grid

## 1. Que es un FX Grid

Un **FX Grid** es un dispositivo de efectos modular que se inserta en una pista, bus, return o Master como si fuera un efecto mas. Dentro contiene un grafo de nodos (entradas, salidas, ganancias, filtros, compresores, delays, reverbs, moduladores, analizadores, plugins) conectados por puertos. El grafo se valida, compila y ejecuta con `dawgraph`, y sus algoritmos viven en `dawdsp`.

Piensa en una cadena de efectos tradicional vs un FX Grid:

- Cadena lineal legacy: `Input -> EQ -> Compresor -> Reverb -> Output` (orden fijo, un solo camino).
- FX Grid: `Input -> Splitter -> rama A (EQ) + rama B (Compresor) -> Mixer -> Output` (paralelo), o `Input + Sidechain -> Compresor -> Limiter -> Output`, o `LFO -> filtro.mod` para modular un cutoff.

## 2. Modelo de datos

En `Project` (formato v8):

- `fxGrids`: lista de `FxGridInstance{id, name, bypass, presetId, schemaVersion=1, graph, macros, metadata}`.
- Cada `graph` es un `GraphDocument` de dominio `Fx` con `nodes`, `connections`, `automation`, `processing`.
- El dispositivo se adjunta a la cadena con `EffectDef{kind:"fxgrid", fxGridId:"fxgrid.1"}` en `track.effects`; en Master se guarda en `Project.masterEffects`.
- `masterEffects` tambien puede contener plugins/efectos internos ademas de FX Grid; el grafo FX Grid resuelve `kind=fxgrid`.
- Los metadatos visuales (`metadata.ui.x/y/color/group/collapsed`) viajan con el nodo pero no afectan al audio.

## 3. Nodos y puertos

Cada tipo de nodo tiene descriptor (`NodeRegistry`) con:

- puertos de entrada/salida: id, nombre, direccion, tipo de senal (`audio_stereo`, `audio_mono`, `modulation`), canales, `unconnectedBehavior`;
- parametros: id, tipo (`float/integer/boolean/enum`), unidad, rango, defecto, escala (`linear/logarithmic`), suavizado, `requiresRecompile`, `modulable`, `automatable`, descripcion;
- capacidades (`audio`, `effects`, `pdc`, `sidechain`, `gain_reduction_telemetry`, etc.);
- latencia declarada (`param_latency_samples`, `fixedLatencyMs`).

Ejemplo: `fx.compressor` tiene puertos `in`, `sidechain`, `mod`, `out`; parametros `thresholdDb`, `ratio`, `attackMs`, `releaseMs`, `kneeDb`, `makeupDb` (hot) y `lookaheadMs` (estructural, PDC).

## 4. Audio real: del grafo al oido

1. `compileFxGridPlan(fx, sampleRate, maxBlockFrames, applyPdc)` valida el grafo y lo compila a un `CompiledGraph` con orden topologico, buffers, delays de compensacion y feedback causal.
2. `FxGridEffectProcessor` prepara un `GraphRuntime` propio (buffers preasignados). `process()` escribe la salida en un buffer interno y la copia al buffer interleaved de la cadena de efectos.
3. `BlockRenderer` crea una `EffectChain` por pista y una `masterChain_`. Cada `EffectChain` puede contener un `fxgrid`; el renderer le pasa audio, sidechain externo (segun aristas routing) y contexto de bloque (`setBlockTiming`).
4. En reproduccion, `WasapiEngine` publica snapshots del proyecto al hilo RT por canal lock-free. Los cambios estructurales hacen crossfade; los cambios de parametros van por cola SPSC (`LiveParamOp::FxGridParam`).

## 5. Paralelo, suma y PDC

Ejemplo `parallel_compressor`:

```
in -> splitter -> dry (gain 0dB) ---------> mixer.in1 -> out
                 -> comp (threshold/makeup) -> mixer.in2
```

`fx.parallel` no existe como nodo magico: se construye con `fx.splitter` y `fx.mixer` reales. El mixer suma las ramas; si ambas ramas tienen latencias distintas (p. ej. una lleva `fx.reverb` con predelay 20 ms = 960 muestras), `GraphCompiler` inserta 960 muestras de retardo en la rama seca para alinearlas y declara 960 muestras de latencia de salida (`fxgrid.get_latency`). Esa latencia se suma en `chainLatencySamples` y entra en el PDC global de pistas/buses/master.

Que se compensa: lookahead de compresor, predelay de reverb, delay compensation, tape (5 ms), latencia de plugin. Que no: delays creativos (`fx.delay`, `fx.stereo_delay`) ni feedback explicito.

## 6. Sidechain

Dos piezas:

- Enrutado externo en Routing Graph: `routing.connect` tipo `sidechain` desde una pista fuente al dispositivo FX Grid (`targetEffectId`). Ese audio llega al bloque como `sidechainStereo`.
- Dentro del grafo: nodo `fx.sidechain_input` que expone esa senal; se conecta a `fx.compressor.sidechain`. Sin esa conexion el compresor no usa sidechain.

## 7. Macros y automatizacion

Macro real: `fxgrid.create_macro` crea un control (0..1 por defecto). `fxgrid.map_macro` mapea el rango del macro a un parametro real (`minValue..maxValue`, opcional `invert`, `curve`). `fxgrid.set_macro` actualiza los parametros del grafo. Si se automatiza con `automation.create target="fxgridMacro" key="macroId"`, el runtime recalcula los destinos por bloque.

Tambien existe automatizacion directa `fxgridParam` (`key="nodeId/paramId"`). Prioridad por bloque: automatizacion > valor base/macro; luego se suma modulacion del puerto `mod` y se limita al rango.

## 8. Presets versionados

Un preset es un JSON con `schemaVersion=1`, grafo, macros, tags, categoria, `dependencies` (plugins) y `compatibility`. Se guarda con `fxgrid.save_preset` (atomico, no sobrescribe sin `overwrite`) y se carga con `fxgrid.load_preset` (crea instancia o reemplaza conservando id). Los 8 presets demo de `docs/qt6-migration/phase2b6/presets/` son ejemplos completos.

## 9. Persistencia y migracion

- v8: `project.fxGrids` y `project.masterEffects` solo se emiten si no estan vacios; un proyecto simple sigue escribiendose v7 automaticamente.
- Si el proyecto tiene FX Grid/master effects/automatizacion fxgrid, `project.save formatVersion:7` devuelve `UNSUPPORTED` sin escribir archivo.
- Lectura v1..v8 se mantiene; v8 rechaza duplicar `sends`/`sidechainTrackId` o adjuntar el mismo FX Grid dos veces.
- El `schemaVersion` de FX Grid es independiente del formato de proyecto.

## 10. Comandos y superficie

26 comandos `fxgrid.*` (206 totales). Ejemplo por SDK Python/API/MCP:

```
fxgrid.create {trackId, name}
fxgrid.add_node {instanceId, typeId:"fx.gain", nodeId:"g", params:{gainDb:-6}}
fxgrid.connect {instanceId, fromNode:"in", fromPort:"out", toNode:"g", toPort:"in"}
fxgrid.connect {instanceId, fromNode:"g", fromPort:"out", toNode:"out", toPort:"in"}
fxgrid.set_parameter {instanceId, nodeId:"g", paramId:"gainDb", value:-12}
fxgrid.get_latency {instanceId}
fxgrid.get_levels {instanceId}
```

Todos los clientes (MCP, API JSONL, CLI, SDK, Shared Core, UI Qt) usan el mismo Dispatcher y los mismos ChangeSets `fxgrid`.

## 11. Como probar y ver la evidencia

- `tests/tst_fxgrid.cpp`: 592 checks (modelo, comandos, audio, PDC, paridad 18 efectos, presets, v8/v7, macros/automatizacion, RT 0 allocs, telemetria, plugins, ChangeSets/sesion).
- `tests/python/test_fxgrid_sdk.py`: 70 checks con daemon real, API standalone, SDK, MCP, v8/v7.
- `tests/qt/tst_fxgrid_ui.cpp`: 6 tests Qt/QML (superficie, edicion real, Live Follow, resoluciones, presets/macros, modulacion real `LFO -> gain.mod` y automatizacion `fxgridParam` visibles en el inspector).
- `scripts/phase2b6_presets.py`, `phase2b6_demo.py`, `phase2b6_bench.py`, `phase2b6_validate.py`.
- Evidencia: `docs/qt6-migration/phase2b6/` (21 capturas reales, proyecto v8, WAV, presets, JSON/logs, benchmarks).

## 12. Limites que conviene recordar

- Cambio estructural en reproduccion: crossfade 10 ms sin transferir estado interno.
- Feedback: solo por bloque, causal, sin PDC.
- Plugins: `fx.plugin` usa hosts in-process; no garantia RT ni editor nativo en FX Grid 2B.6.
- La UI FX Grid es shell de validacion 2B.6, no UI final Fase 3.
- No se implementa Sound Grid (2B.7) ni fases posteriores.
