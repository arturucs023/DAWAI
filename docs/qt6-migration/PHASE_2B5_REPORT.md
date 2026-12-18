# PHASE_2B5_REPORT — Routing Grid (Fase 2B.5)

- **Fecha:** 2026-12-18
- **Rama:** `feature/qt6-migration`
- **Base:** Fase 2B.4 aprobada, commit `00817f9` (Modular Graph Engine).
- **Estado:** **Fase 2B.5 ejecutada, pendiente de revisión/aprobación explícita del usuario.** No se inicia 2B.6 FX Grid, 2B.7 Sound Grid, 2B.8 MCP/API modular completo, 2B.9 Human & Agent Control, 2B.10 validación global ni Fase 3.
- **Formato de proyecto:** **v8** (`kFormatVersion = 8`); lector v1..v8 con migración determinista; escritor automático **v7** si el proyecto es representable sin pérdida y **v8** en caso contrario; `project.save formatVersion:7` con pérdida → `UNSUPPORTED` sin escribir archivo.
- **Comandos:** **180** (`164` históricos + `16` `routing.*`).
- **Dependencias:** ninguna dependencia externa nueva (Qt 6.12.1, Inter, Lucide, A1 Modular Dark ya presentes).
- **Commit:** commit independiente en `feature/qt6-migration` (hash en la respuesta final; este informe no contiene su propio hash).

---

## 1. Resumen ejecutivo

1. **RoutingGraph autoritativo en `Project` v8.** Nodos `track.*`, `bus.*`, `return.*`, `master` y conexiones `direct`/`send`/`sidechain` con identidad estable, metadata visual segura, límites (2048 nodos / 8192 conexiones) y validación de dominio estricta. `tracks[].sends` y `effects.params.sidechainTrackId` pasan a ser **proyecciones derivadas en memoria** para compatibilidad; v8 no las persiste duplicadas.
2. **Formato v8 + migración v1..v7 + escritor conservador.** v1..v7 se abren con grafo derivado determinista; el escritor automático emite v7 cuando no hay pérdida (proyecto simple) y v8 cuando hay Returns, metadata visual, sends pre-fader, bus-to-bus, conexiones deshabilitadas/IDs no canónicos, etc. Nunca hay downgrade silencioso.
3. **Compilación real con `dawgraph`.** 4 tipos nativos nuevos (`routing.track/bus/return/master`, total **27**), `routing.master` reconocido como salida de audio; `compileRoutingPlan` reutiliza `NodeRegistry`, `GraphValidation`, `GraphCompiler` (orden topológico determinista, PDC por arista, llegada de sidechain, fingerprint, diagnóstico JSON y límites de memoria/latencia).
4. **Audio real en el mismo camino para playback y offline.** `BlockRenderer` ejecuta el plan topológicamente con buses, Returns, sends pre/post-fader, sidechain post-FX/pre-fader a compresores, ley de pan de potencia constante, mute/solo, automatización y PDC; medidores reales por nodo desde contadores atómicos. `WasapiEngine` y `renderProject` comparten `renderBlock`.
5. **Cambios en reproducción.** Hot params (`gainDb`/`pan`/`mute`/`solo`/master/`connection.gainDb`/`sendMode`) por cola SPSC de 1024 con rampas de 5 ms sin recompilar plan; topología/efectos/automatización/clips preparan un renderer nuevo fuera de RT y lo adoptan con **crossfade de 10 ms** y reclamación diferida lock-free del anterior. `CompressorProcessor` preasigna buffer de sidechain y copia sin asignar; se eliminó un buffer legacy muerto (`busScratch`) que podía asignar en el primer bloque. La ruta nativa mide **0 allocs/0 frees** en RT; las limitaciones de plugins se documentan aparte.
6. **16 comandos `routing.*` transaccionales.** Lectura (`describe` paginado, `validate`, `list_nodes`, `list_connections`, `inspect`, `get_latency`, `get_levels`) y edición (`connect`, `disconnect`, `update_connection`, `set_send_gain`, `set_send_mode`, `set_connection_enabled`, `create_bus`, `create_return`, `update_node_metadata`). Contratos 2B.1–2B.4 preservados: permisos de servidor, `confirm=false`, `expectedRevision`, `opId`/replay, `simulate`, `system.batch` atómico, undo/redo, errores con `details` propagados por todas las superficies. Invariante de routing validado tras **cada** handler con rollback (también en subcomandos de lote).
7. **Convergencia Mixer/Routing/Agentes.** Comandos legacy (`mixer.create_send/update_send/delete_send`, `effects.update sidechainTrackId`, `track.create/delete/duplicate`, `effects.remove`) mantienen el grafo y las proyecciones; ChangeSets incluyen cambios `topic:"routing"` (`routing_node`/`routing_connection`); `routing.update_node_metadata` (o batch solo visual) incrementa revisión/undo/ChangeSet pero **no publica DSP**.
8. **Routing Grid Qt sobre Scene Graph reutilizable.** `GraphCanvasItem` (un solo `QSGGeometryNode`, sin objetos QML por cable/nodo) + `GraphCanvas.qml` como base futura FX/Sound Grid + `RoutingGridSurface.qml` (toolbar, búsqueda, zoom/pan/fit, arrastre de conexiones, selección/marquee/atajos, inspector nodo/conexión, crear Bus/Return, menú contextual, copiar/pegar conexión, colores/metadata, medidores reales) + `RoutingController` sin lógica musical ni estado duplicado. Identidad A1 Modular Dark/Inter/Lucide/acento naranja.
9. **Live Follow en Routing Grid.** `EditorTarget::RoutingGrid` habilitado; actividad `Routing` agregada; navegación/foco/selección a nodo o conexión con highlights reales; pausa/reanudar solo visual con convergencia del modelo sin navegar; resync/reconnect; supresión por interacción manual.
10. **Pruebas y evidencia reales.** `tst_routing` **509 ok**, `tst_routing_live` **43 ok** en WASAPI real, `tst_routing_ui` **5 passed**, `test_routing_sdk.py` **44 ok**; suites históricas preservadas (`daw_tests` 516/37, `tst_daemon` 251, `tst_sync` 145, `tst_graph` 309, Python SDK 34, Live Follow core 29; CTest core 9/9 y Qt 21/21 en Release y Debug). Demo real con 99 checks/0 fallos, 9 capturas reales (1280×720, 1920×1080, 2560×1440, DPI 150 %, medidores reales, Live Follow, topología), proyecto v8, WAV offline y benchmarks (`bench_routing.json`). Limitaciones y riesgos explícitos en §9.

