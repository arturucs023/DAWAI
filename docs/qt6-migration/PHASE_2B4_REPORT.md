# PHASE_2B4_REPORT — Modular Graph Engine (Fase 2B.4)

- **Fecha:** 2026-12-18
- **Rama:** `feature/qt6-migration`
- **Base:** Fase 2B.3 aprobada (`67e5e0f`) + ajuste menor `20b9872` (`--window-size` en Studio para revisión visual).
- **Estado:** **Fase 2B.4 ejecutada, pendiente de revisión/aprobación explícita del usuario.** No se inicia 2B.5 Routing Grid, 2B.6 FX Grid, 2B.7 Sound Grid, 2B.8 Modular MCP/API, 2B.9 Human & Agent Control, 2B.10 validación global ni Fase 3.
- **Formato de proyecto:** **v7 sin cambios**; el motor modular usa un formato JSON independiente (`schemaVersion: 1`). No se ha introducido v8 ni comandos nuevos en el `Dispatcher` (se preservan los 164 históricos).
- **Dependencias:** ninguna dependencia externa nueva. `Json.cpp` se extrae a la librería estática `dawjson` (sin cambio funcional) para que `dawgraph` la use sin enlazar `dawlib`; `dawdsp` y `dawgraph` no enlazan Qt.
- **Commit:** commit independiente en `feature/qt6-migration` (hash entregado en la respuesta final; este informe no puede contener su propio hash).

---

## 1. Resumen ejecutivo

Se implementó la infraestructura modular real `dawgraph` (C++20, sin Qt) y la base DSP mínima `dawdsp`:

1. **Modelo editable separado** (`GraphDocument`): nodos, puertos, conexiones, parámetros, automatización, subgrafos, recursos, metadatos UI y configuración de procesamiento; IDs estables y `metadata` visual que no afecta al resultado acústico ni al hash/fingerprint.
2. **Sistema de puertos/señales y parámetros universales:** audio mono/estéreo/multicanal, MIDI, eventos musicales, gate, trigger, pitch, control y modulación; sin conversiones implícitas; adaptadores explícitos; unidades físicas, rangos, escalas, normalización, clamp, automatización, modulación y suavizado.
3. **Node Registry con 23 tipos nativos reales** (`io.*`, `signal.*`, `dsp.*`, `analysis.passthrough`, `control.*`, `adapter.*`, `event.*`) y descriptores JSON versionados consultables por agentes; ningún descriptor decorativo sin runtime.
4. **Validación estricta** con errores estructurados: IDs/duplicados, puertos/tipos/canales, referencias, parámetros/NaN/Inf/rangos, ciclos/feedback, subgrafos/recursión/profundidad, automatización, recursos, límites y cancelación.
5. **Compilador** con expansión de subgrafos y overrides de parámetros expuestos, validación del grafo plano, orden topológico determinista, plan de buffers con reutilización por liveness y alineación 64 B, PDC en DAG, buffers de eventos, feedback de bloque y diagnóstico JSON.
6. **Runtime RT-safe propio** (`prepare/process/reset`): buffers preasignados, cola SPSC de parámetros de 256 entradas, automatización/modulación/suavizado por muestra en parámetros aplicables, eventos con offsets de muestra, overflow observable con recuperación de NoteOff, analizador passthrough Peak/RMS y telemetría. **0 allocations / 0 deallocations medidas** en `process()` con detector global de `operator new/delete` por hilo.
7. **Publicación en caliente** reutilizando `daw::audio::SnapshotChannel`: compilación/preparación fuera de RT, handoff SPSC lock-free en frontera de bloque, retirada y destrucción en hilo de control, oferta retirada en timeout, rechazo tras cierre y reclamación diferida tras `exit()`.
8. **Serialización/presets/subgrafos:** JSON estricto con rechazo de campos desconocidos/versiones futuras, límite de tamaño, guardado/carga de archivos, presets versionados, round-trip y reproducción equivalente; migraciones preparadas (solo existe v1).
9. **Demostración headless reproducible:** demo con grafo obligatorio (Signal Source→Splitter; rama A Gain modulado→Mixer; rama B Delay→Gain→Mixer; Mixer→Analyzer→Output; más Event Source/Sink), modificación de parámetro, PDC con impulso, feedback, subgrafo, rechazo de inválido, conservación del activo, publicación en caliente con 40+ publicaciones, WAV real y análisis; **69 checks / 0 fallos**, 17 checks obligatorios verificados.
10. **Evidencia y documentación completa:** benchmarks 16/64/256/1024 nodos, matriz sample rate/block size, instrumentación RT, diagramas `.mmd`, contratos JSON/JSON Schema, informe de análisis real, guía didáctica y especificaciones futuras (Musical/Sound/Vocal Intelligence, Vocal Production, Native Plugin Suite). No se afirma que `analysis.passthrough` o el informe WAV sean el Musical Intelligence Engine completo.

