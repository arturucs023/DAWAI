# LEARNING_GUIDE_PHASE_2B4 — Guía didáctica del Motor Modular `dawgraph`

Esta guía explica desde cero la Fase 2B.4 usando el código real de `src/graph/`, `src/dsp/`, `tests/tst_graph.cpp` y `src/graph/GraphDemoMain.cpp`. No es un texto genérico de teoría: cada concepto se conecta con clases, funciones y pruebas que existen en este repositorio.

---

## 1. Qué es un grafo y por qué DAWAI necesita uno

Imagina una cadena de audio: una fuente (oscilador) se divide en dos caminos; uno pasa por una ganancia y otro por un delay y una ganancia; ambos se suman y el resultado se analiza antes de salir. Eso es un **grafo dirigido**:

- Los **nodos** son procesadores (fuente, gain, delay, mixer, analyzer...).
- Los **puertos** son las entradas/salidas de cada nodo; tienen un **tipo de señal** (audio estéreo, MIDI, modulación...).
- Las **conexiones** (aristas) van de un puerto de salida a uno de entrada compatible.
- Los **parámetros** son los valores configurables de cada nodo (ganancia en dB, tiempo de delay...).

En DAWAI, un grafo no es un dibujo decorativo: el modelo editable (`GraphDocument`) se valida, se compila a un plan (`CompiledGraph`) y se ejecuta en un runtime (`GraphRuntime`). La posición visual de un nodo vive en `metadata` y **no** afecta al sonido. Esta infraestructura servirá después para Routing Grid (2B.5), FX Grid (2B.6) y Sound Grid (2B.7), pero en 2B.4 es independiente del proyecto v7.

Archivos clave:
- Modelo: `src/graph/GraphTypes.hpp`
- Descriptores/registro: `src/graph/NodeRegistry.hpp`, `src/graph/BuiltinNodes.cpp`
- Validación: `src/graph/GraphValidation.cpp`
- Compilador: `src/graph/GraphCompiler.cpp`
- Runtime: `src/graph/GraphRuntime.cpp`
- Publicación: `src/graph/GraphPublication.cpp`
- Serialización: `src/graph/GraphSerialization.cpp`

---

## 2. Grafos dirigidos, DAG, orden topológico, SCC y ciclos

### 2.1 DAG

Un **DAG** (*Directed Acyclic Graph*) es un grafo dirigido sin ciclos: si sigues las flechas nunca vuelves a un nodo ya visitado. La mayoría de cadenas de audio (fuente→ganancia→mixer→salida) son DAG.

### 2.2 Orden topológico

Es una lista de nodos donde cada nodo aparece **después** de todos sus productores. En `GraphCompiler.cpp` se obtiene así:

1. Se ignoran temporalmente las aristas `feedback=true`.
2. Se cuenta el grado de entrada (`indeg`) de cada nodo.
3. Se meten en una cola de prioridad (orden alfabético por `nodeId`) los nodos con `indeg=0`.
4. Se extrae el menor, se añade al orden y se decrementa el grado de sus destinos; los que llegan a 0 entran en la cola.

```cpp
std::priority_queue<std::string, std::vector<std::string>, std::greater<std::string>> ready;
for (const auto& kv : indeg) if (kv.second == 0) ready.push(kv.first);
while (!ready.empty()) {
    std::string u = ready.top(); ready.pop();
    topoOrder.push_back(u);
    for (const auto& v : dagAdj[u]) if (--indeg[v] == 0) ready.push(v);
}
```

El desempate alfabético hace que el plan sea determinista aunque el usuario edite nodos en otro orden. El índice en `topoOrder` es el orden de `CompiledGraph::nodes`.

### 2.3 SCC y ciclos

Los **componentes fuertemente conexos** (SCC) son grupos de nodos donde cada uno puede alcanzar a cualquier otro siguiendo flechas. En 2B.4 no se usa SCC para paralelizar; la detección práctica es:

