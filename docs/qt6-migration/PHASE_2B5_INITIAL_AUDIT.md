# PHASE 2B.5 — Auditoría inicial (Routing Grid)

- **Fecha:** 2026-12-18
- **Rama:** `feature/qt6-migration`
- **Base auditada:** Fase 2B.4 aprobada, commit `00817f9` (Modular Graph Engine).
- **Alcance:** exclusivamente Fase 2B.5 (Routing Grid). No se inician 2B.6 FX Grid, 2B.7 Sound Grid, 2B.8 MCP/API modular completo, 2B.9 Human & Agent Control, 2B.10 ni Fase 3.

## 1. Línea base verificada antes de empezar

| Elemento | Estado al iniciar 2B.5 | Evidencia |
|---|---|---|
| Proyecto | Formato **v7**, lector v1..v7, escritor v7, `kFormatVersion = 7` | `PHASE_2B4_REPORT.md`, `src/core/Project.cpp` |
| Comandos | 164 históricos (`daw.exe info`) | `phase2b4/logs/daw-info.json` |
| Núcleo | `daw_tests` 516 ok / 37 suites; `tst_daemon` 251; `tst_sync` 145 | `phase2b4/logs/` |
| Motor modular | `dawgraph` + `dawdsp` aislados: 23 tipos nativos, validación/compilación/runtime RT-safe, publicación con `SnapshotChannel`, benchmark 16/64/256/1024 nodos | `PHASE_2B4_REPORT.md` |
| Pruebas modular | `tst_graph` 309 ok | `phase2b4/logs/` |
| Sesión compartida | `dawai-core` + named pipe + ACL, revisiones, ChangeSets, snapshot/resync/reconnect; Python SDK 34, Live Follow core 29 | `PHASE_2B2_REPORT.md`, `PHASE_2B3_REPORT.md` |
| Qt Studio | Shell A1 Modular Dark, Live Follow con pausa/reanudar y `EditorTarget::RoutingGrid` declarado pero sin superficie propia | `src/ui/`, `tst_live_follow` 28 |
| CTest | Core Release 6/6, Qt Release 17/17; Debug core/Qt verdes | `phase2b4/logs/` |
| Motor de audio | `BlockRenderer` con ruta legacy de buses/sends/PDC; `WasapiEngine` con doble renderer y `SnapshotChannel` | `src/audio/` |

### 1.1 Hallazgos relevantes de la auditoría

1. **No existía RoutingGraph autoritativo en `Project`.** Los envíos vivían en `Track.sends` y el sidechain en `effects.params.sidechainTrackId` (solo compresor, post-fader, sin bus-to-bus ni Return explícito). No había grafo editable ni identidad estable de nodos/conexiones.
2. **`dawgraph` era aislado.** Su compilador, validación, orden topológico, PDC por arista y fingerprint estaban probados, pero ningún grafo de proyecto los consumía. El `BlockRenderer` aún ejecutaba la mezcla legacy con `computePdc()` y arreglos por pista/bus.
3. **`RoutingGrid` era solo un objetivo de navegación.** `EditorTarget::RoutingGrid` estaba disponible en Live Follow, pero no había `GraphCanvas`, controlador de routing, inspector ni editor visual.
4. **La publicación en caliente existente era de grano grueso.** `publishSnapshot()` reconstruía el renderer; no había camino de parámetros sin recompilación ni crossfade entre planes para topología.
5. **El `Dispatcher` era un único `handle()` monolítico.** En Debug su frame de pila era muy grande; al añadir cientos de líneas de routing y ejecutar `system.batch`/extensiones con `executeNested()`, el anidamiento de dos frames `handle()` podía desbordar la pila de 1 MB. Se detectó durante la validación Debug y se corrigió extrayendo dominios (`handleRouting`, `handleBatch`, `handleLibrary`, `handleExtensions`, `handleLearning`) y despachándolos fuera del frame monolítico.
6. **`Error` no propagaba `details` completos.** 2B.1 añadió `details` en CoreClient/daemon, pero el puente Qt/MCP/CLI principal y `src/main.cpp` no siempre lo conservaban; los errores de routing necesitan `cyclePath`, `projectChanged`, etc.
7. **El snapshot compartido tiene presupuesto de bytes.** Añadir `routing` al snapshot podía romper la paginación histórica de `tst_sync` (1400 bytes); se decidió enviar metadatos canónicos (incluido `routing`) solo en la primera página (`offset == 0`) y permitir que esa primera página exceda ligeramente el presupuesto cuando los metadatos obligatorios dominan.
8. **El renderer personalizado `QSGGeometryNode` exige hardware RHI.** En `offscreen`/software Qt no dibuja geometría personalizada; el shell de validación debe usar `QT_QPA_PLATFORM=windows` + `QSG_RHI_BACKEND=opengl` para evidencia visual real. `src/ui/main.cpp` fija OpenGL RHI por defecto si el usuario no fuerza backend.