---

## 2. Decisiones arquitectónicas

1. **Una sola fuente de verdad (`Project.routing`)**: Mixer, Routing Grid, MCP, API, CLI, SDK, snapshot y render convergen desde el Dispatcher. Las proyecciones legacy se sincronizan en memoria y nunca se escriben en v8.
2. **IDs estables y deterministas**: nodos `track.<id>`, `bus.<id>`, `return.<id>`, `master`; conexiones canónicas `direct.<id>`, `busmaster.<id>`, `send.<src>.<dst>`, `sidechain.<src>.<dst>.<effectId>`; conexiones nuevas `route.<n>` (o `connectionId` explícito). `normalizeRoutingGraph` preserva Returns/kinds/metadata y remapea IDs inválidos sin perder el grafo.
3. **Migración conservadora y sin pérdida**: `routingIsV7Representable` reconstruye el grafo desde campos legacy y compara conjuntos ordenados; cualquier diferencia (Returns, metadata visual, pre-fader, disabled, IDs no canónicos, bus-to-bus) fuerza v8. v8 rechaza archivos con `sends`/`sidechainTrackId` duplicados.
4. **Reutilización de `dawgraph` sin segundo motor**: `RoutingGraph` se adapta a `GraphDocument` con nodos `routing.*`; el compilador existente calcula topo/PDC/fingerprint; `BlockRenderer` ejecuta el plan y reutiliza los mismos instrumentos/efectos/plugins existentes (sin DSP en QML ni doble procesamiento).
5. **Semántica de mezcla explícita y probada**: un solo direct activo por nodo (`ROUTING_DIRECT_OUTPUT_EXISTS`; `replaceDirect:true` reemplaza); send pre-fader toma post-FX/pre-fader; sidechain se extrae siempre post-FX/pre-fader y solo hacia compresores; pan de potencia constante (centro −3.01 dB); solo aísla fuentes, buses/returns siguen transportando señal sola salvo mute.
6. **Hot params vs topología separados**: `diffHotRoutingParams` permite únicamente ganancia/pan/mute/solo de pista, `masterGainDb` y `gainDb`/`sendMode` de conexiones con topología idéntica; el resto reconstruye plan. La cola SPSC + suavizado 5 ms evita clics en parámetros; la topología usa crossfade 10 ms sin transferencia de estado.
7. **Solo visual no publica**: `routing.update_node_metadata` y batches compuestos solo por él no llaman a `afterMutation()`/`publish`; solo actualizan modelo/revisión/undo/ChangeSet. Los comandos de lectura no normalizan ni mutan.
8. **Validación central transaccional**: el `Dispatcher` comprueba el invariante de routing tras cada handler exitoso (incluidos subcomandos de `system.batch`); si se viola, rollback completo de proyecto/revisión/undo y error estructurado. Esto cierra también ciclos introducidos por comandos legacy.
9. **Compatibilidad y seguridad preservadas**: named pipes/ACL, identidad/permisos derivados por servidor, `confirm=false`, grants, revisiones/idempotencia, sin tokens en logs, labels sanitizados, sin ejecución de texto mostrado. `Error.details` se conserva en CoreClient/daemon/MCP/IpcTransport/ControlWorker/`src/main.cpp`.
10. **Estabilidad Debug**: `Dispatcher::handle` era un frame monolítico enorme; en Debug el anidamiento `system.batch`→`handle`/`extensions.call`→`executeNested` desbordaba la pila. Se extrajeron dominios (`handleRouting`, `handleBatch`, `handleLibrary`, `handleExtensions`, `handleLearning`) y un `dispatchCommand` común usado por `executeInternal` y `executeNested`; se añadió `checkUnknown` en el despachador. CTest Debug completo pasa.
11. **UI Scene Graph reutilizable**: `GraphCanvasItem` dibuja rejilla/cables/tarjetas/puertos/medidores/marquee/preview con un único nodo geométrico; `GraphCanvas.qml` superpone etiquetas Inter solo en nodos visibles (culling). `RoutingController` es un adaptador de dominio; la base sirve para FX/Sound Grid. En Windows se usa OpenGL RHI por defecto (el renderer software no dibuja `QSGGeometryNode` personalizados).
12. **Honestidad en límites**: sin E/S hardware/multicanal, sin feedback de audio en routing, sidechain solo compresor, sin transferencia de estado entre planes (crossfade no inaudible), plugins VST3/CLAP con ruta legacy potencialmente asignable, UI etiquetada como shell de validación 2B.5.