- Si tras quitar las aristas `feedback` quedan nodos con `indeg>0`, hay un ciclo algebraico → `GRAPH_CYCLE_NOT_ALLOWED`.
- Una arista `feedback` solo se acepta si pertenece a un ciclo real (hay camino de su destino a su origen) y es de audio; si no, `GRAPH_FEEDBACK_EDGE_NOT_IN_CYCLE` / `GRAPH_UNSUPPORTED_FEEDBACK`.

Pregunta de entrevista: *¿Por qué no vale un orden topológico normal para un ciclo con delay?* Porque el orden topológico no existe en un ciclo; hay que romper explícitamente el ciclo con una arista de retardo y modelar el estado del bloque anterior (en 2B.4, un retardo de bloque).

---

## 3. Del modelo al plan compilado

### 3.1 Datos puros vs estado mutable

`GraphDocument` contiene `nodes`, `connections`, `automation`, `subgraphs`, `resources`, `metadata` y `processing`. No tiene punteros a buffers ni estado de ejecución.

`compileGraph()` produce un `CompiledGraph` inmutable:
- `nodes` en orden topológico, con parámetros resueltos (`default` + explícitos) y puertos compilados.
- `connections` con índices de nodo/puerto (no búsquedas de strings en RT).
- `bufferSlots`, `eventBuffers`, `feedbackDelays`, `compensationDelays`.
- `automation` con nodo/parámetro resueltos.
- `outputLatencySamples`, `memoryEstimateBytes`, `buffersReusedCount`, `acousticFingerprint`.

Esto separa **estructura** (inmutable durante el procesado) de **estado DSP** (mutable en `GraphRuntime`).

### 3.2 Expansión de subgrafos

Un subgrafo es una unidad reutilizable definida en `doc.subgraphs`. Una instancia es un nodo con `typeId = "subgraph:gain_stage"`. El compilador expande con un prefijo:

`stage` (instancia en el grafo principal) + `/` + `g` (nodo interno) = `stage/g`.

Los puertos públicos mapean a puertos internos (`publicInputs`/`publicOutputs`) y los parámetros expuestos a parámetros internos (`exposedParameters`). Los overrides pasan por cadenas anidadas (`wrapped → core`). La validación del grafo plano detecta problemas de frontera (por ejemplo, una entrada interna conectada desde dentro y desde fuera a la vez).

Lee `resolveEndpoint()`, `resolveExposedParam()` y `expandDefinition()` en `GraphCompiler.cpp`.

### 3.3 Fingerprint acústico y metadata visual

El compilador calcula un hash FNV-1a de nodos (ID, tipo, versión, bypass, parámetros), conexiones y automatización, **sin** nombres ni metadata. Además `graphAcousticModelHash(doc)` permite comparar el modelo editable antes/después de mover un nodo y evitar recompilar si no cambió nada acústico. En `tests/tst_graph.cpp` (`serialization/presets`) se comprueba que mover `metadata.ui.x` deja el fingerprint y la salida idénticos.

---

## 4. Puertos, tipos de señal y parámetros

### 4.1 Tipos y compatibilidad

`SignalType` incluye `AudioMono`, `AudioStereo`, `AudioMulti`, `Midi`, `MusicalEvent`, `Gate`, `Trigger`, `Pitch`, `Control`, `Modulation`. `checkPortCompatibility()` exige mismo tipo y mismos canales de audio. No hay conversión automática:

- ¿Fuente estéreo a `dsp.gain_mono`? Error `GRAPH_INCOMPATIBLE_PORTS`; usa `adapter.stereo_to_mono`.
- ¿`Control` a `gainMod` (`Modulation`)? Error; usa `adapter.control_to_modulation`.
- ¿`AudioMulti` de 4 canales a uno de 2? Error de canales.

