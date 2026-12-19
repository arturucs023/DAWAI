# FX Grid - Runtime y latencia (Pdc)

## Runtime

- `createFxGridEffectProcessor(fx, sampleRate, maxBlockFrames, error, applyPdc)` compila el grafo mediante `compileFxGridPlan` (`maxBlockFrames` hasta 8192, `maxChannels=8`, `enableFeedback=true`, `applyPdc` segun `fx.graph.processing.pdcEnabled` y `project.pdcEnabled`).
- Cada procesador posee un `std::unique_ptr<GraphRuntime>` independiente: dos instancias del mismo preset no comparten buffers, filtros, delays ni estado de dinamica.
- `IEffect::process` entrega el buffer estereo interleaved como `inputStereo`, el sidechain externo como `sidechainStereo`, la salida en un buffer preasignado `outBuf_` y `startSample` para LFO/automatizacion temporal. No asigna memoria tras `prepare`.
- Sidechain interno: el nodo `fx.sidechain_input` expone el buffer sidechain externo; conectado al puerto `sidechain` de `fx.compressor` (o similares) activa la dinamica. Sin conexion no se inventa senal.
- El dispositivo bypass (`fx.bypass`) devuelve la senal seca y declara latencia efectiva 0 en `latencySamples()`/`get_latency`.

## Declaracion de latencia por nodo

| Nodo | Campo descriptor | Calculo |
|---|---|---|
| `fx.compressor` | `latencyParamId=lookaheadMs`, ms | `round(lookaheadMs * sr / 1000)` |
| `fx.reverb` | `latencyParamId=predelayMs`, ms | `round(predelayMs * sr / 1000)` |
| `fx.delay_compensation` | `latencyParamId=latencySamples` | directo (0..8192) |
| `fx.tape` | `fixedLatencyMs=5.0` | 240 muestras @ 48 kHz |
| `fx.plugin` | `latencyParamId=latencySamples` | fijado al escanear el plugin (p.ej. 256 en fixture VST3 Latency) |
| resto | sin latencia | 0 (filtros IIR, distorsion, delays creativos, etc.) |

## PDC interno, de pista, master y routing

- El compilador calcula `inputArrivalSamples`/`outputArrivalSamples` por nodo y anade `compensationDelaySamples` en aristas hacia nodos cuya entrada tiene menor llegada. La latencia de salida es la maxima llegada de los sumideros `fx.audio_output`.
- `fxgrid.get_latency` devuelve `outputLatencySamples`, `outputLatencyMs`, nodos con su latencia/llegada, conexiones con `compensationDelaySamples` y lista `compensationDelays`.
- `Pdc.cpp` (`chainLatencySamples`) suma `fxGridLatencySamples(fx)` por cada efecto `fxgrid` habilitado; esto alimenta `trackLatencySamples`, PDC de pistas/buses/master y la latencia de `RoutingGraph`/`RoutingPlan`.
- En el render offline y en `BlockRenderer`/WASAPI, las ramas del FX Grid, la cadena de pista, master y las rutas de routing se alinean con lineas de retardo reales.

## Hot params y automatizacion

- `diffHotRoutingParams` acepta cambios de valor en parametros no estructurales/no enum de nodos FX Grid y los traduce a `HotParamChange{kind=FxGridParam, trackId, effectId, nodeId, paramId, value}`.
- `BlockRenderer`/`WasapiEngine` resuelven un binding precomputado (`FxGridHotBinding`: track/entry/node/param index) y encolan `LiveParamOp` en la cola SPSC de `GraphRuntime`, que se drena en la frontera del bloque.
- Automatizacion de proyecto: `automation.create` admite `target="fxgridParam"` (`key="nodo/param"`) y `target="fxgridMacro"` (`key="macroId"`), valores normalizados 0..1. Por bloque, `Render.cpp` invoca `IEffect::setFxGridAutomation`; los parametros afectados se actualizan de forma inmediata en el runtime y tienen prioridad sobre el valor base guardado.
- Cambios en macros mapeados tambien generan actualizaciones hot de los parametros reales.

## Limites

- Cambios estructurales publican plan nuevo con crossfade de 10 ms; no transfieren estado interno (delays/reverb/filtros) entre planes.
- Feedback explicito: retardo de un bloque, ganancia `[-1,1]`, sin compensacion PDC.
- Delays creativos no se compensan.
- `reset()` reinicia buffers/estado del runtime.