---

## 3. Archivos creados y modificados

### 3.1 Código

- **Núcleo:** `src/core/RoutingGraphModel.hpp/.cpp`, `src/core/RoutingGraph.hpp/.cpp`; modificados `src/core/Project.hpp/.cpp`, `src/core/Commands.hpp/.cpp`, `src/core/session/ChangeSet.cpp`, `src/core/session/ProjectSession.cpp`.
- **Audio:** `src/audio/RoutingPlan.hpp/.cpp`; modificados `src/audio/Render.hpp/.cpp`, `src/audio/Wasapi.hpp/.cpp`, `src/audio/Pdc.hpp/.cpp`, `src/audio/Effects.hpp/.cpp`.
- **Grafo:** nuevo `src/graph/RoutingNodes.cpp`; modificados `src/graph/BuiltinNodes.hpp/.cpp`, `src/graph/NodeRegistry.cpp`, `src/graph/GraphCompiler.cpp`, `src/graph/GraphValidation.cpp`.
- **Daemon/cliente/MCP/CLI:** `src/daemon/main.cpp`, `src/client/CoreClient.cpp`, `src/client/ConnectedMcpServer.cpp`, `src/ai/McpServer.cpp`, `src/main.cpp` (propagación de `details`).
- **Qt:** nuevos `src/ui/app/RoutingController.hpp/.cpp`, `src/ui/items/GraphCanvasItem.hpp/.cpp`, `src/ui/qml/components/GraphCanvas.qml`, `src/ui/qml/RoutingGridSurface.qml`; modificados `src/ui/app/AppController.hpp/.cpp`, `AgentActivityController.hpp/.cpp`, `SemanticNavigation.hpp/.cpp`, `src/ui/bridge/ControlWorker.cpp`, `IpcTransport.cpp`, `src/ui/main.cpp` (acciones de validación, OpenGL RHI por defecto, `frameSwapped`/perf), `src/ui/qml/Main.qml`, `FollowValidationSurface.qml`.
- **Build:** `CMakeLists.txt` (nuevas fuentes, `tst_routing`, `tst_routing_live`, `tst_routing_ui`, `tst_python_routing`, QML/resources, inclusión de `RoutingNodes.cpp` en `dawgraph`).
- **Tests:** nuevos `tests/tst_routing.cpp`, `tests/tst_routing_live.cpp`, `tests/qt/tst_routing_ui.cpp`, `tests/python/test_routing_sdk.py`; ajustes de compatibilidad en `tests/qt/tst_live_follow.cpp` (`RoutingGrid` disponible) y `tests/bench_2b2.cpp` (`BlockRenderer` no copiable, `unique_ptr`).
- **Scripts:** nuevos `scripts/phase2b5_demo.py`, `scripts/phase2b5_bench.py`, `scripts/phase2b5_validate.py`; `scripts/phase2b3_live_follow_demo.py` (reintento de reemplazo atómico del fichero de control en Windows, usado por el arnés de demo/bench).

### 3.2 Documentación