## 2. Requisitos de la fase y brechas

| Requisito 2B.5 | Brecha al iniciar | Enfoque adoptado |
|---|---|---|
| Fuente única de verdad | `sends`/`sidechainTrackId` duplicados | `RoutingGraph` en `Project` v8; proyecciones legacy derivadas en memoria por `syncLegacyProjectionsFromRouting` |
| Formato v8 + migración v1..v7 | Solo v7 | `kFormatVersion = 8`, lector v1..v8, migración determinista, escritor v7 si es representable sin pérdida o v8 si no |
| Sin downgrade silencioso | No existía downgrade | `formatVersion: 7` explícito falla con `UNSUPPORTED` si hay pérdida y no escribe archivo |
| Routing real de audio | Solo legacy | Compilación vía `dawgraph`, ejecución directa en `BlockRenderer` (playback y render offline) |
| Buses/Returns/sends pre-post/sidechain | Parcial/limitado | `RoutingNodeKind::{Track,Bus,Return,Master}`, `RoutingConnectionKind::{Direct,Send,Sidechain}` |
| PDC por arista | Legacy aproximado | `GraphCompiler` calcula `compensationDelaySamples`, llegada y latencia de salida; sidechain influye en `inputArrival` |
| Cambios en reproducción | Reconstrucción completa | Hot params por SPSC (1024, suavizado 5 ms) + crossfade de topología 10 ms con retirada diferida |
| RT sin allocations | Parcial en plugins | `CompressorProcessor` con buffer sidechain preasignado; test de 0 allocs/frees en ruta nativa |
| Comandos `routing.*` | Ninguno | 16 comandos nuevos (total 180) transaccionales, con `expectedRevision`, `opId`, `simulate`, `system.batch`, undo/redo, permisos y errores estructurados |
| Convergencia Mixer/Grid/MCP/API | No aplica | Todos pasan por Dispatcher; ChangeSets incluyen entidades `routing_node`/`routing_connection` |
| UI Routing Grid + Scene Graph reutilizable | No existe | `GraphCanvasItem` C++ sobre `QSGGeometryNode`, `GraphCanvas.qml` genérico, `RoutingGridSurface.qml`, `RoutingController` |
| Live Follow en Routing Grid | Objetivo sin editor | Navegación semántica a nodo/conexión, highlights, pausa visual, resync/reconnect |
| Evidencia real | No existe | Demo real con WASAPI, Studio OpenGL RHI, MCP, SDK, capturas 1280×720/1920×1080/2560×1440/DPI 150 % y benchmarks |

## 3. Decisiones de diseño tomadas antes de implementar