Cada puerto describe dirección, canales, unidad, rango nominal, polaridad, `rate`, `scope`, `updateDivisor`, `multiConnection`, `defaultValue`, `unconnectedBehavior` y semántica opcional (`sidechain`).

### 4.2 Parámetros con significado físico

En `NodeRegistry.cpp`, `ParamDescriptor` guarda tipo (`float/integer/boolean/enum`), unidad (`dB`, `Hz`, `ms`...), rango, defecto, escala (`linear`/`logarithmic`), opciones enum, `automatable`, `modulable`, `modulationDepth`, `smoothingMs` y `requiresRecompile`.

Funciones para estudiar:
- `paramNormalize()` / `paramDenormalize()`: lineal, logarítmica, entero, booleano, enum.
- `validateParamValue()`: tipo, NaN/Inf, rango, enum.
- `paramValueToReal()` / `paramValueFromReal()`.

Ejemplo real: `signal.sine.frequencyHz` va de 1 a 20000 Hz con escala logarítmica y defecto 440. Un agente puede leer `unit:"Hz"` y `scale:"logarithmic"` sin adivinar.

### 4.3 Combinación de valores

En `GraphRuntime.cpp` (`Context::paramReal`):

1. `base` (modelo o cola SPSC).
2. Si hay lane de automatización, se evalúa en la muestra: sustituye al base.
3. Si el parámetro es `modulable`, se suma `clamp(mod,-1,1) * modulationDepth`.
4. Se aplica clamp al rango del descriptor.
5. Se suaviza con `SmoothedValue` (`alpha = 1 - exp(-1/(tau*sr))`) si `smoothingMs > 0`.

Esto responde a: *¿qué diferencia hay entre valor base, automatizado, modulado y efectivo?* El efectivo es el que usa el DSP tras combinar y suavizar.

---

## 5. DSP y procesamiento por bloques

### 5.1 Conceptos básicos

- **Sample rate (`fs`)**: muestras por segundo (48000 en la demo). Un ms son `fs/1000 = 48` muestras.
- **Block size**: número de frames por llamada a `process()`. En la demo principal, 256 frames.
- **Frame vs muestra interleaved**: un frame estéreo tiene dos muestras `[L,R]`; en memoria se usa `frames * channels`.
- **Buffer**: zona de memoria float preasignada.
- **DSP**: procesado matemático de la señal (ganancia, suma, delay, oscilador...).

### 5.2 Primitivas `dawdsp`

`src/dsp/DspPrimitives.{hpp,cpp}` contiene `DelayLine`, `SineOscillator`, `SmoothedValue`, `dbToLinear`, `sanitizeSample` y `measureBlock`. La `DelayLine` es circular: `read()` lee antes de `write()` y `advance()` avanza el índice; para un delay de 16 muestras, un impulso en la muestra 0 sale en la 16.

`sanitizeSample()` solo toca NaN/Inf (→0) y subnormales (→0). No recorta valores finitos >1 (no oculta clipping ni crecimiento válido).

### 5.3 Nodos de referencia

En `BuiltinNodes.cpp`, cada nodo implementa `NodeRuntime` (`prepare`, `reset`, `process`). Ejemplos para leer:

- `GainRuntime`: usa `ctx.paramReal` por muestra cuando hay modulación/automatización; tiene un fast path cuando el parámetro es estable (`paramCanBlockEvaluate`).
- `DelayRuntime`: reserva en `prepare` una `DelayLine` para 2000 ms; en `process` lee dry/wet/feedback por muestra.
- `LookaheadGainRuntime`: reserva una `DelayLine` de `latencySamples`; declara latencia para PDC.
- `AnalyzerPassthroughRuntime`: copia la señal y acumula Peak/suma de cuadrados en átomos.
- `EventSourceRuntime`: calcula eventos periódicos a partir de `startSample` absoluto y emite `MidiEvent` con `sampleOffset`.

---

## 6. Tiempo real, memoria preasignada y publicación

