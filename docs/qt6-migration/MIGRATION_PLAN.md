# MIGRATION_PLAN — Reconstrucción de la interfaz de DAWAI Studio con Qt 6 + QML

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Fecha:** 2026-12-16 (actualizado 2026-12-18 tras Fase 2B.5)
- **Estado:** Fases 0, 1, 2 y 2A aprobadas/ejecutadas. **Fases 2B.0, 2B.1 (`ae68003`), 2B.2 (`9624806`), 2B.3 (`67e5e0f`, + ajuste `20b9872`) y 2B.4 (`00817f9`) aprobadas/ejecutadas.** **Fase 2B.5 (Routing Grid) ejecutada el 2026-12-18 y pendiente de revision/aprobacion explicita del usuario:** RoutingGraph autoritativo en `Project` v8 (escritor v7 si es representable sin perdida), migracion determinista v1..v7, 16 comandos `routing.*` (total 180), integracion real en `BlockRenderer`/WASAPI (buses, Returns, sends pre/post-fader, sidechain a compresor, PDC por arista, hot params SPSC + crossfade de topologia con retirada diferida), Routing Grid Qt/QML sobre Scene Graph reutilizable, Live Follow con `EditorTarget::RoutingGrid`, telemetria real de niveles/motor, pruebas nuevas y evidencia. **No iniciadas:** 2B.6 FX Grid, 2B.7 Sound Grid, 2B.8 MCP/API modular completo, 2B.9 Human & Agent Control, 2B.10 ni Fase 3. Evidencia 2B.5 en `PHASE_2B5_REPORT.md`, `PHASE_2B5_INITIAL_AUDIT.md`, `PROJECT_FORMAT_V8_SPECIFICATION.md`, `PROJECT_V7_TO_V8_MIGRATION.md`, `ROUTING_COMMANDS_SPECIFICATION.md`, `ROUTING_GRAPH_ARCHITECTURE.md`, `ROUTING_RUNTIME_AND_LATENCY.md`, `ROUTING_GRID_ARCHITECTURE.md`, `ROUTING_GRID_UX.md`, `LEARNING_GUIDE_PHASE_2B5.md` y `phase2b5/`.
- **Objetivo:** sustituir progresivamente la GUI Win32 por una UI Qt Quick/QML de calidad profesional, conservando íntegro el núcleo C++20 (WASAPI, VST3, CLAP, MIDI, DSP, PDC, dispatcher, MCP, API, SDK y formato de proyecto).

---

### Estado de ejecucion Fase 2B.3 (2026-12-17)

- **Implementado:** `AgentActivityController` (presentacion pura), modelos de clientes/actividad/filtros/highlights, contratos `SemanticNavigation`, navegacion semantica tras aplicar modelos, modos Live Follow/Overview/Free Navigation, superficies main_editor/context_panel/highlights_only/activity_only, prioridad humana (pausa visual temporal y manual, sin boton de detener agente), agrupacion por lotes y ventana temporal configurable, resync/historial diferenciado, `session.clients`/capability `clients.v1`, detalle `details.simulate` en eventos `command`, reenvio de eventos completos a la GUI, `MidiPreviewItem`, superficie QML de validacion y arnes local `--validation-control` solo para evidencia; correccion del bug `dawai-studio --session <sid>` de 2B.2 y capturas 2B.2 regeneradas.
- **Pruebas nuevas:** `tst_live_follow` (28 passed), `tst_live_follow_ui` (3 passed), `tests/python/test_live_follow_core.py` (29 checks), `tests/python/test_live_follow_studio.py` (regresion `--session`), `bench_live_follow`, `scripts/phase2b3_bench.py` y demo real de 30 pasos; suites previas preservadas (nucleo 516 ok/37 suites, `tst_daemon` 251, `tst_sync` 145, Python SDK 34). CTest Release: core 5/5 y Qt 16/16; Debug validado en `phase2b3/logs/`.
- **OpenCode:** CLI real v2.5.0 ejecuto `session.status` + `track.create` via `daw.exe mcp --connect` contra una sesion real y creo `"OpenCode Track"` (prueba puntual de este entorno; no se afirma compatibilidad de todos los proveedores/modelos).
- **Evidencia:** `docs/qt6-migration/phase2b3/` (capturas reales de los 30 pasos, `demo_live_follow.{json,log}`, `perf_live_follow*.json`, `perf_2b2_repeat.json`, `perf_studio_2b2_repeat.json`, `opencode_e2e.{json,log}` y `logs/`).
- **Siguiente paso (2B.3):** 2B.3 revisada y **aprobada por el usuario**; se autorizo exclusivamente 2B.4, ya ejecutada y pendiente de revision/aprobacion.
- **Nota historica 2B.2:** ejecutada el 2026-12-17 y **aprobada por el usuario** (commit `9624806`); detalle original en `PHASE_2B2_REPORT.md`.

---

### Estado de ejecucion Fase 2B.4 (2026-12-18)

- **Implementado:** `dawdsp` minimo (`DspPrimitives`: gain dB, saneado, DelayLine, SineOscillator, SmoothedValue, measureBlock); `dawgraph` C++20 sin Qt (`GraphTypes`, `NodeRegistry`, 23 nodos nativos, `GraphValidation`, `GraphCompiler`, `GraphRuntime`, `GraphSerialization`, `GraphPublication`, `GraphApi`); tipos de senal/puerto y parametros universales con unidades/normalizacion/modulacion/suavizado; validacion estricta con errores estructurados; expansion de subgrafos/exposed parameters; orden topologico determinista; PDC en DAG con impulso; plan de buffers con reutilizacion por liveness y alineacion 64 B; eventos con offsets de muestra y recuperacion de NoteOff en overflow; feedback de audio por bloque; runtime con `prepare/process/reset` sin allocations medidas; publicacion en caliente sobre `SnapshotChannel` con retirada/reclamacion diferida fuera de RT; serializacion/presets independientes `schemaVersion:1`; contratos JSON de lectura y hash acustico de modelo.
- **Formato y compatibilidad:** proyecto **v7** sin cambios; 164 comandos historicos sin cambios; `Json.cpp` extraido a libreria `dawjson` sin cambio funcional; modo standalone/headless y Qt Studio conservados; `dawgraph`/`dawai-core` sin dependencias Qt.
- **Pruebas nuevas:** `tests/tst_graph.cpp` (309 checks, CTest `tst_graph`), `dawgraph-demo` (67 checks y 17 checks obligatorios verificados por `scripts/phase2b4_demo.py`), `scripts/phase2b4_validate.py`; suites previas preservadas (detalle exacto y logs en `PHASE_2B4_REPORT.md` y `phase2b4/logs/`).
- **Evidencia:** `docs/qt6-migration/phase2b4/` (grafos JSON, preset, WAV, `analysis/report.json`, `benchmarks/perf_graph.json`, `benchmarks/rt_instrumentation.json`, contratos, diagramas `.mmd`, scripts y logs Release/Debug).
- **Limites explicitos:** sin grafo autoritativo en `Project` v8, sin integracion WASAPI/BlockRenderer ni MCP/API/CLI mutante (2B.5+), sin migracion de efectos/instrumentos a `dawdsp` (2B.6/Fase 10), sin feedback sample-accurate/de modulacion, sin crossfade ni transferencia automatica de estado entre planes, sin editores visuales ni grids; no se afirma compatibilidad de plugins comerciales ni WASAPI real en esta fase.
- **Siguiente paso:** revision/aprobacion explicita de **2B.4** (`PHASE_2B4_REPORT.md`). No se inicia 2B.5 Routing Grid ni ninguna otra subfase/fase sin aprobacion.

---

### Estado de ejecucion Fase 2B.5 (2026-12-18)

- **Implementado:** `RoutingGraph` autoritativo (`track.*`, `bus.*`, `return.*`, `master`; conexiones `direct`/`send`/`sidechain`), proyecciones legacy derivadas sin duplicacion persistente, formato v8 con lectura v1..v8 y escritor automatico v7/v8; compilacion con `dawgraph` (27 tipos nativos con `routing.track/bus/return/master`, orden topologico, PDC por arista, fingerprint); ejecucion real en `BlockRenderer` (playback WASAPI y render offline con el mismo camino); sidechain post-FX/pre-fader a compresores; niveles reales por nodo; hot params por cola SPSC de 1024 con suavizado 5 ms; cambios de topologia con preparacion fuera de RT, crossfade de 10 ms y reclamacion diferida; `RoutingController`, `GraphCanvasItem` (Scene Graph), `GraphCanvas.qml` reusable, `RoutingGridSurface.qml` (toolbar, buscador, inspector, dialogo Bus/Return, menu contextual, teclado, portapapeles, Live Follow); integracion en shell de validacion y Live Follow.
- **Formato y contratos:** v8 solo cuando hace falta; `project.save formatVersion:7` con perdida -> `UNSUPPORTED` sin archivo; v8 no persiste `sends` ni `sidechainTrackId`; 180 comandos (`164` historicos + `16` routing) con `expectedRevision`/`opId`/`simulate`/`system.batch`/undo/redo/permisos/errores con `details`; invariante de routing validado tras cada handler con rollback; snapshot con metadatos canonicos en la primera pagina; ChangeSets `routing_node`/`routing_connection`; Live Follow con `routingId`/`routingEntityType`, highlights reales, pausa/reanudar, resync/reconnect.
- **Pruebas:** `tst_routing` 509 ok (C++ sin Qt), `tst_routing_live` 43 ok (WASAPI real), `tst_routing_ui` 5 passed (Qt), `tests/python/test_routing_sdk.py` 44 ok; suites historicas preservadas: `daw_tests` 516 ok / 37 suites, `tst_daemon` 251, `tst_sync` 145, `tst_graph` 309, Python SDK 34, Live Follow core 29, Qt CTest 21/21; CTest core Release/Debug 9/9 y Qt Release/Debug 21/21.
- **Evidencia:** `docs/qt6-migration/phase2b5/` (capturas reales `routing_grid_1280x720.png`, `routing_grid_1920x1080.png`, `routing_grid_2560x1440.png`, `routing_grid_playback_meters.png`, `routing_grid_live_follow.png`, `routing_grid_follow_paused.png`, `routing_grid_topology_live.png`, `routing_grid_node_inspector.png`, `routing_grid_dpi150.png`; `demo_routing.json/.log`, proyecto v8, WAV offline, `benchmarks/bench_routing.json`, `logs/` Release/Debug).
- **Limites explicitos:** sin E/S hardware multicanal, sin feedback de audio en routing, sidechain solo a compresores, sin transferencia de estado entre planes (crossfade 10 ms, no inaudible), ruta de plugins VST3/CLAP conserva limitaciones legacy (posibles asignaciones), capturas/uso real del canvas requieren RHI OpenGL; superficie Qt etiquetada como shell de validacion 2B.5 (no UI final).
- **Objetivo de la fase:** editar/observar el routing real del proyecto desde Routing Grid y desde MCP/API/CLI/SDK sobre la misma fuente de verdad, con audio real, PDC, sidechain y Live Follow. **Siguiente paso:** revision/aprobacion explicita de 2B.5 (`PHASE_2B5_REPORT.md`). No se inicia 2B.6+ sin aprobacion.

## 1. Principios y reglas de obligado cumplimiento

1. **No se reescribe el motor de audio ni el núcleo.** `src/core`, `src/audio`, `src/plugins`, `src/ai`, `src/json`, `src/main.cpp` y `third_party` permanecen. Cualquier cambio en el núcleo será **aditivo, mínimo, justificado y con tests** (p. ej. arreglos aprobados de un comando concreto), nunca una reescritura.
2. **Todas las mutaciones del proyecto pasan por `Dispatcher::execute`/`executeBatch`.** La UI no modifica `Project`, archivos de proyecto, historial, biblioteca ni ajustes del proyecto por otra vía. Las únicas operaciones fuera del dispatcher son de **infraestructura de la aplicación** (enumerar/reabrir dispositivo de audio, abrir/cerrar ventana de editor de plugin, preferencias de UI en `QSettings`) y se centralizan en servicios C++ dedicados, nunca en QML.
3. **Nada de QML en el hilo de audio** ni en el hilo de control: QML vive solo en el hilo GUI; el `Dispatcher` y `WasapiEngine` viven en un hilo de control dedicado; el hilo RT de WASAPI no se toca.
4. **Cero controles decorativos.** Todo control ejecuta una operación real o está deshabilitado con motivo visible. Si el núcleo no tiene una capacidad (escenas, patrones, loop, metrónomo, edición de compás, ASIO, tamaño de buffer), no se simula.
5. **La GUI anterior no se elimina** hasta superar el gate de retirada (§11). `daw-gui.exe` (Win32) y `dawai-studio.exe` (Qt) conviven durante toda la migración.
6. **Licencias revisadas antes de elegir dependencias** (§9): Qt 6.12.1 LTS, solo módulos LGPLv3/comercial (o licencia comercial), activos Inter (OFL 1.1) y Lucide (ISC/MIT) con sus textos.
7. **Metodología por fases:** en cada fase: compilar con CMake, ejecutar suite del núcleo + pruebas nuevas, ejecutar la app real, capturar pantallazos reales y verificar rendimiento/accesibilidad. No se declara una fase completada con errores funcionales o visuales abiertos.
8. **Calidad visual como criterio de aceptación independiente:** ninguna vista definitiva (Fase 3+) se implementa antes de que el usuario apruebe una dirección visual salida de la **Fase 2A — Visual Design & UX** (ya aprobada: A1 por defecto, A2/A3 seleccionables) **y** de completar/aprobar la **Fase 2B** (núcleo compartido, Live AI y arquitectura modular). La migración no busca reproducir la GUI Win32 en QML; busca una interfaz profesional moderna con identidad propia (§5, Fase 2A).
9. **Filosofía definitiva del producto (aprobada para Fase 2):** DAWAI es una infraestructura de producción musical operable completamente por agentes de IA, con una GUI profesional para control manual. Principios: **AI-Native, Model-Agnostic, Genre-Agnostic, Resource-Aware, Fully Editable, Headless-First y Local-First**. La integración nativa de proveedores LLM será opcional y nunca una dependencia obligatoria. Desarrollo completo en `PRODUCT_ARCHITECTURE_PRINCIPLES.md`.
10. **Arquitectura compartida e identidad provisional:** GUI Qt, MCP, API JSONL, CLI y SDK son vias de acceso al mismo nucleo musical. Tras 2B.1/2B.2 **si existe proyecto vivo compartido**: `dawai-core` posee la sesion y los clientes conectados (`dawai-studio --connect`, `daw mcp --connect`, `daw serve --connect`, CLI, SDK) operan sobre ella con permisos de servidor, revisiones, ChangeSets, resync y reconexion segura; el modo standalone por proceso se conserva explicito. El nombre DAWAI es provisional y no se cambia; la identidad se centraliza para un futuro renombrado sin romper contratos (`PRODUCT_ARCHITECTURE_PRINCIPLES.md` seccion 3).

### 1.1 Decisiones estratégicas incorporadas (Fase 2)

| Decisión | Documento | Implicación para la migración |
|---|---|---|
| Filosofía AI-Native / Model-Agnostic / Genre-Agnostic / Resource-Aware / Fully Editable / Headless-First / Local-First | `PRODUCT_ARCHITECTURE_PRINCIPLES.md` | La UI Qt es un cliente de presentación sin lógica musical; el núcleo y la compilación `core-only` siguen siendo la base; cualquier función nueva nace como comando del dispatcher con pruebas; el LLM es opcional |
| Evaluación del proyecto compartido entre GUI y MCP/API externos | `PRODUCT_ARCHITECTURE_PRINCIPLES.md` §2, `COMMUNICATION_DIAGRAM.md` | Estado actual tras 2B.2/2B.3: **SI existe proyecto vivo compartido** vía `dawai-core` (GUI, MCP, API JSONL, CLI, SDK y OpenCode como cliente MCP real probado); la fila original de Fase 2A se conserva como antecedente histórico: en Fase 2 los procesos eran independientes y solo compartían `.daw.json`. Alternativas evaluadas: A daemon local headless (adoptada en 2B.1/2B.2), B servidor embebido en GUI, C archivos, D statu quo; el modo standalone se conserva explícito. |
| Evolución genre-agnostic desde el productor de reggaetón (PoC/banco de pruebas) | `GENRE_AGNOSTIC_EVOLUTION.md` | Línea independiente de la migración gráfica; herramientas musicales universales parametrizables; sin productores por género, datasets ni KB gigantes obligatorias; no implementado en Fase 2 |
| Inteligencia sobre recursos locales | `RESOURCE_INTELLIGENCE_ARCHITECTURE.md` | Índice local futuro de samples/loops, instrumentos, plugins VST3/CLAP, presets, efectos, MIDI, rasgos acústicos y capacidades; consultas selectivas y top-K compacto; nunca bibliotecas completas al contexto LLM; no implementado en Fase 2 |
| Identidad provisional centralizada | `PRODUCT_ARCHITECTURE_PRINCIPLES.md` §3 | No cambiar el nombre; separar nombre visible de contratos estables (proyecto, comandos, SDK, DB de biblioteca, claves de entorno); centralizar literales en Fase 3+ |
| Integración opcional de LLM | `AI_INTEGRATION_FUTURE.md` | Fuera de alcance de Fases 1–8; proveedores externos/locales opcionales, tool calling sobre dispatcher, propuestas/dry-run/undo/costes/credenciales seguras; el tutor actual por reglas no es un LLM |