- Nuevos: `PHASE_2B5_INITIAL_AUDIT.md`, `PHASE_2B5_REPORT.md` (este), `LEARNING_GUIDE_PHASE_2B5.md`, `PROJECT_FORMAT_V8_SPECIFICATION.md`, `PROJECT_V7_TO_V8_MIGRATION.md`, `ROUTING_COMMANDS_SPECIFICATION.md`, `ROUTING_GRAPH_ARCHITECTURE.md`, `ROUTING_RUNTIME_AND_LATENCY.md`, `ROUTING_GRID_ARCHITECTURE.md`, `ROUTING_GRID_UX.md`, `phase2b5/README.md`.
- Actualizados: `MIGRATION_PLAN.md`, `PHASE_2B_IMPLEMENTATION_PLAN.md`, `COMMUNICATION_DIAGRAM.md`, `PRODUCT_ARCHITECTURE_PRINCIPLES.md`, `RESOURCE_INTELLIGENCE_ARCHITECTURE.md`, `SEMANTIC_NAVIGATION_CONTRACT.md`, `AI_PRODUCER_UX.md`, `WORKSPACE_ARCHITECTURE.md`, `SHARED_CORE_ARCHITECTURE.md`.

### 3.3 Evidencia (`docs/qt6-migration/phase2b5/`)

- Capturas reales: `routing_grid_1280x720.png`, `routing_grid_1920x1080.png`, `routing_grid_2560x1440.png`, `routing_grid_node_inspector.png`, `routing_grid_playback_meters.png`, `routing_grid_topology_live.png`, `routing_grid_live_follow.png`, `routing_grid_follow_paused.png`, `routing_grid_dpi150.png`.
- Artefactos: `project/routing_demo.daw.json`, `wav/routing_demo_offline.wav`, `demo_routing.json/.log`, `benchmarks/bench_routing.json/.log`, `scripts/` (copias reproducibles), `logs/` (builds/tests/CTest/demo/bench Release y Debug).
- Criterio de capturas: ventana real `dawai-studio.exe` con `QT_QPA_PLATFORM=windows`, `QSG_RHI_BACKEND=opengl`, dispositivo WASAPI real `Headphone (Realtek(R) Audio)` a 48 kHz; sin mockups ni animación inventada.

---

## 4. Compilación y pruebas

### 4.1 Compilación

| Configuración | Resultado | Log |
|---|---|---|
| Core-only Release (`core-release`) | OK (`dawlib`, `dawgraph`, `dawdsp`, `dawai-core`, `daw`, `daw-gui`, tests) | `logs/build-core-release.txt` |
| Core-only Debug (`core-debug`) | OK | `logs/build-core-debug.txt` |
| Qt Release (`qt-release`) | OK (`dawai-studio`, `tst_routing_ui`, etc.) | `logs/build-qt-release.txt` |
| Qt Debug (`qt-debug`) | OK | `logs/build-qt-debug.txt` |

`dawgraph`/`dawdsp`/`dawai-core` siguen sin enlazar Qt; core-only no contiene `dawai-studio` ni Qt. No se ejecutó GitHub Actions en este entorno; los presets/CTest locales Release y Debug se ejecutaron completos (ver §4.2).

### 4.2 CTest

| Configuración | Resultado | Log |
|---|---|---|
| Core-only Release | **9/9 passed** (`daw_tests`, `tst_daemon`, `tst_sync`, `tst_graph`, `tst_routing`, `tst_routing_live`, `tst_python_sdk`, `tst_python_live_follow`, `tst_python_routing`) | `logs/ctest-core-release.txt` |
| Core-only Debug | **9/9 passed** | `logs/ctest-core-debug.txt` |
| Qt Release | **21/21 passed** (incluye `tst_routing_ui`, `tst_live_follow`, `tst_live_follow_ui`, `tst_python_live_follow_studio`, `tst_routing_ui`, `dawai_studio_smoke`, etc.) | `logs/ctest-qt-release.txt` |
| Qt Debug | **21/21 passed** | `logs/ctest-qt-debug.txt` |

### 4.3 Suites históricas preservadas

- `daw_tests` FULL en core-release y qt-release: **516 ok, 0 fallos, 37/37 suites** (`logs/core-tests-core-release.txt`, `core-tests-qt-release.txt`).
- `tst_daemon`: **251 ok, 0 fallos**; `tst_sync`: **145 ok, 0 fallos**; `tst_graph`: **309 ok, 0 fallos** (Release core y qt; Debug vía CTest).
- Python `test_shared_session.py`: **34 ok, 0 fallos**; `test_live_follow_core.py`: **29 ok, 0 fallos**; `test_live_follow_studio.py`: OK.
- Qt previas: `tst_live_follow` **28 passed** (actualizada expectativa `RoutingGrid` disponible), `tst_live_follow_ui` **3 passed**; resto de suites Qt vía CTest 21/21.
- `daw.exe info`: **180 herramientas** (`164` + `16 routing.*`), `formatVersion: 8` (`logs/daw-info.json`).
- `dawai-studio.exe --smoke-test`: `SMOKE OK`; `daw.exe render tests/fixtures/phase2_demo.daw.json`: WAV real con pico 1.472 y 180 000 frames (`logs/daw-render-standalone.txt`).

