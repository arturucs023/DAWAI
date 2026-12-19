# GRAPH_RUNTIME_AND_LATENCY — Runtime RT, buffers, latencia y publicación (Fase 2B.4)

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Fecha:** 2026-12-18
- **Estado:** implementado en `src/graph/GraphRuntime.{hpp,cpp}`, `GraphCompiler.cpp`, `GraphPublication.{hpp,cpp}` y `src/dsp/DspPrimitives.{hpp,cpp}`.
- **Alcance:** runtime propio de `dawgraph` validado con callback simulado (hilo de test/demo), no integrado aún en `WasapiEngine`/`BlockRenderer` ni en el proyecto v7. No se ha usado WASAPI real en 2B.4.

---

## 1. Contrato del runtime

### 1.1 Ciclo de vida

| Fase | Método | Qué hace | Dónde |
|---|---|---|---|
| Preparación | `GraphRuntime::prepare(plan, options, error)` | Valida que el plan exista; asigna buffers alineados 64 B, almacenamiento de eventos, buffers de feedback, líneas de compensación, estado de nodos, cola SPSC y átomos de analizadores. | Hilo control/offline, **fuera de RT**. |
| Proceso | `process(RuntimeBlockContext)` | Procesa `frames` (0..`maxBlockFrames`) desde `startSample` absoluto ≥ 0, escribe `outputStereo` interleaved. | Callback RT/simulado. |
| Reset | `reset()` | Reinicia estado DSP, delays, feedback, eventos, parámetros base a valores iniciales, cola, analizadores y telemetría. | Control/offline, sin proceso concurrente. |
| Liberación | Destructor (`~GraphRuntime`/borrado de `PublishedGraph`) | Libera todos los recursos. | Fuera de RT (en control tras reclamar). |

`RuntimeBlockContext`: `frames`, `startSample`, `inputStereo` opcional, `inputMono` opcional, `outputStereo` obligatorio. Si `frames<0`, `frames>maxBlockFrames`, `startSample<0` u `outputStereo==nullptr`, `process()` devuelve `false` e incrementa `blockSizeViolations` sin tocar el estado de audio. `frames==0` devuelve `true` y cuenta una llamada.

### 1.2 Reglas RT del camino propio

En `process()` (runtime y nodos nativos):

- **Sin asignaciones ni liberaciones dinámicas.**
- **Sin locks/mutex** (solo átomos y cola SPSC).
- **Sin strings, JSON, IO, IPC, logging bloqueante, GUI ni espera de otros hilos.**
- **Sin crecimiento de buffers:** todo buffer tiene tamaño fijo de `prepare`.
- **Sin destrucción de nodos/planes.**
- Se permiten operaciones aritméticas, bucles, copias de bloques y actualizaciones atómicas de telemetría.

Verificación real: `tests/tst_graph.cpp` y `dawgraph-demo` sobrescriben `operator new/delete` (incluidas variantes alineadas) y activan un contador `thread_local` alrededor de `poll()` + `process()`; el resultado registrado es **0 allocations / 0 deallocations** en los escenarios medidos (demo principal, PDC, feedback, eventos, publicación concurrente, límites y benchmarks de 16/64/256/1024 nodos). `RuntimeTelemetry.bufferGrowthEvents` es siempre 0 por diseño. `enableTiming=false` evita incluso la lectura del reloj en benchmarks de publicación; con `enableTiming=true` se mide con `steady_clock` dentro del callback (operación no bloqueante, pero opcional).

**Límite honesto:** esta garantía cubre el runtime propio y los nodos nativos de 2B.4. No se ha validado con WASAPI real ni con plugins externos; los plugins VST3/CLAP pueden tener locks/asignaciones propios y no se integran como nodos en esta fase.

---

## 2. Planificación de buffers

El compilador (`GraphCompiler.cpp`) genera un `BufferSlotPlan` para cada buffer float compartido:

