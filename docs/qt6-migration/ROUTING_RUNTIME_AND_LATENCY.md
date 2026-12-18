# Runtime de routing, actualización en caliente, transiciones y latencia (Fase 2B.5)

- **Runtime:** `src/audio/Render.cpp` (`BlockRenderer`), `src/audio/Wasapi.cpp` (`WasapiEngine`), `src/audio/RoutingPlan.cpp` (`diffHotRoutingParams`)
- **Publicación:** `SnapshotChannel` (2B.1/2B.4) + cola SPSC de parámetros + crossfade 10 ms
- **Mismo camino:** reproducción WASAPI y `renderProject` offline usan `BlockRenderer::renderBlock` con el mismo plan compilado

## 1. Publicación de cambios: tres caminos

El `Dispatcher` ejecuta `afterMutation()` tras cada mutación (salvo lecturas y `routing.update_node_metadata` solo visual). `WasapiEngine::publish(project)` decide:

### 1.1 Solo visual (sin DSP)

`routing.update_node_metadata` (o un `system.batch` compuesto solo por él) no llama a `afterMutation()`; no construye plan, no toca el renderer, no cambia fingerprint ni latencia. Incrementa revisión/undo y emite ChangeSet `routing` con el nodo actualizado.

### 1.2 Hot params (sin reconstruir plan)

`diffHotRoutingParams(before, after, changes)` devuelve `true` solo si:

- no cambian metadatos globales (id, nombre, `nextId`, tempo, compás, sampleRate, loop, `pdcEnabled`);
- mismo número/orden/estructura de pistas **no hot** (id, kind, name, color, groupId, monitor, instrumento, efectos y parámetros de efectos — ignorando `sidechainTrackId`, que es proyección —, clips/notas, automatización);
- misma topología de routing: `schemaVersion`, `graphId`, `nextConnectionSeq`, nodos (id/kind/trackId) y conexiones (id/source/target/kind/enabled/targetEffectId);
- y al menos/únicamente cambian parámetros permitidos:
  - `Track.gainDb` → `LiveParamOp::TrackGainDb`
  - `Track.pan` → `TrackPan`
  - `Track.mute` → `TrackMute`
  - `Track.solo` → `TrackSolo`
  - `masterGainDb` → `MasterGainDb`
  - `RoutingConnection.gainDb` → `EdgeGainDb` (por `edgeId`)
  - `RoutingConnection.sendMode` → `EdgeSendMode` (por `edgeId`)

En ese caso `WasapiEngine::publishHotParameters` traduce los cambios a `LiveParamOp`, los encola en el renderer activo y actualiza `apiProject_`. **No** se crea `BlockRenderer`, no se compila plan, no cambian `fullPublications` ni `topologyTransitions`; incrementa `hotParameterUpdates`.

Los comandos de UI que producen hot params incluyen `mixer.set_gain_db`, `mixer.set_pan`, `mixer.set_mute`, `mixer.set_solo`, `mixer.set_master_gain`, `routing.set_send_gain` y `routing.update_connection`/`set_send_mode` cuando no alteran topología. `routing.set_connection_enabled`, `routing.connect/disconnect`, `create_bus/return`, cambios de efectos/automatización/clips/instrumentos o `set_connection_enabled` que cambie topología → publicación completa.

### 1.3 Publicación completa / cambio de topología

Cualquier otro cambio (incluidos nodos/aristas nuevos, efectos, automatización, clips, sample rate, PDC, plugins) llama a `WasapiEngine::publishSnapshot`:

1. En el hilo de control (nunca RT) crea y prepara un **nuevo** `BlockRenderer` con `init(project, sr, ch, ...)`; si falla, conserva el renderer y el proyecto anterior (error `PUBLISH_FAILED`/rollback).
2. Publica el snapshot compilado en `SnapshotChannel` (SPSC lock-free).
3. El hilo RT adopta el nuevo renderer en frontera de bloque (`channel_.poll(renderer)`), hace `seekSample(localPos)` para conservar posición y:
   - si estaba reproduciendo: mantiene el renderer anterior como `fadeRenderer` durante **10 ms** (`fadeLengthFrames = sr/100`) con mezcla de potencia constante `sqrt(t)` (nuevo) + `sqrt(1-t)` (anterior), y devuelve el anterior por cola lock-free al terminar;
   - si estaba detenido: devuelve el anterior inmediatamente para reclamación.