### 4.4 Suites nuevas 2B.5

| Suite | Resultado | Cobertura principal |
|---|---|---|
| `tst_routing` (C++ sin Qt, 33 funciones) | **509 ok, 0 fallos** (Release core/qt; Debug CTest) | `routing.describe/validate/list_*`, paginación, rechazo de refs/tipos/rangos/NaN, self/track target/replaceDirect, sends y convergencia legacy, gain/pan/mute audio, send pre/post-fader, bus-to-bus/Return, solo/mute buses, ciclos con `cyclePath`, disconnect, sidechain (reglas, compresor, pre-fader audio, PDC llegada), PDC track/bus/disabled, roundtrip v8 con buses/Returns/metadata/pre-fader/disabled, auto writer v7 y versiones explícitas, migración v7/v1 determinista, rechazos v8 duplicado/malformado, preservación instrumentos/efectos/plugins, ciclo de vida de pistas, sidechain legacy, metadata visual-only (sin publish), undo/redo, simulate, batch atómico/rollback, permisos/errores, ChangeSets routing, `ProjectSession` revisión/idempotencia/snapshot, `BlockRenderer` hot/RT 0 allocs/0 frees y cola llena, plan compilado/27 tipos `dawgraph`, coherencia latencia/PDC legacy, contratos de comandos (180). |
| `tst_routing_live` (WASAPI real) | **43 ok, 0 fallos** (Release core/qt; Debug CTest) | Reproducción real con routing, niveles reales por nodo > 0, hot params sin `fullPublications`, topología en vivo con crossfade y `retiredAfterFade`/`pendingRetired=0`, publicación inválida conserva motor, stop y medidores a cero; skip honesto si no hay dispositivo. |
| `tst_routing_ui` (Qt Test) | **5 passed** (Release/Debug CTest) | Carga de `RoutingGridSurface`, `GraphCanvasItem`, sync del modelo, error estructurado visible, Live Follow en Routing Grid (navegación, pausa/reanudar, supresión, highlights), ventanas 1280×720/1920×1080/2560×1440, ausencia de medidores falsos sin motor. |
| `test_routing_sdk.py` (Python, `tst_python_routing`) | **44 ok, 0 fallos** (Release core/qt; Debug CTest) | API standalone (`DawClient`), CLI `daw info` (180/16/v8), SDK compartido (`routing.create_bus/return`, connect send/sidechain, describe/validate, errores, simulate, expectedRevision, opId replay, batch rollback, undo/redo, save v8 sin `sends`/`sidechainTrackId`, rechazo v7 `UNSUPPORTED`, reopen en sesión nueva con proyección sidechain, MCP `tools/list`/`tools/call`/error estructurado, permisos editor). |

---

## 5. Demo real de evidencia (`scripts/phase2b5_demo.py`)

