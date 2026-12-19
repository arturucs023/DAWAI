# FX Grid - Biblioteca DSP compartida y paridad legacy

## Unica implementacion

Los 18 efectos internos legacy (`eq, compressor, delay, limiter, gate, chorus, flanger, phaser, reverb, saturation, distortion, clipper, stereo-imager, transient-shaper, multiband-compressor, dynamic-eq, de-esser, tape`) se implementaron una sola vez en `src/dsp/EffectsDsp.hpp/.cpp` como procesadores `daw::dsp::EffectProcessor`.

- `daw::dsp::createEffectProcessor(kind, sampleRate, channels, params)` construye el procesador y reserva sus buffers en `prepare()/configure()`.
- `setParam()` aplica parametros en caliente sin asignaciones; los parametros estructurales (`lookaheadMs`, `size`, `predelayMs`, `stages`, etc.) se fijan en configuracion/compilacion.
- `process()` no asigna memoria. El estado interno (filtros, envelopes, delays, combs) es por instancia.
- `src/dsp/EffectsDsp.cpp` incluye ademas filtros RBJ (`FilterDsp`), `StereoDelayDsp` y `ExpanderDsp` para los nodos extra de FX Grid.

## Adaptadores

- **Legacy `EffectChain`** (`src/audio/Effects.cpp`): `DspNativeEffect` crea el mismo `EffectProcessor` con `paramsFor(def)`; `EqProcessor` es una fachada fina sobre el procesador `eq` y mantiene `effects.response`.
- **Nodos FX Grid** (`src/graph/FxNodes.cpp`): `EffectRuntime` crea el mismo `daw::dsp::EffectProcessor` con los parametros efectivos del nodo; los parametros se actualizan via `paramReal` (con suavizado/automatizacion/modulacion) solo cuando cambian.
- No hay copias de algoritmos en `Render.cpp`, `EffectChain` ni nodos FX.

## Evidencia de paridad (tests)

`tests/tst_fxgrid.cpp` (`t12LegacyParityAll18Effects`) procesa la misma senal estereo determinista (1024 frames) por:

1. `daw::dsp::createEffectProcessor(kind, ...)` directo.
2. `EffectChain` legacy con el `EffectDef` equivalente.
3. Un `FxGridEffectProcessor` con grafo `in -> fx.<kind> -> out` (defaults explicitos del descriptor).

Criterios:
- `max|dawdsp - legacy| < 1e-7` (en la practica identico, mismo codigo).
- `max|dawdsp - FX Grid| < 1e-5` (diferencia solo por suavizado/parametros iniciales).
- Latencia declarada de `EffectChain` == latencia del procesador FX Grid.
- Se comprueban los 18 efectos y que `dspEffectKinds()` devuelve 18.
- `effects.response` sigue devolviendo curva de magnitud real con el `EqProcessor` sobre `dawdsp`.

## Parametros, unidades y rangos

Los descriptores FX (`GraphParamType`, rangos, unidades, `ParamScale`, `automatable`, `modulable`, `stiming`, `fmodulationDepth`, `fsmoothingMs`, `requiresRecompile`, `description`) se publican en `fxgrid.describe` y `fxgrid.describe_node_type`. Los nombres de parametros coinciden con las especificaciones legacy (`effectParamSpecs`) para conservar automatizacion y proyectos existentes.

## Latencia declarada

`NodeRegistry.cpp` (`descriptorLatencySamples`) aplica:
- compresor: `lookaheadMs` -> muestras;
- reverb: `predelayMs` -> muestras;
- delay compensation: `latencySamples`;
- tape: 5 ms fijos;
- plugin: `latencySamples` fijado por escaneo.

El resto de efectos son 0 muestras (IIR de fase minima, saturacion, delays creativos con via seca sin retardo).