---

## 2. Arquitectura objetivo

### 2.1 Capas

```
┌──────────────────────────────────────────────────────────────────────────────┐
│  QML (hilo GUI): vistas, componentes, layout, animaciones, accesibilidad     │
│  Sin lógica de negocio. Solo properties/signals/slots de la capa siguiente.  │
└───────────────────────────────▲──────────────────────────────────────────────┘
                                │ Q_PROPERTY · signals · slots · Q_INVOKABLE
┌───────────────────────────────┴──────────────────────────────────────────────┐
│  Presentación C++ (hilo GUI)                         src/ui/                 │
│  AppController · ProjectController · TransportController · MeterBridge       │
│  TrackListModel · ClipListModel · MidiNoteModel · EffectChainModel ·         │
│  SendModel · AutomationLaneModel/PointModel · BrowserModel · PluginListModel │
│  LessonModel · ActivityModel · JobsModel · ToastModel · WorkspaceState       │
│  WaveformCache · ClipSummaryCache · PluginEditorBridge · SettingsStore       │
└───────────────────────────────▲──────────────────────────────────────────────┘
        queued invoke / result signal (QThread boundary, QObject::connect)
┌───────────────────────────────┴──────────────────────────────────────────────┐
│  Puente de control (QThread dedicado)                 src/ui/bridge/         │
│  ControlWorker: posee Dispatcher + WasapiEngine + preview engine             │
│  Instala TransportHooks · serializa comandos · allowDir · jobs polling       │
└───────────────────────────────▲──────────────────────────────────────────────┘
                                │ llamadas C++ directas (mismo hilo de control)
┌───────────────────────────────┴──────────────────────────────────────────────┐
│  Núcleo C++20 existente (sin modificar)                                      │
│  daw::core::Dispatcher/Project · daw::audio (Wasapi/Render/Effects/…)        │
│  daw::plugins (CLAP/VST3) · MCP · API JSONL · SDK                            │
└──────────────────────────────────────────────────────────────────────────────┘
```

### 2.2 Componentes del puente C++ (clases y responsabilidades)

| Clase (sugerida) | Base | Hilo | Responsabilidad |
|---|---|---|---|
| `ControlWorker` | `QObject` | Control (`QThread` con event loop) | Único dueño de `Dispatcher`, `WasapiEngine` principal y motor de preview. Crea el `Dispatcher`, instala `TransportHooks` (publish/play/stop/seek/devices/editor/preview), ejecuta comandos y emite `commandFinished(requestId, ok, resultJson, error, stateVersion, durationMs)`. Serializa todo. |
| `DispatcherClient` (fachada en GUI) | `QObject` | GUI | API tipada de alto nivel para los controllers (`requestTrackList()`, `createTrack()`, `setGain()`, …). Genera `requestId`, envía con `QMetaObject::invokeMethod(..., Qt::QueuedConnection)` y entrega resultados vía callbacks/`std::function` en el hilo GUI. Añade prioridad (interactivo > refresco) con una cola interna en el worker. |
| `ProjectController` | `QObject` | GUI | Fachada de estado del proyecto; posee los modelos; escucha `commandFinished` y aplica actualizaciones incrementales; expone `Q_PROPERTY` (projectName, tempoBpm, …) y señales `errorOccurred(code,message,field)`, `stateVersionChanged`. |
| `TransportController` | `QObject` | GUI | Propiedades: `playing`, `positionTicks`, `bar`, `beat`, `tickInBeat`, `tempoBpm`, `timeSigNumerator/Denominator`, `recording`, `deviceName`, `sampleRate`, `channels`, `outputPeakL/R`, `canRecord`, `busy`. Slots: `play()`, `stop()`, `togglePlay()`, `seekTick(t)`, `setTempo(bpm)`, `startRecording(params)`, `stopRecording()`, `cancelRecording()`, `undo()`, `redo()`, `saveProject(path)`, `loadProject(path)`, `newProject()`, `renderJob(params)`. Todo pasa por `DispatcherClient`; el transporte usa `transport.play/stop`, no llamadas directas al motor. |
| `MeterBridge` | `QObject` | GUI (timer 30 Hz) | Lee solo atómicos (`outputPeak()`, `positionSamples()`) y pide `trackPeaksSnapshot()` al worker/engine (o lo recibe por señal a 20–30 Hz); aplica caída 12 dB/s y peak-hold 800 ms; emite arrays compactos que los items Scene Graph consumen. Sin QML por medidor. |
| `TrackListModel` | `QAbstractListModel` | GUI | Filas = pistas. Roles: `trackId`, `name`, `kind`, `color`, `colorIndex`, `gainDb`, `pan`, `mute`, `solo`, `instrumentLabel`, `instrumentKind`, `clipCount`, `effectCount`, `sendCount`. |
| `ClipListModel` | `QAbstractListModel` | GUI | Clips de todas las pistas (orden estable por `trackIndex`/`startTick`). Roles: `clipId`, `trackId`, `kind` (midi/audio), `name`, `startTick`, `lengthTicks`, `selected`, `hasContent`, `contentRevision`, `fadeIn/OutTicks`. |
| `MidiNoteModel` | `QAbstractListModel` | GUI | Notas del clip seleccionado; roles `noteId`, `pitch`, `startTick`, `lengthTicks`, `velocity`, `channel`, `probability`, `selected`. Carga con `midi.get_clip`; actualizaciones quirúrgicas; el `MidiRollCanvas` lee también el vector crudo por API C++ para dibujar. |
| `MixerModel` (o roles de `TrackListModel`) + `MeterModel` | `QAbstractListModel` + `QObject` | GUI | Datos de canal, picos, reducción, etc. Para no duplicar, `TrackListModel` expone roles de mezcla y `MeterBridge` publica picos por índice. |
| `EffectChainModel` | `QAbstractListModel` | GUI | Cadena de la pista seleccionada; roles `effectId`, `kind`, `name`, `enabled`, `isPlugin`, `format`, `params`. Actualiza con `effects.list`/resultados de mutaciones. |
| `SendModel` | `QAbstractListModel` | GUI | Envíos de la pista seleccionada (`mixer.list_sends`), buses disponibles del `TrackListModel`. |
| `AutomationLaneModel` / `AutomationPointModel` | `QAbstractListModel` | GUI | Lanes (`automation.list`) y puntos de la lane seleccionada; metadatos de rango/dominio por target calculados en C++ (tabla §2.11). |
| `BrowserModel` + `BrowserFilterProxy` | `QAbstractListModel` + `QSortFilterProxyModel` | GUI | Fuente unificada: instrumentos nativos (`instruments.list`), plugins (`plugin.list`), samples (`library.search` con filtros reales: query, favorite, tag, collectionId, format, duración, sortBy). Roles: `kind`, `id`, `label`, `subtitle`, `path`, `format`, `durationSeconds`, `bpm`, `key`, `favorite`, `tags`, `readable`, `loadable`. La búsqueda se hace en el dispatcher (debounce 200 ms), no filtrando por heurística de texto en cliente. |
| `PluginListModel` / `LibraryAdminModel` | `QAbstractListModel` | GUI | Resultados de `plugin.scan/list`; bibliotecas y colecciones (`library.list/get_collections`). |
| `LessonModel` + `LearningController` | `QAbstractListModel` + `QObject` | GUI | Catálogo (`learn.list`), estado/progreso (`learn.state`), acciones `learn.start/check/pause/skip/reset`. |
| `TutorController` + `ConversationModel` | `QObject` + `QAbstractListModel` | GUI | Panel AI Producer: mensajes/respuestas de `tutor.ask` (mode/context/problems), ejecución de propuestas con `tutor.apply`, acciones reales (`music.evaluate`, `midi.generate_*`, `sound.analyze_samples`, `render.master`) y `activity.list`. |
| `JobsModel` + `JobsController` | `QAbstractListModel` + `QObject` | GUI | `jobs.start/status/cancel/list`; progreso con timer de 250 ms en el worker; botón cancelar real. |
| `ClipContentCache` | `QObject` + `QThreadPool` | GUI/worker pool | Caché LRU por `(clipId, kind, revision)`: picos de waveform (`clip.waveform`, buckets adaptados al zoom) y resumen de mini-notas (`midi.get_clip` → pares start/len/pitch). Peticiones a través de `DispatcherClient` (hilo de control), nunca desde el pool directamente al `Dispatcher`. Invalida por clip y `stateVersion`. |
| `WorkspaceState` | `QObject` | GUI | Estado de presentación persistente en `QSettings`: vista activa, zoom, scroll, paneles, tema, dispositivo preferido, tamaño de ventana, herramientas, snap. No escribe en el proyecto ni cuenta como mutación. |
| `NativeDialogService` | `QObject` | GUI | `QFileDialog`/`FolderDialog` (Qt Quick Dialogs o diálogo nativo): al aprobar una ruta, el **worker** ejecuta `allowDir(dir)` y después el comando. Devuelve también error legible si el usuario cancela. |
| `PluginEditorBridge` | `QObject` | GUI | Marshalling al hilo GUI para `plugin.open_editor/close_editor` (HWND vía `QWindow::winId()`; ventana nativa propia del plugin, ver §2.9) y devolución síncrona al hook del worker con `BlockingQueuedConnection`. |
| `AudioDeviceService` | `QObject` (lógica en worker) | GUI/worker | Enumera salidas (`enumerateOutputDevices`), reinicia el motor en el worker (stop → start(deviceIndex) → publish) y publica estado/errores. Persiste índice/nombre en `QSettings`. |

### 2.3 Modelos e interfaz QML

- Los modelos derivan de `QAbstractListModel`/`QAbstractItemModel` con `roleNames()` en inglés estable y `dataChanged`/`beginInsertRows`… por actualización. QML usa `ListView`/`TableView`/`Repeater` solo para paneles y listas; **nunca** crea un delegate por nota MIDI, clip, punto de automatización o muestra de waveform: eso lo dibujan items Scene Graph (§2.8) que leen el modelo por C++ (puntero `QAbstractItemModel*` o vector espejo en C++).
- Propiedades expuestas con `Q_PROPERTY(... NOTIFY ...)`; slots `Q_INVOKABLE` o `public slots` con parámetros tipados (nada de `QVariantMap` gigantes en QML salvo en el despachador genérico interno).
- Errores: el worker devuelve `{ok:false, error{code,message,field}, failedIndex}`; `ProjectController` emite `errorOccurred`; QML muestra toast rojo con código + mensaje (en `QString::fromUtf8`, corrigiendo el mojibake ANSI) y registra en `ActivityModel`.
- Conversión de texto: **siempre `QString::fromUtf8(std::string)`** al cruzar la frontera con el núcleo (el núcleo usa UTF-8 en literales y JSON).

### 2.4 Flujo de un comando y refresco de modelos

```
QML (botón/fader/nota) → Controller slot (GUI)
  → DispatcherClient.request(cmd, params, ctxPolicy, callback)
  → [cola con prioridad] → ControlWorker.run() (hilo control)
      → (si aplica) allowDir(dir) por ruta aprobada por el usuario
      → Dispatcher.execute(cmd, params, ctx)
          → afterMutation() → transport.publish() (rebuild renderer, hilo control)
      → emite commandFinished(id, ok, resultJson, error, stateVersion)
  → Controller callback (GUI) → actualización incremental de modelos
      → dataChanged/rowsInserted/rowsRemoved/propertyChanged → QML repinta
```

- **Ningún comando se ejecuta en el hilo GUI.** QML nunca llama a `Dispatcher` ni a `WasapiEngine`.
- **Refresco incremental por dominio** (sustituye a `refreshAll()`):

| Comando(s) exitoso(s) | Acción en modelos |
|---|---|
| `project.load`, `project.load_backup`, `project.create`, `history.undo`, `history.redo`, `system.batch` | Releer `track.list`, `clip.list` por pista (o `project.get` en worker y reconstruir), `automation.list`, `marker.list`; resetear modelos; recargar clip seleccionado |
| `track.create/update/delete/duplicate` | Upsert/elimina fila en `TrackListModel`; recargar clips si cambia estructura |
| `mixer.set_gain_db/pan/mute/solo`, `track.update` | Actualizar rol(es) de la fila afectada con el resultado |
| `mixer.set_master_gain` | Actualizar `masterGainDb` en `TransportController` |
| `midi.create_clip`, `clip.*`, `audio.create_clip`, `audio.delete_clip` | Recargar `clip.list` de la(s) pista(s) afectada(s); invalidar caché de contenido del clip |
| `midi.add_note/update_note/delete_note/duplicate_notes/quantize/transpose/scale_velocity/swing_notes/humanize/groove_humanize` | Recargar `midi.get_clip` del clip activo (o aplicar el resultado si lo devuelve) y refrescar resumen del clip en caché |
| `effects.add/remove/update/add_plugin` | Recargar `effects.list` de la pista |
| `mixer.create_send/update_send/delete_send` | Recargar `mixer.list_sends` de la pista |
| `automation.create/delete_lane` | Recargar `automation.list` |
| `automation.add_point/update_point/delete_point` | Recargar la lane afectada |
| `instrument.set_*`, `instrument.set_params/param` | Recargar `instrument.get_params` y resumen de pista |
| `library.*`, `plugin.scan` | Actualizar `LibraryAdminModel`/`BrowserModel` bajo demanda |
| `learn.*` | `LearningController.refreshState()` (`learn.state`) |
| `recording.*` | `TransportController.recording` + `clip.list` de la pista |

- **Comandos destructivos** (`track.delete`, `clip.delete`, `midi.delete_note`, `effects.remove`, `audio.delete_clip`, `midi.clear_clip`, `automation.delete_lane`, etc.): QML abre diálogo de confirmación; solo tras aceptar, el contexto de esa petición incluye permiso `delete` y `confirm=true`. El contexto base del puente es `read,edit,file,export` (sin `delete`, sin `confirm`). Los comandos no destructivos que internamente usan permiso `delete` (p. ej. `midi.delete_note` según spec) necesitan que el diálogo/gesto sea explícito; el puente mapea la spec `destructive` vs `permission==delete` para decidir confirmación. Documentado y cubierto por tests.
- **Rutas:** el `ControlWorker` arranca con `allowDir(projectDir)` y `allowDir(cwd)`; cada ruta elegida por el usuario en un diálogo nativo concede `allowDir(dirname)` **solo** para esa ruta. Los argumentos CLI (proyecto a abrir) conceden su carpeta. Prohibido `allowDir("C:\\")` o rutas no aprobadas. Tests de seguridad: ruta fuera de lo permitido → `PERMISSION_DENIED` mostrado al usuario sin crash.
- **Lotes:** ediciones múltiples (pegar N notas, aplicar cuantización + humanizar, toggles de pasos, mover selección) se empaquetan en `system.batch` (un undo, un publish, un refresco).
- **Coalescencia de interacción:** fader/pan/knob/velocity arrastran con **estado transitorio local en QML/C++** (preview visual, sin tocar el proyecto); al soltar (o cada ~120 ms si se necesita audio en vivo, con presupuesto y cancelación) se envía **un** comando `mixer.set_*`/`midi.update_note`. El estado transitorio nunca se serializa ni se presenta como verdad del proyecto; si el comando falla, el control revierte al valor del modelo y muestra error. Botones/teclas de paso (nudge) envían un comando por pulsación.
- **Operaciones largas:** `jobs.start` (`render.wav`, `render.mp3`, `analysis.wav`) con `JobsModel` (progreso, cancelar). Las que no tienen job (`render.master`, `render.offline/stems`, `library.scan`, `plugin.scan`, `project.load` con plugins, `sound.analyze_samples`) se ejecutan en el hilo de control con estado `busy` honesto en la UI (botón ocupado + bloqueo de acciones dependientes, sin congelar QML). Si más adelante se aprueba ampliar `jobs.start` a `render.master` (cambio aditivo en el núcleo con tests), el puente lo consumirá sin cambiar QML.