**Resultado:** `OK`, **99 checks, 0 fallos**, 18 pasos, dispositivos y procesos reales:
- `dawai-core.exe` con WASAPI `Headphone (Realtek(R) Audio)` 48 kHz; `dawai-studio.exe` con `QT_QPA_PLATFORM=windows` + `QSG_RHI_BACKEND=opengl` (ventana real 1920×1080; segundo Studio HiDPI 150 %); `daw.exe mcp --connect` siguiendo Live Follow; SDK Python como segundo cliente.
- **Proyecto:** 3 pistas MIDI (Drums/Bass/Lead con clips/notas e instrumento `dawai.piano` en Lead), 2 buses, 1 Return, compresor (lookahead 10 ms) + EQ en Lead, 7 nodos / 8 conexiones (directs a buses, bus-to-bus, send pre-fader a Return, sidechain Drums→compresor Lead).
- **PDC/latencia:** `outputLatencySamples = 480` (10.00 ms); `describe` válido con capabilities reales (`busToBus`, `returns`, `preFaderSends`, `sidechainCompressor`, `audioFeedback=false`).
- **Live Follow:** al recibir `routing.*` cambia automáticamente al editor Routing Grid, `followContext.target=routing_grid` y sigue la conexión creada; navegación semántica aplicada.
- **Metadata visual:** batch de layout/colores → revisión +1, `metadata.ui` persistida; motor antes/después con idénticos `fullPublications`, `hotParameterUpdates` y `topologyTransitions` (no publica ni recompila DSP).
- **Errores/contratos:** ciclo rechazado con `ROUTING_CYCLE_DETECTED` y `details.cyclePath`/`projectChanged:false` sin cambiar revisión ni grafo; `expectedRevision=0` → `STALE_REVISION`; `simulate` → `simulated:true` sin mutar; `opId` primera vez muta y replay devuelve `idempotentReplay:true` sin revisión nueva; batch fallido con auto-conexión → `ROUTING_SELF_CONNECTION` y rollback del cambio previo.
- **Undo/redo:** `set_send_gain -9` → undo restaura −6 → redo −9; Studio converge y routing válido.
- **Reproducción y medidores reales:** `playing`, `positionTicks` avanza, `routing.get_levels` disponible con pico real >0 en pista, bus, Return y master (16/16 nodos con señal en el benchmark); captura `routing_grid_playback_meters.png`.
- **Hot params en vivo:** send gain + track gain sin incrementar `fullPublications` ni `topologyTransitions` (`fullPublications` 23→23, `topologyTransitions` 23→23); `hotParameterUpdates` 4→6, `liveParameterOpsApplied` 3→5, `callbackOverruns=0`; Studio converge a −12 dB.
- **Topología en vivo:** se crea `Live Bus` y se conecta un send nuevo durante reproducción (dos comandos de topología: `create_bus` y `connect`); `topologyTransitions` 23→25 (+2), `fullPublications` 23→25 (+2), `retiredAfterFade` 23→25 (+2) y `pendingRetired=0` tras una hot update; `callbackOverruns=0`; el audio sigue reproduciendo, Studio converge a 8 nodos / 10 conexiones (más la conexión `send.lead.live` posterior en Live Follow hasta 8/11) y los medidores siguen activos; captura `routing_grid_topology_live.png`.
- **Live Follow pausa/reanudar:** pausa manual (`suspended=true`) conserva editor/contexto y no aplica navegación mientras el cambio externo converge al modelo; reanudar enfoca y selecciona la nueva conexión `send.lead.live` con highlight real `Conexion creada`; capturas `routing_grid_follow_paused.png` y `routing_grid_live_follow.png`.
- **Guardado v8 y rechazo v7:** `project.save` elige v8 (10 850 bytes), `formatVersion:8`, routing con 8 nodos/11 conexiones, sin `"sends"` ni `"sidechainTrackId"` en el archivo; Return preservado; `project.save formatVersion:7` → `UNSUPPORTED` (`metadatos visuales...`) sin escribir archivo.
- **Render offline:** WAV real de 2 s (96 000 frames, 48 kHz estéreo, 384 044 bytes), pico 0.576, RMS 0.173, no silencioso (`wav/routing_demo_offline.wav`).
- **Reapertura en sesión nueva (SDK):** routing idéntico por clave ordenada, 7 pistas (3 MIDI + 2 buses + Return + Live Bus), proyección `sidechainTrackId` reconstruida, routing válido, latencia 480 idéntica. Se verificó también que una sesión nueva no puede abrir el archivo con lease activo (`PROJECT_LOCKED`) y reabre una copia.
- **Resync/reconnect de Studio:** resync reconstruye snapshot con 8/11 y routing válido sin inventar highlights (resyncCount 2); reconnect conserva sesión y modelo (8 nodos, 11 conexiones).
- **HiDPI:** segundo Studio real con `QT_SCALE_FACTOR=1.5` y ventana lógica 1280×720 produce captura física 1920×1080 (`routing_grid_dpi150.png`), cierre ordenado.
- **Cierre:** transporte detenido, Studio rc=0, daemon apagado ordenadamente; `demo_routing.json/.log` y estado final guardados en `logs/`.

---

## 6. Benchmarks reales (`scripts/phase2b5_bench.py`)

### 6.1 Proyecto de referencia 50 pistas / 300 clips / 20 000 notas (core daemon real, audio=True)

| Metrica | Valor |
|---|---:|
| Crear 50 pistas (batch) | 22.56 ms |
| Crear 300 clips (5 lotes de 60) | 130.26 ms |
| Crear 20 000 notas (200 lotes de 100) | 13.16 s (media 65.78 ms/lote, p95 93.46 ms) |
| Snapshot coherente | 101.00 ms, 2097740 bytes |
| routing.describe (51 nodos/50 conexiones) | 1.64 ms avg (p95 1.88) |
| routing.validate | 0.87 ms avg (valido=True) |
| routing.inspect (compila plan) | 3.39 ms avg |
| project.save automatico | v7, 34.86 ms, 2086642 bytes |
| Reapertura en sesion nueva | 97.74 ms (snapshot 92.65 ms; 50/300/20000 conservados; valido=True) |