1. **IDs estables:** nodos `track.<id>`, `bus.<id>`, `return.<id>`, `master`; conexiones legacy canónicas `direct.<id>`, `busmaster.<id>`, `send.<src>.<dst>`, `sidechain.<src>.<dst>.<effectId>`; conexiones nuevas `route.<n>` salvo `connectionId` explícito.
2. **v8 persistente sin duplicación:** `tracks[].sends` y `effects.params.sidechainTrackId` se omiten al escribir v8 y el lector los reconstruye en memoria tras cargar `routing`; un v8 que los incluya se rechaza con `PARSE_ERROR`. `project.get` sigue exponiéndolos como proyección de API.
3. **v7 como formato preferente cuando no hay pérdida:** un proyecto simple (solo pistas, direct al master, sin Returns, sin metadatos visuales, sin IDs no canónicos) se sigue guardando en v7; cualquier característica avanzada fuerza v8.
4. **Nodos `routing.*` en `dawgraph`:** 4 descriptores nativos nuevos (`routing.track`, `routing.bus`, `routing.return`, `routing.master`, total 27) reutilizan `NodeRegistry`, `validateGraphDocument`, `GraphCompiler` (orden topológico, PDC, fingerprint) y `routing.master` se reconoce como salida de audio.
5. **Semántica de mezcla:** constante de potencia estéreo con centro a −3.01 dB por pista/bus/return; send pre-fader toma la señal post-FX/pre-fader; sidechain se extrae siempre post-FX/pre-fader; solo compresores admiten sidechain; un solo direct activo por nodo (`ROUTING_DIRECT_OUTPUT_EXISTS`; `replaceDirect:true` reemplaza).
6. **Ciclos:** prohibidos en el routing del proyecto; error `ROUTING_CYCLE_DETECTED` con `cyclePath`; el invariante se valida tras cada comando (también dentro de `system.batch`) con rollback transaccional.
7. **Solo visual:** `routing.update_node_metadata` (o un batch compuesto solo por él) incrementa revisión/undo/ChangeSet pero no republica audio. `routing.inspect`/`describe`/`validate`/`get_latency` son lecturas y no normalizan ni mutan.
8. **Runtime:** un `BlockRenderer` sigue haciendo la mezcla real usando el plan compilado (sin DSP duplicado en QML). El hot path aplica ops por cola SPSC + rampas; la topología se prepara fuera de RT y entra con crossfade de 10 ms.
9. **Límites honestos:** sin E/S hardware multicanal, sin feedback de audio en routing, sin sidechain a efectos distintos de compresor, sin transferencia de estado entre planes; no se promete inaudibilidad en cambios de topología.
10. **UI:** A1 Modular Dark, Inter, Lucide, acento naranja; `GraphCanvasItem` no crea objetos QML por nodo/cable; los textos se superponen en QML; sin animación de señal falsa, solo medidores reales del motor.

## 4. Plan de implementación y pruebas

1. Núcleo: `RoutingGraphModel`, `RoutingGraph`, `RoutingPlan`, integración `Project` v8, proyecciones legacy, migración, `ChangeSet`.
2. Motor: `BlockRenderer` con plan compilado, ejecución topológica, PDC/sidechain, niveles reales por nodo, hot params por SPSC, `WasapiEngine` con hot publish/crossfade/reclamación diferida, `CompressorProcessor` RT-safe.
3. Dispatcher: 16 comandos `routing.*`, validación de invariante central, hooks `afterMutation`, puente de errores con `details`.
4. Núcleo/daemon/MCP/API/CLI/SDK: propagación de `details`, snapshot paginado con routing, convergencia de proyecciones.
5. Qt: `RoutingController`, `GraphCanvasItem`, `GraphCanvas.qml`, `RoutingGridSurface.qml`, integración shell/Live Follow, arnés de validación.
6. Pruebas: `tst_routing` (C++), `tst_routing_live` (WASAPI real), `tst_routing_ui` (Qt), `test_routing_sdk.py` (SDK/CLI/API/MCP), ajustes de expectativa 2B.3/2B.4.
7. Evidencia: `phase2b5_demo.py`, `phase2b5_bench.py`, `phase2b5_validate.py`, capturas reales, JSON/logs, documentación y commit independiente.

## 5. Riesgos identificados y mitigación

- **Regresión de audio legacy:** se conservaron `daw_tests` 516/37, `tst_daemon` 251, `tst_sync` 145, `tst_graph` 309 y PDC legacy; la ruta de mezcla usa el plan nuevo para el proyecto y se validó con tests de audio comparativo.
- **Stack overflow Debug en `Dispatcher::handle`:** mitigado con despacho por dominios fuera del frame monolítico; verificado con CTest Debug completo.
- **Pila de snapshots:** mitigado enviando metadatos canónicos solo en la primera página; `tst_sync` y snapshot/reopen verificados.
- **Determinismo de v8:** comparación de claves ordenadas de nodos/conexiones y roundtrip exacto; rechazo de campos desconocidos/futuros.
- **Coste de validación en grafos grandes:** el invariante se valida tras cada mutación; se indexaron búsquedas en validación/proyecciones para evitar O(N²). El benchmark registra el coste real hasta 1024 nodos (ver informe).
- **Render Qt sin hardware:** la evidencia visual usa plataforma Windows + RHI OpenGL; las pruebas funcionales Qt pueden ejecutarse en `offscreen` cuando no evalúan píxeles del canvas.