1. Cada puerto de salida float (`Audio*`, `Control`, `Modulation`, `Pitch`) recibe un slot. Los puertos de evento usan un `EventBufferPlan` independiente (`capacity = maxEventsPerBlock`).
2. Se calcula `lastUseOrder` de cada puerto de salida = máximo orden topológico de sus consumidores (y el propio orden del productor para captura de feedback). Los consumidores leen el buffer de salida del productor en modo **solo lectura compartida**; las entradas sin conexión no leen buffer.
3. Al recorrer los nodos en orden topológico, un puerto de salida reutiliza el primer slot cuyo `lastUseOrder < ordenActual`; si no, crea un slot nuevo. Se registra `reuseCount`, `buffersReusedCount` y los puertos asignados para diagnóstico.
4. Cada slot reserva `maxBlockFrames * maxChannels * sizeof(float)` con alineación de 64 bytes (`operator new(..., std::align_val_t{64})`). `maxChannels` es el máximo entre puertos que comparten slot.
5. No se hace procesamiento in-place ni alias entre entrada y salida: cada nodo escribe su(s) puerto(s) de salida en slots propios y lee entradas en solo lectura. Esto evita aliasing incorrecto; la evaluación de in-place queda para optimizaciones futuras.
6. Buffers adicionales planificados y contados en `memoryEstimateBytes`:
   - **Feedback:** doble buffer por arista (`current`/`next`), `2 * maxBlockFrames * width * 4` bytes.
   - **Compensación de latencia:** histórico de `delaySamples * width` + scratch de `maxBlockFrames * width` por arista compensada.
   - **Eventos:** `maxEventsPerBlock * sizeof(MidiEvent)` por puerto de salida de evento.
   - **Estado de nodos:** estimación de buffers internos (p. ej. `dsp.delay` reserva 2000 ms al sample rate de `prepare`, `dsp.lookahead_gain` reserva `latencySamples`, sinks de evento su buffer de captura).
7. Si `memoryEstimateBytes > maxMemoryBytes` (defecto 64 MiB), la compilación devuelve `GRAPH_MEMORY_LIMIT_EXCEEDED` con desglose (`bufferBytes`, `eventBytes`, `feedbackBytes`, `compensationBytes`, `nodeStateBytes`).

Diagnóstico de ejemplo (demo, cadena de 1024 nodos): 2 slots, 1021 reutilizaciones, 270 336 bytes estimados, 0 allocs en proceso.

---

## 3. Compensación de latencia (PDC)

### 3.1 Modelo

- Cada nodo declara una latencia en muestras mediante su descriptor: fija (0 en los nodos nativos salvo `dsp.lookahead_gain`, cuya latencia es el parámetro estructural `latencySamples`) o eliminada por bypass (`pass_through_zero_latency`).
- El cálculo se hace sobre el DAG de aristas **no-feedback** y solo propaga latencia por puertos de **audio**:
  - `inputArrival[nodo] = max(outputArrival[fuente])` sobre conexiones de audio entrantes no-feedback (0 si no hay).
  - `outputArrival[nodo] = inputArrival[nodo] + latency[nodo]`.
  - Para cada arista de audio no-feedback `src→dst`: `delay = inputArrival[dst] - outputArrival[src]` (≥ 0); si PDC está activo y `delay > 0`, se crea una línea de compensación en esa arista. Si el nodo destino tiene varias ramas, todas se alinean a la llegada máxima antes de procesarlo.
  - `outputLatencySamples = max(outputArrival[nodo])` sobre nodos `io.audio_output`; se limita por `maxLatencySamples` (defecto 192 000 muestras) → `GRAPH_LATENCY_LIMIT_EXCEEDED`.
- **Delay creativo vs latencia de procesamiento:** `dsp.delay` declara latencia 0 porque la vía seca no se retarda; su eco es un efecto creativo intencionado y **no** lo elimina ni compensa el PDC. `dsp.lookahead_gain` representa latencia de procesamiento compensable.
- **PDC desactivado:** si `doc.processing.pdcEnabled=false` o `CompileOptions.applyPdc=false`, no se insertan líneas de compensación; las ramas quedan desalineadas y se conserva el diagnóstico de llegada/latencia máxima. `CompiledGraph.pdcEnabled` refleja el estado efectivo.
- **Cambios dinámicos de latencia:** `latencySamples`/parámetros de latencia son `requiresRecompile`; `stageParameterChange` los rechaza con `GRAPH_PARAM_REQUIRES_RECOMPILE`. Cambiar la latencia exige compilar y publicar un plan nuevo; no hay compensación dinámica dentro de un plan.
- **Ciclos:** las aristas `feedback` se excluyen del cálculo de PDC; el retardo de bloque del feedback es causal y no se compensa. En grafos con feedback el PDC se aplica solo al resto del DAG; no se promete alineación a través de ciclos.