### 6.1 Por qué no asignar en `process()`

`new`/`malloc`, locks, strings, JSON o IO pueden tardar un tiempo impredecible y bloquear el hilo de audio, causando glitches. El runtime de 2B.4:

- Asigna todo en `prepare()`: slots de buffers (64 B alineados), listas de eventos, buffers de feedback, líneas de PDC y estado de nodos.
- Usa una cola SPSC preasignada de 256 cambios de parámetros.
- En `process()` solo hace bucles, copias, aritmética y átomos.

¿Cómo se comprueba que no asigna? En `tests/tst_graph.cpp` y `GraphDemoMain.cpp` se sustituye globalmente `operator new/delete` y se activa un contador por hilo (`t_track=true`) alrededor de `poll()`/`process()`. Si el runtime asignara, `t_allocs` sería >0 y el test fallaría.

### 6.2 Planificación de buffers con liveness

`GraphCompiler.cpp` asigna un slot a cada puerto de salida float. Calcula hasta qué orden topológico se usa cada puerto (`lastUse`). Si un slot ya no se usará (`lastUse < ordenActual`), se reutiliza para otro puerto. Los consumidores leen el buffer del productor en modo solo lectura compartida y no se hace in-place. Ejemplo: una cadena de 5 ganancias reutiliza 2 slots en lugar de 1 por nodo.

La memoria se diagnostica antes de publicar con `compiledGraphDiagnosticsToJson()`. Si supera `maxMemoryBytes`, se rechaza con `GRAPH_MEMORY_LIMIT_EXCEEDED`.

### 6.3 Snapshots y reclamación diferida

`PublishedGraph` contiene un `CompiledGraph` y un `GraphRuntime` ya preparado. `GraphPublicationManager` lo ofrece con `daw::audio::SnapshotChannel`:

```text
Control: prepare(next) -> publish(next) -------------> espera adopción
RT:      poll() en frontera de bloque -> intercambia puntero -> processBlock()
Control: publish devuelve old -> lo destruye en control
RT:      nunca destruye el plano anterior
Consumer exit: port.exit() entrega el activo -> control lo reclama y destruye
```

El canal es SPSC (un productor, un consumidor) y lock-free. El mutex de `GraphPublicationManager` solo serializa hilos de control, nunca se toma en RT.

**Política 2B.4:** no se conserva estado DSP entre planes; un plan nuevo arranca limpio. No hay crossfade; un cambio de topología/parámetro en caliente es en frontera de bloque y puede ser audible. Los tests/demo verifican que no hay allocs, que el plan antiguo se destruye en control y que el nuevo se adopta, no que el cambio sea inaudible.

---

## 7. Latencia y compensación (PDC)

Imagina dos ramas desde un splitter:

- Rama A: ganancia 0,5, latencia 0.
- Rama B: `dsp.lookahead_gain` retrasa 16 muestras y gana 1,0.
- Ambas llegan a un mixer y salida.

Sin PDC, un impulso daría 0,5 en la muestra 0 y 1,0 en la 16. Con PDC, el compilador calcula:

- `inputArrival[mixer] = max(0, 16) = 16`.
- En la arista A→mixer inserta un retardo de compensación de `16 - 0 = 16`.
- En la arista B→mixer, `16 - 16 = 0`.
- `outputLatencySamples = 16`.

Resultado: el impulso sale alineado en la muestra 16 con valor 1,5. La demo (`graphs/pdc_impulse.graph.json`, `wav/pdc_impulse.wav`) y `tst_graph` lo verifican numéricamente.

Un **delay creativo** (`dsp.delay`) declara latencia 0: su eco es intencionado y no se compensa. Para cambiar latencia en caliente, `latencySamples` es estructural (`requiresRecompile`), por lo que hay que recompilar/publicar. En grafos con feedback, las aristas feedback se excluyen de PDC.

---