4. El hilo de control drena la cola de retirados (`popFadeReclaimed`), los destruye fuera de RT y actualiza `retiredAfterFade`; `pendingRetired` expone cuántos siguen pendientes de reclamación.
5. Si ya existía un crossfade anterior (cambio muy rápido), el renderer de fade previo se devuelve para reclamación y se reemplaza por el actual.
6. `fullPublications` y `topologyTransitions` cuentan publicaciones completas; `activeFadeFrames`/`activePlanFingerprint` muestran el estado real.

**Límite honesto:** la transición de topología es una conmutación segura entre renderers independientes con crossfade de 10 ms. **No** transfiere estado DSP (voces, delays, filtros, compresores, buffers de plugin) entre planes; no es inaudible ni sample-accurate, y con cambios de PDC la latencia de salida puede variar (se publica `outputLatencySamples` del plan activo). Cambios de automatización, efectos o clips también siguen esta ruta.

### 1.4 Si la publicación falla

`Dispatcher` hace rollback del proyecto lógico y devuelve `PUBLISH_FAILED`; el renderer anterior sigue activo (verificado en tests y demo de publicación inválida).

## 2. Hot path RT y cola SPSC

- **Cola:** `LiveParamOp` ring de `kLiveParamQueueCapacity = 1024` entradas (potencia de 2), productor control (`stageLiveOps`/`enqueueLiveOp`), consumidor RT (`drainLiveOps()` al inicio de cada `renderBlock`).
- **Operaciones:** `TrackGainDb`, `TrackPan`, `TrackMute`, `TrackSolo`, `MasterGainDb`, `EdgeGainDb`, `EdgeEnabled`, `EdgeSendMode`; cada una referencia índice de pista/arista o id resuelto en control.
- **Suavizado:** 5 ms (`liveSmoothingSamples = max(1, sr/200)`) con rampas lineales por muestra en ganancia de pista/master/arista y pan; mute/solo se aplican en el siguiente bloque (sin rampa). La cola se consume al inicio del bloque; si está llena, `stageLiveOps` rechaza sin bloquear ni asignar.
- **Observabilidad:** `liveParameterOpsApplied` cuenta ops aplicadas en RT; `hotParameterUpdates` cuenta publicaciones hot; `hotSmoothingMs=5`; `lastCallbackUs`, `maxCallbackUs`, `callbacks`, `callbackOverruns` y `callbackBudgetUs` se publican en `routingEngineInfo`. La UI muestra estos datos reales (sin animación falsa).

## 3. Requisitos RT y estado real

### 3.1 Garantías verificadas

- `BlockRenderer::init` y `WasapiEngine::publishSnapshot` construyen/preparan todo fuera del hilo de audio.
- `WasapiEngine` crea `scratch` y `fadeScratch` antes del bucle RT; en el callback no asigna para la ruta nativa (salvo crecimiento defensivo si `avail > bufferFrames`, no esperado). El crossfade usa `fadeScratch` preasignado; la retirada usa cola lock-free y `delete` solo en control (`flushPendingCleanup`).
- `CompressorProcessor` preasigna `sidechainBuffer` (`reserve(8192*2)`) en `init`/`prepare`; `setSidechainBuffer` copia sin asignar ni limpiar; `reset()` no libera capacidad. En `renderBlock`, la ruta sidechain usa `sidechainBuffer` preasignado y solo llama a `assign` si el bloque excede la capacidad preasignada (no ocurre con bloques normales; `preallocFrames = max(8192,64)`).
- `t30BlockRendererHotPathSimulatedOnBlockRenderer` activa un detector global de `operator new/delete` por hilo y mide **0 allocs / 0 frees** en varios `renderBlock` de estado estacionario con pistas, bus, send y sidechain; también verifica cola llena (rechazo sin bloquear) y aplicación de ops.
- `tst_routing_live` mide en WASAPI real: `callbackOverruns` y `callbacks`, cambios hot sin `fullPublications`, transición de topología con `retiredAfterFade`, `pendingRetired=0` tras drenar y niveles reales.