### 2.5 Hilos y tiempo real

| Hilo | Contenido | Prohibido |
|---|---|---|
| **GUI (Qt event loop)** | QML, controllers, modelos, `QAbstractItemModel`, items Scene Graph (hilo de render de Qt Quick es interno del GUI), diálogos nativos, `PluginEditorBridge` | Ejecutar `Dispatcher`, tocar `Project`, bloquear en disco/red, esperar al worker |
| **Control (`QThread` + event loop)** | `Dispatcher`, `WasapiEngine` (principal y preview), hooks, `allowDir`, polling de `jobs`, builds de renderer de `publish` | Tocar QML/QObject de GUI, tocar buffers de audio |
| **Audio RT (WASAPI, ya existente)** | `BlockRenderer::renderBlock`, escritura en buffer, picos atómicos | Cualquier cosa de la GUI/QML; no se modifica |
| **Jobs (std::thread del Dispatcher)** | Render/MP3/análisis sobre copia del proyecto | Mutar el proyecto (ya lo cumplen) |
| **Worker pool Qt (`QThreadPool`)** | Tareas de presentación: preparación de geometría de waveform, cálculo de curvas, formateo de miniaturas (no llaman al Dispatcher directamente; piden datos al worker) | Parsear proyecto, escribir archivos del proyecto |
| **Hooks de transporte** | `publish/play/stop/positionTicks/seekTicks` en hilo control; `openEditor/closeEditor` marshalling bloqueante a GUI; `previewPlay/Stop` en hilo control | Llamar a QML |

- El hilo de audio jamás recibe señales Qt ni objetos QML. `MeterBridge` solo consume atómicos/instantáneas existentes.
- `WasapiEngine::start/stop/publish` se invocan **solo** desde el worker (serializados); `openEditorFor/closeEditorFor` se ejecutan en el hilo GUI a través de `PluginEditorBridge` para que la ventana nativa del plugin tenga bomba de mensajes y pertenencia correcta.
- Al cerrar la app: detener timers, esperar jobs/worker, `WasapiEngine::stop`, `QThread::quit/wait` en orden, sin bloquear el hilo GUI más de lo razonable (indicador de cierre si hace falta).

### 2.6 Sistema de diseño QML

#### Tokens (base: `DESIGN_SYSTEM.md` v2, con correcciones de accesibilidad)

| Token | Valor propuesto | Uso | Contraste / nota |
|---|---|---|---|
| `bg0` | `#18191E` | Fondo ventana | — |
| `bg1` | `#1E2026` | Lienzos | — |
| `panel` | `#23242C` | Barras, strips, cards | — |
| `panel2` | `#2B2D37` | Controles, celdas vacías | — |
| `line` | `#3A3D4A` | Separadores decorativos | 1,43:1 — **solo decorativo** |
| `lineStrong` | `#5B6073` (nuevo, validar ≥3:1 sobre panel/panel2) | Bordes de controles interactivos, handles | ≥3:1 WCAG 1.4.11 |
| `grid` | `#2E3140` | Rejillas musicales | — |
| `text` | `#E9EBF1` | Texto primario | 14,7:1 / `bg0`; 13:1 / `panel` |
| `textSecondary` (`dim`) | `#9AA0B2` (ajustar si se valida) o `#9196A5` | Metadatos | 5,2:1 / panel; ≥4,5 en `panel2` |
| `accent` | `#FF8F2B` | Único acento activo/selección/playhead | 7,7:1 / `bg0`; 6,8:1 / panel |
| `sel` | `#FFB246` | Hover de acento, peak-hold | 8,6:1 / panel |
| `green` | `#58CD82` | Audio/OK/niveles sanos | 7,7:1 |
| `blue` | `#52A2F0` | MIDI/info | 5,7:1 |
| `red` | `#F05656` | Rec, mute, clipping, error | 4,54:1 / panel (usar `#FF6B6B` para texto pequeño si se valida; no usar `red` como fondo de texto) |
| `focus` | `accent` + halo 2 px `#FFB246` | Anillo de foco visible | ≥3:1 |
| `track[8]` | 8 colores actuales | Identidad de pista (nunca aleatoria) | Validar par con texto/íconos; no usar solo color para estado |
| `overlay` | `rgba(0,0,0,0.6)` | Modales | — |
| `disabled` | texto `dim` al 60 % + `opacity` control | Estado deshabilitado | WCAG excluye deshabilitados; siempre acompañar de tooltip con motivo |

Reglas: unidad base 4 px (4/8/12/16/24), radios 4 (controles) / 6 (cards) / 8 (píldoras), borde 1 px, sin gradientes decorativos; un solo acento naranja y 8 colores de pista fijos. Todos los pares texto/fondo y bordes interactivos se comprueban con un script de contraste en CI (`tools/check_contrast.*`) y en revisión visual.

#### Tipografía

- **Inter** vendorizada sin modificar (`src/ui/assets/fonts/`), cargada vía `QFontDatabase::addApplicationFont`/recurso Qt; incluir `OFL.txt` y aviso de copyright. Pesos: Regular 400, Medium 500, SemiBold 600, Bold 700.
- Roles: Display 24/SemiBold (logo), Título 13/SemiBold, Cuerpo 13/Regular, Caption 11/Regular, Micro 10/Medium para hints, Numérico 11/Medium con cifras tabulares (Inter `tnum` vía `QFont::setFeature(QFont::Tag("tnum"), 1)` o `font.features` en QML) para tiempos, dB, BPM, ticks; no usar mono para párrafos.
- Tamaños en píxeles lógicos (Qt 6 escala por DPI del monitor automáticamente); sin tamaños fijos en layouts que no escalen.

#### Iconografía Lucide

- Vendorizar solo el subconjunto necesario (`src/ui/assets/icons/lucide/*.svg`) con versión fijada y `LICENSE` (ISC + MIT de Feather) en recursos.
- `DIcon.qml` + `SvgIconTextureProvider` (C++) que rasteriza `QSvgRenderer` a textura cacheada por `(icon, color, size, dpr)` y la dibuja en Scene Graph; recolorizado por `currentColor` real, nítido a cualquier DPI. Nada de emojis, iconos de sistema ni glifos GDI.
- Tamaños 12/16/18/20 px lógicos, trazo 2 px (Lucide estándar). Iconos con `Accessible.name` cuando son la única etiqueta.

#### Componentes QML reutilizables (`src/ui/qml/components/`)

`DButton` (primary/secondary/ghost/danger/toggle), `DIconButton`, `DTransportButton`, `DTab`, `DNavRail`, `DPanel`, `DSectionHeader`, `DSplitView`/`DPanelHandle` (paneles redimensionables con `QSplitView` o handle propio persistido en `WorkspaceState`), `DScrollBar`, `DFader` (arrastre vertical, doble clic reset, teclado ±, rango por parámetro), `DKnob` (pan/knob angular accesible con teclado), `DMeter` (item Scene Graph con peak-hold real), `DClipView`/`TimelineCanvas` (Scene Graph), `PianoRollCanvas` (Scene Graph), `AutomationCanvas` (Scene Graph), `DStepGrid`, `DBrowserRow`, `DSearchField`, `DComboBox`, `DDialog`, `DConfirmDialog`, `DToast`, `DTooltip`, `DContextMenu`, `DStatusBar`, `DEmptyState`, `DBadge`, `DKeyHint`, `DProgressBar`, `DSpinner` (solo estados ocupado reales), `DJobItem`. Cada componente documenta sus estados y su binding a datos reales.

#### Estados, animaciones y accesibilidad

- Estados obligatorios en todo control: normal, hover, pressed, focus-visible, active/selected, disabled (con motivo), loading (solo operaciones reales en curso), error. Sin hover en disabled.
- Animaciones permitidas y medidas: transición de vista fundido 120 ms; toast desliza 8 px + fundido 150 ms, permanencia 2,5 s; hover 90 ms; medidores ataque instantáneo / caída 12 dB/s / peak-hold 800 ms (en C++); playhead interpolado con reloj de audio (no animación decorativa). Prohibidos rebotes, blur animado, parallax y cualquier animación ligada al hilo de audio; opción «reducir movimiento» en `WorkspaceState` que desactiva fundidos/deslizamientos.
- **DPI:** Qt 6 high-DPI automático (PassThrough/PerMonitorV2). Sin coordenadas absolutas de layout; `Layout`/`anchors`/`SplitView`; probar 100/125/150/200 % y ventanas 1280×720, 1920×1080, 2560×1440; mínimo soportado 1100×700 con paneles plegables/scroll; iconos/fuentes vectoriales.
- **Accesibilidad:** `Accessible.name/role/description/checked/enabled` en todos los controles; foco por teclado (`activeFocusOnTab`, orden lógico, anillo visible); atajos (Espacio, Ctrl+S/O/N, Ctrl+Z/Y, Supr, Ctrl+D, 1-9, T, Esc); estado no comunicado solo por color (texto/forma/icono); tooltips y mensajes de error con código; zoom de texto del sistema respetado; items Scene Graph exponen `Accessible` y ofrecen edición alternativa por teclado/paneles (p. ej. inspector de nota seleccionada); prueba con Narrador/AccScope/Inspect y auditoría de contraste. Tema oscuro primero; tema claro solo se habilita tras validar contraste y capturas.

### 2.7 Scene Graph y virtualización

- Items C++ (`QQuickItem` con `updatePaintNode` + `QSGGeometryNode`, material texto/atlas propio o `QSGSimpleTextureNode` para waveforms):
  - **`TimelineCanvas`** (Arrangement): fondo de rejilla y compases, lanes, clips como rects redondeados, mini-notas (líneas) y waveforms (geometría/textura), marcadores/regiones, selección, playhead, marquee. Culling por viewport y LOD (menos buckets de waveform al alejar).
  - **`PianoRollCanvas`**: teclado, rejilla, filas de escala, notas (color por velocity/pista, borde de selección), ghost/resize handles, lane de velocity integrada, playhead; hasta decenas de miles de notas sin delegates QML.
  - **`AutomationCanvas`**: curva (linear/smooth/step), puntos, relleno, rejilla temporal, playhead.
  - **`DMeter`**: barras segmentadas + peak-hold leyendo `MeterBridge` directamente en C++ (sin bindings QML por segmento).
  - **`EqResponseCanvas`** (opcional Fase 6): curva de `effects.response`.
- Los items reciben datos por métodos/propiedades C++ (`setModel(...)`, `setViewport(...)`, `setSelection(...)`), se marcan sucios con flags y hacen `update()`; nunca iteran el modelo desde JavaScript ni crean objetos QML por elemento.
- Listas extensas (tracks, clips en inspector, browser, plugins, actividad, notas si hubiera lista alternativa) usan `ListView`/`TableView` con virtualización de delegates y modelos `QAbstractItemModel`; `cacheBuffer` acotado; delegates ligeros; `reuseItems`.
- Texto en Scene Graph: atlas de glifos o nodos de texto propios con `QPainterPath`/`QStaticText` cacheado; evitar `Text` QML dentro de bucles densos.

### 2.8 Plugins, dispositivos y servicios de aplicación

- **Editor de plugins (VST3/CLAP):** `plugin.open_editor` se ejecuta en el worker; el hook `openEditor` marshala al hilo GUI (`PluginEditorBridge`) que abre la ventana nativa del plugin como **ventana top-level propiedad del plugin** (`parentHwnd=0` por defecto; o ventana contenedora `QWindow` creada en GUI con `winId()` como HWND padre si el plugin lo exige). Evitar incrustar HWND nativo hijo dentro de la superficie RHI de Qt Quick (airspace/z-order). Se prueba con los fixtures `daw-test.clap` y `daw-test-vst.vst3`; `capturePluginState` (plugin.save_state) y `plugin.get_state/load_state` se exponen en el panel del plugin. Sin ventana embebida decorativa: si el plugin no ofrece GUI, se muestra solo su editor de parámetros generado desde `instrument.get_params`/`effects.list`.
- **Dispositivos de audio:** `AudioDeviceService` enumera salidas con `enumerateOutputDevices()` (o hook `outputDevices`), muestra el dispositivo actual y el formato real (`sampleRate`, `channels`); cambiar dispositivo = `stop` + `start(idx)` + `publish(project)` en el worker, con estado busy/error real y persistencia en `QSettings`. Entradas vía `recording.list_devices`. Ajustes honestos: el motor WASAPI compartido no permite elegir buffer/ASIO/frecuencia; se muestra como información de solo lectura y no se ofrecen controles falsos. PDC: `pdc.get` + `pdc.set_enabled`.
- **Rutas de datos:** en `main()` antes de crear el `Dispatcher`, fijar `DAWAI_LIBRARY_DB` y `DAWAI_LEARN_PROGRESS` a `QStandardPaths::AppDataLocation` si no vienen definidas por el entorno. Así se evita el fallo silencioso al instalar en `Program Files` sin tocar el núcleo. `WorkspaceState` usa `QSettings` (organización/app propias).
- **MCP/API/SDK:** intactos. La app Qt es un cliente más del dispatcher en su proceso, igual que la GUI Win32; `daw.exe mcp/serve/render/info/script` no cambian. Se ejecutan sus suites existentes en cada fase como regresión de contrato.

### 2.9 Riesgos técnicos del puente Qt: revisión obligatoria (Fase 1+)

Esta revisión se incorpora al plan tras la aprobación de Fase 1. Ninguno de estos puntos se resuelve con optimizaciones invasivas del núcleo durante la migración; los que requieran cambio de núcleo se documentan y se abordan solo con aprobación y tests.

1. **Interbloqueo de `BlockingQueuedConnection` en `PluginEditorBridge`.**
   - *Riesgo:* si el hilo GUI llama al worker con `BlockingQueuedConnection` mientras el worker llama al GUI con `BlockingQueuedConnection` (o espera al GUI), ambos se bloquean; también si el hilo GUI se bloquea esperando al worker y el worker necesita al GUI para completar.
   - *Diseño obligatorio:* prohibido GUI→worker bloqueante. El único cruce bloqueante permitido es worker→GUI para `openEditor/closeEditor`, y aun así el worker **no** usará `BlockingQueuedConnection` directo: enviará la petición con `QueuedConnection` y esperará en una condición/promesa con **timeout** (p. ej. 5 s), cancelable al apagar. El worker nunca tendrá locks del `Dispatcher`/motor tomados mientras espera al GUI. El hilo GUI debe tener el event loop activo (no bloquearlo en diálogos modales durante la apertura). Se cubre con test de hilo que simula editor lento y cierre de app simultáneo.
   - *Riesgo específico de plugins:* `WasapiEngine::publish()` cierra editores del renderer anterior bajo lock; el editor abierto puede quedar destruido tras publicar. La UI debe tratar `plugin.open_editor/close_editor` como estado transitorio, cerrar/reabrir de forma segura y no asumir ventana viva tras una mutación.
2. **Afinidad de hilos y ciclo de vida de objetos Qt.**
   - `ControlWorker`, `Dispatcher` y `WasapiEngine` se crean **dentro** del `QThread` de control (slot `started`), no en el hilo GUI ni como miembros con parent cruzado; se destruyen en el mismo hilo antes de `quit()` (orden: detener jobs/timers → `WasapiEngine::stop()` → liberar `Dispatcher` → liberar worker). Los QObject de GUI pertenecen al hilo GUI y se destruyen antes de salir del event loop. Nada de `QObject` con parent entre hilos; conexiones con `Qt::QueuedConnection` y contextos válidos; `QPointer`/`QMetaObject::Connection` para callbacks a objetos posiblemente destruidos.
3. **Seguridad durante el cierre de la aplicación.**
   - Secuencia explícita en `Application`: (a) marcar `closing` y rechazar nuevas peticiones; (b) cancelar trabajos/Jobs cuando sea posible y dejar de emitir timers de UI/medidores; (c) pedir apagado del worker con timeout (si hay comando síncrono largo en curso, mostrar estado «cerrando» y esperar con límite; no `terminate()`); (d) el worker cierra editores de plugins, detiene motores WASAPI (join del hilo RT) y sale; (e) `QThread::wait` acotado; (f) destruir engine QML y controladores. Prohibido que callbacks tardíos del worker toquen modelos/QML destruidos: cada petición lleva `epoch` y el `DispatcherClient` descarta respuestas si el cliente está cerrado o el epoch cambió. Crash/cierre forzado no debe dejar archivos `.tmp` (el núcleo ya escribe atómico).