## 8. Eventos, automatización, modulación y feedback

- **Eventos:** `MidiEvent {sampleOffset, kind, channel, data1, data2}`. Las fuentes generan NoteOn/NoteOff en posiciones absolutas; los sinks capturan listas por bloque. Si se llena el buffer (`maxEventsPerBlock`), se descarta lo nuevo y se reprograman NoteOff pendientes para no dejar notas colgadas. En `tst_graph` hay escenarios de overflow de fuente y de sink con dos fuentes.
- **Automatización:** `AutomationLane` con `timeMs` y valores reales; el runtime convierte a muestras. Prueba real: a 8 kHz, 10 ms = 80 muestras; la ganancia va de 0 dB a -6,0206 dB y en la muestra 40 vale -3,0103 dB (~0,7071). El test compara bloques de 7, 17 y 120 frames y reset.
- **Modulación:** `control.lfo` (oscilador de control) → `gainMod` en `dsp.gain` con `modulationDepth=12 dB`. En la demo, LFO a 0,5 Hz y `depth=0.5` modula la ganancia ±6 dB.
- **Feedback:** solo audio y por bloque. En `GraphRuntime.cpp`, cada arista feedback tiene buffers `current` y `next`; el consumidor lee `current` (bloque anterior), el productor escribe `next` tras procesarse y al final del bloque se intercambian. Prueba: constante 1 × 0,25 con feedback 0,5 da 0,25 → 0,375 → 0,4375 → 0,46875 por bloques.

---

## 9. Validación, serialización y presets

- `validateGraphDocument()` comprueba todo antes de compilar. `CompiledGraph` solo se produce si no hay errores. Un grafo inválido nunca sustituye al activo.
- `GraphSerialization.cpp` lee/escribe JSON estricto: campos desconocidos → `GRAPH_UNKNOWN_FIELD`; `schemaVersion` distinto → `GRAPH_UNSUPPORTED_SCHEMA`; tamaño de archivo → `GRAPH_FILE_TOO_LARGE`; recursos no autorizados → `GRAPH_RESOURCE_NOT_AUTHORIZED`.
- Los **presets** (`GraphPreset`) son plantillas de grafo con `schemaVersion:1`; se guardan/cargan con validación y se instancian con `instantiatePreset`.
- Los **metadatos** (`metadata`) no son acústicos; `state` es un objeto opaco persistente no usado por los nodos nativos 2B.4.
- El formato del **proyecto** `.daw.json` sigue siendo v7; no se ha tocado `Project.cpp`/`kFormatVersion`.

---

## 10. Recorrido real de una señal en la demo

Grafo `graphs/demo_main.graph.json`:

1. `signal.sine` (220 Hz, amp 0,4) produce un seno estéreo.
2. `dsp.splitter` lo duplica en `a` y `b`.
3. Rama A: `gainA` (`gainDb` base -6 dB, `gainMod` desde `control.lfo` 0,5 Hz/depth 0,5 → ±6 dB).
4. Rama B: `delayB` (5 ms, feedback 0,25, mix 0,35) → `gainB` (-12 dB).
5. `dsp.mixer` suma in1 (A) + in2 (B).
6. `analysis.passthrough` copia la mezcla y mide Peak/RMS.
7. `io.audio_output` escribe en la salida del runtime.
8. En paralelo, `event.midi_source` (cada 4800 muestras, gate 480) → `event.midi_sink` captura 10 eventos en 0,5 s.

En la demo se cambia `gainA.gainDb` de -6 a -3 dB en la muestra 12000 con `stageParameterChange`; la telemetría confirma 1 cambio aplicado y el RMS del segundo tramo aumenta. El WAV resultante (`wav/demo_main.wav`) se exporta y analiza con `analyzeWav`: peak ≈ 0,6608, RMS ≈ 0,3580, dominante ≈ 219,7 Hz (la señal de 220 Hz).

---

## 11. Cómo localizar problemas