---

## 2. Decisiones arquitectónicas

1. **Independencia real de `dawgraph`:** solo enlaza `dawjson` y `dawdsp`; incluye `SnapshotChannel.hpp` header-only para reutilizar el canal de 2B.1 sin acoplar `dawlib`. `dawai-core` y los targets core-only no enlazan Qt.
2. **No tocar el proyecto ni el Dispatcher en 2B.4:** el grafo sigue siendo un documento/preset independiente; no se introduce v8 ni comandos mutantes `graph.*` sin integración autoritativa (eso evita herramientas que no operen sobre un grafo real de proyecto). Las operaciones de lectura (`validate/describe/compile/inspect/list_types/describe_type`) sí están implementadas en `GraphApi`/`NodeRegistry`; las mutantes quedan como contratos JSON con `exposed:false`, bloqueadas hasta 2B.5/2B.8.
3. **Un solo modelo de señal, sin conversiones silenciosas:** adaptadores explícitos deterministas (`mono_to_stereo`, `stereo_to_mono`, `control_to_modulation`); el resto de combinaciones incompatibles se rechaza con detalles de tipos/canales.
4. **Plan inmutable vs runtime mutable:** `CompiledGraph` contiene índices/planes/buffers; `GraphRuntime` es el único estado mutable DSP. La compilación no muta el documento; el runtime no muta el plan.
5. **PRNG/orden determinista:** orden topológico con cola de prioridad por `nodeId`; automatización/eventos evaluados con posición absoluta de muestra; `reset()` reinicia todo; round-trip/reproducción comparados con tolerancia 1e-6 (resultado observado: `maxAbsDiff = 0.0`).
6. **PDC solo en aristas de audio no-feedback:** las aristas feedback representan retardo de un bloque y quedan fuera del cálculo; los delays creativos no se compensan. `latencySamples` es estructural y exige recompilar/publicar.
7. **Feedback acotado y honesto:** solo audio, `feedbackGain` en `[-1,1]`, doble buffer `current/next`, retardo de un bloque (no sample-accurate). No se implementa feedback de modulación; se rechaza explícitamente.
8. **Overflow determinista:** cola SPSC de parámetros acotada con rechazo `GRAPH_PARAMETER_QUEUE_FULL`; eventos drop-newest con contadores y NoteOff diferidos para evitar notas colgadas.
9. **Publicación sobre `SnapshotChannel`:** un solo productor serializado en control (mutex fuera de RT), consumidor lock-free en frontera de bloque; retirada y reclamación diferida fuera de RT; timeout retira la oferta y conserva ownership.
10. **Estado entre planes:** política 2B.4 = reset completo del estado DSP en cada plan nuevo; no hay transferencia automática ni crossfade; no se afirma inaudibilidad. IDs estables preparados para futuras políticas opt-in.
11. **Formato/presets independientes:** `schemaVersion: 1` para grafos/presets, estricto, con límites de tamaño/profundidad, sin cargar código/plugins y con autorización explícita para recursos.
12. **Documentación futura separada de lo implementado:** Musical Intelligence, Vocal Production/Intelligence y Native Plugin Suite se documentan como especificaciones preliminares no implementadas; no se registran herramientas `analysis.*`.

---

## 3. Archivos modificados/creados

### 3.1 Código y build