### 3.2 Verificación con impulso

Grafo `demo.pdc` (`graphs/pdc_impulse.graph.json`):

- `io.audio_input → dsp.splitter`.
- Rama corta: `dsp.gain` (`gainDb = -6.0206 dB` → 0,5), latencia 0.
- Rama larga: `dsp.lookahead_gain` (`latencySamples=16`, `gainDb=0` → 1,0), latencia 16.
- Ambas a `dsp.mixer → io.audio_output`.

Resultado compilado: `outputLatencySamples=16`, una `CompensationDelayPlan` de 16 muestras en la rama corta. Con impulso unitario en `inputStereo` muestra 0:

- `output[0] = 0.0` (no hay fuga temprana).
- `output[16] = 1.5` (0,5 + 1,0 alineados).
- `wav/pdc_impulse.wav` exportado y analizado (peak 1.5).
- Con bypass del nodo con latencia: latencia efectiva 0, sin compensación, ambos impulsos en muestra 0 (`1.5`).
- Con PDC desactivado: sin líneas de compensación; 0,5 en muestra 0 y 1,0 en muestra 16 (desalineadas por diseño).

---

## 4. Feedback soportado (2B.4)

- **Modelo implementado:** feedback de **audio** exclusivamente, con retardo de **un bloque** (block-delay feedback). Una conexión `feedback=true` debe:
  - Ser de un puerto de audio a otro de misma compatibilidad/canales.
  - Formar parte de un ciclo en el grafo original (`GRAPH_FEEDBACK_EDGE_NOT_IN_CYCLE` si no).
  - Tener `feedbackGain` finito en `[-1, 1]` (`GRAPH_FEEDBACK_GAIN_OUT_OF_RANGE`).
- En compilación, las aristas feedback se eliminan del grafo usado para orden topológico; si queda algún ciclo sin arista feedback se rechaza (`GRAPH_CYCLE_NOT_ALLOWED`). El runtime lee el buffer `current` (salida del bloque anterior escalada por `feedbackGain`) durante el bloque actual, captura la salida actual en `next` tras procesar el nodo fuente y al final del bloque intercambia ambos buffers.
- **Precisión:** es retardo de un bloque de `frames` muestras, no sample-accurate; cambiar el tamaño de bloque cambia la semántica temporal. No se afirma precisión de muestra.
- **No soportado en 2B.4:** feedback de modulación/control/eventos (`GRAPH_UNSUPPORTED_FEEDBACK`), retardo de una muestra, retardos largos dentro del lazo (más allá del nodo `dsp.delay` como procesador), feedback polifónico/por voz. Se documentan como líneas futuras.
- **Inestabilidad:** un lazo con ganancia efectiva ≥ 1 puede crecer; el validador limita `feedbackGain` pero no analiza la ganancia del resto del lazo. El runtime sanitiza valores no finitos/subnormales a 0 y los contabiliza (`nonFiniteSamplesSanitized`, `denormalFlushes`) sin recortar valores finitos válidos ni ocultar crecimiento finito.
- **Prueba:** `demo.feedback` con constante 1 → ganancia 0,25 → mixer con feedback `gain=0.5` produce por bloques de 4 muestras: 0,25 → 0,375 → 0,4375 → 0,46875 (recurrencia exacta verificada en `tst_graph` y demo).

---

## 5. Eventos musicales/MIDI

- Representación: `MidiEvent { sampleOffset (0..frames-1), kind (NoteOn/NoteOff/ControlChange), channel, data1, data2 }`; las listas por puerto de evento tienen capacidad `maxEventsPerBlock`.
- `event.midi_source`/`event.musical_source` generan NoteOn/NoteOff periódicos deterministas a partir de `startSample` absoluto, `intervalSamples` (mín. 2) y `gateSamples` (limitado a `interval-1`), con offsets exactos dentro del bloque. `event.*_sink` captura eventos (admite varias conexiones de entrada en orden determinista de conexión).
- **Límite y overflow determinista:** al llenarse la lista se descarta lo más nuevo (drop-newest), se incrementan `eventOverflows`/`droppedEvents` y se registra `sinkDroppedEvents`. Para no dejar notas colgadas:
  - Una fuente que no puede emitir un NoteOff de una nota activa marca un NoteOff pendiente y lo intenta emitir al inicio de bloques siguientes (offset 0).
  - Un sink que descarta un NoteOff de una nota activa lo marca pendiente y lo sintetiza al inicio del siguiente bloque con espacio disponible.
  - Un NoteOn descartado no activa ninguna nota.