4. **Sincronización de datos entre modelos GUI y el hilo de renderizado de Scene Graph.**
   - Los `QAbstractItemModel` viven en el hilo GUI; el hilo de render de Qt Quick lee/actualiza `QSGNode` en `updatePaintNode`. **Está prohibido que `updatePaintNode` lea directamente modelos, vectores o `Dispatcher` mientras el hilo GUI los muta** (data race). Cada item Scene Graph mantiene un **snapshot inmutable propio** (vectores de notas/clips/puntos, waveform ya calculada) que se actualiza **solo en el hilo GUI** (`syncFromModel()` al cambiar modelo/estado) y se publica al hilo de render con `update()`; `updatePaintNode` solo consume ese snapshot (intercambio seguro con mutex corto o copia inmutable al marcar sucio; nunca locks durante el dibujo). Recursos GPU (geometría, texturas, atlas) se crean/destruyen solo en el hilo de render; al destruir el item, liberar nodos con `deleteLater`/patrón Qt. Misma regla para `DMeter`/`MeterBridge`: el hilo GUI actualiza el snapshot; el render solo dibuja.
5. **Vida útil de `WasapiEngine` y acceso seguro a sus medidores.**
   - El engine pertenece al worker y solo se crea/arranca/reinicia/detiene allí; el reinicio por cambio de dispositivo o por error reemplaza el estado dentro del worker. La GUI **nunca** guarda punteros crudos al engine ni lo llama: `TransportController`/`MeterBridge` consumen propiedades publicadas por el worker o atómicos leídos de forma explícita (`outputPeak()`, `positionSamples()` son atómicos; `trackPeaksSnapshot()` toma el mutex compartido con el hilo RT, por lo que se invoca en el worker a ritmo acotado —20–30 Hz— y se envía por señal, no desde QML ni por cada frame). Al cerrar o cambiar de dispositivo se invalida el epoch de métricas para no mezclar picos/posición de instancias distintas. Los medidores toleran ausencia de engine (`ready()==false` → 0/«sin dispositivo»).
6. **Acumulación de solicitudes obsoletas en `DispatcherClient`.**
   - *Riesgo:* arrastres, teclas repetidas, búsquedas o cambios de proyecto rápidos pueden encolar cientos de comandos; el `Dispatcher` es serial y cada mutación publica renderer, así que la cola crece y ejecuta trabajo inútil.
   - *Diseño:* cola con prioridades y **claves de coalescencia** (`coalesceKey`, p. ej. `mixer.set_gain_db:17`): una solicitud nueva sustituye a otra pendiente no iniciada con la misma clave (se resuelve el callback anterior como cancelado). Búsquedas con debounce (≈200 ms). Previews de arrastre locales con commit al soltar. Las lecturas de refresco se marcan como «descartables» si llega otra más nueva del mismo dominio. `epoch` de proyecto: al hacer `project.load/create` se descartan respuestas y solicitudes de lectura pendientes de la sesión anterior. Límite de cola con error honesto (`BUSY`) y contadores de diagnóstico (encoladas/ejecutadas/descartadas). Test de ráfaga (1.000 solicitudes) verificando que la cola no crece sin control y que el estado final converge al último valor.
7. **Coste de reconstrucción completa del renderer tras cada mutación.**
   - `Dispatcher::afterMutation()` llama a `transport.publish(project)` en **cada** comando mutante y `WasapiEngine::publish()` construye un `BlockRenderer` nuevo (carga WAVs, instancia plugins). En el hilo de control esto puede tardar decenas/cientos de ms con proyectos grandes.
   - *Mitigación en la UI (sin tocar el núcleo):* commit único al soltar, `system.batch` para ediciones múltiples, prohibido despachar en `onValueChanged` de arrastres, `jobs.*` para operaciones largas, indicador de ocupado real. *Mejora futura del núcleo (no en Fase 1):* publicación incremental / dirty-tracking / reutilización de renderer o renderer dedicado por comando interactivo, con pruebas de audio y de hilos; se deja documentado como deuda técnica priorizable tras la migración.