- **Nuevos `src/dsp/`:** `DspPrimitives.hpp`, `DspPrimitives.cpp`.
- **Nuevos `src/graph/`:** `GraphTypes.hpp/.cpp`, `NodeRegistry.hpp/.cpp`, `BuiltinNodes.hpp/.cpp`, `NodeRuntimeInternal.hpp`, `GraphValidation.hpp/.cpp`, `GraphCompiler.hpp/.cpp`, `GraphRuntime.hpp/.cpp`, `GraphSerialization.hpp/.cpp`, `GraphPublication.hpp/.cpp`, `GraphApi.hpp/.cpp`, `GraphDemoMain.cpp`.
- **Nuevos tests/scripts:** `tests/tst_graph.cpp`; `scripts/phase2b4_demo.py`; `scripts/phase2b4_validate.py`.
- **Modificados:** `CMakeLists.txt` (nuevas librerías `dawjson`, `dawdsp`, `dawgraph`, targets `tst_graph` y `dawgraph-demo`, CTest `tst_graph`); `.github/workflows/ci.yml` (incluye `tst_graph` en core-only y verifica su binario); `scripts/run_tests.py` (reglas de módulos `src/graph/`, `src/dsp/`).
- **Sin cambios:** `src/core/*`, `src/audio/*` (efectos/render/PDC legacy), `src/plugins/*`, `src/daemon/*`, `src/ui/*`, SDK Python, formato v7 y los 164 comandos históricos. `src/json/Json.cpp` no se modifica, solo cambia de target CMake (`dawlib`→`dawjson`).

### 3.2 Documentación nueva

- `PHASE_2B4_REPORT.md` (este informe)
- `LEARNING_GUIDE_PHASE_2B4.md`
- `MODULAR_GRAPH_ARCHITECTURE.md`
- `MODULAR_DSP_ARCHITECTURE.md`
- `GRAPH_SERIALIZATION_SPECIFICATION.md`
- `GRAPH_NODE_DESCRIPTOR_SPECIFICATION.md`
- `GRAPH_RUNTIME_AND_LATENCY.md`
- `MUSICAL_INTELLIGENCE_ARCHITECTURE.md`
- `VOCAL_PRODUCTION_ARCHITECTURE.md`
- `VOCAL_INTELLIGENCE_ARCHITECTURE.md`
- `NATIVE_PLUGIN_SUITE_FUTURE.md`

### 3.3 Documentación actualizada

- `MIGRATION_PLAN.md` (estado 2B.3 aprobada/2B.4 ejecutada pendiente; roadmap Fases 9–12; registro de Vocal Production/challenges futuras; evidencia)
- `PHASE_2B_IMPLEMENTATION_PLAN.md` (cabecera obsoleta corregida; estado/realidad de 2B.4)
- `COMMUNICATION_DIAGRAM.md` (estado actual y sección 4D motor modular aislado)
- `PRODUCT_ARCHITECTURE_PRINCIPLES.md` (estado tras 2B.4 y documentos relacionados)
- `RESOURCE_INTELLIGENCE_ARCHITECTURE.md` (actualización 2B.4 sobre presets/recursos/descriptores y puentes futuros)
- `SEMANTIC_NAVIGATION_CONTRACT.md` (IDs estables preparados para futuros grafos sin activar editores)
- `AI_PRODUCER_UX.md` (nota 2B.4: introspección para agentes, sin UI nueva ni herramientas ficticias)
- `WORKSPACE_ARCHITECTURE.md` (registro futuro del workspace `Vocal Production`, no implementado)
- `SHARED_CORE_ARCHITECTURE.md` (nota de estado tras 2B.4; 2B.2 aprobada)

### 3.4 Evidencia (`docs/qt6-migration/phase2b4/`)

- `graphs/`: `demo_main.graph.json`, `pdc_impulse.graph.json`, `feedback.graph.json`, `subgraph_demo.graph.json`, `invalid_cycle.graph.json`.
- `presets/demo_bright_preset.json`.
- `wav/demo_main.wav` (Float32 estéreo, 24 000 frames, 48 kHz), `wav/pdc_impulse.wav`.
- `analysis/report.json` (métricas reales del analyzer y del WAV; declaración explícita de que no es Musical Intelligence Engine).
- `benchmarks/perf_graph.json`, `benchmarks/rt_instrumentation.json`.
- `contracts/graph_document.schema.json` (JSON Schema 2020-12), `contracts/graph_tool_contracts.json`, `contracts/node_descriptors.json`.
- `diagrams/architecture.mmd`, `buffer_planner.mmd`, `pdc_compensation.mmd`, `publication.mmd`, `feedback_block_delay.mmd`.
- `scripts/phase2b4_demo.py`, `scripts/phase2b4_validate.py` (copias reproducibles).
- `expected_results.json` (valores esperados calculados independientemente), `README.md`, `demo_report.json`, `demo.log`, `logs/` (builds Release/Debug, CTest, suite núcleo, demo, `tst_graph-release/debug`, suites legacy Release y `daw-info.json` con 164 herramientas y `formatVersion: 7`).

