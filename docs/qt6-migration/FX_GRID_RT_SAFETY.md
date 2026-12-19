# FX Grid - Seguridad en tiempo real y limites

## Camino RT nativo (sin plugins)

`FxGridEffectProcessor::process` y `GraphRuntime::process` siguen las mismas reglas que 2B.4/2B.5:

- Sin `new/delete`, `std::string`, JSON, IO, locks, QObject ni compilacion en el hilo de audio.
- Todos los buffers (slots float, eventos, feedback, compensaciones, `outBuf_`, medidores) se reservan en `prepare`/`init` fuera de RT.
- La cola SPSC de parametros (`ParameterQueue`, capacidad 256) transporta actualizaciones reales por indice de nodo/parametro precomputado; se drena al inicio del bloque.
- Automatizacion/macros se aplican por bloque en `Render.cpp` escribiendo directamente en `ParamSlot::baseReal` del runtime propiedad del hilo de audio.
- Feedback por bloque usa doble buffer preasignado con `swap` (sin copias extra).
- La telemetria usa atomics (`peak`, `peakL`, `peakR`, `sumSquares`, `samples`, `clipped`, `gainReductionDb`, ring `waveform`); la lectura de niveles (`takeAnalyzerMetrics`) es destructiva y se hace en hilo control.
- El sanitizado de no finitos/subnormales se hace en la salida sin asignar.
- Sin construccion de `std::string`/`std::to_string`/`std::map` en caliente: `EqDsp` guarda sus parametros en campos/arrays fijos y `FilterRuntime` usa setters directos (`setCutoffHz/setQ/setGainDb`) sobre `FilterDsp`, evitando temporales que en Debug STL reservan proxies de contenedor.

## Evidencia de 0 asignaciones

`tests/tst_fxgrid.cpp` (`t17RtNoAllocProcess`) instrumenta `operator new/delete` en un hilo con flag y verifica:

- 32 bloques de 512 frames con `FxGridEffectProcessor` (EQ + compresor) -> 0 allocs, 0 frees.
- `stageFxGridParameterByIndex` + `process` -> 0 allocs/frees.
- `BlockRenderer::renderBlock` con un FX Grid (lowpass) -> 0 allocs/frees.
- `stageLiveOps` con `FxGridParam` + render -> 0 allocs/frees y operacion aplicada.

## Publicacion y reclamacion

- Los cambios de valor de parametros/macros mapeados se aplican en caliente mediante `diffHotRoutingParams` -> `LiveParamOp::FxGridParam` -> cola SPSC del `BlockRenderer` -> cola SPSC del `GraphRuntime`; no recompilan ni publican plan.
- Los cambios estructurales (nodos, conexiones, bypass de dispositivo/nodo, metadatos no visuales, automatizacion) construyen un renderer/plan nuevo fuera de RT. `WasapiEngine` publica el snapshot por canal lock-free y mantiene el renderer anterior durante un crossfade de 10 ms; los retirados se destruyen en hilo control (reclamacion diferida, contador `retiredAfterFade`).
- `fxgrid.update_node_metadata` es visual-only y evita publicar DSP incluso en `system.batch` si todos los subcomandos son visuales.

## Limites honestos

1. **Transiciones estructurales:** el crossfade de 10 ms no transfiere estado interno DSP (colas de delay/reverb/filtros) entre planes; puede haber discontinuidad audible en cambios estructurales durante reproduccion. Los hot params si preservan estado.
2. **Plugins VST3/CLAP:** `fx.plugin` ejecuta hosts in-process existentes. Los plugins de terceros pueden asignar memoria, bloquear o usar hilos propios; la garantia 0 allocs/frees solo cubre la ruta nativa sin plugins. `PluginRuntimeV2` usa un buffer temporal en pila y un `std::string` de error en proceso (deuda documentada para fases de plugin suite).
3. **Feedback:** solo causal por bloque (`feedback=true`, `feedbackGain in [-1,1]`); no es sample-accurate.
4. **Editores de plugins:** abrir editor nativo dentro de FX Grid devuelve error explicito; la edicion de parametros normalizados `param1..param8` si funciona.
5. **Telemetria:** Peak/RMS/GR/waveform son reales; no se publica espectro porque no existe analizador FFT en este camino. La UI muestra `Sin motor/telemetria` cuando `available=false`.