- **Precisión:** los `sampleOffset` de eventos son exactos dentro del bloque (no se cuantizan a frontera de bloque); el consumidor (futuro instrumento/sampler) decide cómo aplicarlos. No es un secuenciador MIDI completo ni implementa MPE/aftertouch/CC completos.

---

## 6. Automatización, modulación y suavizado

- Automatización por `AutomationLane(nodeId,paramId,points)`: tras expansión/compilación se resuelve al nodo/parámetro finales; `points.timeMs` se convierte a muestras al `sampleRate` de `prepare`. Evaluación por muestra: hold antes del primer punto y después del último; tramos `linear` o `step`. Debe ser un parámetro `automatable`; los valores se validan en rango y orden.
- Modulación: las señales `Control` [0,1] y `Modulation` [-1,1] se transmiten como buffers float por bloque; los adaptadores convierten explícitamente. Solo `dsp.gain.gainDb` (depth 12 dB) y `control.lfo.depth` (smoothing 10 ms) son modulables en 2B.4; `gainMod` se evalúa por muestra con clamp al rango del parámetro y suavizado de 5 ms.
- Suavizado: `SmoothedValue` por parámetro, un polo por muestra; al alcanzar el destino hace snap para evitar colas infinitas. Los parámetros con `requiresRecompile` no son automatizables/modulables.
- Los cambios de parámetro por control (`stageParameterChange`) usan una cola SPSC de 256 entradas trivially-copyable; si está llena se rechaza con `GRAPH_PARAMETER_QUEUE_FULL` y se incrementa `parameterQueueOverflows`. Se drenan al inicio de cada bloque.
- Pruebas: rampa de automatización a 8 kHz (10 ms = 80 muestras): muestra 0 = 1.0, muestra 40 = 0.7071, muestra 80/119 = 0.5, idéntico con bloques de 7/17/120 y tras `reset()`; suavizado de ganancia converge a -6.0206 dB sin salto inicial; modulación ±12 dB y LFO real acotado.

---

## 7. Publicación en caliente, propiedad y reclamación diferida

### 7.1 Componentes

- **`PublishedGraph`:** `{ shared_ptr<const CompiledGraph> compiled; unique_ptr<GraphRuntime> runtime; function<void()> destructionObserver; }`. El observador es solo para tests/evidencia; se invoca en el destructor fuera de RT.
- **`preparePublishedGraph(compiled, runtimeOptions, error)`:** crea y prepara el runtime fuera de RT.
- **`GraphPublicationManager` (control):** envuelve un `daw::audio::SnapshotChannel<PublishedGraph>`, serializa productores con un mutex fuera de RT y expone `publish(next, timeoutMs, retiredOut, error)`, `close()`, `stats()`, `reclaimAfterConsumerExit()`.
  - `publish` incrementa `attempted`; si está cerrado o el plan es inválido → rechazo (`rejected`). Si el canal no puede ofrecer (oferta previa en vuelo) → rechazo. Si el consumidor no adopta antes del timeout → retira la oferta si aún no fue tomada, devuelve `false` con error de timeout, incrementa `rejected`/`timeouts` y el llamador conserva ownership de `next`. Si se adopta, devuelve `true`, transfiere ownership al consumidor y entrega el plan anterior en `retiredOut` para que el hilo de control lo destruya. Estadísticas: `attempted`, `succeeded`, `rejected`, `timeouts`, `retiredDelivered`, `consecutiveAdoptions`.
- **`GraphRenderPort` (consumidor/RT):** `poll()` en frontera de bloque intercambia el puntero activo sin bloquear ni asignar; `active()`; `processBlock()`; `exit()` entrega el activo al canal (`consumerExit`). El consumidor nunca destruye planes.
- **Reclamación:** tras detener el consumidor y llamar `exit()`, `reclaimAfterConsumerExit()` extrae `exitReturn`, `returned` y `offer` pendientes como `unique_ptr<PublishedGraph>` para destruirlos en control. `stats.retiredDelivered` cuenta los planes antiguos devueltos por `publish`.

### 7.2 Flujo