---

## 4. Resultados exactos de compilación y pruebas

### 4.1 Compilación (Windows 11 x64, MSVC 19.44, CMake 4.4.4, Qt 6.12.1)

| Configuración | Resultado | Log |
|---|---|---|
| Core-only Release (`windows-core-release` / `core-release`) | **OK** (incluye `dawgraph`, `dawdsp`, `tst_graph`, `dawgraph-demo`, `dawai-core`, `daw`, `daw-gui`) | `logs/build-core-release.txt` |
| Core-only Debug (`windows-core-debug` / `core-debug`) | **OK** | `logs/build-core-debug.txt` |
| Qt Release (`windows-qt-release` / `qt-release`) | **OK** | `logs/build-qt-release.txt` |
| Qt Debug (`windows-qt-debug` / `qt-debug`) | **OK** | `logs/build-qt-debug.txt` |

`dawgraph`/`dawdsp` no enlazan Qt; `core-only` no contiene `Qt6_DIR`/`Qt6Core_DIR` ni `dawai-studio.exe` (verificado por CI/CMake). No se ejecutó GitHub Actions en este entorno; CI fue actualizada para incluir `tst_graph` en core-only y las suites Qt (`tst_` ya incluye `tst_graph`).

### 4.2 CTest

| Configuración | Resultado | Tiempo | Log |
|---|---|---|---|
| Core-only Release | **6/6 passed** (`daw_tests`, `tst_daemon`, `tst_sync`, `tst_graph`, `tst_python_sdk`, `tst_python_live_follow`) | 18.48 s | `logs/ctest-core-release.txt` |
| Core-only Debug | **6/6 passed** | 50.30 s | `logs/ctest-core-debug.txt` |
| Qt Release | **17/17 passed** (incluye `tst_graph`, `tst_live_follow`, `tst_live_follow_ui`, `tst_shared_session`, etc.) | 34.92 s | `logs/ctest-qt-release.txt` |
| Qt Debug | **17/17 passed** | 138.38 s | `logs/ctest-qt-debug.txt` |

### 4.3 Suites del núcleo y previas

- `daw_tests` FULL Release en `core-release` y `qt-release`: **516 ok, 0 fallos, 37/37 suites** (`logs/core-tests-release.txt`, `logs/core-tests-qt-release.txt`; wall 8,4 s); sin cambios en tests ni expectativas previas.
- `daw.exe info`: **164 herramientas**, `formatVersion: 7` (`logs/daw-info.json`).
- `tst_daemon`: **251 ok, 0 fallos** (Release; `logs/legacy-suites-core-release.txt`).
- `tst_sync`: **145 ok, 0 fallos**.
- Python `test_shared_session.py`: **34 ok, 0 fallos**; `test_live_follow_core.py`: **29 ok, 0 fallos**.
- Qt suites previas (`tst_live_follow` 28, `tst_live_follow_ui` 3, etc.) pasan vía CTest Release/Debug.
- `daw_tests`/Debug pasan vía CTest Debug (37 suites incluidas en `daw_tests` Debug).

### 4.4 Suite nueva `tst_graph`

- **309 ok, 0 fallos** en Release (`logs/tst_graph-release.txt`) y **309 ok, 0 fallos** en Debug (`logs/tst_graph-debug.txt`).
- Cubre: primitivas DSP y saneado; registro/descriptores/paginación/normalización; validación de todos los errores principales (IDs, puertos, tipos, canales, parámetros, NaN/Inf, rangos, ciclos, feedback, subgrafos, recursos, límites, cancelación); grafo vacío; adaptadores mono/estéreo; suma/splitter/delay/bypass; PDC con impulso (16 muestras → 1.5), bypass y PDC off; modulación con adaptador y LFO real; automatización lineal/step, determinismo con distintos block sizes y reset; suavizado de ganancia; eventos MIDI/musicales con offsets exactos, overflow de fuente y de sink multi-conexión sin notas colgadas; feedback exacto por bloque y guarda NaN/Inf/subnormal; analyzer Peak/RMS/passthrough/reset; subgrafos, anidamiento, overrides, automatización expuesta, recursión, profundidad, interfaz inválida y doble excitación de frontera; serialización round-trip, campos desconocidos, schema futuro, archivos/límites, presets; publicación concurrente con 40+ publicaciones, cambio de topología, timeout, rechazo tras cierre, reclamación diferida, **0 allocs/0 frees en RT** y destrucción fuera del hilo RT; cola SPSC (256 aceptadas/20 rechazadas, drenado, overflow observable); sample rates 44100/48000/96000 con bloques 17/64/128 y bloque final parcial; reutilización de buffers por liveness y alineación 64 B; contratos de herramientas (lectura expuesta, mutantes no expuestas).