El escritor automatico eligio **v7** para este proyecto historico sin routing avanzado, confirmando la politica de no forzar v8 cuando no hay perdida.

### 6.2 Escalado del RoutingGraph (buses en cadena hasta master, daemon real, audio=False)

| Nodos | Aristas | Construir (ms) | validate avg (ms) | inspect/compilar avg (ms) | describe paginado (ms / paginas / bytes) | update_metadata avg (ms) | Save v8 (ms / bytes) | Reopen (ms / valido) |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 16 | 15 | 7.9 | 0.53 | 1.15 | 0.80 / 1 / 11056 | 0.59 | 4.99 / 6607 | 3.58 / True |
| 64 | 63 | 65.4 | 1.09 | 4.23 | 3.07 / 1 / 43340 | 1.82 | 7.99 / 26455 | 5.60 / True |
| 256 | 255 | 932.3 | 3.79 | 15.32 | 12.53 / 1 / 173648 | 5.58 | 9.46 / 106875 | 10.82 / True |
| 1024 | 1023 | 22620.4 | 23.98 | 85.24 | 98.57 / 3 / 702868 | 25.89 | 25.36 / 429635 | 46.01 / True |

**Lectura honesta:** la construccion incluye 2047 comandos para 1024 nodos (1023 create_bus + 1023 connect encadenados) y la validacion completa del invariante tras cada comando, por lo que el coste crece de forma no lineal (~22.6 s a 1024 nodos en esta corrida Release); las lecturas/compilacion a 1024 nodos son ~24 ms (`validate`), ~85 ms (`inspect`) y ~99 ms (`describe` en 3 paginas). No se oculta el coste; ver riesgos en ?8.

### 6.3 Proceso Studio real (16 nodos, 18 conexiones, WASAPI real, OpenGL RHI, 1920x1080)

| Metrica | Valor |
|---|---:|
| Setup del grafo (4 pistas, 10 buses, 1 return, 10 edges, layout batch) | 444.0 ms |
| Reposo 2 s | CPU 1.54 %, working set 221.7 MB, 0 frames nuevos (render bajo demanda) |
| Resync / reconnect | 44.7 ms / 86.0 ms (convergen; sesion conservada) |
| Reproduccion 3 s + 25 hot params MCP | CPU 35.3 %, 216 frames (71.3 fps medios, p95 intervalo 46.6 ms), 16/16 nodos con senal real |
| Motor durante playback (antes -> despues) | callbacks 14 -> 311; fullPublications 45 -> 45; topologyTransitions 45 -> 45; hotParameterUpdates 0 -> 25; liveParameterOpsApplied 0 -> 24; callbackOverruns 0; maxCallbackUs 282.0 (presupuesto 10000) |
| Latencia hot updates MCP (25) | avg 1.57 ms, p95 1.84 ms |
| MCP -> GUI `routing.set_send_gain` (16) | avg 28.40 ms, p50 24.64 ms, p95 44.61 ms, max 46.43 ms (MCP RTT avg 1.61 ms; incluye polling del arnes de validacion cada ~15 ms) |
| Live Follow a nodos alternos (10) | avg 39.27 ms, p95 54.23 ms, navegado=True |
| Zoom interactivo 2 s | 91 comandos, 130 frames (64.2 fps, p95 intervalo 31.1 ms), CPU 24.1 %, ack avg 22.08 ms |
| Render offline 2 s (96 000 frames) | 29.0 ms, WAV 384044 bytes, pico 0.1876, RMS 0.0676 |
| Guardar v8 / reabrir | 8, 6.91 ms / 18079 bytes; reopen 3.76 ms, 16 nodos/18 conexiones validos |

**Lectura honesta:** las cifras de CPU/FPS corresponden a este host Windows 11 con OpenGL RHI (sin GPU dedicada) y ventana real; el canvas dibuja bajo demanda en reposo (0 frames) y se repinta por medidores/zoom durante reproduccion. La latencia MCP->GUI es la observable por el arnes de validacion (incluye su polling de 15 ms), no una cota teorica del bus de eventos. El renderer de plugins/efectos legacy no se incluye en esta medicion de 16 nodos con efectos internos.

---

## 7. Evidencia y reproducibilidad