```mermaid
sequenceDiagram
    participant C as Control (GraphPublicationManager)
    participant SC as SnapshotChannel (SPSC)
    participant R as RT (GraphRenderPort)
    C->>C: editar modelo + validar + compilar
    C->>C: preparePublishedGraph(next) [alloc fuera RT]
    C->>SC: publish(next, timeout): offer=next
    loop cada bloque RT
        R->>SC: poll(): offer.exchange(nullptr)
        alt había oferta
            SC-->>R: nuevo PublishedGraph*
            R->>SC: returned=old; adopted++
        end
        R->>R: processBlock(activo)
    end
    SC-->>C: publish devuelve old (retiredOut)
    C->>C: destruir old en hilo control
    Note over R: al terminar: consumeExit(active)
    C->>SC: reclaimAfterConsumerExit() -> destruir en control
```

### 7.3 Políticas y límites

- **Publicaciones consecutivas/ráfagas:** el manager serializa; cada `publish` espera la adopción del siguiente bloque del consumidor. No se acumulan más de una oferta pendiente (cola acotada implícita de 1). En la demo se encadenan 40 publicaciones consecutivas además del cambio de topología inicial; todas se adoptan y los planes retirados se destruyen en el hilo de control.
- **Cambios durante compilación/cierre:** `CompileOptions.cancelRequested` permite cancelación cooperativa (`GRAPH_COMPILE_CANCELLED`) sin producir plan; si el publicador se cierra, `publish` rechaza nuevas ofertas. La destrucción de un plan retirado se comprueba en el hilo de control mediante `destructionObserver` (thread hash) en tests/demo.
- **Estado de nodos entre planes:** en 2B.4 **no hay transferencia de estado**: un plan nuevo arranca con fases/delays/feedback/analizadores a cero. La identidad estable (`expanded nodeId`, `typeId`, `typeVersion`) y los parámetros recompilados desde el modelo quedan disponibles para futuras políticas opt-in de conservación de estado. Un cambio de topología o de parámetro publicado en caliente puede producir discontinuidad audible; no se afirma que sea inaudible.
- **Crossfade/rampa:** evaluado y **no implementado** en 2B.4. La adopción es en frontera de bloque. No se presentan pruebas de inaudibilidad.
- **Cambio de latencia entre planes:** se recalcula el plan; no hay compensación dinámica entre el plan antiguo y el nuevo. La frontera de bloque es el único punto de cambio.
- **Timeout de publicación:** si no hay consumidor o está bloqueado, `publish` falla y el plan nuevo no se instala; el plan activo permanece. `GraphPublicationManager::~GraphPublicationManager` no libera un consumidor vivo; el llamador debe garantizar el orden cierre/detención→exit→reclaim.

---

## 8. Telemetría y análisis ligero

`RuntimeTelemetry` (snapshot con átomos, `runtimeTelemetryToJson`):

- `processCalls`, `framesProcessed`, `nodesProcessed`
- `eventOverflows`, `droppedEvents`
- `nonFiniteSamplesSanitized`, `denormalFlushes`
- `parameterChangesApplied`, `parameterQueueOverflows`
- `blockSizeViolations`, `bufferGrowthEvents` (siempre 0), `feedbackCopies`
- `timingEnabled`, `totalProcessNs`, `lastProcessNs`, `maxProcessNs`

`GraphRuntime::analyzerMetrics(nodeIndex)` devuelve Peak, RMS (sobre todas las muestras de ambos canales acumuladas) y número de muestras del último `reset()`; se actualiza por bloque en átomos desde `analysis.passthrough` (sin FFT, LUFS ni análisis espectral en RT). `copyCapturedEvents(nodeIndex)` y `sinkDroppedEvents(nodeIndex)` se usan tras procesar (en offline o con el consumidor detenido).

La demo exporta además el WAV a Float32 y lo analiza con `daw::audio::analyzeWav` (pico, RMS, LUFS integrado, true peak, frecuencia dominante, clipping) como **análisis real de archivo fuera de RT**; el informe no se presenta como Musical Intelligence Engine completo.

---

## Actualizacion Fase 2B.6 (2026-12-19)

FX Grid anade latencias por parametro/fijas y PDC interno por aristas, sidechain externo via `RuntimeBlockContext::sidechainStereo`, telemetria por nodo (peakL/R, RMS, clipping, GR, waveform 256 en osciloscopio) y `takeAnalyzerMetrics` de ventana.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