- **Conexión inválida:** llama a `validateGraphDocument` y mira `error.code`/`nodeId`/`edgeId`/`portId`. Si es `GRAPH_INCOMPATIBLE_PORTS`, revisa tipos/canales y usa un adaptador explícito.
- **Ciclo:** si `GRAPH_CYCLE_NOT_ALLOWED`, busca el camino de vuelta; si es feedback de audio deliberado, marca la arista `feedback=true` con `feedbackGain` en `[-1,1]` y comprueba que pertenece a un ciclo.
- **Latencia inesperada:** inspecciona `compiledGraphDiagnosticsToJson()`: `outputLatencySamples`, `declaredLatencySamples` por nodo, `compensationDelays`. Recuerda que `dsp.delay` no declara latencia (es creativo) y que un nodo en bypass con `pass_through_zero_latency` elimina su latencia.
- **Memoria excesiva:** mira `memoryEstimateBytes`, `bufferSlots` (reuseCount), `eventBuffers`, `feedbackDelays`, `compensationDelays`. Un `dsp.delay` reserva 2000 ms; los lookahead reservan su latencia; los events reservan `maxEventsPerBlock`.
- **Eventos perdidos:** revisa `RuntimeTelemetry.eventOverflows`/`droppedEvents`, `sinkDroppedEvents` y `maxEventsPerBlock`. En overflow se descartan eventos nuevos y se reprograman NoteOff.
- **Parámetro que no cambia:** `stageParameterChange` devuelve error si es `requiresRecompile`, tipo incorrecto, fuera de rango o cola llena (`GRAPH_PARAMETER_QUEUE_FULL`). Si el nodo no lo lee en caliente (p.ej. `latencySamples`), hay que recompilar.
- **Realtime:** si hay allocs en RT, busca en el nodo/runtime cualquier contenedor que crezca en `process`; el presupuesto se comprueba con el detector de `operator new` de tests/demo.

---

## 12. Ejercicios prácticos con el código real

1. **Añadir un nodo `dsp.gain_multi`** (AudioMulti de 4 canales): crea descriptor en `BuiltinNodes.cpp` (puertos `in`/`out` `SignalType::AudioMulti`, `channels=4`), reutiliza `GainRuntime` (usa `width_ = outputPorts[out].width`), añade test de validación de canales y procesado con un grafo de prueba. No olvides `estimateBuiltinNodeStateBytes` y la documentación de descriptores.
2. **Hacer un adaptador `multi4_to_stereo` explícito** con una regla determinista documentada; añade puerto/descriptor/runtime y test con señal de 4 canales. Comprueba que no se permite conectar AudioMulti directamente a `io.audio_output`.
3. **Construir un subgrafo `delay_send`** con `dsp.delay` + `dsp.gain`, exponer `delayMs`/`gainDb`, instanciarlo dos veces en un grafo y verificar que los IDs expandidos son `inst1/...` e `inst2/...` y que los overrides no se mezclan.
4. **Añadir una lane de automatización step** sobre `dsp.lookahead_gain.gainDb` con puntos a 0/5/10 ms a sampleRate 8000 y comprobar el valor en muestras 0, 39, 40 y 80 con `tst_graph` como base.
5. **Forzar un overflow de sink** conectando dos `event.midi_source` a un `event.midi_sink` con `maxEventsPerBlock=4`; comprueba que `droppedEvents>0`, `eventOverflows>0` y que ninguna nota queda activa tras procesar bloques suficientes.
6. **Medir el coste de tu nodo:** añade un caso a `makeChainGraph`/demo o crea un benchmark propio con `steady_clock`; no confundas una corrida Release con una garantía RT universal.

---

## 13. Preguntas de entrevista técnica (con respuestas basadas en el código)