### 4.5 Demo headless obligatoria

- `python scripts/phase2b4_demo.py` → `dawgraph-demo` exit 0; **DEMO RESULT: OK checks=69 failures=0**; verificación del script: **17 checks obligatorios, 13 artefactos** OK (`logs/demo_console.txt`, `demo_report.json`).
- Checks obligatorios 01–17 todos `ok: true`: crear grafo, validar, compilar, procesar audio, modificar parámetros, ramas paralelas, PDC, eventos, serialización, recarga, reproducción equivalente (`maxAbsDiff=0.0`), rechazo de grafo inválido (`GRAPH_CYCLE_NOT_ALLOWED`), conservación del grafo activo, cambio de topología en reproducción, reclamación diferida, exportación WAV e informe JSON.
- Evidencia adicional: preset round-trip, feedback de bloque, subgrafos, hash acústico de modelo estable ante metadata visual.

---

## 5. Métricas reales

### 5.1 Demo principal y análisis de audio (`analysis/report.json`)

- Grafo `demo.main`: 11 nodos, 48 kHz, bloques de 256 frames, 0,5 s (24 000 frames), LFO 0,5 Hz/depth 0,5 → `gainA.gainMod` (modulación real ±6 dB sobre base con depth 12 dB).
- Cambio en caliente: `gainA.gainDb` −6 → −3 dB en muestra 12 000; `parameterChangesApplied=1`; RMS antes 0,25285 → después 0,43865.
- Runtime `analysis.passthrough`: peak **0,660825**, RMS **0,358013**, samples **48 000**.
- WAV `demo_main.wav` (Float32, 48 kHz, 2 ch, 24 000 frames = 0,5 s): peak **0,660825** (−3,598 dBFS), RMS **0,358013** (−8,922 dBFS), loudness integrado **−6,854 LUFS**, true peak **−3,598 dBTP**, frecuencia dominante **219,73 Hz**, clipped samples **0**.
- Eventos MIDI: **10** (NoteOn en 0, 4800, 9600, 14400, 19200; NoteOff en 480, 5280, 10080, 14880, 19680; note 60, velocity 100, channel 0).
- Reproducción tras recarga desde archivo: `maxAbsDiff=0.0` (tolerancia 1e-6), `fingerprintEqual=true`.
- PDC: latencia de salida **16**, compensación **16**, salida[0]=0, salida[16]=**1,5**; WAV `pdc_impulse.wav` peak 1,5; `clippedSamples=2` en el impulso de prueba (valor >1 esperado, se conserva sin recorte).
- **0 allocations / 0 deallocations** en `process()` de demo principal, PDC, feedback y publicación (detector global por hilo).

### 5.2 Benchmarks (`benchmarks/perf_graph.json`, Release, callback simulado, 48 kHz/bloques 512 salvo matriz)

| Nodos | Compile (ms) | Prepare (ms) | Mean (µs) | p95 (µs) | p99 (µs) | Max (µs) | Presupuesto bloque (µs) | p99/presupuesto | Memoria (bytes) | Slots / reutilizaciones | Allocs proceso |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 16 | 0,15 | 0,06 | 50,0 | 73,7 | 76,3 | 80,2 | 10 666,7 | 0,007 | 12 288 | 2 / 13 | 0 |
| 64 | 0,63 | 0,07 | 174,2 | 209,0 | 239,6 | 246,9 | 10 666,7 | 0,022 | 24 576 | 2 / 61 | 0 |
| 256 | 2,93 | 0,12 | 638,5 | 673,9 | 793,0 | 803,2 | 10 666,7 | 0,074 | 73 728 | 2 / 253 | 0 |
| 1024 | 18,17 | 0,45 | 2 849,0 | 3 279,4 | 3 300,8 | 3 306,2 | 10 666,7 | 0,309 | 270 336 | 2 / 1 021 | 0 |

Matriz de sample rate/block size (cadena de 64 nodos, 40 bloques):