- `scripts/phase2b5_demo.py`: demo real completa (procesos reales, 99 checks, capturas/artefactos).
- `scripts/phase2b5_bench.py`: benchmarks (referencia 50/300/20k, escala 16/64/256/1024, proceso Studio/MCP/SDK real).
- `scripts/phase2b5_validate.py`: builds Release/Debug, CTest completos, suites, catálogo/v8, smoke/standalone render, demo/bench opcionales; logs en `docs/qt6-migration/phase2b5/logs/`.
- Copias reproducibles en `docs/qt6-migration/phase2b5/scripts/` y `benchmarks/scripts/`; instrucciones en `phase2b5/README.md`.
- Capturas inspeccionadas visualmente: `routing_grid_1280x720.png`, `routing_grid_1920x1080.png`, `routing_grid_2560x1440.png`, `routing_grid_dpi150.png`, `routing_grid_live_follow.png`, `routing_grid_follow_paused.png`, `routing_grid_playback_meters.png` (tarjetas, cables direct/send/sidechain, inspector, medidores reales, highlights, layout A1).

---

## 8. Riesgos y notas de mantenimiento

- **Coste de validación en grafos muy grandes:** el invariante se valida tras cada mutación; el benchmark muestra el coste real de construir 1024 nodos encadenados mediante 2047 comandos (~22.6 s en Release en este host, frente a 7.9 ms para 16 nodos), con lecturas `validate` ~24 ms e `inspect` ~85 ms y `describe` ~99 ms/3 paginas a 1024. Se indexaron búsquedas para evitar O(N²), pero un proyecto con miles de nodos y muchas ediciones secuenciales puede requerir optimización adicional (validación incremental/cache) si un caso de uso real lo exige; no se ocultó el coste.
- **Pila Debug:** el despacho por dominios fuera de `handle()` evitó el stack overflow; cualquier nuevo dominio grande debería seguir el mismo patrón (handler propio, `dispatchCommand`, `checkUnknown`).
- **Ruta de plugins:** VST3/CLAP mantienen procesadores legacy con posibles asignaciones internas; la garantía RT de 0 allocs/frees es para la ruta nativa sin plugins. No se declara compatibilidad universal de plugins comerciales.
- **Crossfade de topología:** 10 ms sin transferencia de estado; no inaudible, latencia de salida puede cambiar con el plan.
- **RHI OpenGL:** el canvas Scene Graph personalizado requiere hardware/RHI; en entornos sin OpenGL el canvas no dibuja geometría (las pruebas offscreen validan modelo/controlador, no píxeles).

---

## 9. Limitaciones honestas y no-objetivos

1. **Sin E/S hardware ni multicanal:** master usa salida estéreo del dispositivo/WAV; no hay nodos de entrada/salida hardware ni routing multicanal (`capabilities` lo declara `false`).
2. **Sin feedback de audio en routing de proyecto:** los ciclos se rechazan (`ROUTING_CYCLE_DETECTED`), a diferencia del `GraphDocument` general de 2B.4.
3. **Sidechain solo a compresores:** otros efectos o destinos → `ROUTING_SIDECHAIN_UNSUPPORTED_TARGET`.
4. **Transición de topología:** crossfade de 10 ms entre renderers independientes; no conserva estado DSP (voces/delays/filtros/plugins) ni promete transición inaudible; cambio de PDC puede alterar latencia de salida del plan.
5. **Plugins/efectos legacy:** los 18 efectos/instrumentos no se migraron a `dawdsp`; los plugins externos pueden asignar/bloquear en su propio `process`; el test de 0 allocs/frees cubre la ruta nativa.
6. **Superficie Qt:** shell de validación 2B.5 (no UI final); sin mini-mapa, edición inline de efectos/automatización ni enrutado manual ortogonal; inspector/toolbar básicos pero reales.
7. **Sin edición de nodos/pistas desde el grid:** los nodos representan pistas/recurso musical; `Delete` solo desconecta cables; crear/eliminar pistas se hace en Mixer/Arrangement/API (decisión de seguridad coherente con el core).
8. **Benchmarks de un host concreto:** Windows 11, WASAPI `Headphone (Realtek(R) Audio)` 48 kHz, OpenGL RHI, sin GPU dedicada; los números de CPU/FPS/latencias son indicativos y deben repetirse en el hardware objetivo.
9. **No se inicia 2B.6+:** FX Grid, Sound Grid, MCP/API modular completo, Human & Agent Control, validación global y Fase 3 quedan pendientes de aprobación explícita.

---

## 10. Conclusión

La Fase 2B.5 entrega un **Routing Grid real y verificable**: grafo autoritativo en `Project` v8 con migración conservadora, compilación con `dawgraph`, ejecución de audio con PDC/sidechain y actualización segura en reproducción, contrato `routing.*` completo en todas las superficies, editor Qt sobre Scene Graph reutilizable con telemetría real y Live Follow, pruebas Release/Debug y evidencia reproducible. Queda **pendiente de revisión y aprobación explícita**; no se avanza a la siguiente subfase.