1. **¿Por qué separar `GraphDocument`, `CompiledGraph` y `GraphRuntime`?** El modelo es editable/serializable; el plan es inmutable y optimizado para RT; el runtime es el único estado mutable DSP. Cambiar metadata visual no obliga a recompilar ni altera el plan acústico.
2. **¿Cómo se garantiza determinismo?** Orden topológico con desempate alfabético, evaluación determinista de automatización/eventos por muestra absoluta, buffers preasignados, misma secuencia de bloques produce los mismos valores; `reset()` reinicia todo. Los tests comparan distintos block sizes y recarga/roundtrip.
3. **¿Cómo se evita un ciclo infinito de feedback?** El validador solo permite aristas `feedback` de audio, dentro de un ciclo, con `feedbackGain` en `[-1,1]`; el runtime las procesa con retardo de un bloque (doble buffer) y no las incluye en el orden topológico del DAG. No se permite feedback de modulación en 2B.4.
4. **¿Por qué un `DelayLine` no hace `new` en `process`?** Porque `prepare()` reserva `capacity * channels`; `read/write/advance` solo indexan el vector preasignado. En RT cualquier asignación puede tardar y provocar glitches.
5. **¿Cómo se compensa la latencia en ramas paralelas?** Se calcula `arrival` en orden topológico: `in=max(out de fuentes)`, `out=in+latency`; en cada arista se inserta `in(destino)-out(fuente)` muestras de retardo. Un impulso de prueba verifica que las ramas suman alineadas en `outputLatencySamples`.
6. **¿Por qué `dsp.delay` no se compensa por PDC?** Porque su vía seca no se retrasa y el eco es un efecto creativo intencionado; compensarlo eliminaría el efecto musical. Solo se compensa latencia de procesamiento declarada (p.ej. `dsp.lookahead_gain`).
7. **¿Cómo se publica un grafo nuevo sin bloquear/matar el hilo de audio?** Se compila y prepara fuera de RT; se ofrece por `SnapshotChannel`; el consumidor hace `poll()` en frontera de bloque e intercambia el puntero; el plan anterior se devuelve al hilo de control para destruirlo. Si no hay adopción, la oferta se retira y el plan activo queda intacto.
8. **¿Qué ocurre si se llena la cola de parámetros o el buffer de eventos?** La cola de parámetros rechaza con `GRAPH_PARAMETER_QUEUE_FULL` y cuenta el overflow. Los eventos descartan lo nuevo y reprograman NoteOff pendientes para no dejar notas colgadas; ambos son observables en telemetría.
9. **¿Por qué no se puede afirmar que un parámetro sea sample-accurate solo porque se evalúe por bloque?** Porque un nodo que solo lee el parámetro al inicio del bloque cuantiza el cambio a la frontera del bloque; en 2B.4 se documenta qué parámetros se evalúan por muestra (gainDb, automatización) y cuáles son estructurales o de bloque.
10. **¿Qué valida el compilador además del modelo original?** El grafo expandido tras subgrafos, porque una frontera puede crear dobles conexiones o incompatibilidades que no se ven en el modelo compuesto; también valida memoria exacta del plan, latencia máxima y límites de canales/eventos.

---

## 14. Cómo reproducir la evidencia

```powershell
cmake --build --preset core-release --target tst_graph dawgraph-demo --parallel 8
.\build\core-release\Release\tst_graph.exe
python scripts\phase2b4_demo.py
python scripts\phase2b4_validate.py --stage all --demo
```

- `tst_graph.exe` imprime `RESULTADO: 309 ok, 0 fallos`.
- `phase2b4_demo.py` ejecuta el binario real, verifica los 17 checks obligatorios y artefactos, y guarda/copia scripts en `docs/qt6-migration/phase2b4/`.
- `phase2b4_validate.py` guarda logs de compilación, CTest y suite del núcleo en `docs/qt6-migration/phase2b4/logs/`.

Consulta `PHASE_2B4_REPORT.md` para resultados exactos, métricas y limitaciones.