### 3.2 Limitaciones honestas (no ocultas)

1. **Plugins CLAP/VST3:** la ruta de instrumentos/efectos plugin conserva el código legacy (`pluginTracks`); puede asignar vectores por bloque (`evts`, `fxParams`, `activePitches`) y el propio plugin puede asignar/bloquear internamente. No se declara 0 allocs ni RT-safety universal para plugins de terceros en 2B.5. La instrumentación RT se aplica a la ruta nativa.
2. **Ruta legacy de voces/efectos internos:** los efectos nativos internos (`EffectChain`) se reutilizan sin migrarlos a `dawdsp`; el wrapper de cadena y el compresor están preparados, pero no se afirma que cualquier combinación de efectos/plugins cumpla 0 allocs.
3. **Cola SPSC llena:** las ops rechazadas no se reintentan automáticamente; el estado del motor converge en la siguiente publicación completa o comando aplicado; la UI/motor no debe asumir entrega garantizada bajo saturación extrema (>1024 ops pendientes).
4. **Crossfade de topología:** 10 ms, sin transferencia de estado ni promesa de inaudibilidad; los cambios de topología durante reproducción pueden producir un leve artefacto/transición audible y la latencia de salida puede cambiar con el nuevo plan.
5. **Primer bloque tras iniciar WASAPI:** `WasapiEngine::start` crea buffers antes de `Start()`; cualquier crecimiento defensivo de buffers en el callback solo ocurriría si el dispositivo entrega un bloque mayor que el máximo asumido.

## 4. PDC y latencias

- **Latencia de cadena por nodo:** `trackLatencySamples(track, sampleRate)` = suma de lookahead de compresores (`lookaheadMs * sr/1000`) + latencia de instrumentos/efectos plugin VST3/CLAP (cacheada por escaneo). EQ y delay (vía seca) = 0.
- **PDC por arista:** `GraphCompiler` calcula `compensationDelaySamples = inputArrival(destino) - outputArrival(origen)` cuando `pdcEnabled` y `>0`. `routing.get_latency` expone `nodes[{order,nodeId,typeId,latencySamples,inputArrivalSamples,outputArrivalSamples,kind,trackId}]` y `connections[{id,source,target,compensationDelaySamples}]`.
- **Salida:** `outputLatencySamples` = `outputArrival` del nodo master (p. ej. compresor con lookahead 10 ms a 48 kHz → 480 muestras + latencias aguas arriba).
- **Sidechain:** el `inputArrivalSamples` del nodo destino incluye la llegada de la fuente sidechain (calculada en `GraphCompiler` porque el puerto `sidechain` es de audio); en `BlockRenderer`, si un nodo `Track` tiene `inputDelaySamples>0` (llegada máxima > 0) se retrasa su entrada antes de la cadena para alinear fuentes con distinta latencia; las aristas sidechain también reciben `compDelaySamples` cuando procede. `t15SidechainPdcArrivalAlignment` cubre fuente lenta destino rápido y fuente rápida destino lento.
- **PDC desactivada (`pdcEnabled=false`):** el plan expone la latencia real (`latencySamples`) pero ninguna arista lleva compensación (`compensationDelaySamples=0`) y `inputDelay` no se aplica.
- **Delays creativos:** no se compensan (nota explícita en `routing.get_latency`).
- **Monitorización/dispositivo:** la latencia de salida WASAPI/monitorización es independiente del plan de routing; el motor reporta `outputLatencySamples` del plan y `callbackBudgetUs` según el periodo del dispositivo.

## 5. Telemetría de niveles y motor

`BlockRenderer` asigna un `LevelMeta` por nodo de routing en orden topológico con arrays atómicos `peakL/peakR/rms/clipped`. `updateLevels` se invoca para cada nodo procesado (fuentes, buses/returns, master) y guarda el máximo del bloque; `routingLevels()` devuelve una instantánea copiada bajo control. `WasapiEngine::routingLevelsJson()` añade `available`, `playing`, `sampleRate`, `device` y `levels[]`; `routing.get_levels` la sirve por Dispatcher. Sin motor en vivo devuelve `available:false` con motivo honesto.