| Sample rate | Block | Mean (µs) | p95 (µs) | p99 (µs) | Max (µs) | Presupuesto (µs) | p99/presupuesto | Allocs |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 44 100 | 32 | 12,0 | 12,3 | 15,0 | 15,9 | 725,6 | 0,021 | 0 |
| 44 100 | 128 | 41,2 | 43,3 | 45,9 | 46,8 | 2 902,5 | 0,016 | 0 |
| 48 000 | 64 | 21,8 | 21,7 | 26,2 | 28,9 | 1 333,3 | 0,020 | 0 |
| 48 000 | 512 | 159,7 | 167,6 | 201,0 | 221,3 | 10 666,7 | 0,019 | 0 |
| 96 000 | 256 | 83,6 | 87,5 | 124,2 | 129,3 | 2 666,7 | 0,047 | 0 |

**Lectura honesta:** el benchmark es offline/Release con callback simulado y nodos de ganancia en cadena (no representa todos los grafos, plugins externos ni WASAPI real). El pico p99/presupuesto para 1024 nodos es ~0,309 en esta corrida; se recomienda medir de nuevo con grafos reales/efectos en 2B.6/2B.10.

### 5.3 Publicación en caliente (`publication` en `perf_graph.json` y `demo_report.json`)

- 40 publicaciones rápidas consecutivas + publicación inicial + cambio de topología; `attempted=43`, `succeeded=42`, `rejected=1` (tras `close`), `timeouts=0`, `retiredDelivered=41`, `consecutiveAdoptions=42`.
- Salida inicial 0,5 → cambio de topología a 0,25 → última publicación 0,49 (40 publicaciones con valores 0,10..0,49). `rejectedAfterClose=true`; el plan activo no cambió tras el rechazo.
- Latencia de `publish` (control, esperando adopción): count 40, mean **1,60 µs**, p95 **2,91 µs**, p99 **3,06 µs**, max **3,10 µs**.
- **RT allocations/deallocations = 0/0**; **41 planes retirados + 1 plan activo reclamado + 1 plan rechazado tras cierre = 43 objetos `PublishedGraph` destruidos en hilo de control** (`destructionOnControlThread=true`, `destroyedTotal=43`, `reclaimedHandles=1`); ningún plan destruido en RT.
- Timeout sin consumidor, rechazo de plan nulo/no preparado y reclamación tras `exit()` verificados en `tst_graph`.

### 5.4 Instrumentación RT (`benchmarks/rt_instrumentation.json`)

- Callback simulado en hilo de demo/test (**no WASAPI real**); detector `operator new/delete` global por hilo; `mainProcessAllocations=0`, `mainProcessDeallocations=0`, `bufferGrowthEvents=0`.
- Escenario overflow de eventos (intervalo 2, gate 1, `maxEventsPerBlock=4`, 32 frames): `eventOverflows=16`, `droppedEvents=16`, entregados 16, `stuckNotes=false`; proceso 4 llamadas/32 frames/8 nodos; 0 allocs.
- Escenario cola SPSC de parámetros: capacidad 256, aceptados 256, rechazados 8; tras `process`, `parameterQueueOverflows=8`, `parameterChangesApplied=256`.
- Limitaciones registradas: no WASAPI real, sin garantía RT universal bajo plugins externos, publicación bloquea en frontera de bloque y no hay crossfade.

---

## 6. Criterios de finalización (verificación)

| Criterio | Estado |
|---|---|
| Librería modular real independiente de Qt | **Sí**: `dawgraph` + `dawdsp`, solo enlazan `dawjson`/`dawdsp`. |
| Grafos se validan y compilan | **Sí**; errores estructurados y plan inmutable. |
| Runtime procesa señales reales | **Sí**; seno/gain/delay/mixer/feedback/PDC/eventos verificados contra valores esperados. |
| Nodos funcionales | **23** tipos nativos reales. |
| Modulación y automatización básicas | **Sí**; LFO/control + adaptador + gain modulación; lanes lineal/step, suavizado. |
| PDC verificada | **Sí**; impulso alineado en muestra 16 = 1,5; bypass y PDC off verificados. |
| Grafos inválidos se rechazan | **Sí**; suite negativa amplia; grafo activo conservado. |
| Serialización funciona | **Sí**; round-trip, archivos, presets, reproducción equivalente. |
| Subgrafos dentro de límites | **Sí**; públicos, params expuestos, anidamiento, overrides, recursión/profundidad. |
| Publicación durante procesamiento probada | **Sí**; cambio de topología, 40 consecutivas, timeout/rechazo, reclamación diferida. |
| Riesgos RT documentados | **Sí**; `GRAPH_RUNTIME_AND_LATENCY.md`, demo/RT JSON y este informe. |
| Pruebas anteriores conservadas | **Sí**; 516/37, 251, 145, 34, 29, 28, 3, Qt suites y CTest Release/Debug. |
| Pruebas nuevas pasan | **Sí**; `tst_graph` 309 en Release/Debug; demo 69 checks/0 fallos. |
| Proyecto principal conserva v7 | **Sí**; `Project.hpp`/serialización no modificados; 164 comandos intactos. |
| Funcionalidades futuras documentadas | **Sí**; Musical/Sound/Vocal Intelligence, Vocal Production, Native Plugin Suite. |
| No se inició ninguna fase posterior | **Sí**; sin 2B.5–2B.10 ni Fase 3. |
| Commit independiente | **Sí** (hash en respuesta final). |