8. **Permisos persistentes concedidos mediante `allowDir`.**
   - `Dispatcher::allowDir()` añade directorios a una lista que **solo crece** durante la vida del proceso; no existe comando para revocar. Conceder el directorio padre de cada archivo elegido en diálogo es necesario para que `project.save/load`, `library.add`, `render.*` etc. funcionen (hoy la GUI falla fuera del cwd), pero amplía el conjunto de rutas permitidas para siempre (p. ej. tras abrir un proyecto en `D:\`, toda esa carpeta queda permitida en la sesión).
   - *Reglas:* conceder solo el directorio estricto necesario tras una acción explícita del usuario (diálogo nativo o argumento CLI), nunca discos completos ni `..`; registrar en bitácora cada concesión; no reutilizar permisos de una sesión en otra; para el proyecto actual basta la carpeta del proyecto y la del archivo elegido. *Limitación conocida:* no hay revocación ni permisos por operación en el núcleo; si se requiere, será un cambio aditivo aprobado (p. ej. `allowDir` con alcance/expiración o comando de revocación) con tests. Se documenta en el informe de Fase 2.
9. **Compatibilidad entre los diferentes clientes del Dispatcher.**
   - GUI Qt, GUI Win32, CLI, `daw serve`, MCP, SDK y extensones comparten el mismo registro de 164 comandos y semántica (permisos, `confirm`, `simulate`, `stateVersion`, errores estables, bites atómicos). La UI no debe depender de comportamientos no documentados ni crear "atajos" internos: todo lo que ofrezca debe existir ya en el dispatcher (paridad) y las pruebas del núcleo/MCP/API/SDK (516 checks) se ejecutan en cada fase. Los campos nuevos de presentación (selección, zoom, workspace) no se añaden al formato de proyecto salvo decisión explícita; viven en `WorkspaceState`/QSettings. Cualquier extensión futura del contrato (p. ej. más `jobs.*`, escenas/patrones, revocación de `allowDir`) será aditiva, versionada y probada contra todos los clientes.
10. **Rutas de datos de usuario y empaquetado.** `DAWAI_LIBRARY_DB` y `DAWAI_LEARN_PROGRESS` se fijan a `QStandardPaths::AppDataLocation` antes de crear el `Dispatcher` (respetando si el usuario ya definió esas variables de entorno). El despliegue incluye `vc_redist.x64.exe` (windeployqt `--compiler-runtime`) y `licenses/`; se verifica ejecutando desde carpeta limpia sin Qt en `PATH`.

---

### 2.10 Estado del puente tras la Fase 2 (resumen)

La Fase 2 implementó la capa de presentación en `src/ui/` sin modificar `dawlib`: `ControlWorker` (dueño de `Dispatcher` + `WasapiEngine` + hooks en un `QThread` de control), `DispatcherClient` (solicitudes asíncronas con cola priorizada, coalescencia, cancelación de pendientes, contadores y callbacks en el hilo GUI), `PermissionPolicy` (permisos mínimos; `delete`+`confirm` solo tras aprobación explícita), `ProjectController`/`TransportController`/`AppController`, modelos `TrackListModel`/`ClipListModel`/`MidiNoteModel`/`ToastModel`, `WorkspaceState` (QSettings), `MeterBridge` (caída 12 dB/s + peak-hold 800 ms desde telemetría atómica), `PluginEditorBridge` (invocación encolada al hilo GUI con timeout, sin `BlockingQueuedConnection`), `SvgIconItem` (Scene Graph + Lucide) y el módulo QML `Dawai.Studio` con `Theme` (Inter + tokens), 16 componentes reutilizables, shell de validación (`Main.qml`) y galería de desarrollo (`--dev-gallery`). Las pruebas `tst_bridge`, `tst_models`, `tst_studio_smoke`, `tst_qml_shell` y `dawai_studio_smoke` cubren hilo de control, errores, permisos/confirmación, `allowDir`, coalescencia, cancelación, cierre limpio, hook de editor sin deadlock, mutaciones concurrentes, refresco incremental, toasts, transporte sin audio, `MeterBridge`, `WorkspaceState` y componentes QML. Detalle y límites en `PHASE_2_REPORT.md`.

## 3. Estructura de archivos propuesta

```
src/ui/
  main.cpp                         # QGuiApplication, fuentes/licencias, QML engine, ControlWorker
  app/
    Application.{hpp,cpp}          # arranque, ventana, ciclo de vida, orden de parada
    AppController.{hpp,cpp}
    TransportController.{hpp,cpp}
    ProjectController.{hpp,cpp}
    LearningController.{hpp,cpp}
    TutorController.{hpp,cpp}
    JobsController.{hpp,cpp}
    PluginEditorBridge.{hpp,cpp}
    AudioDeviceService.{hpp,cpp}
    WorkspaceState.{hpp,cpp}
    MeterBridge.{hpp,cpp}
    ClipContentCache.{hpp,cpp}
    IconTextureProvider.{hpp,cpp}
  bridge/
    ControlWorker.{hpp,cpp}
    DispatcherClient.{hpp,cpp}
    CommandTypes.hpp               # request/result/error/priority, Q_DECLARE_METATYPE
    PermissionPolicy.{hpp,cpp}     # CallContext por petición, confirmación destructiva, allowDir
  models/
    TrackListModel.{hpp,cpp}  ClipListModel.{hpp,cpp}  MidiNoteModel.{hpp,cpp}
    EffectChainModel.{hpp,cpp} SendModel.{hpp,cpp}
    AutomationLaneModel.{hpp,cpp} AutomationPointModel.{hpp,cpp}
    BrowserModel.{hpp,cpp} BrowserFilterProxy.{hpp,cpp}
    PluginListModel.{hpp,cpp} LessonModel.{hpp,cpp} ActivityModel.{hpp,cpp}
    JobsModel.{hpp,cpp} ConversationModel.{hpp,cpp} ToastModel.{hpp,cpp}
  items/
    TimelineCanvas.{hpp,cpp}  PianoRollCanvas.{hpp,cpp}  AutomationCanvas.{hpp,cpp}
    MeterItem.{hpp,cpp}  QsgTextAtlas.{hpp,cpp}  WaveformTexture.{hpp,cpp}
  qml/
    Main.qml
    views/    SessionView.qml ArrangementView.qml PianoRollView.qml MixerView.qml
              RackView.qml AutomationView.qml LibraryView.qml AiProducerPanel.qml
              LearnView.qml SettingsView.qml PluginEditorPanel.qml
    components/ (lista §2.6)
    theme/    Theme.qml (singleton) Typography.qml Motion.qml IconCatalog.qml
  assets/
    fonts/Inter-*.ttf + OFL.txt
    icons/lucide/*.svg + LICENSE
    licenses/ (LGPLv3.txt, Qt notices, third-party notices, OFL, ISC)
    qml.qrc (o recursos gestionados por qt_add_qml_module)
tests/
  qt/       tst_bridge.cpp tst_models.cpp tst_permissions.cpp tst_cancel.cpp
            tst_clipcache.cpp tst_screens.cpp (grabWindow golden) 
  qml/      tst_components.qml tst_navigation.qml tst_pianoroll.qml ...
  fixtures/ demo_project.daw.json (o script generador versionado) + generate_fixture.py
  perf/     benchmark_project.json / generate_perf_project.py
CMakePresets.json
docs/qt6-migration/  PHASE_0_AUDIT.md MIGRATION_PLAN.md PHASE_1_REPORT.md ... phaseN/ (capturas)
```

`CMakeLists.txt`: se conserva `dawlib`, `daw`, `daw-gui` (legacy), fixtures y `daw_tests` sin cambios de fuentes; se añade opción `DAWAI_BUILD_QT_UI` (ON por defecto cuando Qt 6.12 se encuentra; FATAL_ERROR claro si falta) y el target `dawai-studio` con `qt_add_executable` + `qt_add_qml_module(URI Dawai.Studio VERSION 1.0 ...)`, `find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 QuickLayouts QuickDialogs2 Svg Test QuickTest)`, `CMAKE_AUTOMOC` solo para el target Qt, `qt_standard_project_setup(REQUIRES 6.12)`, instalación con `windeployqt` y copia de `licenses/`. Subir `cmake_minimum_required` a 3.25 (Qt recomienda 3.25). `scripts/build.ps1` pasa a delegar en CMake (o se mantiene como wrapper de compatibilidad) para eliminar la deriva con `CMakeLists.txt`.

---

## 4. Cobertura funcional de los 10 módulos (contrato UI ↔ dispatcher ↔ huecos)

| # | Módulo / vista | Controles y comandos reales | Huecos del núcleo → tratamiento honesto | Fase |
|---|---|---|---|---|
| 1 | **Transporte** (`TopBar` + `TransportController`) | `transport.play/stop/get/set_tempo/set_position`; `recording.start/stop/cancel/status` (botón Rec real; estado deshabilitado con motivo si no hay entrada/dispositivo); `history.undo/redo/list`; `project.create/save/load/load_backup`; render vía `jobs.start` (`render.wav`, `render.mp3`) o `render.offline/master/stems` (diálogo con busy real si no hay job); `mixer.set_master_gain`; TEST SALIDA (`audio.preview` de tono generado o preview engine); meter OUT real; undo/redo habilitado por profundidad | Sin loop/cycle, metrónomo, compás editable, tempo map ni count-in en el núcleo → no se muestran controles (o chip informativo no interactivo). Sin llamadas directas al motor | 3 |
| 2 | **Arrangement** (`ArrangementView` + `TimelineCanvas`) | Selección simple/múltiple, arrastre (preview local → `clip.move` al soltar), resize (`clip.resize`), split (`clip.split`), duplicar (`clip.duplicate`), borrar (`clip.delete` con confirmación), fades (`clip.set_fades`), crear clip MIDI/audio/doble clic (`midi.create_clip`, `audio.create_clip`), marcadores (`marker.list/create/delete`), regiones (`region.list/create/delete`), seek (`transport.set_position`), zoom/scroll, waveforms (`clip.waveform`) y mini-notas (`midi.get_clip`) desde caché con LOD, playhead real | Sin escenas, sin mover clip entre pistas, sin reordenar pistas, sin comping → no se ofrece. Session view: cuadrícula de slots reales por compases (seleccionar clip / crear clip en compás) sin modelo de escenas falso; se etiqueta como «Clips por compás», no «Escenas» | 4 |
| 3 | **Piano Roll** (`PianoRollView` + `PianoRollCanvas`) | Dibujar/borrar (`midi.add_note/delete_note`), seleccionar/mover/redimensionar (preview local → `midi.update_note`), velocity lane (`midi.update_note`), multiselección + copia/duplicado (`midi.duplicate_notes` o `system.batch`), cuantizar (`midi.quantize`), swing (`midi.swing_notes`), transponer (`midi.transpose`), escalar velocity (`midi.scale_velocity`), humanizar/groove (`midi.humanize/groove_humanize`), probabilidad (`probability` en add/update), vaciar (`midi.clear_clip` confirmado), zoom H/V, snap (UI), reproducción desde posición | Sin preview auditivo de nota aislada (no hay comando; no se simula); sin ghost notes de otras pistas si no se cargan explícitamente; escala solo como guía visual configurable por el usuario (no hay tonalidad en el modelo) | 5 |
| 4 | **Mixer** (`MixerView`) | Faders/pan/M/S (`mixer.set_gain_db/pan/mute/solo`), master fader (`mixer.set_master_gain`), medidores reales por pista/master, cadena FX (`effects.list/add/remove/update/response`), plugins (`effects.add_plugin`, `instrument.set_vst3/clap`), parámetros de efectos/instrumentos generados desde las specs reales (`effects.list`, `instrument.get_params/set_param/set_params`, `plugin.presets`), bypass, editor nativo (`plugin.open_editor/close_editor/save_state/get_state/load_state`), sends a buses (`mixer.list_sends/create_send/update_send/delete_send`), PDC (`pdc.get/set_enabled`) | Sin knobs para parámetros que el núcleo no expone; instrumentos/efectos nativos se listan desde `instruments.list` y el catálogo real de efectos; sin «analizador» ficticio | 6 |
| 5 | **Channel Rack** (`RackView` + `DStepGrid`) | Filas = pistas MIDI con selector de clip explícito (primer clip o elegido por el usuario; si no hay clip, botón «Crear clip» → `midi.create_clip`); rejilla de pasos real (división elegible 1/4, 1/8, 1/16 según rejilla del proyecto) mapeada a notas del clip; clic activa/desactiva (`midi.add_note/delete_note` por paso o `system.batch`); velocity por paso (`midi.update_note`); pitch por fila **elegido por el usuario y visible** (no inferido del nombre); selector de instrumento (`instrument.set_native/set_clap/set_vst3/set_synth`); sin preview falso | Sin «patrones» ni «canales» separados de pistas en el modelo → el Rack se presenta como «Secuenciador de pasos del clip»; no se simulan patrones múltiples ni swing por rack | 5 |
| 6 | **Biblioteca** (`BrowserPanel`, `LibraryView`) | Categorías reales: Instrumentos (`instruments.list`), Plugins (`plugin.scan/list`), Samples (`library.search` con query/favorite/tag/collectionId/format/duración/sortBy), Favoritos (`library.search favorite=true` + `library.set_favorite`); registro/escaneo/borrado de bibliotecas (`library.add/scan/remove/list`), colecciones (`library.*_collection`), tags/BPM/tonalidad (`library.set_tags/set_metadata`), metadata (`library.get_metadata`), preview (`library.preview/stop_preview` o `audio.preview`), insertar (`library.load_sample` target playlist/sampler, `instrument.set_native` sampler, doble clic/DnD), drag&drop con feedback real | Formatos FLAC/MP3/OGG con `readable=false` se muestran como no reproducibles (honesto); sin heurísticas de texto para categorías; `plugin.scan` es largo → busy real | 6 |
| 7 | **Automatizaciones** (`AutomationView` + `AutomationCanvas`) | Lista de lanes (`automation.list` filtrable por pista), crear lane eligiendo target real: `gainDb` (−60..24), `pan` (−1..1), `fxParam` (efecto + `paramId` de la cadena, normalizado 0..1), `masterGainDb` (−60..12, trackId 0), `sendDb` (−60..12, effectId = bus); elegir curva `linear|smooth|step`; añadir/arrastrar/editar/borrar puntos (`automation.add_point/update_point/delete_point`); borrar lane (`automation.delete_lane` confirmado); zoom/scroll; playhead real; undo/redo | Sin automatización de parámetros de plugin fuera de `fxParam`; sin curvas Bézier libres (solo las del modelo) | 6 |
| 8 | **Productor IA** (`AiProducerPanel` + `TutorController`) | Pregunta libre al tutor local (`tutor.ask`, con contexto de módulo) → respuesta real (`mode`, `context`, `problems`) con botón «Aplicar propuesta» (`tutor.apply`, confirmación y actor `tutor`); acciones con parámetros reales: `music.evaluate`, `midi.generate_chords/melody/bass/drums/arpeggiate`, `midi.groove_humanize`, `midi.detect_key/chords`, `sound.analyze_samples` (rutas aprobadas), `render.master` (ruta elegida por el usuario, busy real; nunca `build/ai_master.wav` fijo); historial de acciones desde `activity.list`; todo aparece en bitácora; jobs con progreso/cancelar | No hay LLM externo en el núcleo → el panel es el tutor/reglas reales, no un chat simulado; si el usuario quiere un modelo externo, sería integración aparte (no en este plan) | 7 |
| 9 | **Learning** (`LearnView` + `LearningController`) | Catálogo con niveles (`learn.list`), iniciar/continuar (`learn.start`), estado y paso actual (`learn.state`), comprobar postcondición (`learn.check`), pausar (`learn.pause`), omitir (`learn.skip`), reiniciar (`learn.reset`), progreso y lecciones completadas; pista contextual con `tutor.ask(module)`; refresco tras cada paso | El progreso se guarda en `learn-progress.json` (redirigido a AppData, §2.8) | 7 |
| 10 | **Ajustes de audio** (`SettingsView`) | Lista real de dispositivos de salida y selección (servicio `AudioDeviceService` en worker, con estado busy/error); dispositivo y formato actuales (`deviceName`, `sampleRate`, `channels`); dispositivos de entrada (`recording.list_devices`); PDC (`pdc.get`, `pdc.set_enabled`); TEST SALIDA; rutas de biblioteca/learning; tema (oscuro validado; claro solo si está validado); «Acerca de / Licencias»; atajos de teclado | Sin buffer/ASIO/frecuencia exclusiva (no soportado por el motor compartido) → no se ofrecen controles; se documenta como limitación | 3/6 |

---

## 5. Fases de ejecución

Cada fase termina con: **compilación CMake limpia + suite del núcleo + tests nuevos + ejecución real + capturas en `docs/qt6-migration/phaseN/` + informe `PHASE_N_REPORT.md`**. Sin errores funcionales/visuales abiertos no se declara completada.

### Fase 1 — Integración de Qt 6 con CMake (EJECUTADA)

- **Estado:** completada; evidencia en `docs/qt6-migration/PHASE_1_REPORT.md` y `docs/qt6-migration/phase1/`.
- **Objetivo:** toolchain Qt + CMake funcionando sin tocar el núcleo ni retirar la GUI Win32.
- **Trabajo:**
  1. Instalar Qt 6.12.1 MSVC 2022 x64 (módulos `qtbase`, `qtdeclarative`, `qtsvg`, `qttools` si se usa; sin módulos GPL-only). Documentar método (Online Installer o `aqtinstall` con verificación de integridad) y `CMAKE_PREFIX_PATH`. **Resultado real:** `aqtinstall 3.3.0` no soporta el nuevo layout de repositorio de Qt 6.12 (`qt6_6121/qt6_6121_msvc2022_64/Updates.xml`) y el Online Installer exige cuenta; se implementó `scripts/install_qt.py`, que descarga del repositorio oficial con verificación SHA-256/SHA-1 y extrae con 7-Zip/py7zr.
  2. CMake: `cmake_minimum_required(3.25)`, `CMakePresets.json` (Release/Debug Qt, variante `core-only` para entornos sin Qt), `find_package(Qt6 6.12 COMPONENTS ...)`, `qt_standard_project_setup(REQUIRES 6.12)`, target `dawai-studio` (`qt_add_executable` + `qt_add_qml_module` con `main.cpp` mínimo que abra una ventana vacía con `ApplicationWindow` + `Text` de versión), `windeployqt` en install, copia de licencias. `dawlib`, `daw`, `daw-gui` (legacy), fixtures y `daw_tests` intactos.
  3. `scripts/build.ps1`: wrapper de CMake (conserva `-RunTests` y `-Full`; añade `-Mode core|qt|auto`, `-Preset`, `-Deploy`, `-Clean`) y actualizar `scripts/run_tests.py` (reglas para `src/ui/**`, `tests/qt/**`, `tests/qml/**`, `CMakeLists.txt`/presets → suite correspondiente; el núcleo sigue FULL).
  4. CI: instalar Qt 6.12.1 (repositorio oficial + caché), compilar ambos presets, ejecutar `daw_tests` + CTest (Qt Test, QuickTest y smoke del ejecutable) y publicar artefactos si falla. `QT_QPA_PLATFORM=offscreen` para tests sin ventana.
  5. Verificar licencias: incluir textos LGPLv3/GPLv3 y `licenses/NOTICE.md`; pantalla de créditos completa en Fase 2.
- **Pruebas/DoD:** CMake limpio en Release y Debug; `daw_tests` 516 ok; `dawai-studio.exe` arranca y muestra ventana vacía (captura), `daw-gui.exe` legacy sigue arrancando; CI verde con Qt; `windeployqt` produce carpeta ejecutable desde cero; sin cambios en `dawlib`/core.

### Fase 2 — Puente C++/QML y sistema de diseño (EJECUTADA)

- **Estado:** completada; evidencia y límites en `docs/qt6-migration/PHASE_2_REPORT.md`. No se implementaron vistas definitivas (Arrangement, Piano Roll, Mixer, Channel Rack, AI Producer quedan para después de la Fase 2A).
- **Objetivo:** cimientos del puente y del design system, con datos reales. **No implementa vistas definitivas**: solo componentes base, galería de desarrollo y una pantalla de validación del circuito QML↔controller↔dispatcher. Las vistas de producto llegan tras la Fase 2A y la aprobación de dirección visual.
- **Trabajo:**
  1. `ControlWorker` + `DispatcherClient` + `ProjectController` + `TransportController` + `PermissionPolicy` + hooks centralizados (publish/play/stop/position/seek/devices/preview/editor). Arranque con `DAWAI_LIBRARY_DB`/`DAWAI_LEARN_PROGRESS` en AppData. Cola priorizada, serialización, timeouts/errores.
  2. Modelos base: `TrackListModel`, `ClipListModel`, `MidiNoteModel` + actualización incremental por resultado de comando (tabla §2.4). `WorkspaceState` (QSettings). `MeterBridge` (timer 30 Hz, atómicos).
  3. Design system QML: `Theme` singleton (tokens §2.6, validación de contraste automática), `Typography` con Inter embebida, `DIcon` con Lucide embebido, componentes base (`DButton`, `DIconButton`, `DTab`, `DPanel`, `DSectionHeader`, `DSplitView`, `DFader`, `DKnob`, `DMeter`, `DToast`, `DSearchField`, `DDialog`, `DTooltip`, `DStatusBar`, `DEmptyState`) y galería de componentes **solo en build de desarrollo** (`--dev-gallery` o test QML; no se envía como vista de producto).
  4. Pantalla shell mínima: ventana con top bar vacía + panel de demostración interno conectado a `TrackListModel` real (p. ej. lista de pistas de un fixture cargado por CLI) y botón de play/stop real vía `transport.play/stop` para validar el circuito completo.
  5. Tests: `tst_bridge` (hilo de control, cola, errores, permisos, allowDir), `tst_models` (roles/actualización), `tst_theme`/`tst_components.qml` (QuickTest), captura real con `QQuickWindow::grabWindow`. Fixture `tests/fixtures/demo_project.daw.json` versionado (o generador reproducible).
- **DoD:** QML no referencia `Dispatcher` directo; test de hilo de control (assert de afinidad); 516 ok + tests Qt verdes; galería/interfaz mínima capturada; contraste verificado; CI ejecuta QuickTest; sin regresiones de API/MCP.

### Fase 2A — Visual Design & UX (APROBADA — A1 Modular Dark por defecto; A2/A3 seleccionables)

- **Estado:** ejecutada el 2026-12-17 (commit `dadaad8`) y **aprobada por el usuario**. Dirección aprobada: **A1 Modular Dark** como tema predeterminado; conservar **A2 Modular Creative** y **A3 Modular Minimal** como temas seleccionables; incorporar opcionalmente el tinte de pista de A2 y reducir bordes innecesarios en paneles secundarios siguiendo A3; mantener identidad visual, densidad profesional, Inter, Lucide y arquitectura modular; mantener paneles inferiores contextuales; preparar escalado configurable de la interfaz y prever paneles desacoplables y soporte multimonitor. **No realizar otro rediseño completo.** Evidencia y detalle en `docs/qt6-migration/PHASE_2A_REPORT.md`. Dirección explorada: **Propuesta A — Modular** con tres variantes (A1 Modular Dark, A2 Modular Creative, A3 Modular Minimal) implementadas en un único prototipo Qt 6/QML aislado (`dawai-design-preview`, módulo `Dawai.DesignPreview`), datos DEMO etiquetados + fixture real de Fase 2, 6 vistas principales + automatización, 7 workspaces con persistencia, AI Producer como centro de control, capturas reales de las 3 variantes × 6 vistas en 1280×720/1920×1080/2560×1440 + DPI 100/125/150/200 % + estados, documentación (`VISUAL_DESIGN_PROPOSALS.md`, `DESIGN_SYSTEM.md` v3, `UX_WORKFLOWS.md`, `WORKSPACE_ARCHITECTURE.md`, `AI_PRODUCER_UX.md`, `LEARNING_GUIDE_PHASE_2A.md`) y tests Qt nuevos. **No se implementaron vistas definitivas; núcleo, puente, GUI Win32, MCP/API/CLI/SDK sin cambios.**
- **Objetivo:** definir y validar la calidad visual y la experiencia de DAWAI Studio **antes** de construir las vistas definitivas. La migración no es una reproducción QML de Win32: esta fase produce dirección de arte, prototipos navegables y un sistema de identidad aprobado por el usuario.
- **Entregables:**
  1. **Tres propuestas visuales diferenciadas** para DAWAI Studio (p. ej. dirección A «consola oscura de alta densidad», B «estudio modular con acento cromático funcional», C «mesa de edición minimalista cinematográfica»), cada una con racional, paleta, tipografía, tratamiento de iconos, profundidad/bordes, motion y referencias de calidad (Bitwig Studio, FL Studio, Logic Pro, Ableton Live) sin copiar ninguna interfaz.
  2. **Propuesta de identidad visual propia:** logotipo/wordmark, marca de aplicación, paleta semántica, iconografía Lucide curada, ilustraciones/estados vacíos, tono de microcopy, sonido/feedback visual.
  3. **Prototipos visuales de alta fidelidad** (HTML/QML estático o mockups interactivos; datos de demostración claramente marcados como «DEMO») de: **Arrangement**, **Piano Roll**, **Mixer**, **Channel Rack** y **AI Producer**, más shell/transporte como contexto. Los prototipos no se envían en el producto final.
  4. **Distribución coherente de paneles y herramientas:** top bar de transporte, navegación/espacios de trabajo, browser lateral, paneles acoplables/plegables y redimensionables, barra de estado, toasts, menús contextuales, diálogos y estados vacíos/carga/error.
  5. **Espacios de trabajo personalizables:** definición de layouts (p. ej. «Composición», «Mezcla», «Edición MIDI», «Producción IA»), guardado/restauración de paneles, tamaños y visibilidad; qué se persiste en `WorkspaceState` y cómo se restaura en 1280×720, 1920×1080 y 2560×1440.
  6. **Controles profesionales especializados en producción musical:** faders de alta precisión con escala/ganancia, medidores segmentados con peak-hold y clipping, knobs/pan con doble clic y teclado, clip con waveform/mini-notas, edición de notas con velocity/probabilidad, lanes de automatización, step grid, browser con preview/audición, timeline con zoom/scroll/snap. Cada control define sus estados (hover, pressed, focus, active, disabled, loading, error), unidades y comportamiento de teclado.
  7. **Diseño de estados vacíos, menús contextuales, diálogos y notificaciones:** textos, iconografía, acciones primarias/secundarias, confirmación de acciones destructivas, toasts con duración y accesibilidad, diálogo de render/guardado/carga/ajustes.
  8. **Adaptación a 1280×720, 1920×1080 y 2560×1440:** densidad, tamaños mínimos, comportamiento de paneles (colapso/overflow/scroll), escalado DPI (100–200 %) y tipografía legible.
  9. **Guía de estilo viva** (`docs/qt6-migration/design/`) con tokens finales (colores con contraste medido, tipografía Inter, rejilla de espaciado, radios, sombras/elevación, motion), inventario de componentes y reglas de composición; se convertirá en la base del `Theme`/componentes QML de Fase 3+.
- **Criterios de calidad visual (evaluación independiente de compilación/tests):** evitar apariencia de aplicación administrativa, interfaces genéricas de Qt, botones excesivamente grandes, bordes innecesarios alrededor de todo, espacios vacíos sin propósito, texto diminuto o de bajo contraste, exceso de colores/decoración y copia de la distribución Win32 anterior. Priorizar alta densidad sin saturación, jerarquía Inter clara, iconografía Lucide coherente, controles compactos y precisos, waveforms/notas legibles, faders/medidores profesionales, paneles redimensionables/plegables, interacción rápida y fluida, e identidad reconocible.
- **Reglas:** los prototipos pueden usar datos de demostración **claramente identificados**; la aplicación final no puede simular funcionalidades (solo comandos reales del dispatcher). No se implementan las vistas definitivas (Fase 3+) hasta que el usuario apruebe una dirección visual. La aprobación se registra en un informe `PHASE_2A_REPORT.md` con capturas de los prototipos en las tres resoluciones.
- **DoD:** tres propuestas + identidad + prototipos de las cinco vistas + guía de estilo + distribución/workspaces/estados documentados y capturados en 1280×720, 1920×1080 y 2560×1440; revisión y aprobación explícita del usuario sobre una dirección (o fusión de elementos) antes de arrancar la Fase 3.
- **Resultado Fase 2A (2026-12-17):**
  - **Prototipo real aislado:** target CMake `dawai-design-preview` (no instalado/desplegado) + librería estática `dawai_preview_ui` con módulo QML `Dawai.DesignPreview`; `PreviewController` C++ lee el fixture real `tests/fixtures/phase2_demo.daw.json` (6 pistas MIDI, 6 clips, 109 notas, 128 BPM) y construye datos de prototipo etiquetados; añade 2 pistas de audio DEMO y datos de mezcla/rack/automatización; sin Dispatcher/motor/audio/MCP reales. 48 archivos QML (shell, 6 vistas + automatización, paneles contextuales, AI Producer, sistema `P*`), iconos Lucide ampliados a 90.
  - **Variantes:** A1 Modular Dark, A2 Modular Creative y A3 Modular Minimal comparten arquitectura/distribución y cambian solo tokens/flags en `PTheme.qml`; identidad provisional DAWAI, Inter + Lucide, paleta oscura neutra, un acento funcional, 8 colores de pista, radios 3–5 px, sin tarjetas web/sombras/gradientes; contraste medido en `DESIGN_SYSTEM.md §3` (`text` ≥ 13:1, `text2` ≥ 6:1, `text3` ≥ 4,5:1 sobre `bg2`, `lineStrong` ≥ 3,19:1, foco ≥ 8,9:1). Recomendación: **A1** (ver `VISUAL_DESIGN_PROPOSALS.md §8`).
  - **Prototipos obligatorios:** Arrangement, Piano Roll, Channel Rack, Mixer, Device Rack y AI Producer, más Automatización, navegador, editor de clips, cadena de dispositivos, instrumentos, efectos, mixer compacto e inspector pista/clip; estados vacío/error/cola/completado, menú principal, menús contextuales, ayuda modal, toasts, tooltips, foco y atajos. Datos DEMO claramente etiquetados; AI Producer sin conexión MCP/LLM simulada y con distinción explícita tutor por reglas vs LLM.
  - **Workspaces y layout:** 7 workspaces (Production, Composition, Sound Design, Mixing, AI Production, Mastering, Custom) con defaults proporcionales, paneles redimensionables/ocultables/maximizables/restaurables, guardado/restablecimiento por workspace en `QSettings` aislado, barra dev solo prototipo (F2) y modo CLI reproducible; evaluación de docking en `WORKSPACE_ARCHITECTURE.md §8` (se elige divisores propios + presets, sin dependencias nuevas).
  - **UX AI Producer:** consola de 3 columnas con objetivo, plan, operaciones, cambios, agentes/conexiones (Orquestador local de ejemplo, Tutor local por reglas, MCP/API no conectados, Proveedor LLM ninguno opcional), recursos, permisos, aprobaciones, evaluación, actividad, trabajos, historial y errores; modos conceptuales Manual/Copilot/Autopilot; escalado responsivo 1.0–1.8; UX futura Fase 2B documentada en `AI_PRODUCER_UX.md`.
  - **Validación:** Release y Debug compilados (todos los targets Qt); CTest Release 8/8 y Debug 8/8; nuevos tests `tst_design_preview_controller` y `tst_design_preview_ui` (este último cubre variantes, workspaces, todos los editores/paneles, interacciones AI, ayuda F1/Esc, persistencia/reset y 3 resoluciones); 516/516 checks del núcleo en `qt-release` y `core-release` (37 suites); core-only sin Qt compilado (`daw.exe`, `daw-gui.exe`, `daw_tests.exe`); `tst_bridge` de Fase 2 corregido en su uso de puntero tras destruir el cliente (fallo latente que solo se manifestaba en Debug). Evidencia en `docs/qt6-migration/phase2a/logs/`.
  - **Capturas reales:** 54 capturas de vistas (3 variantes × 6 vistas × 3 resoluciones) en `docs/qt6-migration/phase2a/captures/<A1|A2|A3>/<vista>/<resolución>.png`, 6 de DPI (100/125/150/200 % + extras) en `dpi/`, 13 de estados/workspaces/paneles en `states/`, manifiesto con SHA-256 en `captures/manifest.json`; generador reproducible `scripts/capture_phase2a.py`.
  - **Documentación:** `PHASE_2A_REPORT.md`, `VISUAL_DESIGN_PROPOSALS.md`, `DESIGN_SYSTEM.md` v3, `UX_WORKFLOWS.md`, `WORKSPACE_ARCHITECTURE.md`, `AI_PRODUCER_UX.md`, `LEARNING_GUIDE_PHASE_2A.md` y este plan actualizado.
  - **Límites:** no se implementan vistas definitivas, daemon compartido (Fase 2B), proveedores LLM, Resource Intelligence, genre-agnostic completo ni renombrado; CI no ejecutada en GitHub Actions desde este entorno; auditoría de lector de pantalla/zoom de texto y rendimiento de frames quedan para Fase 8. **Decisión del usuario:** dirección visual aprobada (A1 por defecto, A2/A3 seleccionables; tinte de pista opcional de A2 y menos bordes secundarios de A3 permitidos); sin nuevo rediseño. **Próximo hito:** Fase 2B (aprobación/ejecución por subfases, empezando por 2B.1 tras aprobar la auditoría 2B.0).

### Fase 2B — Shared Core, Live AI & Modular Architecture (2B.0/2B.1/2B.2/2B.3 aprobadas; 2B.4 ejecutada pendiente de aprobacion)

- **Estado:** **Fases 2B.0 (auditoria/plan), 2B.1 (Shared Core Daemon), 2B.2 (sesion compartida) y 2B.3 (Live Agent Follow) aprobadas/ejecutadas**; **Fase 2B.4 (Modular Graph Engine) ejecutada el 2026-12-18 y pendiente de aprobacion explicita del usuario**; **2B.5-2B.10 pendientes de aprobacion**. Evidencia 2B.0/2B.1/2B.2 en sus informes y `phase2b*/`; evidencia 2B.3 en `PHASE_2B3_REPORT.md` y `phase2b3/`; evidencia 2B.4 en `PHASE_2B4_REPORT.md` y `phase2b4/`.
- **Objetivo:** construir antes de las vistas definitivas el núcleo compartido entre procesos (daemon local headless), la sincronización entre clientes, el seguimiento visual de agentes (Live Follow), el motor de grafos modular (Routing Grid, FX Grid, Sound Grid), la API/MCP modular, la infraestructura de control humano/agente, la biblioteca DSP compartida y la validación/estabilidad, manteniendo el modo standalone y la compatibilidad de clientes/proyectos.
- **Principios obligatorios:** C++20 en núcleo/daemon/grafos; core-only sin Qt; sin QML en el hilo de audio; sin duplicar lógica musical entre GUI y MCP; no eliminar interfaces Win32; no reescribir innecesariamente el motor; preservar compatibilidad de proyectos; versionar protocolos y formatos; revisar licencias antes de nuevas dependencias; mantener el nombre DAWAI; no introducir controles falsos; sin dependencias obligatorias de servicios externos; commits independientes por subfase; documentar límites reales; priorizar estabilidad/calidad sobre cantidad.
- **Subfases (detalle, alternativas, tareas, tests y DoD en `PHASE_2B_IMPLEMENTATION_PLAN.md`):**

| Subfase | Contenido | Estado |
|---|---|---|
| **2B.0** | Auditoría técnica completa, línea base, arquitectura propuesta, plan detallado y roadmap | **Aprobada; ejecutada** |
| **2B.1** | Shared Core Daemon (`dawai-core` C++20 sin Qt), IPC named pipe con ACL, sesiones, hilo de control, lifecycle, refactor transaccional mínimo, seguridad base, cliente C++ | **Aprobada; ejecutada** |
| **2B.2** | Sincronización entre clientes: revisiones monotónicas, `expectedRevision`/conflictos, ChangeSets/eventos incrementales/journal/resync, idempotencia, backpressure, `CommandTransport` Qt + `IpcTransport`, fachadas MCP/API/CLI/SDK, reconexión | **Aprobada** (commit `9624806`) |
| **2B.3** | Live Agent Follow: `AgentActivityController`, eventos reales, modos Live Follow/Overview/Free Navigation, agrupación/highlights/progreso, prioridad manual, suspensión/restauración, superficie de validación real (no vistas definitivas) | **Aprobada** (commit `67e5e0f`) |
| **2B.4** | Modular Graph Engine `dawgraph` + `dawdsp` mínimo: señales/puertos/nodos, registro, validación, compilador, runtime RT-safe, publicación/reclamación diferida, serialización/presets/subgrafos, demo y docs futuras | **Ejecutada; pendiente de aprobación** |
| **2B.5** | Routing Grid: routing real del proyecto como grafo editable, integración en motor/PDC, comandos, editor Scene Graph con A1 | **Ejecutada; pendiente de aprobación** |
| **2B.6** | FX Grid: `dawdsp` compartido, nodos FX/paralelo/sidechain/LFO/PDC/bypass/wet-dry, presets, evaluación de plugins como nodos, editor | **Ejecutada; pendiente de aprobación** |
| **2B.7** | Sound Grid: módulos de síntesis priorizados, polifonía/voice stealing, anti-aliasing, analizadores reales, instrumento de grafo en Device Rack, editor | Pendiente |
| **2B.8** | Modular MCP/API: specs ampliadas (JSON Schema, unidades, rangos, ejemplos, permisos, capacidades, reversibilidad), comandos `graph.*`/lotes, bajo consumo de tokens, paridad de transportes | Pendiente |
| **2B.9** | Interacción humana y agentes: modos Manual/Copilot/Autopilot compartidos, Take Control/Resume, aprobaciones, permisos/revocación/límites, historial/undo atribuido, conflictos/recuperación, Activity Timeline y Replay visual; AI Producer con estado real | Pendiente |
| **2B.10** | Validación y estabilidad: matriz Release/Debug/core-only, concurrencia/reconexión/recuperación/audio real/rendimiento, seguridad, accesibilidad de superficies nuevas, docs futuras (Native Plugin Suite, Sound Intelligence, On-Demand Preset, Sound Compatibility) y cierre | Pendiente |

- **Resultado Fase 2B.0 (2026-12-17):**
  - **Línea base verificada:** CTest Release **8/8** (35,94 s) y Debug **8/8** (427,41 s); núcleo **516 ok / 0 fallos / 37 suites** en `build/qt-release` (26,2 s) y `build/core-release` (26,5 s); 164 comandos, formato v7; logs en `phase2b0/logs/`. CI revisada (no ejecutada en GitHub Actions desde este entorno).
  - **Hallazgos principales:** ausencia de núcleo compartido (cada proceso con su `Dispatcher`/`Project`/motor); `Dispatcher` no thread-safe con reentrancia (`system.batch`, `tutor.apply`, `ExtensionBridge`); data races en `jobs.*`; `stateVersion` no es revisión ni hay `expectedRevision`; `system.batch` publica por subcomando y no republica en fallo; permisos auto-declarados/elevables en `serve`/MCP/extensiones; `allowDir` no revocable; hilo de audio con mutex/cierres de editores/destrucción de plugins y allocs; renderer reconstruido completo por mutación; comandos largos síncronos; formato v7 sin grafos; puente Qt sin `CommandTransport`/eventos/reconexión. Todo con referencias archivo:línea en `PHASE_2B_AUDIT.md`.
  - **Arquitectura propuesta:** daemon local headless `dawai-core` (C++20 sin Qt) + named pipes locales con ACL de usuario + sesión con hilo de control único + revisiones/ChangeSets/EventJournal + permisos/aprobaciones/control compartidos + snapshots de audio inmutables RT-safe + librería de grafos `dawgraph` + DSP compartido `dawdsp` + `CommandTransport` (in-process/IPC). Clasificación de cambios aditivos vs estructurales, alternativas, riesgos y dependencias en el plan.
  - **Decisiones abiertas para el usuario:** ciclo de vida del daemon, named pipe sin red, correcciones de seguridad de `serve`/MCP/extensiones, editores de plugins en daemon headless (error honesto inicial), política de formato v8/routing, alcance de editores visuales modulares en 2B (recomendado: funcionales reales sobre A1), evaluación futura de SQLite, orden/gates. **Siguiente paso:** aprobar el plan 2B.0 y autorizar únicamente 2B.1; **no iniciar Fase 3**.
  - **Resultado Fase 2B.1 (2026-12-17):** daemon local `dawai-core` (C++20, sin Qt) con named pipes ACL usuario+SYSTEM y rechazo remoto; protocolo v1 frame 4B+JSON UTF-8 estricto (max 8 MiB) con handshake, tokens CNG, sesiones/perfiles (`owner/editor/restricted`), actor/permisos de servidor y rechazo de campos de elevación; `CoreClient`/`dawai-client`; hilo de control único por sesión, cola acotada y `QUEUE_FULL`, transacciones únicas (`system.batch`/anidados), `PUBLISH_FAILED`, `revision`/`stateVersion`/`eventSeq`, `expectedRevision`, idempotencia LRU/TTL aislada por sesión/cliente, journal acotado; `PathGrants` canonicalizados/revocables, sin cwd implícito, extensiones por pipe+token con pump en hilo de control, `daw serve`/MCP con permisos solo reducibles y actor/confirm de servidor; persistencia con `ProjectFileLease` cooperativo (persistente en daemon, transitorio standalone), huella SHA-256+tamaño+FILETIME (`EXTERNAL_MODIFICATION`/`FILE_EXISTS`/`PROJECT_LOCKED`) y escritura atómica `MoveFileExW`+`.bak`; base RT con `SnapshotChannel` (adopción en frontera de bloque, sin borrado en audio, reclamación diferida), `WasapiEngine::publish` fuera de RT, editores con runner/timeout corregido, `outputPeak` corregido y validado con audio real cuando hay dispositivo, carreras de jobs/plugins corregidas y riesgos RT restantes documentados para 2B.4/2B.6/2B.10. Sin formato v8 ni migración de GUI/MCP/API/SDK (2B.2). Evidencia y límites en `PHASE_2B1_REPORT.md` y `phase2b1/`.
  - **Resultado Fase 2B.4 (2026-12-18):** `dawgraph` (C++20 sin Qt) con modelo editable, NodeRegistry versionado (23 nodos nativos con runtime real), validación y errores estructurados, compilación con expansión de subgrafos/PDC/plan de buffers 64 B con reutilización, runtime preasignado sin allocations medidas, eventos/automatización/modulación/feedback de bloque, publicación SPSC con reclamación diferida y serialización/presets JSON independientes (`schemaVersion: 1`). Se extrajo `dawjson` para compartir JSON sin acoplar `dawgraph` a `dawlib`. No se tocó el formato v7 ni se publicaron comandos mutantes; no se integran aún WASAPI/BlockRenderer/Project v8/MCP. Evidencia y límites en `PHASE_2B4_REPORT.md`, `MODULAR_GRAPH_ARCHITECTURE.md`, `GRAPH_RUNTIME_AND_LATENCY.md` y `phase2b4/`.
  - **Resultado Fase 2B.6 (2026-12-19):** FX Grid ejecutado y pendiente de aprobación explícita: `FxGridInstance` insertable en pistas/buses/returns/Master, grafo `dawgraph` dominio Fx con 80 tipos de nodo reales, 18 efectos migrados a `dawdsp` con paridad numérica, paralelo/serie/dry-wet/sidechain interno y externo, PDC interno y hacia pistas/master/routing, hot params SPSC sin recompilar, macros y automatización, presets v1, v8 sin cambios retrocompatibles y rechazo v7 lossy `UNSUPPORTED`, 26 comandos `fxgrid.*` (206 totales), editor Qt reutilizando `GraphCanvas`, Live Follow `EditorTarget::FxGrid`, 8 presets demo, 21 capturas reales, proyecto v8, WAV offline, benchmarks y validación Release/Debug. Evidencia: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_*.md`, `PLUGIN_GRID_INTEGRATION.md` y `phase2b6/`. No iniciar 2B.7 Sound Grid sin aprobación.

### Fase 3 — Ventana principal, navegación y transporte (NO INICIADA; requiere completar/aprobar Fase 2B y aprobación explícita)

- **Objetivo:** shell profesional y paridad de transporte con Studio + extras reales (grabación, undo/redo, render con progreso), implementando la dirección visual aprobada en Fase 2A.
- **Trabajo:**
  1. `Main.qml`: barra superior de transporte, navegación entre vistas (Session/Clips, Arrangement, Piano Roll, Mixer, Rack, Automation, Library, AI Producer, Learn), paneles redimensionables persistidos, status bar, toasts, diálogos (confirmación destructiva, guardar/cargar, render, ajustes shell), menús (`File/Edit/View/Transport/Help`) y tabla de atajos.
  2. `TransportController` completo: play/stop/toggle (`transport.play/stop`), tempo (`transport.set_tempo` con edición numérica y ±), posición display bar/beat + tiempo, seek (`transport.set_position`), TEST SALIDA real, master output meter real (`outputPeak`), undo/redo (`history.*`, habilitado según profundidad), nuevo/guardar/cargar con `NativeDialogService` + `allowDir` y manejo de errores, render con `JobsModel`/`jobs.start` o busy honesto, grabación real (`recording.start/stop/cancel/status` + `recording.list_devices`; si no hay dispositivo, botón deshabilitado con motivo).
  3. `SettingsView` shell (dispositivo de salida real vía `AudioDeviceService`, formato actual, PDC, tema, rutas, créditos/licencias) + `AudioDeviceService` en worker.
  4. Persistencia de `WorkspaceState` (vista, tamaño, paneles, tema, dispositivo).
- **Pruebas/DoD:** paridad checklist del top bar vs Studio (todas las acciones reales); tests de atajos y cola; prueba de carga/guardado con ruta fuera del cwd (regresión F-03); prueba de cambio de dispositivo (si hay al menos 2 endpoints, si no se documenta); capturas 1280×720, 1920×1080, 150 % DPI; sin llamadas directas al motor desde QML/controller (grep/test); 516+ verdes.

### Fase 4 — Arrangement y edición de clips

- **Objetivo:** timeline profesional con edición completa de clips y rendimiento por Scene Graph.
- **Trabajo:**
  1. `ArrangementView` + `TimelineCanvas` (QSG): regla de compases/beats, cabeceras de pista (sincronizadas, virtualizadas), lanes, clips MIDI (mini-notas) y audio (waveform con LOD), marcadores, regiones, selección múltiple + marquee, playhead real, zoom/scroll (rueda/Ctrl+rueda, botones), snapping visual a rejilla.
  2. `ClipContentCache` (QThreadPool + LRU) alimentado a través del worker (`clip.waveform`, `midi.get_clip`); invalidación por clip/estado; presupuesto de buckets adaptativo.
  3. Interacciones: seleccionar, mover (preview → `clip.move`), resize (`clip.resize`), split (`clip.split` en playhead/cursor), duplicar (`clip.duplicate`), borrar (confirmación → `clip.delete`), fades de audio (`clip.set_fades`), crear clip MIDI/audio (`midi.create_clip`, `audio.create_clip`) y desde biblioteca (`library.load_sample`), marcadores (`marker.create/delete/list`), regiones (`region.list/create/delete` con confirmación), seek (`transport.set_position`), undo/redo.
  4. Vista «Clips por compás» honesta (slots por compases, sin escenas ficticias): seleccionar/crear clip MIDI en un compás; si se aprueba modelo de escenas, se ampliará con comandos nuevos.
  5. Fixture de rendimiento (`tests/perf`) con 50 pistas, 300 clips, 5 pistas de audio, 20k notas; medir frame time en scroll/zoom y apertura.
- **DoD:** checklist de clips (mover/resize/split/duplicate/delete/fades/crear/marcadores/regiones) verificada por tests y capturas; sin regresiones de undo; benchmark dentro de presupuesto (§7); capturas fase 4; tests de modelos/caché.

### Fase 5 — Piano Roll y Channel Rack

- **Objetivo:** edición MIDI avanzada y secuenciador de pasos honesto.
- **Trabajo:**
  1. `PianoRollView` + `PianoRollCanvas` (QSG): teclado, rejilla, guía de escala opcional, notas con velocity, selección simple/múltiple/marquee, arrastrar/redimensionar (preview → `midi.update_note`), dibujar/borrar (`midi.add_note`/`delete_note`), lane de velocidad integrada, zoom H/V, scroll, snap, playhead del clip, inspector de nota (pitch/start/len/velocity/probability/channel editables accesibles). **Requisitos obligatorios de teclado/preescucha:** teclado lateral con preescucha real del instrumento seleccionado; note-on al pulsar y note-off al soltar; **pulsar una tecla no crea una nota**; la creación/edición de notas es una acción explícita distinta.
  2. Operaciones: cuantizar (`midi.quantize`), swing (`midi.swing_notes`), transponer (`midi.transpose`), escalar velocity (`midi.scale_velocity`), duplicar (`midi.duplicate_notes`), humanizar/groove (`midi.humanize/groove_humanize`), probabilidad, copiar/pegar en `system.batch`, vaciar (`midi.clear_clip` confirmado), atajos de teclado.
  3. `RackView`: filas MIDI con selector de clip explícito, rejilla de pasos real (división configurable), pitch por fila visible/editable (sin heurística por nombre), activar/desactivar pasos y velocity (`midi.add_note/update_note/delete_note` o `system.batch`), selector de instrumento (`instruments.list`, `instrument.set_native/set_clap/set_vst3/set_synth`), crear clip (`midi.create_clip`).
  4. Pruebas de rendimiento con 20k notas; tests de interacción QML (QTest::mouseClick/mouseMove sobre `QQuickWindow`) y de comandos emitidos (espía en `DispatcherClient`).
- **DoD:** matriz de edición Piano Roll completa; Rack sin heurísticas y con comandos reales; benchmark y capturas; accesibilidad por teclado verificada en ambos.

### Fase 6 — Mixer, plugins y automatizaciones

- **Objetivo:** mezcla completa, cadenas de efectos/instrumentos con plugins reales y editor de automatización correcto.
- **Trabajo:**
  1. `MixerView`: strips (ListView horizontal virtualizado) con fader/pan/M-S, medidores reales, master fader (`mixer.set_master_gain`), nombres/colores, selección; PDC (`pdc.get`, `pdc.set_enabled`).
  2. Panel de canal: `EffectChainModel` (`effects.list`), añadir efectos internos reales (catálogo de `effects.add` + kinds del núcleo), añadir plugins (`effects.add_plugin`, `instrument.set_vst3/clap`), bypass, eliminar (confirmación), parámetros del efecto/instrumento generados desde las specs reales (`effects.update`, `instrument.set_params/set_param`, `plugin.presets`), curva EQ (`effects.response` → `EqResponseCanvas` si aplica), editor nativo (`PluginEditorBridge`, `plugin.open_editor/close_editor/save_state/get_state/load_state`; probar con fixtures `daw-test.clap`/`daw-test-vst.vst3`).
  3. Sends/buses: `SendModel` (`mixer.list_sends/create_send/update_send/delete_send`), crear pista bus (`track.create kind=bus`), gestionar envíos desde el strip.
  4. Automatización: `AutomationView` + `AutomationCanvas` (QSG) con creación de lanes por target real (elegir efecto/param para `fxParam`, bus para `sendDb`), rangos correctos por target (tabla §4 fila 7), añadir/arrastrar/editar/borrar puntos con curva (`automation.*`), borrar lane con confirmación, undo/redo, zoom/scroll, playhead; sin mapeo fijo −60..24.
  5. Biblioteca/Plugins UI: `LibraryView` real (bibliotecas, colecciones, tags, favoritos, metadata, scan busy) y vista de plugins (`plugin.scan/list`, busy real).
  6. **Paneles inferiores contextuales funcionales (no decoración):** Piano Roll editable, Device Rack, Mixer compacto, Automatización, Sound Grid, FX Grid, Analizadores (osciloscopio/espectro con señal real) y Actividad del agente; deben poder mostrar editores reales cuando estén disponibles (reutilizando los módulos de Fase 2B) y estados honestos cuando no.
- **DoD:** fixture con plugins: abrir editor, cambiar parámetro, guardar estado y verificar persistencia; sends/buses probados; automatización verificada por render (el núcleo ya la evalúa) y por edición UI; todas las cifras de parámetros provienen de la spec real; tests y capturas.

### Fase 7 — Productor IA y Learning System

- **Objetivo:** panel lateral de IA real (tutor + acciones) y sistema de aprendizaje completo.
- **Trabajo:**
  1. `AiProducerPanel` + `TutorController` + `ConversationModel`: preguntas a `tutor.ask` con módulo activo, render de `mode/context/problems`, propuesta aplicable con confirmación (`tutor.apply`), historial de acciones (`activity.list/summary`), acciones reales parametrizadas (`music.evaluate`, `midi.generate_*`, `midi.groove_humanize`, `midi.detect_key/chords`, `sound.analyze_samples`, `render.master` con ruta elegida y busy real), visualización de jobs (`jobs.*` progreso/cancelar). Errores del dispatcher mostrados con código; nada de rutas hardcodeadas ni acciones fingidas.
  2. `LearnView` + `LearningController` + `LessonModel`: catálogo con nivel, lección activa, paso actual y postcondición, progreso/completadas, botones `learn.start/check/pause/skip/reset`, pista contextual con `tutor.ask`, refresco de estado tras cada paso y tras mutaciones relevantes; persistencia en AppData.
  3. Tests de integración con la suite `learning`/`tutor` existente y tests de UI (flujo completo de una lección sobre fixture); capturas.
- **DoD:** flujo de lección completo verde (inicio→check→completado→reset), panel IA ejecuta al menos evaluación/generación/tutor real y registra en bitácora, sin controles sin acción; capturas y tests.

### Fase 8 — Optimización, accesibilidad y validación final

- **Objetivo:** calidad de producción y decisión de retirada de la GUI Win32.
- **Trabajo:**
  1. **Rendimiento:** perfiles QML (`QSG_RENDER_TIMING`, QML Profiler, WPR/ETW), frame times en scroll/zoom/drag con fixture de estrés; ajustes de culling/batching/atlas/caché; arranque en frío; CPU en reposo (~0 % sin reproducción, medidores a 30 Hz acotados); memoria; tamaño de distribución; comprobar que ningún comando bloquea el hilo GUI (test de latencia con comandos simulados lentos); límites documentados.
  2. **Accesibilidad:** auditoría de nombres/roles/foco/orden de tabulación en todas las vistas; atajos completos y help overlay; contraste automatizado; tema oscuro validado y tema claro validado o deshabilitado explícitamente; pruebas de escalado de texto (150/200 %), DPI 100/125/150/200 % y ventanas mínimas; Narrador/AccScope/Inspect; «reducir movimiento».
  3. **Validación integral:** suite completa del núcleo (516+), Qt Test, QuickTest, capturas golden con umbral; E2E real: abrir fixture versionado, reproducir (pico OUT real > 0 con TEST SALIDA / reproducción), pausar, editar nota/clip/fader, undo/redo, automatización, guardar, reabrir y comparar; render con `jobs.start` y verificar WAV; verificar que archivos `.daw.json` creados por la GUI Win32 abren en la Qt y viceversa; MCP/API/SDK sin cambios (suites existentes); empaquetado `windeployqt` + licencias + prueba en carpeta limpia (incluida ruta con espacios y sin permisos de escritura junto al exe); verificar `DAWAI_*` en AppData.
  4. **Gate de retirada de la GUI Win32** (§11): checklist de paridad firmada, informe final y decisión de retirada.
- **DoD:** presupuestos de rendimiento cumplidos o desviaciones documentadas; accesibilidad conforme a la checklist; todas las suites verdes; instalador/carpeta desplegable verificada; capturas finales; informe `PHASE_8_REPORT.md` con evidencia y limitaciones honestas.

### Fases 9–12 — Roadmap futuro provisional (posterior a Fases 3–8; numeración ajustable con justificación)

| Fase | Objetivo | Notas |
|---|---|---|
| **Fase 9** | **Musical, Sound & Vocal Intelligence** | Análisis musical universal (MIDI+audio, estructura, armonía, melodía, ritmo, interpretación, mezcla/masterización) con JSON versionado, procedencia medida/estimada, confianza, caché/invalidación y comparación iterativa; Sound Intelligence (recursos/presets, compatibilidad sonora, On-Demand Preset Intelligence sin eludir licencias); Vocal Intelligence (pitch/notas/vibrato/dinámica/sibilancia/ruido/alineación) y corrección iterativa. Documentos: `MUSICAL_INTELLIGENCE_ARCHITECTURE.md`, `VOCAL_INTELLIGENCE_ARCHITECTURE.md`, `RESOURCE_INTELLIGENCE_ARCHITECTURE.md`, `SOUND_INTELLIGENCE_ARCHITECTURE.md`, `ON_DEMAND_PRESET_INTELLIGENCE.md`, `SOUND_COMPATIBILITY_ARCHITECTURE.md`. |
| **Fase 10** | **Native Plugin Suite y procesamiento vocal** | Suite de instrumentos/efectos nativos profesionales sobre `dawdsp` (EQ/dinámica/limiter/reverb/delay/saturación/analizadores), `Vocal Tune` (corrección tonal con preservación de formantes, offline/baja latencia, automatización/edición manual) y cadena vocal; producción vocal completa (grabación/tomas/comping/corrección/mezcla/masterización), parámetros semánticos/unidades/rangos/docs/automatización/presets/análisis; evaluar exportación VST3/CLAP sin implementarla en 2B (`NATIVE_PLUGIN_SUITE_FUTURE.md`, `VOCAL_PRODUCTION_ARCHITECTURE.md`). |
| **Fase 11** | **Extensibilidad y SDK de dispositivos** | API/SDK estable para dispositivos, nodos, extensiones y agentes; permisos, aislamiento, empaquetado y documentación; compatibilidad con SDK Python/CLI/MCP/API; ampliaciones futuras registradas: Vocal Pitch Editor, Vocal Alignment, restauración espectral avanzada, comping avanzado y exportación de dispositivos personalizados como plugins (no implementadas). |
| **Fase 12** | **Optimización, estabilidad y distribución** | Rendimiento, memoria, estrés, accesibilidad, seguridad, recuperación, empaquetado/instalador multiplataforma si se aprueba, licencias y publicación. |
| **IA LLM nativa** | Opcional, fuera de 2B y no obligatoria | Proveedores externos/locales opcionales, propuestas/dry-run/undo/costes/credenciales seguras; agentes MCP/API externos siguen siendo ciudadanos de primera clase sin depender de LLM. Ver `AI_INTEGRATION_FUTURE.md`. |

> **Regla de roadmap:** Fase 2B (shared core, Live AI y arquitectura modular) se ejecuta antes de la implementación definitiva de las vistas de producto (Fases 3–8). La Fase 3 no comienza hasta cerrar 2B.10 y obtener aprobación explícita. La numeración 9–12 es provisional y podrá ajustarse con justificación técnica. **Pruebas futuras de validación de producto registradas (no realizadas en 2B.4):** `DAWAI Piano Challenge` (piano solo original ~3 min: melodía, armonía, desarrollo, fraseo, dinámica, interpretación, pedal, tempo variable, realismo, corrección iterativa, exportación) y `DAWAI Vocal Production Challenge` (voz original grabada/proporcionada, instrumental adaptada, edición/corrección/mezcla/masterización editable, con evaluación técnica y escucha humana); detalle en `MUSICAL_INTELLIGENCE_ARCHITECTURE.md` y `VOCAL_PRODUCTION_ARCHITECTURE.md`.

---

## 6. Estrategia de pruebas, validación visual y CI

| Nivel | Herramienta | Qué cubre |
|---|---|---|
| Núcleo/regresión | `daw_tests` (suite actual 516+) + `run_tests.py` | Que el núcleo, WASAPI, plugins, MCP/API/SDK no se rompen. Se ejecuta en cada fase y en CI. |
| Puente C++ (Qt Test) | `tests/qt/tst_*.cpp` | Hilo de control y afinidad, cola/prioridad, errores y códigos, permisos/confirmación/allowDir, cancelación, modelos (roles, inserción/actualización/reset), caché LRU, `MeterBridge`, `WorkspaceState`, `PluginEditorBridge` con fixtures. |
| Componentes QML (QuickTest) | `tests/qml/tst_*.qml` | Comportamiento de controles (estados, foco, teclado, accesibilidad básica), binding a controllers reales o dobles de prueba, navegación/atajos. |
| Interacción | QTest + `QQuickWindow` (offscreen o windows) | Clics/arrastres sobre items Scene Graph (notas, clips, fades), verificación de comandos emitidos (espía en `DispatcherClient`) y del estado del modelo. |
| Capturas / golden | Test C++ que carga la app con fixture y `QQuickWindow::grabWindow()` a 1280×720 y 1920×1080 (y 150 % DPI si el runner lo permite) | Imágenes deterministas en `docs/qt6-migration/phaseN/` + comparación con tolerancia perceptual (SSIM/umbral de píxeles); sin depender de `pyautogui` ni de `build/validation/` ignorado. |
| Rendimiento | Benchmark Qt/C++ + fixtures de estrés versionados | Tiempos de frame en scroll/zoom, apertura, comandos, memoria; registro en informe de fase. |
| E2E real | Script/ejecutable de aceptación sobre la app real en sesión Windows | Flujos completos (cargar, reproducir, editar, guardar, render, undo/redo, lecciones, plugins con fixtures) + medición real de `outputPeak`. |
| CI | GitHub Actions Windows + Qt 6.12.1 | Instalar Qt (acción oficial fijada o `aqt` + caché), CMake presets, `daw_tests`, tests Qt/QuickTest con `QT_QPA_PLATFORM=offscreen`, capturas como artefacto, smoke de arranque. Actualizar `MODULE_RULES` de `run_tests.py`. |

Fixtures: `tests/fixtures/demo_project` (13 pistas, clips MIDI/audio, efectos, sends, automatización, lecciones) y `tests/perf/perf_project` (estrés) generados por script versionado en `tests/fixtures/` o cometidos como JSON pequeño; nunca dependen de archivos ignorados.

---

## 7. Presupuestos de rendimiento (objetivo verificable en equipo de desarrollo)

| Métrica | Presupuesto |
|---|---|
| Hilo GUI bloqueado por comando | 0 ms en operaciones normales (todo comando cruza al worker); ningún `Q_INVOKABLE` síncrono con dispatcher |
| Frame time en scroll/zoom/drag de Arrangement con fixture de estrés (50 pistas/300 clips/20k notas) | ≤ 16,7 ms p95 (objetivo 60 fps), sin asignaciones por frame no acotadas |
| Piano roll con 20.000 notas | ≤ 16,7 ms p95 en scroll/zoom; apertura ≤ 1 s percibido con caché |
| Medidores | actualización 30 Hz en GUI; sin QML por segmento; caída 12 dB/s y hold 800 ms deterministas |
| CPU en reposo (sin reproducir) | < 2 % de un núcleo (ideal ~0) |
| Arranque en frío hasta ventana usable | ≤ 2 s (sin proyecto), sin cargar plugins hasta necesitarlos |
| Comandos interactivos (play/stop/mute/solo/seek) | resultado percibido < 50 ms en proyecto de fixture (no bloquea audio) |
| Repintados completos del proyecto por interacción | 0; solo actualizaciones incrementales por dominio |
| Publicaciones de renderer por arrastre | 1 al soltar (no por evento de ratón) |

Instrumentación: `QSG_RENDER_TIMING=1`, QML Profiler/Qt Creator, `QElapsedTimer` en el worker/bridge, contadores de frames, WPR/ETW si hace falta. Los resultados se documentan por fase; una desviación se justifica o se corrige antes de cerrar Fase 8.

---

## 8. Licencias y cumplimiento (checklist operativo)

- [ ] Decidir **LGPLv3 dinámico** vs **licencia comercial Qt** antes de distribución (recomendación: LGPLv3 dinámico para desarrollo/validación; comercial si se quiere exe único/estático, app stores o parches LTS garantizados).
- [ ] Usar solo módulos LGPLv3/comercial: `Core, Gui, Qml, Quick, QuickControls2, QuickDialogs2, QuickLayouts, Svg, Test, QuickTest` (y los que se aprueben explícitamente; nada de la lista GPL-only ni Qt Charts/Graphs/Quick 3D/Timeline/VirtualKeyboard/QmlCompiler/Multimedia/WebEngine).
- [ ] Enlace dinámico (DLLs de Qt oficiales vía `windeployqt`), sin static linking, sin bloquear la sustitución de DLLs.
- [ ] Incluir textos de licencia: LGPLv3/GPL aplicables, avisos de copyright de Qt, licencias de terceros de los módulos enviados (SBOM de Qt 6.8+ como fuente), OFL 1.1 de Inter, ISC/MIT de Lucide; pantalla «Acerca de / Licencias» y archivo `licenses/` junto al ejecutable.
- [ ] Disponibilidad del código fuente de Qt 6.12.1 exacto (oferta escrita/enlace) y de modificaciones si las hubiera (no se prevén).
- [ ] No introducir EULA/DRM que contradiga LGPLv3; revisión legal antes de publicar.
- [ ] Aviso de marcas: no usar logos de Qt/Inter/Lucide que sugieran respaldo; «Inter» y «Lucide» son nombres de sus proyectos.
- [ ] Terceros existentes (VST3 SDK, CLAP) sin cambios.

---

## 9. Riesgos y mitigaciones

| Riesgo | Prob. | Impacto | Mitigación |
|---|---|---|---|
| Licencia Qt mal elegida o incumplida al distribuir | Media | Alto (legal) | Decisión explícita §8; build solo con módulos permitidos; auditoría de licencias en Fase 8; textos y fuentes incluidos; asesoría legal |
| Qt no instalado / instalación con cuenta o versión LTS con parches limitados | Media | Medio | `scripts/install_qt.py`: descarga directa del repositorio oficial con verificación SHA-256/SHA-1 (aqtinstall 3.3.0 no soporta el layout de Qt 6.12 y el Online Installer exige cuenta); CI reproducible con caché; evaluar licencia comercial para parches de seguridad LTS |
| Condiciones de carrera/dispatcher desde hilos | Media | Alto | `Dispatcher`/`WasapiEngine` solo en hilo de control; tests de afinidad; QML sin acceso al núcleo; no añadir concurrencia al motor; `publish` serializado |
| Bloqueos del hilo GUI por comandos largos (`project.load`, `render.master`, `plugin.scan`, `library.scan`) | Alta | Medio | Worker dedicado; `jobs.*` para render/MP3/análisis; busy honesto; evaluar job aditivo para `render.master`; nunca ejecutar en QML |
| Rendimiento QML (miles de delegates/bindings) | Alta | Alto | Scene Graph C++ para elementos densos, virtualización, caché LRU, benchmarks por fase, presupuestos §7, code review de QML |
| `publish()` reconstruye renderer en cada mutación | Alta | Medio | Commits únicos al soltar, `system.batch`, previews locales; no enviar comandos por evento de ratón; medir latencia; optimización del núcleo solo si se aprueba (con tests) |
| Editor de plugins nativo vs Qt Quick (HWND/RHI) | Media | Medio | Ventana top-level nativa del plugin; marshalling a hilo GUI; probar fixtures CLAP/VST3; no incrustar HWND hijo en la superficie RHI |
| Huecos del modelo (escenas, patrones, loop, metrónomo, compás, mover clip entre pistas) | Alta | Medio | UI honesta (omitir/deshabilitar con motivo); no simular; extensiones aditivas del dispatcher solo con aprobación y tests |
| Rutas/permisos (`PERMISSION_DENIED`) y escritura junto al `.exe` | Alta | Medio | `allowDir` tras diálogo nativo + tests; `DAWAI_*` a AppData; instalación en carpeta de usuario o con permisos correctos |
| Regresiones del núcleo/API/MCP/SDK | Baja | Alto | No tocar `dawlib`; suites existentes en cada fase y CI; pruebas de contrato MCP/API |
| CI sin Qt / tiempos de build | Media | Medio | CI con dos jobs (core-only y Qt Studio); Qt 6.12.1 instalado con `scripts/install_qt.py` + caché de `C:\Qt`; presets; tests del núcleo en paralelo; tests Qt con `ctest` y `QT_QPA_PLATFORM=offscreen` |
| Deriva `build.ps1` vs CMake | Alta | Bajo/Medio | Unificar en CMake + `CMakePresets.json`; script wrapper; CI usa CMake |
| Accesibilidad insuficiente en items Scene Graph | Media | Medio | Roles/nombres/foco, inspector alternativo por teclado, auditoría con herramientas y checklist en Fase 8 |
| Diferencias de fuentes/DPI entre máquinas | Media | Bajo | Inter embebida, tamaños lógicos, pruebas 100–200 %, golden con tolerancia |

---

## 10. Retirada de la GUI Win32 (gate)

1. Durante Fases 1–7 `daw-gui.exe` (Studio Win32) y `daw-gui-win32` (clásica si se necesita) siguen compilando y disponibles para comparar comportamiento.
2. En Fase 8 se firma una **checklist de paridad** que cubre: los 10 módulos, las 38 acciones de Studio, las 41 funciones exclusivas de la clásica (implementadas en Qt o aceptadas formalmente como fuera de alcance con motivo), rendimiento, accesibilidad, licencias y empaquetado.
3. Solo entonces se decide retirar `daw-gui.exe` del build por defecto y, más tarde, archivar/eliminar `src/gui_studio_main.cpp` y `src/gui_main.cpp`. Hasta ese momento **no se borra nada**.

---

## 11. Estado de ejecución y próximo paso

- **Fase 0:** aprobada (documentos `PHASE_0_AUDIT.md` y este plan, commit de Fase 0 en la rama `feature/qt6-migration`).
- **Fase 1:** ejecutada y documentada en `docs/qt6-migration/PHASE_1_REPORT.md` (rama `feature/qt6-migration`, commit independiente de Fase 1). Decisiones aplicadas: Qt 6.12.1 MSVC 2022 x64 bajo LGPLv3 con enlace dinámico; instalación reproducible desde el repositorio oficial (`scripts/install_qt.py`); CMake + `CMakePresets.json` con presets `windows-core-{release,debug}` y `windows-qt-{release,debug}`; `scripts/build.ps1` wrapper de CMake; `dawai-studio.exe` con QML module `Dawai.Studio` mínimo; `windeployqt` con carpeta limpia verificada; CI para ambos modos; `licenses/` con LGPLv3/GPLv3/NOTICE; pruebas Qt (`tst_studio_smoke`, `tst_qml_shell`, `dawai_studio_smoke`); núcleo sin modificaciones y GUI Win32 conservada.
- **Fase 2:** ejecutada y documentada en `docs/qt6-migration/PHASE_2_REPORT.md` (commit independiente en la rama `feature/qt6-migration`). Implementa el puente C++/QML (`ControlWorker`, `DispatcherClient`, `PermissionPolicy`, `ProjectController`, `TransportController`, `AppController`, modelos, `MeterBridge`, `WorkspaceState`, `PluginEditorBridge`, `SvgIconItem`), el módulo QML `Dawai.Studio` (tema Inter/tokens, Lucide vía Scene Graph, 16 componentes, shell de validación y galería dev), pruebas Qt/QuickTest y documentación estratégica. **Núcleo sin modificar; sin vistas definitivas; sin proyecto compartido entre procesos (evaluado y documentado con alternativas y solicitud de aprobación).**
- **Fase 2A:** ejecutada y documentada en `docs/qt6-migration/PHASE_2A_REPORT.md` (commit independiente `dadaad8` en la rama `feature/qt6-migration`) y **aprobada por el usuario**: A1 Modular Dark como tema predeterminado, A2/A3 seleccionables, tinte de pista opcional de A2, reducción de bordes secundarios de A3, sin nuevo rediseño; preparar escalado configurable y prever paneles desacoplables/multimonitor. Entrega el entorno de prototipado aislado `dawai-design-preview`, las variantes A1/A2/A3, el sistema de diseño v3, los prototipos, los 7 workspaces con persistencia, la UX del AI Producer, capturas en 3 resoluciones/DPI/estados, la guía de aprendizaje y los tests Qt de prototipado. **Sin cambios en el núcleo ni en el puente; sin vistas definitivas.**
- **Fase 2B.0:** **ejecutada el 2026-12-17** (commit independiente de documentación en la rama `feature/qt6-migration`). Entrega `PHASE_2B_AUDIT.md`, `PHASE_2B_IMPLEMENTATION_PLAN.md`, `LEARNING_GUIDE_PHASE_2B0.md`, logs de línea base en `phase2b0/logs/` y este roadmap actualizado. Línea base verificada: CTest Release 8/8 (35,94 s), CTest Debug 8/8 (427,41 s), 516 ok / 0 fallos / 37 suites en `qt-release` y `core-release`. No se modificó código; no se implementó daemon ni grafos; no se inició Fase 3. **Aprobada; ejecutada.**
- **Fase 2B.1:** **ejecutada el 2026-12-17** (commit independiente en la rama `feature/qt6-migration`). Entrega `SHARED_CORE_ARCHITECTURE.md`, `IPC_PROTOCOL.md`, `SECURITY_CHANGES_2B1.md`, `PHASE_2B1_REPORT.md`, `LEARNING_GUIDE_PHASE_2B1.md`, evidencia en `phase2b1/`, daemon `dawai-core`, CLI/cliente `CoreClient`/`dawai-client`, tests `tst_daemon` (flujo real con procesos + seguridad/concurrencia/persistencia/RT/audio real) y suite previa conservada (516 ok / 0 fallos / 37 suites; 164 comandos, formato v7). **Aprobada** (commit `ae68003`). Las Fases 2B.2 (`9624806`) y 2B.3 (`67e5e0f`) se ejecutaron y aprobaron después; la Fase 2B.4 está ejecutada pendiente de aprobación.
- **Fase 2B.2:** **ejecutada el 2026-12-17 y aprobada por el usuario** (commit `9624806` en `feature/qt6-migration`). Entrega sesion compartida unica para Studio/MCP/API/CLI/SDK, ChangeSets, suscripciones push dedicadas, snapshots paginados, resume/reconexion, modelos Qt incrementales y demo multi-proceso; evidencia en `PHASE_2B2_REPORT.md`, `SESSION_AND_EVENT_MODEL.md`, `COMMAND_TRANSPORT_ARCHITECTURE.md`, `CLIENT_INTEGRATION_GUIDE.md`, `MCP_SHARED_SESSION_GUIDE.md`, `LEARNING_GUIDE_PHASE_2B2.md` y `phase2b2/`.
- **Fase 2B.3:** **ejecutada el 2026-12-17 y aprobada por el usuario** (commit `67e5e0f`). Entrega Live Agent Follow (presentacion pura), modos y superficies, agrupacion, highlights accesibles, navegacion semantica, pausa visual, resync/historial, superficie QML de validacion, demo real de 30 pasos, soporte `clients.v1` y prueba puntual OpenCode v2.5.0; evidencia en `PHASE_2B3_REPORT.md`, `AGENT_LIVE_FOLLOW_ARCHITECTURE.md`, `SEMANTIC_NAVIGATION_CONTRACT.md`, `AGENT_ACTIVITY_MODEL.md`, `ARRANGEMENT_FEATURE_SPECIFICATION.md`, `LEARNING_GUIDE_PHASE_2B3.md` y `phase2b3/`.
- **Fase 2B.4:** **ejecutada el 2026-12-18, pendiente de revision/aprobacion explicita**. Entrega `dawgraph`/`dawdsp` minimo (C++20 sin Qt), 23 nodos nativos, validacion/compilador/runtime RT-safe, PDC/buffers/eventos/automatizacion/modulacion/feedback de bloque, publicacion con reclamacion diferida, serializacion/presets/subgrafos, contratos de lectura y docs futuras (Musical/Sound/Vocal Intelligence, Vocal Production, Native Plugin Suite). Evidencia en `PHASE_2B4_REPORT.md`, `MODULAR_GRAPH_ARCHITECTURE.md`, `MODULAR_DSP_ARCHITECTURE.md`, `GRAPH_*_SPECIFICATION.md`, `GRAPH_RUNTIME_AND_LATENCY.md`, `LEARNING_GUIDE_PHASE_2B4.md` y `phase2b4/`. **Fases 2B.5-2B.10 y Fase 3:** planificadas, no iniciadas.
- **Siguiente paso:** a la espera de **revision y aprobacion explicita del usuario** de la Fase 2B.4 (`PHASE_2B4_REPORT.md`). No se inicia 2B.5 Routing Grid, 2B.6-2B.10 ni Fase 3 sin aprobacion.

---

## 12. Integración futura de IA (LLM) — fuera de alcance de las Fases 1, 2, 2A y 2B

El tutor actual (`tutor.ask` / `tutor.apply`) es un **motor de reglas local y determinista**, no un LLM; la Fase 7 construye el panel AI Producer sobre ese tutor y comandos reales del dispatcher. La integración real con modelos de lenguaje (proveedores externos por API, modelos locales, selección de proveedor/modelo, *tool calling* sobre el dispatcher, contexto musical/proyecto, propuestas antes de ejecutar, dry-run y aprobación, undo de acciones de agentes, historial de acciones de IA, control de permisos/costes y almacenamiento seguro de credenciales) está documentada como fase futura en **`docs/qt6-migration/AI_INTEGRATION_FUTURE.md`**. Es **opcional** y coherente con Model-Agnostic: el producto y el núcleo funcionan sin proveedor ni modelo LLM. **No se implementa en las Fases 1, 2, 2A ni 2B**; la Fase 2A prototipa solo la UX del centro de control AI Producer y la Fase 2B construye la infraestructura de sesiones, eventos, agentes MCP/API, permisos y control humano/agente, sin proveedor LLM obligatorio ni simulación de conexión (ver `AI_PRODUCER_UX.md`, `AGENT_CONTROL_AND_PERMISSIONS.md` futura). Solo se fija su contrato para no hipotecar la arquitectura.

> Este documento es un plan vivo; cada fase se reporta con compilacion, tests, ejecucion real y capturas. Las Fases 0, 1, 2, 2A, 2B.0, 2B.1, 2B.2 y 2B.3 estan aprobadas/ejecutadas; la Fase 2B.4 esta ejecutada y pendiente de aprobacion; las Fases 2B.5-2B.10 y la Fase 3 no se inician hasta aprobacion explicita.

---

## Actualizacion Fase 2B.6 (2026-12-19)

Plan general: FX Grid ya es una funcionalidad real (no futura); el siguiente paso es revision/aprobacion de 2B.6 antes de 2B.7. Catalogo actual 206 herramientas, formato v8 sin cambios retrocompatibles.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