## 6. Métricas medidas (Release, host Windows 11, WASAPI 48 kHz, 2026-12-18)

Fuente completa: `docs/qt6-migration/phase2b5/benchmarks/bench_routing.json`, `demo_routing.json`, `logs/`.

- **Demo real (8 nodos, 11 conexiones, compresor lookahead 10 ms):** `outputLatencySamples = 480` (10.00 ms); `callbackOverruns=0`. Batch visual de layout: revisión 23→24 y motor sin cambios (`fullPublications` 23→23, `hotParameterUpdates` 1→1, `topologyTransitions` 23→23). Hot params (send + track gain): `fullPublications` 23→23, `topologyTransitions` 23→23, `hotParameterUpdates` 4→6, `liveParameterOpsApplied` 3→5. Topología en vivo (crear Live Bus + conectar send): `fullPublications` 23→25, `topologyTransitions` 23→25, `retiredAfterFade` 23→25, `pendingRetired=0` tras drenar; audio sigue reproduciendo; tras la conexión posterior de Live Follow el proyecto queda en 8 nodos/11 conexiones y `callbackOverruns=0` en toda la corrida (`callbacks=1154` al final, `maxCallbackUs=312.2`).
- **Benchmark de proceso real (16 nodos, 18 conexiones):** 3 s de reproducción con 25 actualizaciones hot vía MCP (~120 ms) → `callbacks` 14→311, `hotParameterUpdates` 0→25, `fullPublications` 45→45, `topologyTransitions` 45→45, `liveParameterOpsApplied` 24, `callbackOverruns=0`, `maxCallbackUs=282` µs (presupuesto 10 000 µs); 16/16 nodos con señal real; CPU del proceso Studio 35.3 % durante la reproducción+medidores; 216 frames en 3.03 s (71.3 fps medios, p95 intervalo 46.6 ms).
- **Latencia MCP→GUI observable:** `routing.set_send_gain` media 28.4 ms, p50 24.6 ms, p95 44.6 ms, max 46.4 ms (incluye sondeo del arnés de validación cada ~15 ms; round-trip MCP medio 1.6 ms, p95 1.8 ms); hot updates MCP durante playback media 1.57 ms, p95 1.84 ms. Live Follow a nodos alternos media 39.3 ms, p95 54.2 ms.
- **Frames reales del Scene Graph (`frameSwapped`):** zoom interactivo 2 s → 91 comandos, 130 frames, 64.2 fps medios, intervalo p95 31.1 ms, CPU proceso 24.1 %, ack medio 22.1 ms; reproducción con medidores + hot params → 216 frames en 3.03 s (71.3 fps), p95 46.6 ms, CPU 35.3 % (render RHI OpenGL + ventana real 1920×1080; no es un benchmark de GPU dedicada). En reposo: 0 frames nuevos (render bajo demanda) y CPU 1.55 % con working set 221.7 MB.
- **Offline vs playback:** mismo `BlockRenderer`; render offline 2 s (96 000 frames) en 29.0 ms con pico real 0.1876 (`wavBytes=384044`).
- **Snapshot / guardado / reapertura (proceso real 16 nodos):** guardar v8 6.91 ms, 18 079 bytes; reabrir 3.76 ms; resync 44.7 ms; reconnect 86.0 ms. Proyecto de referencia 50 pistas/300 clips/20 000 notas: guardar v7 34.86 ms, 2 086 642 bytes; reabrir 97.74 ms; snapshot 101.0 ms; `inspect` 3.39 ms. Escala 1024 nodos v8: construir 22.62 s (2047 comandos con validación por comando), `validate` 23.98 ms, `inspect` 85.24 ms, `describe` 98.57 ms/3 páginas, guardar 25.36 ms (429 635 bytes), reabrir 46.01 ms.

Las cifras exactas de la última corrida están en los JSON de evidencia; este documento describe el comportamiento y las garantías, no sustituye a los logs.