---

## 7. Limitaciones, riesgos y requisitos pendientes

1. **Sin integración en el proyecto/motor real:** `dawgraph` no es aún el motor de `dawai-core`/`Project` v8/`BlockRenderer`/WASAPI ni se expone por MCP/API/CLI/SDK; esto corresponde a 2B.5–2B.8. El formato v7 sigue siendo el único persistente.
2. **WASAPI real no probado con este runtime:** toda la evidencia 2B.4 usa callback simulado. El camino RT propio mide 0 allocations/locks en tests/demo, pero no se garantiza RT universal con plugins externos ni bajo todas las condiciones del dispositivo.
3. **Feedback limitado:** solo audio por bloque; no sample-accurate, no delay de una muestra/largo dentro del lazo, no feedback de modulación, no análisis de estabilidad del lazo completo (solo límite de `feedbackGain` y saneado de no finitos).
4. **Sin crossfade/transferencia de estado:** cada plan nuevo arranca limpio; puede haber clicks/discontinuidad al publicar; no se afirma inaudibilidad. No hay compensación dinámica de latencia entre planes.
5. **DSP mínimo:** los 18 efectos/instrumentos legacy no se migraron a `dawdsp`; no hay EQ/dinámica/reverb/compresor/plugins como nodos, ni polifonía/Sound Grid/FX Grid/Routing Grid. `analysis.passthrough` solo mide Peak/RMS; no es un analizador FFT/LUFS/estéreo completo ni Musical Intelligence Engine.
6. **Tipos preparados sin nodos:** `Gate`, `Trigger`, `Pitch`, `AudioMulti`, sidechain semántico y scope `per_voice`/MPE están en el modelo/contrato de puertos pero no tienen nodos nativos en 2B.4.
7. **Presets/recursos:** presets son plantillas de grafo completo; no hay aplicación sobre grafo existente, presets de nodo/parámetro ni indexación de recursos. `state` opaco se conserva pero los nodos nativos 2B.4 no lo usan.
8. **Limitaciones de tamaño/rendimiento:** límites por defecto (1024 nodos, 4096 conexiones, 64 subgrafos, profundidad 8, 4096 nodos expandidos, 4 MiB JSON, 64 MiB memoria, 192 000 muestras latencia, 256 eventos/bloque). El benchmark de 1024 nodos es una cadena de ganancias; grafos con efectos/plugins/eventos pueden tener otro perfil y deben medirse al integrarse.
9. **Migraciones:** solo existe `schemaVersion: 1`; cualquier otra versión se rechaza. El punto de migración está preparado, pero no hay versiones antiguas reales.
10. **CI:** no se ejecutó GitHub Actions en este entorno; los resultados son locales Release/Debug. La workflow se actualizó para incluir `tst_graph`.
11. **Líneas futuras no implementadas:** Musical Intelligence Engine, Vocal Production, Vocal Tune/Vocal Intelligence, Native Plugin Suite, Vocal Pitch Editor/Alignment/comping avanzado/exportación de dispositivos como plugins, Sound Grid/FX Grid/Routing Grid, MCP/API modular y control humano/agente. Los documentos correspondientes son especificaciones preliminares, no funcionalidades entregadas.

---

## 8. Requisito de parada

La Fase 2B.4 queda entregada en un commit independiente en `feature/qt6-migration` y **pendiente de revisión y aprobación explícita**. No se inicia **2B.5 — Routing Grid** ni ninguna otra subfase/fase hasta recibir esa aprobación.
