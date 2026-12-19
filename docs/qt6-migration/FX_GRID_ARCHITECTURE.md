# FX Grid - Arquitectura modular de efectos (Fase 2B.6)

## Vision general

FX Grid es un **dispositivo nativo insertable** en una pista (audio/MIDI/bus/return) o en la cadena Master. Cada instancia posee id estable (`fxgrid.<n>`), nombre, bypass, grafo `dawgraph` de dominio `Fx`, macros reales, metadatos visuales y un estado DSP independiente creado por su propio `GraphRuntime`.

```
Project (v8)
  ├─ tracks[].effects[] ──> EffectDef{kind:"fxgrid", fxGridId:"fxgrid.1"}
  ├─ masterEffects[]    ──> EffectDef{kind:"fxgrid", fxGridId:"fxgrid.2"}
  └─ fxGrids[]          ──> FxGridInstance
                              ├─ schemaVersion = 1
                              ├─ GraphDocument{domain:"Fx", graphId=id}
                              ├─ FxMacro[] {value, min, max, mappings[]}
                              └─ metadata (ui, etc.)
```

## Reutilizacion de `dawgraph` y `dawdsp`

- El grafo usa `GraphDocument`, validacion, compilador con PDC por arista y orden topologico, feedback causal por bloque, runtime con buffers preasignados y telemetria ya existentes en `dawgraph`.
- Los nodos FX viven en `src/graph/FxNodes.hpp/.cpp` y se registran en el `NodeRegistry` global (catalogo real de 80 tipos en esta fase).
- Los 18 efectos internos legacy se implementaron una sola vez en `dawdsp` (`src/dsp/EffectsDsp.*`). `EffectChain` (`src/audio/Effects.*`) y los nodos `fx.<efecto>` comparten los mismos procesadores (`daw::dsp::EffectProcessor`), con adaptadores finos.
- `FxGridRuntime` (`src/audio/FxGridRuntime.*`) compila un plan (`compileFxGridPlan`, bloques de hasta 8192 frames, feedback habilitado, PDC segun proyecto) y expone un `IEffect` que el `BlockRenderer`/WASAPI tratan como un efecto mas de la cadena.

## Nodos y senales

- **I/O:** `fx.audio_input`, `fx.audio_output`, `fx.sidechain_input`.
- **Estructura/mezcla:** ganancia, pan, ancho estereo, balance, fase, mono, split/merge, mid/side, splitter, mixer 4x, crossfader equal-power, dry/wet, selector, delay compensation.
- **18 efectos legacy:** EQ, compresor, delay, limitador, gate, chorus, flanger, phaser, reverb, saturacion, distorsion, clipper, stereo imager, transient shaper, multiband compressor, dynamic EQ, de-esser, tape.
- **Extras:** stereo delay, expander y 7 filtros RBJ (low/high/band/motch/shelves/bell).
- **Modulacion:** constant, LFO, smooth, scale, offset, clamp, add, multiply, mod mixer, envelope follower. Puertos `mod` en nodos modulables.
- **Analizadores:** peak meter, RMS meter, oscilloscope (waveform real de 256 muestras).
- **Plugin:** `fx.plugin` con puente VST3/CLAP (`src/audio/FxPluginBridge.cpp`); no declarado RT-safe de terceros.

## Flujo de edicion y audio

1. Comandos `fxgrid.*` mutan el modelo (`Project.fxGrids` + adjuntos) a traves del Dispatcher con snapshot/rollback, undo/redo, permisos, idempotencia y revisiones.
2. Si el cambio es solo valor de parametro/parametro modulable o macro mapeado, `diffHotRoutingParams` lo clasifica como `FxGridParam` y el renderer vivo aplica una operacion SPSC al `GraphRuntime` sin recompilar/publicar el plan.
3. Cambios estructurales (nodos, conexiones, bypass de dispositivo/nodo, metadatos no visuales, automatizacion) publican un nuevo renderer con crossfade de 10 ms; los renderers retirados se liberan fuera del hilo RT.
4. Metadatos visuales (`fxgrid.update_node_metadata`) son visual-only: no publican DSP aunque cambien la revision logica y el undo.
5. En audio, `EffectChain` crea un `FxGridEffectProcessor` por instancia. `BlockRenderer` entrega audio de pista, sidechain externo (si hay arista routing `sidechain` al dispositivo) y contexto de bloque/tiempo.
6. La automatizacion de proyecto `fxgridParam` (`key="nodeId/paramId"`) y `fxgridMacro` (`key="macroId"`) se aplica por bloque antes de procesar el grafo; prevalece sobre el valor base y luego se aplica modulacion de puerto `mod`.

## PDC

- El descriptor declara latencia: compresor `lookaheadMs`, reverb `predelayMs`, `fx.delay_compensation latencySamples`, `fx.plugin latencySamples` y `fx.tape` fija 5 ms.
- `GraphCompiler` calcula llegada por nodo y anade lineas de compensacion en las ramas paralelas.
- La latencia de salida del dispositivo entra en `chainLatencySamples`/`trackLatencySamples` (Pdc) y por tanto en PDC de pistas, buses, master y plan de routing.
- Delays creativos (`fx.delay`, `fx.stereo_delay`) no se compensan. El feedback explicito tiene retardo causal de bloque y no se compensa.

## Presets y macros

- Presets JSON `schemaVersion=1`: `presetId`, `name`, `description`, `category`, `tags`, `graph`, `macros`, `metadata`, `dependencies`, `compatibility`.
- Al guardar se detectan dependencias `fx.plugin`; al cargar se verifica que existan (`FXGRID_PLUGIN_DEPENDENCY_MISSING`).
- Los macros mapean rango normalizado a rango real del parametro con `invert` y `curve`; `applyFxMacrosToGraph` actualiza parametros base en crear/mapear/ajustar macro. `fxgridMacro` automation recalcula los destinos por bloque.

## Limites honestos

- Los cambios estructurales no transfieren estado DSP interno entre planes; hay crossfade de 10 ms y recompilacion completa.
- El feedback solo es causal por bloque (no sample-accurate) y debe declararse (`feedback=true`).
- `fx.plugin` usa hosts in-process existentes; la ruta de plugins no garantiza 0 allocs/bloqueos ni editor nativo desde FX Grid en 2B.6.
- La UI es un shell de validacion 2B.6 (no UI final Fase 3) sobre el modulo QML compartido.
