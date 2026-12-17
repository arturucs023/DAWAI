# PHASE_2B_AUDIT — Auditoría técnica Fase 2B.0 (Shared Core, Live AI & Modular Architecture)

- **Fecha:** 2026-12-17
- **Rama:** `feature/qt6-migration` · **Commit base auditado:** `dadaad8` (Fase 2A aprobada; árbol limpio antes de esta auditoría).
- **Estado:** **Fase 2B.0 ejecutada (auditoría + plan)**. No se ha modificado código de producto, CMake, tests ni el núcleo. No se ha implementado el daemon, ni IPC, ni grafos modulares, ni la Fase 3. **Pendiente de revisión y aprobación explícita del usuario antes de iniciar la Fase 2B.1.**
- **Alcance de la lectura:** `PHASE_0_AUDIT.md`, `PHASE_1_REPORT.md`, `PHASE_2_REPORT.md`, `PHASE_2A_REPORT.md`, `MIGRATION_PLAN.md`, `PRODUCT_ARCHITECTURE_PRINCIPLES.md`, `COMMUNICATION_DIAGRAM.md`, `GENRE_AGNOSTIC_EVOLUTION.md`, `RESOURCE_INTELLIGENCE_ARCHITECTURE.md`, `AI_INTEGRATION_FUTURE.md`, `VISUAL_DESIGN_PROPOSALS.md`, `DESIGN_SYSTEM.md`, `UX_WORKFLOWS.md`, `WORKSPACE_ARCHITECTURE.md`, `AI_PRODUCER_UX.md`, `LEARNING_GUIDE_PHASE_2A.md`; código real de `src/core`, `src/audio`, `src/plugins`, `src/ai`, `src/json`, `src/main.cpp`, `src/ui/**`, `src/design_preview/**`, `tests/**`, `scripts/**`, `CMakeLists.txt`, `CMakePresets.json`, `.github/workflows/ci.yml` y `sdk/**`.
- **Plan detallado de todas las subfases:** `docs/qt6-migration/PHASE_2B_IMPLEMENTATION_PLAN.md`.
- **Guía didáctica de esta subfase:** `docs/qt6-migration/LEARNING_GUIDE_PHASE_2B0.md`.
- **Evidencia de línea base:** `docs/qt6-migration/phase2b0/logs/`.

---

## 1. Resumen ejecutivo

1. **La base standalone es sólida y real.** `dawlib` (C++20, sin Qt) compila en core-only y expone **164 comandos únicos** (`82` mutantes, `9` destructivos; permisos: `56 read`, `75 edit`, `16 file`, `13 delete`, `4 export`) con validación, permisos, `confirm`, `simulate`, lotes, undo/redo, bitácora, jobs y formato de proyecto v7. Dispone de motor WASAPI, render offline WAV/MP3/stems/master, 18 efectos internos, instrumentos nativos (catálogo de 8 IDs incluyendo `builtin.synth`), PDC, automatización, grabación, hosts VST3/CLAP, MCP stdio, API JSONL, SDK Python y tests reales. **No es un esqueleto.**
2. **No existe núcleo compartido vivo.** Cada proceso (`daw.exe mcp`, `daw.exe serve`, `daw.exe render`, `daw-gui.exe`, `dawai-studio.exe`, cada `DawClient` del SDK) crea su propio `Dispatcher`, su propio `Project` y —si arranca audio— su propio `WasapiEngine`. La única comunicación entre procesos es el archivo `.daw.json` (last-write-wins). GUI y un agente MCP externo **no pueden** operar hoy el mismo proyecto activo.
3. **Hallazgos críticos que condicionan el diseño de Fase 2B:**
   - **Concurrencia/reentrancia:** `Dispatcher` no es thread-safe; el puente de extensiones llama a `execute()` desde otro hilo mientras el hilo del Dispatcher está bloqueado (`Commands.cpp:341-403`, `5449-5460`); `system.batch` y `tutor.apply` ejecutan `execute()` recursivamente; los campos `state/error/result` de `Job` tienen data races (`Commands.cpp:5251-5264` vs `5132-5153`).
   - **Versiones y transacciones:** `stateVersion` es un contador de sesión, no una revisión de proyecto con precondiciones; `system.batch` publica el renderer una vez por subcomando y otra al final, y en fallo restaura el proyecto pero **no republica** el motor; `afterMutation()` ignora el error de publicación.
   - **Seguridad/permisos:** `daw serve` permite que el sobre de cada petición **reemplace** los permisos concedidos por `--allow` (`main.cpp:170-175`); MCP acepta `actor/confirm/simulate` desde los argumentos de la herramienta; el puente de extensiones es TCP loopback sin autenticación; `allowDir` solo crece y el `cwd` está siempre permitido; `plugin.scan` sin directorios explícitos escanea rutas por defecto sin `pathAllowed`.
   - **Tiempo real y ciclo de vida de plugins:** el hilo de audio toma un `std::mutex` en cada vuelta (`Wasapi.cpp:360`); `publish()` llama `closeAllEditors()` bajo lock sobre un renderer que el hilo de audio puede seguir usando; el renderer antiguo/plugins pueden destruirse en el hilo de audio; `renderBlock` y los hosts/efectos hacen asignaciones dinámicas; cerrar ventanas de editor VST3 desde el hilo de control viola la afinidad Win32; el timeout de editor no es efectivo si el plugin se cuelga dentro de la lambda GUI (retención de `state->mutex`); `outputPeak` incluye cola obsoleta al final del proyecto.
   - **Renderizado:** cada comando mutante reconstruye síncronamente todo `BlockRenderer` (copia del proyecto, relectura de WAVs, carga/activación de plugins, PDC, reseteo de estado), también para `transport.set_position`; no hay dirty tracking ni publicación incremental.
   - **Bloqueos/cancelación:** `render.offline/master/mp3/stems`, `plugin.scan`, `library.scan`, `sound.analyze_samples`, `extensions.call` (30 s), `recording.stop`, `audio.process_stretch`, etc. son síncronos y no cancelables; solo `jobs.start` (`render.wav|render.mp3|analysis.wav`) es asíncrono; `simulate` no es side-effect-free en todos los handlers (`extensions.call`, `plugin.scan`, `recording.*`, hooks vivos).
   - **Formato y grafos:** no existe modelo de nodos/puertos/edges/grafos ni routing general; el formato v7 es estricto con claves desconocidas; añadir grafos/routing modular exige v8 + migración explícita + fixtures; el renderer es monolítico pista→cadena→fader→send→bus→master con PDC de un nivel.
   - **Puente Qt:** funciona bien como cliente único in-process (`ControlWorker`/`DispatcherClient`), pero no existe `CommandTransport`; no hay reconexión, eventos incrementales, backpressure ni límites de cola; `stop()` espera al comando síncrono en curso.
4. **Arquitectura recomendada:** **daemon local headless `dawai-core` en C++20 sin Qt**, con sesiones aisladas, un hilo de control por sesión, named pipes de Windows con ACL del usuario actual (sin red por defecto), revisiones monotónicas, journal/eventos incrementales por dominio, snapshots/resync, idempotencia, permisos/revocación por sesión, cola de aprobaciones y control Manual/Copilot/Autopilot compartidos, snapshots inmutables de audio y un **motor de grafos reutilizable (`dawgraph`)** para Routing Grid, FX Grid y Sound Grid, más una biblioteca DSP compartida (`dawdsp`) extraída de los efectos/instrumentos existentes. La GUI y los clientes existentes conservan modo standalone/embebido; MCP/API/CLI/SDK se conectan al daemon mediante fachadas.
5. **Aditivo vs estructural:** la mayor parte de la capa de sesión, protocolo, eventos, comandos nuevos (`session.*`, `control.*`, `graph.*`), cliente IPC, tests y documentación es **aditiva**. Requieren cambio estructural controlado y tests de regresión: pipeline de ejecución del `Dispatcher` (transacción/revisión/publicación única, sin reentradas), publicación RT-safe de snapshots y ciclo de vida de plugins/editores, formato de proyecto v8 con grafos/routing, sustitución progresiva del renderer monolítico por grafo compilado, extracción de DSP y abstracción `CommandTransport` en Qt.
6. **Línea base verificada en esta auditoría (2026-12-17):** CTest Release **8/8** (35,94 s), CTest Debug **8/8** (427,41 s), suite del núcleo **516 ok / 0 fallos / 37 suites** en `build/qt-release` (26,2 s) y en `build/core-release` (26,5 s). La CI de GitHub Actions existe para core-only y Qt Release, pero **no se ha ejecutado en GitHub Actions desde este entorno**.
7. **Recomendación:** aprobar este informe y el plan de implementación, y autorizar el arranque exclusivo de **Fase 2B.1 (Shared Core Daemon)**. No iniciar Fase 3 ni implementar aún grafos/editores modulares. Antes de 2B.1 deben confirmarse las decisiones abiertas de §9 (especialmente política de ciclo de vida del daemon, alcance de editores de plugins en headless, y modelo de routing/grafo en formato v8).

---

## 2. Línea base de compilación y pruebas (evidencia real)

| Comprobación | Resultado | Evidencia |
|---|---|---|
| Git | Rama `feature/qt6-migration`, HEAD `dadaad8`, árbol limpio antes de esta auditoría | `phase2b0/logs/baseline-commit.txt` |
| Entorno | Windows 11 x64, MSVC 19.44 (VS 2022), CMake 4.4.4, Qt 6.12.1 (`C:/Qt/6.12.1/msvc2022_64`), Python 3.12 | `CMakePresets.json`, `PHASE_1_REPORT.md` |
| Presets CMake | `windows-core-{release,debug}` (`DAWAI_BUILD_QT_UI=OFF`) y `windows-qt-{release,debug}` (`ON`); build/test presets homónimos | `CMakePresets.json:8-130` |
| **CTest Release (Qt)** | **8/8 passed**, 35,94 s (`daw_tests` 25,28 s; `tst_studio_smoke`; `tst_qml_shell`; `tst_bridge`; `tst_models`; `dawai_studio_smoke`; `tst_design_preview_controller`; `tst_design_preview_ui`) | `phase2b0/logs/ctest-release.txt` |
| **CTest Debug (Qt)** | **8/8 passed**, 427,41 s (`daw_tests` 350,58 s; `tst_design_preview_ui` 72,19 s) | `phase2b0/logs/ctest-debug.txt` |
| **Núcleo sobre binario Qt Release** | **516 ok, 0 fallos, 37/37 suites**, 26,2 s (`run_tests.py --level full --jobs 4`) | `phase2b0/logs/core-tests-qt-release.{txt,json}` |
| **Núcleo sobre binario core-only Release** | **516 ok, 0 fallos, 37/37 suites**, 26,5 s | `phase2b0/logs/core-tests-core-release.{txt,json}` |
| **`daw.exe info`** | 164 herramientas, `formatVersion: 7`, `stateVersion: 0`, `audioEngineAttached: false` en proceso info; fases 0–8 `available: true`, `phase9_stability.available: false` | `phase2b0/logs/daw-info.json` |
| Builds | Directorios `build/qt-release`, `build/qt-debug`, `build/core-release` presentes y ejecutados en la línea base; no se recompiló desde cero en esta auditoría (el código no cambia en 2B.0) | `CMakeLists.txt`, `CMakePresets.json` |
| CI | `.github/workflows/ci.yml` con jobs `core-only` y `qt-studio` (Release); **no ejecutada en GitHub desde este entorno**; no cubre Debug ni daemon | `.github/workflows/ci.yml:11-171` |

**Cobertura de tests existente:** 37 suites del núcleo (`3 smoke`, `31 integration`, `3 full`) con 516 checks en ejecución (502 sitios `CHECK` estáticos, algunos en bucles): JSON, validación/permisos, transporte, MIDI, lotes, persistencia, render WAV, clips de audio, MCP in-process, aceptación, automatización/buses, procesamiento MIDI, stems/análisis, plugins CLAP/VST3 con fixtures propios, biblioteca, efectos, delay, PDC, loudness, MP3, grabación (se omite captura real si no hay dispositivo de entrada), jobs, extensiones/scripting, plugin-state, learning/tutor, instrumentos/efectos nativos, composición, audio avanzado, evaluación musical, sound-intel y project-publish. **No hay tests de:** daemon/IPC, sesión compartida GUI+MCP, revisiones/conflictos, eventos incrementales, reconexión, grafos, ni instanciación del callback real de `WasapiEngine`/swap de snapshots. Los tests MCP actuales son in-process (`handleMessage`), no stdio de proceso real; no hay fixture de audio versionado (todo se genera en runtime con senos/ruido).

**Deudas de documentación detectadas (no bloquean 2B.0, corregir en 2B.1/2B.10):** `docs/03-project-format.md` sigue describiendo v1; `ARCHITECTURE.md`/`DATA_MODEL.md` hablan de v2 y de 78 comandos; `AI_API_SPEC.md`/`TESTING_STRATEGY.md` citan 78/161/170 checks; `docs/05-roadmap-status.md` niega VST3/MP3/Recording/LUFS implementados; `licenses/NOTICE.md` etiqueta el VST3 SDK como licencia dual GPLv3/propietaria cuando el `LICENSE.txt` vendorizado es MIT (2026); `docs/01-architecture.md` afirma snapshot lock-free/SPSC que el código no implementa. `scripts/run_tests.py` no tiene suites con dependencia `qt-studio` (los cambios en `src/ui/` solo seleccionan el suelo smoke del núcleo) y el `--use-cache` no incluye el fixture de proyecto en la clave.

---

## 3. Arquitectura actual (as-is)

```mermaid
flowchart LR
    subgraph QTGUI["dawai-studio.exe (Qt)"]
        QML["QML / modelos / controladores"] --> DC["DispatcherClient (hilo GUI)"]
        DC --> CW["ControlWorker (QThread)"]
        CW --> QD["Dispatcher + Project unico"]
        CW --> QE["WasapiEngine principal + preview"]
        CW -. "openEditor gate" .-> PE["PluginEditorBridge (hilo GUI)"]
    end
    subgraph WIN["daw-gui.exe (Win32)"]
        WG["GUI + Dispatcher + Engine propios (globales)"]
    end
    subgraph MCP["daw.exe mcp"]
        MS["McpServer stdio"] --> MD["Dispatcher + Project + Engine propios"]
    end
    subgraph API["daw.exe serve"]
        AS["API JSONL stdio"] --> AD["Dispatcher + Project + Engine propios"]
    end
    subgraph CLI["daw.exe render/info/script"]
        CD["Dispatcher + Project propios (y Engine si aplica)"]
    end
    subgraph SDK["SDK Python / extensiones"]
        PY["DawClient"] -->|"spawn propio serve --no-audio"| API
        PY -->|"TCP loopback efimero sin auth"| XB["ExtensionBridge (durante extensions.call)"]
    end
    DISK[(".daw.json + .bak")]
    QTGUI -. "save/load manual" .-> DISK
    WIN -.-> DISK
    MCP -.-> DISK
    API -.-> DISK
    CLI -.-> DISK
    XB --> MD
```

Hechos verificados con código:

- **Ownership:** `Dispatcher` es dueño por valor de `Project`, `undoStack_`, `redoStack_`, `allowedDirs_`, `subscriptions_`, `jobs_`, `extensions_`, `learnSession_`, `recorder_`; no tiene mutex para el estado del proyecto (`Commands.hpp:149-222`). `WasapiEngine` es dueño de su hilo RT y de un `published_` (`shared_ptr<BlockRenderer>`) protegido por `mutex_` (`Wasapi.hpp:54-79`). `ControlWorker` crea `Dispatcher` y motores dentro del `QThread` de control (`ControlWorker.cpp:49-93`) y los destruye en `shutdown()` (`95-118`). En CLI/GUI Win32 los objetos son locales/estáticos; `attachAudio()` captura punteros crudos a `engine` y `Dispatcher` (`main.cpp:82-134`).
- **Instancias de proyecto:** una por `Dispatcher`. Además existen copias temporales en `BlockRenderer::project`, `WasapiEngine::fallbackProject_` (sin uso real), `Project projCopy` en jobs, snapshots JSON por comando y `PreviewController` del prototipo 2A (lee el fixture sin Dispatcher, solo lectura). No hay singleton ni servicio compartido.
- **Persistencia:** `project.save` escribe `.tmp`, copia la versión anterior a `.bak`, renombra (`writeTextAtomic`, `Commands.cpp:143-169`) y añade el directorio padre a `allowedDirs_`; no hay autosave, journal, bloqueo de archivo ni detección de mtime/conflictos. `project.load` exige `confirm` si el proyecto no está vacío, limpia undo/redo y publica al motor. `learn-progress.json` y `library-db.json` se escriben por defecto junto al ejecutable (override por `DAWAI_LEARN_PROGRESS`/`DAWAI_LIBRARY_DB`), con errores de escritura ignorados.
- **Hilos:** GUI Qt → `DispatcherClient` (hilo GUI) → eventos priorizados → `ControlWorker` (hilo control, serial) → `Dispatcher`/`WasapiEngine`; audio RT en hilo propio de `WasapiEngine`; jobs en `std::thread`; extensión en hilo `ExtensionBridge`; render offline en el hilo llamante.
- **UI Qt:** `DispatcherClient` gestiona cola/pending/coalescencia/tokens localmente (`DispatcherClient.cpp:91-186`), sin `CommandTransport`. Los modelos se refrescan con `project.get` completo o `midi.get_clip` del clip seleccionado; no consumen eventos del Dispatcher. `PermissionPolicy` concede `read/edit/file/export` y añade `delete+confirm` solo con `confirmedDestructive` (`PermissionPolicy.cpp:5-25`). `WorkspaceState` persiste preferencias en `QSettings`.

---

## 4. Hallazgos de auditoría (con evidencia)

> Severidad: **P0** bloquea el núcleo compartido o puede causar corrupción/crash/brecha; **P1** necesario para calidad/estabilidad de Fase 2B; **P2** deuda menor/documentación.

### 4.1 Propiedad, ciclo de vida y estado

| ID | Sev | Hallazgo | Evidencia |
|---|---|---|---|
| OWN-1 | P0 | Cada proceso tiene su propio `Dispatcher`/`Project`; no hay autoridad compartida ni transporte entre procesos. Un agente MCP y la GUI no comparten estado vivo; solo el archivo, con last-write-wins. | `main.cpp:145-148,286-291`; `ControlWorker.cpp:56-63`; `gui_studio_main.cpp:36-38`; `sdk/python/dawai.py:40-52`; docs `COMMUNICATION_DIAGRAM.md:58-72` |
| OWN-2 | P1 | `Dispatcher::project()` no const expone estado mutable; tests y hooks leen/escriben directamente. `fallbackProject_`/`baseDirForPublish_` se escriben bajo lock pero no se leen. | `Commands.hpp:113-114`; `tests/tests.cpp:2081-2092`; `Wasapi.cpp:166-176` |
| OWN-3 | P1 | `publish()` puede fallar tras aceptar la mutación: `afterMutation()` descarta el error (`(void)err`) y el comando devuelve `ok`, dejando al motor con el proyecto anterior en silencio. | `Commands.cpp:944-949,1108-1110` |
| OWN-4 | P1 | `jobs.start` captura `this`, crea hilos que nunca se unen/recolectan hasta el destructor y el mapa `jobs_` crece sin límite. | `Commands.hpp:167-179`; `Commands.cpp:775-785,5239-5250` |
| OWN-5 | P1 | `WasapiEngine::start()` espera en busy-poll hasta 5 s y `stop()` hace `join()` sin timeout; `fail()` tiene `deviceName_ = deviceName_;` (no-op). | `Wasapi.cpp:178-207,223-231` |

### 4.2 Concurrencia, hilo de audio y ciclo de vida de plugins

| ID | Sev | Hallazgo | Evidencia |
|---|---|---|---|
| CON-1 | P0 | `Dispatcher` no es thread-safe. `ExtensionBridge` ejecuta `disp->execute()` en otro hilo mientras el hilo llamante está bloqueado en `runProcessCapture`; el `Project& p = project_` del `handle` exterior queda suspendido y puede ser invalidado por comandos del puente. `extensions.call` bloquea el control hasta 30 s. | `Commands.cpp:315-405,5449-5460,1194`; `Commands.hpp:149-222` |
| CON-2 | P0 | Reentrancia in-process: `system.batch` llama `execute()` por cada ítem y permite anidamiento sin límite; `tutor.apply` llama `execute()` recursivamente (dos entradas de undo/dos publicaciones); `library.preview` reentra en `audio.preview`. | `Commands.cpp:1039-1055,1116-1188,6034-6042,4390` |
| CON-3 | P0 | Data race en `Job`: `state`, `error` y `result` (`std::string`/`json::Value`) se escriben en el hilo del job sin lock y se leen en `jobs.status/list/cancel` bajo `jobsMutex_` (que el job no usa para esos campos). | `Commands.hpp:167-176`; `Commands.cpp:5250-5264,5288-5324,5119-5154` |
| CON-4 | P0 | El hilo RT de WASAPI bloquea `mutex_` en cada iteración del callback; `publish()` retiene ese mutex mientras ejecuta `published_->closeAllEditors()`. El hilo de audio puede quedar bloqueado por el cierre de ventanas/plugins. | `Wasapi.cpp:360-370,154-170` |
| CON-5 | P0 | El renderer antiguo y sus plugins pueden destruirse en el hilo de audio al reasignar el `shared_ptr` local (`renderer = published_`) y al salir de `threadMain`; el destructor de `BlockRenderer` destruye `Vst3PluginInstance`/`ClapPluginInstance`/cadenas (FreeLibrary, desactivar plugin, liberar buffers) en RT. | `Wasapi.cpp:332,361-365,461-464`; `Render.hpp:98-111,120`; `ClapHost.cpp:62-77`; `Vst3Host.cpp:309-333` |
| CON-6 | P0 | `closeAllEditors()` se ejecuta en el hilo de control/worker sobre un `BlockRenderer` que el hilo de audio aún puede estar renderizando (el audio no mantiene `mutex_` durante `renderBlock`). Además `DestroyWindow` de la ventana VST3 se llama desde un hilo distinto al que la creó (GUI), violando afinidad Win32. | `Wasapi.cpp:105-146,160-169,371,408-411`; `Render.cpp:19-94`; `Vst3Host.cpp:780-836`; `ControlWorker.cpp:242-270` |
| CON-7 | P1 | `openEditorFor`/`capturePluginStateFor` copian `published_` bajo lock y llaman al plugin fuera de lock; un `publish` concurrente puede retirar/cerrar ese renderer entre la copia y la llamada. `capturePluginStateFor` de Qt no pasa por `EditorGate`. | `Wasapi.cpp:105-146`; `ControlWorker.cpp:339-345` |
| CON-8 | P1 | El callback RT y el renderer hacen asignaciones/construcciones dinámicas: `std::vector<PluginNoteEvent>` y `fxParams` por bloque, `std::string perr`, copias de `synthParams_`/`sidechainCache_`, `std::vector` en hosts VST3/CLAP, reallocs en `DelayProcessor::setParamNormalized`, `CompressorProcessor::setSidechainBuffer`, `PhaserProcessor` y buffers de `ReverbProcessor` dentro del bucle de muestras. | `Render.cpp:454-479,511-535,827`; `Effects.cpp:162-170,182-187,255-265,616-619,721-724`; `ClapHost.cpp:257-354`; `Vst3Host.cpp:568-720` |
| CON-9 | P1 | Data race en VST3: `ComponentHandlerHost::onPerform`/`setParamNormalized` añaden a `pendingParams_` (hilo GUI/editor) sin lock mientras `processInternal` lo copia/limpia en audio; `ClapPluginInstance::pendingParams_` es un `std::vector` no sincronizado. | `Vst3Host.cpp:437,638-639,752-755`; `ClapHost.cpp:243-245,272-288` |
| CON-10 | P1 | Timeout de editor inefectivo: la lambda GUI retiene `state->mutex` durante toda la llamada `openEditorFor`; si el plugin se cuelga, `waitForEditorCall` no puede re-adquirir el mutex para comprobar deadline/abort. El hilo de control y el cierre de la app pueden quedar bloqueados. | `ControlWorker.cpp:245-273`; `PluginEditorTypes.cpp:17-33` |
| CON-11 | P1 | El callback no tiene protección de denormales (FTZ/DAZ), no comprueba éxito de MMCSS/prioridad, asume salida estéreo de 2 canales aunque el mix format pueda tener más, y el camino float no comprueba `bits`. | `Wasapi.cpp:219-231,420-449`; `Render.cpp:886-900`; grep sin `_MM_SET_FLUSH`/`denormal` |
| CON-12 | P1 | `outputPeak_` se calcula sobre `avail*ch` aunque `renderBlock` solo rellena `framesToFill*ch`; al final del proyecto incluye muestras obsoletas del bloque anterior. `stopPlayback()` no pone el pico a cero. | `Wasapi.cpp:398-404,451-457,215-217` |
| CON-13 | P2 | El hilo de audio de `WasapiEngine` no se instancia en ningún test; no hay prueba de swap/seek/publish/stop con audio real ni de reproducción con proyecto vacío/cambio de dispositivo. | `tests/tests.cpp` (sin `WasapiEngine`); `PHASE_2B_AUDIT` §7 |

**Sobre el defecto `cleanShutdownWithQueuedBurst`:** se corrigió en Fase 2A en `tests/qt/tst_bridge.cpp` (el test usaba `workerThread` tras destruir `client`). En la auditoría **no se ha encontrado un use-after-free idéntico en código de producto**, pero sí los riesgos reales de ciclo de vida/concurrencia anteriores (CON-4..CON-10, CON-3) que deben resolverse antes de convertir el motor en compartido.

### 4.3 Dispatcher: versiones, transacciones, historial y publicación

| ID | Sev | Hallazgo | Evidencia |
|---|---|---|---|
| DSP-1 | P0 | `stateVersion_` no es una revisión de proyecto: se incrementa por comando mutante pero `system.batch` lo incrementa por cada subcomando y luego lo fija a `preVersion+1`; no se persiste, no viaja en `project.get` ni en MCP `tools/call`, y no admite `expectedRevision`. | `Commands.cpp:1086-1110,1116-1188`; `McpServer.cpp:74-95`; `main.cpp:180-192` |
| DSP-2 | P0 | `system.batch`: cada subcomando llama a `execute()` (snapshot completo, undo, log, `stateVersion++`, `afterMutation/publish`); al final se publica otra vez. En fallo se restaura el proyecto pero **no se republica** el motor, que queda con el estado parcialmente aplicado publicado por subcomandos previos. | `Commands.cpp:1135-1152,1169-1179` |
| DSP-3 | P0 | `executeInternal` toma snapshot JSON completo y copia `undoStack_`/`redoStack_`/suscripciones para **todos** los comandos, incluidos lecturas; `executeBatch` lo repite por ítem. Coste O(tamaño del proyecto × historial) por comando. | `Commands.cpp:1057-1070,1118-1129` |
| DSP-4 | P1 | El rollback de fallo/simulate no restaura todo el estado: quedan fuera `libraryDb_`, `learnProgress_`, `extensions_`, `jobs_`, `lastPluginScan_`, `lastLibrary_`, `recorder_`/`recActive_*`, efectos secundarios de archivos/extensiones/hooks. `simulate` no es side-effect-free en `extensions.call` (ejecuta el proceso y su puente), `plugin.scan` (escanea/instancia plugins), `recording.start/stop/cancel`, `plugin.save_state`, etc. | `Commands.cpp:1072-1083,1139-1151,5417-5482,3501-3573,4756-4938` |
| DSP-5 | P1 | Clasificación `mutating` inconsistente: `learn.*`, `extensions.*`, `jobs.*`, `events.*`, `plugin.scan`, `project.save`, `render.*`, `recording.*` se declaran no mutantes aunque cambian estado/archivos; `library.*` (DB) se declara mutante y dispara publish/undo; `transport.set_position` es mutante y reconstruye el renderer en cada seek; `transport.play/stop` no. | `Commands.cpp:482-550,707-765,1095-1110` |
| DSP-6 | P1 | Undo/redo son snapshots JSON completos (tope 100) sin metadatos de comando, actor, sesión, revisión ni timestamp; no hay undo selectivo; `project.load/create` limpian historial; operaciones de archivo/biblioteca/learning no entran. | `Commands.hpp:152-153`; `Commands.cpp:1089-1095,2285-2315` |
| DSP-7 | P1 | `events.subscribe/poll/unsubscribe` solo expone entradas de bitácora (`LogEntry`: categoría, comando, actor, ok, error, trackId, stateVersion, duración, nombres de parámetros) sin valores, diffs ni entidades; sin push, sin suscripción entre procesos y con log limitado a 8192 entradas sin señal de pérdida. MCP solo emite notificaciones tras cada petición entrante. | `Commands.hpp:88-100`; `Commands.cpp:5007-5117`; `McpServer.cpp:164-178` |
| DSP-8 | P1 | Sin idempotencia, cancelación por petición, ownership de jobs, límites de cola/tamaño de JSON, ni transacciones generales; el `id` de petición solo se ecoa. | `main.cpp:164-192`; `BridgeTypes.hpp:27-48`; `Commands.cpp:5174-5331` |

### 4.4 Permisos, seguridad y política de rutas

| ID | Sev | Hallazgo | Evidencia |
|---|---|---|---|
| SEC-1 | P0 | `daw serve` reemplaza los permisos del proceso con el array `permissions` del sobre de cada petición; un cliente puede auto-concederse `edit/delete/file/export/confirm`. El SDK permite además `permissions=` por llamada. Contradice `sdk/README.md`. | `main.cpp:47,170-179`; `sdk/python/dawai.py:55-65`; `sdk/README.md:15-18` |
| SEC-2 | P0 | MCP acepta `actor`/`_actor`, `confirm`/`_confirm`, `simulate`/`_simulate` desde los argumentos de la herramienta; el actor es auto-declarado y la confirmación destructiva es un booleano del cliente. | `McpServer.cpp:64-72` |
| SEC-3 | P0 | `ExtensionBridge` escucha en TCP loopback con puerto efímero, sin autenticación, ACL ni límite de tamaño; cualquier proceso local que conecte mientras dura `extensions.call` puede ejecutar comandos con los permisos efectivos de la extensión y `confirm` del sobre. El socket aceptado queda bloqueante (`noblock=0`); un cliente que no envía datos cuelga `stopExtensionBridge`/`extensions.call`. | `Commands.cpp:291-415,5449-5460` |
| SEC-4 | P1 | `allowDir` solo crece, sin revocación; el constructor añade siempre `"."` (cwd); `project.save/load` añaden el directorio padre; `plugin.scan` sin `directories` escanea rutas por defecto (`Program Files/...`) sin `pathAllowed`; `extensions.load` no valida `entry` contra `pathAllowed`; el nombre de fichero temporal `dawai-ext-<pid>-<eid>.json` usa `id` sin sanear; la comparación prefijo es case-sensitive en Windows. | `Commands.cpp:771-773,917-942,1259,1287,3513-3516,5350-5394,5441`, `WorkerProcess.hpp` |
| SEC-5 | P1 | `runCapture`/`runProcessCapture` tienen un bucle que, si el hijo produce salida continua, hace `continue` sin comprobar timeout (posible inanición del timeout de 20/30 s); `TerminateProcess` no mata árboles de procesos; fallback a escaneo in-process si no hay `daw.exe` hermano. | `WorkerProcess.hpp:83-105`; `Commands.cpp:224-256` |
| SEC-6 | P1 | `plugin.scan`/`plugin.set_vst3`/`effects.add_plugin`/`plugin.presets` pueden cargar y ejecutar código de plugin en el proceso del Dispatcher (`scanVst3Plugin` in-process); el procesamiento de plugins en vivo y offline también es in-process. Solo el descubrimiento de clases/CLAP se aísla en hijos. | `Vst3Host.cpp:888-891`; `Commands.cpp:3745,4962,5565`; `Render.cpp:250-278`; `Effects.cpp:1142-1152`; `Commands.cpp:823` |
| SEC-7 | P1 | No hay identidad de conexión/cliente/sesión, autenticación, rate limit, límites de tamaño de línea/mensaje ni auditoría con `sessionId`/`clientId`/`opId`. `actor` se puede falsificar en todas las vías. | `McpServer.cpp:64-73`; `main.cpp:176-177`; `Commands.cpp:379-383`; `CommandSpec`/`CallContext` |

### 4.5 Render, routing, automatización, DSP y análisis (reutilizable vs ausente)

- **Automatización (sí, parcial):** `AutomationLane`/`AutomationPoint` en `Project.hpp:76-90`; targets `gainDb`, `pan`, `fxParam` (0..1 sobre efecto o instrumento nativo/plugin), `masterGainDb` (trackId 0), `sendDb` (bus); curvas `linear|smooth|step`; validación `Project.cpp:274-312`; evaluación `Project.cpp:191-215` y aplicación por bloque en `Render.cpp:454-473,519-523,807-811,834-854,919-921,954`. Reutilizable para automatización de parámetros de grafos. No soporta tempo/time-signature, bypass/mute, MIDI CC ni parámetros arbitrarios de nodos.
- **Routing (sí, fijo de 2 niveles):** pistas `Audio|Midi|Bus`; envíos post-fader a buses (`SendRef`, `Project.cpp:259-265`); suma de buses y master gain; sidechain **solo** en compresor vía parámetro `sidechainTrackId` (resuelto al init, `Render.cpp:167-184,813-827`; test Goertzel en `native-effects`). No hay envíos bus→bus (se recogen pero no se procesan, `Render.cpp:189-198,797,913-949`), ni routing matrix, ni master FX chain, ni track-to-track, ni returns independientes, ni sidechain general. Límite de 16 envíos automatizados (`float effSendGain[16]`, `Render.cpp:837`). Semántica solo/bus: si hay solo, un bus no solo se silencia (`trackAudible`, `Render.cpp:135-148,917`). PDC: un nivel directo/envío/bus (`Pdc.cpp:37-162`); ignora latencia de reverb (predelay) y tape aunque `Effects.hpp:151,277` la declaran (`Pdc.cpp:41-47`); latencias de plugin se obtienen llamando a `scanVst3Plugin`/`scanClapPlugin` bajo cache con mutex (`Pdc.cpp:13-33`).
- **Instrumentos nativos:** catálogo `NativeInstruments.cpp:23-55`: `builtin.synth` (sine/saw/square), `dawai.poly-synth`, `mono-synth`, `bass-synth`, `sub-bass`, `drum-machine`, `sampler` (kind `dawai.sampler:<ruta>`), `piano`; params/presets reales; síntesis implementada dentro de `BlockRenderer::renderBlock` (`Render.cpp:544-741`), no en módulos reutilizables. Límites: 64 voces sin stealing (`Render.hpp:112`), sin anti-aliasing/oversampling (saw/square directos), sampler de una muestra mono, sin capas/zonas, sin FM/wavetable/granular; LFO/ADSR/filtro cableados por voz en el synth, no modulares.
- **Efectos internos:** **18** kinds (`eq, compressor, delay, limiter, gate, chorus, flanger, phaser, reverb, saturation, distortion, clipper, stereo-imager, transient-shaper, multiband-compressor, dynamic-eq, de-esser, tape`) + 2 wrappers (`vst3`, `clap`); specs de parámetros y rangos en `Project.cpp:61-156`; procesadores reales en `Effects.hpp/.cpp`; `EffectChain` lineal (`Effects.cpp:1116-1181`). Reutilizables como nodos hoja de FX Grid, aunque `IEffect` es in-place estéreo y algunos hacen allocs en audio (CON-8). La descripción de `effects.add` en `buildSpecs` sigue diciendo solo `(eq|compressor|delay)` (`Commands.cpp:744`) aunque acepta los 18+plugins (`4568-4574`).
- **Análisis/medición (real):** `Loudness.cpp` implementa BS.1770 con K-weighting, gating absoluto/relativo, LRA y true-peak (sinc 32 taps 4 fases); `Analysis.cpp` mide pico/RMS/dBFS/clipping/silencio, FFT dominante (primeros 16k frames), estéreo (correlación, mid/side, width), transitorios por novedad de energía; `TimeStretch` phase vocoder offline; `sound.analyze_samples` (FFT 4096, bandas, ataque/decay, crest, ZCR, transitorios, rol sugerido con confianza heurística + bonus por nombre) y `music.evaluate` (diagnóstico MIDI). `AudioFile` solo decodifica WAV/AIFF; FLAC/MP3/OGG solo sondean cabecera (`readable=false`). Reutilizable para Sound Intelligence/analizadores, pero no hay streaming FFT ni descriptores persistidos; `TimeStretch`/`analysis.wav`/`analyzeStereo`/`detectTransients` no tienen cancelación/progreso.
- **PDC/mezcla:** `renderProject` y `BlockRenderer` comparten pila de mezcla; `reverb`/`tape` no compensados en PDC; sin resampling en vivo si el dispositivo no está a la frecuencia del proyecto (usa `mix->nSamplesPerSec` para ticks-to-samples); solo 2 canales de salida efectivos; `renderProject` evalúa automatización al inicio de bloque (dependencia del tamaño de bloque; PDC se prueba a 64 vs 4096); orden de eventos con igual `startSample` no estable (`std::sort` sin desempate, `Render.cpp:321`).
- **No existe:** motor de grafos, nodos/puertos/edges, Routing Grid, FX Grid, Sound Grid, subgrafos/presets de grafo, polifonía modular, MIDI input/clock, anti-aliasing, sampler multizona, importación/exportación MIDI (`.mid`), master FX chain, escenas/patrones/loop/metrónomo/tempo map. `phase9_stability.available=false` reconoce journal/aislamiento de plugins pendientes (`Commands.cpp:823`).

### 4.6 Puente Qt, MCP/API/CLI/SDK

| ID | Sev | Hallazgo | Evidencia |
|---|---|---|---|
| QT-1 | P0 | No existe `CommandTransport`; `DispatcherClient` está acoplado a `ControlWorker`/`QThread` local. No hay cliente IPC ni reconexión (`start()` no reinicia tras `stop()`). | `DispatcherClient.hpp:121-139`; `DispatcherClient.cpp:23-74`; grep sin `CommandTransport` en `src/` |
| QT-2 | P1 | Sin push de eventos: los modelos solo se refrescan por respuestas de comandos (`project.get` completo, `midi.get_clip`); cambios de otro cliente/agente no aparecen. | `ProjectController.cpp:43-62,160-191`; `src/ui` sin `events.subscribe`/`activity.list` |
| QT-3 | P1 | Sin backpressure/límite de cola (`m_pending`/eventos posteados sin tope); sin cancelación por petición (solo cancelar todos los pendientes); sin timeout de comando normal. `stop()` espera al comando síncrono en curso, congelando el cierre si hay `plugin.scan`/render/etc. | `DispatcherClient.cpp:54-74,91-186`; `ControlWorker.cpp:141-204` |
| QT-4 | P1 | `tst_bridge` cubre bien hilo/coalescencia/cierre, pero no hay tests de plugins reales con editor, ni de publish concurrente con editor, ni de plugin colgado, ni de backend IPC. `tst_bridge` usa `audio=false,previewAudio=false`. | `tests/qt/tst_bridge.cpp`; `PHASE_2_REPORT.md:191` |
| MC-1 | P1 | MCP es stdio síncrono de un solo hilo; `tools/list` lista los 164 comandos sin filtrar por permisos; sin resources/prompts/paginación; notificaciones solo tras cada mensaje; sin `revision`/`stateVersion` en respuestas `tools/call`. | `McpServer.cpp:33-49,51-96,98-181` |
| MC-2 | P1 | API JSONL `serve` arranca WASAPI por defecto si no se pasa `--no-audio` (consumo de dispositivo en automatización), es síncrona por línea y no tiene push/eventos; `parseArgs` no soporta `--actor` ni `--` aunque `printHelp`/`daw script` los anuncian; `_spawnv(_P_WAIT, "python", ...)` no busca en PATH. | `main.cpp:28-43,53-80,145-196,301-356` |
| MC-3 | P1 | SDK Python no puede adjuntarse a una sesión persistente; cada `DawClient` lanza un `daw serve` nuevo y vacío (`--no-audio`); sin timeout de lectura, sin eventos/notificaciones, sin comprobar que `resp.id` coincide; `DawClient` en modo bridge no autentica. | `sdk/python/dawai.py:26-101` |
| MC-4 | P1 | Hosts de plugins: CLAP es mínimo (sin editor, sin captura de estado, extensiones host stubs, output events descartados, `allNotesOff` aproximado); VST3 tiene editor top-level con clase ANSI y callback `onResize` capturando `this`; `scanVst3Plugin` in-process; `WorkerProcess` timeout starvation; `HostApplication::getName` copia 128 chars de un literal corto (lectura fuera de límites menor). | `ClapHost.cpp:14-17,366-394`; `Vst3Host.cpp:150-161,780-836,888-891`; `Render.cpp:28-29,52-53` |
| MC-5 | P2 | `extensions.load` acepta permisos de una lista fija donde no aparece `script` aunque docs lo citan; el `id` de extensión se usa sin sanear en nombres temporales; `runProcessCapture`/`WorkerProcess::runCapture` código duplicado. | `Commands.cpp:5382-5394,5441`; `WorkerProcess.hpp:48-112` |

### 4.7 Formato de proyecto y compatibilidad

- **Versión actual:** `kFormatVersion = 7` (`Project.hpp:15`); el lector acepta `1..7` y rechaza `>7` con `UNSUPPORTED`; escritor emite siempre `7` (`Project.cpp:684-807`). `ppq` debe ser 960. Claves desconocidas se rechazan en todos los niveles (`checkKeys`, `Project.cpp:433-441` aplicado a documento, proyecto, pista, efecto, send, clip, nota, lane, punto, región, grupo). No hay función/tabla de migración versionada: la "migración" v1→v7 son defaults opcionales y reescritura a v7; solo hay un test inline v1 (`tests/tests.cpp:845-863`). `nextId` debe ser mayor que todos los IDs existentes (`Project.cpp:791-804`), pero `validate()` no comprueba unicidad de IDs.
- **Persistencia:** sin `metadata`/`autosave`; `.tmp` + `.bak` con ventana no atómica en Windows si el rename falla (`Commands.cpp:143-169`); sin journal ni lock de archivo. `project.save`/`load` añaden directorio padre a `allowedDirs_` (SEC-4).
- **Necesidad para Fase 2B:** añadir `graphs` (nodos/edges/puertos/subgrafos/presets) y routing/fx/sound grid requiere:
  1. `formatVersion` 8 y lector `1..8`; idealmente escritor que emita v7 si no hay entidades nuevas (compatibilidad hacia atrás con builds v7) y v8 solo cuando el documento use grafos/routing nuevo; alternativa más simple: subir siempre a v8 documentando que builds antiguos rechazan `UNSUPPORTED`. **Decisión a aprobar.**
  2. Ampliar `checkKeys` en todos los niveles afectados, `projectToJson`/`parseTrack`/`projectFromDocumentJson`, `validate()`, `nextId` scan y `restore()`/rollback/simulate; IDs de nodos/edges con `Project::allocId()` y comprobación de referencias (puertos, ciclos, límites).
  3. Registrar migraciones puras `vN→vN+1` con fixtures versionados (v1..v7 reales, no solo inline), pruebas round-trip y rechazo limpio de grafos corruptos/versiones futuras.
  4. Integrar el nuevo modelo en render/PDC/automatización/undo/jobs/renderer o mantener camino legacy cuando el proyecto sea v7 sin grafos.
- **Deuda documental:** ver §2; además `effects.add` spec desactualizada; `docs/03-project-format.md` sin v3–v7; `docs/01-architecture.md` describe un diseño RT que no es el implementado.

---

## 5. Arquitectura propuesta para Fase 2B (visión general)

> El detalle por subfase, tareas, archivos propuestos, alternativas, riesgos y criterios de aceptación está en **`PHASE_2B_IMPLEMENTATION_PLAN.md`**.

```mermaid
flowchart TB
    subgraph CLIENTS["Clientes (procesos locales)"]
        GUI["dawai-studio (Qt)<br/>CommandTransport: InProcess | IPC"]
        MCPP["daw.exe mcp<br/>(fachada MCP)"]
        APIP["daw.exe serve / CLI / SDK<br/>(fachada JSONL)"]
        LLM["Proveedor LLM opcional<br/>(nunca obligatorio)"]
    end
    subgraph DAEMON["dawai-core daemon local headless (C++20, sin Qt)"]
        IPC["IPC local: named pipe Windows + ACL usuario<br/>framing JSON versionado + handshake + límites"]
        SM["SessionManager<br/>sesiones, clientes, tokens, permisos, lifecycle"]
        subgraph S1["ProjectSession (una por proyecto/sesión)"]
            CTL["Hilo de control dedicado (serial)<br/>Dispatcher + Project + Revision"]
            TX["Transaccion / ChangeSet / Idempotencia<br/>expectedRevision / aprobaciones"]
            EVT["EventJournal + suscripciones<br/>revision + seq + topics + resync"]
            JOBS["JobManager (pool acotado, progreso/cancel)"]
            ENG["Audio Engine + GraphRuntime<br/>snapshot inmutable compilado"]
            RT["Hilo audio RT (sin locks/allocs/IO)"]
            KEEP["Persistencia atomica + recuperacion"]
            CTL --> TX --> EVT
            CTL --> JOBS
            CTL --> ENG --> RT
            CTL --> KEEP
        end
        IPC --> SM --> CTL
    end
    GUI --> IPC
    MCPP --> IPC
    APIP --> IPC
    LLM -. "opcional" .-> MCPP
    STORE[(".daw.json v8 + .bak + (opcional) journal/autosave")]
    KEEP --> STORE
```

### 5.1 Decisiones y alternativas

| Tema | Alternativas | Recomendación / justificación |
|---|---|---|
| Núcleo compartido | (A) daemon local headless; (B) servidor embebido en la GUI; (C) sincronización por archivos; (D) statu quo | **A**. Cumple Headless-First/Local-First/AI-Native: GUI y agentes son clientes; la sesión sobrevive al cierre de la GUI; un solo dueño del `Dispatcher`, el motor y los jobs. B subordina la sesión a la GUI y duplica modos; C/D no cumplen concurrencia, revisiones, undo ni permisos. |
| Transporte IPC | Named pipe Windows con ACL; TCP loopback; HTTP; WebSocket | **Named pipe local** con DACL del usuario actual + `PIPE_REJECT_REMOTE_CLIENTS`, sin red por defecto; loopback HTTP/TLS solo opt-in futuro. Abstracción `ITransport` para Unix domain sockets futuros. |
| Hilos y propiedad | Hilo de control por sesión; event loop por sesión; locks finos | **Un hilo de control por sesión** dueño único de `Dispatcher`/`Project`; las conexiones solo encolan peticiones. El hilo RT solo lee snapshots inmutables; jobs en pool acotado; sin locks de control en RT. |
| Revisiones y eventos | `stateVersion` actual; `revision` + `ChangeSet` por diff; replay de comandos | **`revision` monotónica por sesión + `stateVersion` como alias compatible**, con `ChangeSet` por tópicos generado por diff de modelo (y metadatos de operación); `expectedRevision` opcional; journal resumible con `seq` y resync por snapshot. Evita acoplar clientes al log de comandos. |
| Idempotencia | Sin dedup; clave cliente; `opId` servidor | **`opId` opcional + cache acotada de resultados por sesión**; reintentos seguros; conflicto si mismo `opId` con carga distinta; jobs con id propio. |
| Permisos | Auto-declarados; por proceso; por sesión/cliente | **Autenticación por conexión + permisos efectivos de sesión/cliente**, perfiles Asesor/Copiloto/Autopilot/Personalizado, concesión/revocación de directorios con id/expiración, aprobaciones ligadas a propuesta+revisión, límites/rate-limit, auditoría por `actor/sessionId/clientId/opId`. Nunca confiar en `permissions/confirm/actor` del payload en modo daemon. |
| Audio RT / snapshots | `shared_ptr`+mutex actual; ring lock-free con swap atómico | **Snapshot compilado inmutable + publicación lock-free con epoch/deferred reclamation**; sin `closeAllEditors()` en el objeto vivo; editores coordinados en el hilo creador; sin allocs/locks en callback; medidores por atómicos/SPSC; buffers preasignados. |
| Renderer modular | Reescribir todo el motor; capa de grafo opcional | **Motor de grafos genérico (`dawgraph`) + integración progresiva**: proyectos sin grafos siguen por el camino legacy (paridad); Routing/FX/Sound Grids se compilan a planes inmutables; el mix actual se mantiene como caso especial/adaptador. |
| Modelo de routing | Mantener solo `sends[]` y derivar vista; grafo explícito como fuente de verdad | **Grafo explícito en `Project` v8 para routing y FX/Sound Grids**, con conversión `fromLegacy` al cargar v7 y escritura v7 si no hay features nuevas (o v8 documentado); una sola fuente de verdad para motor/UI/API. |
| Formato v8 | Campos nuevos sin bump; bump siempre; bump solo si hay grafos | **Lector 1..8 y migraciones explícitas; escritor v7 si el documento no usa features v8, v8 si las usa** (recomendado); alternativa simple: siempre v8 con rechazo limpio en builds v7. Decisión §9. |
| Editores de plugins en daemon | In-process en daemon con hilo UI; host de plugins por proceso; GUI genera editor de parámetros | Para 2B.1: `plugin.open_editor` en daemon headless devuelve error honesto (`NO_UI`/`UNSUPPORTED_IN_DAEMON`) documentado; 2B.6/2B.10 evalúan host de plugins en proceso separado/ventana top-level con pump dedicado o editor de parámetros en GUI. No prometer editores nativos hasta probarlos. |
| DSP compartido | Duplicar procesadores; extraer librería | **Extraer `dawdsp`** (biquads, dinámica, delay/reverb, saturación, loudness/FFT) reutilizada por EffectChain, FX Grid, Sound Grid, analizadores y futura Native Plugin Suite. |
| Almacén de descriptores | JSON plano; SQLite; híbrido | Evaluar SQLite (dominio público, sin servidor) como índice local y **JSON versionado como formato de intercambio**; el índice debe ser opcional/reconstruible; no introducir dependencia obligatoria sin revisión de licencia/empaquetado. |
| Editores modulares visuales | Posponerlos a Fase 3; construirlos en 2B sobre el motor real | **Construirlos en 2B.5–2B.7 como superficies funcionales reales** sobre `GraphCanvas` Scene Graph y tokens A1, claramente etiquetadas como editor modular (no sustituyen las vistas definitivas de Fase 3). Alternativa: solo API+superficie de validación si se prioriza núcleo; decisión §9. |

### 5.2 Invariantes de diseño propuestos

1. **Un solo dueño por sesión:** `Dispatcher`, `Project`, historial y motor viven en el hilo de control de `ProjectSession`; ningún cliente ni hilo IPC toca el proyecto.
2. **Audio RT puro:** callback sin locks, sin allocaciones, sin strings/JSON, sin IPC, sin destrucción de objetos; solo consume snapshots compilados inmutables reclamados fuera del hilo RT.
3. **Contratos versionados:** protocolo IPC con `protocolVersion`/negociación; formato de proyecto con `formatVersion` y migraciones; eventos con `eventSchemaVersion`; comandos nuevos con JSON Schema y ejemplos.
4. **Compatibilidad:** los 164 comandos actuales y sus códigos de error se preservan; parámetros/campos nuevos son opcionales; los clientes existentes (`daw mcp`, `daw serve`, SDK) siguen funcionando en modo standalone o como fachadas del daemon.
5. **Honestidad:** ninguna capacidad inexistente se simula (editores de plugin en daemon, hardware routing, analyzer sin señal, plugins comerciales no testeados); estados `UNSUPPORTED`/deshabilitado con motivo.
6. **Seguridad local por defecto:** sin puertos de red; named pipe con ACL del usuario; permisos/confirmaciones calculados en servidor; secretos/LLM fuera del proyecto y de logs; opcionalidad de proveedores LLM.
7. **Trazabilidad:** cada cambio atribuido a `(sessionId, clientId, actor, opId, revision)`; historial/undo y eventos comparten la misma secuencia de commits.
8. **Core-only sin Qt:** daemon, protocolo, grafos, DSP y clientes C++ compilan sin Qt; Qt solo implementa el cliente visual.

### 5.3 Resumen de cambios aditivos vs estructurales

| Cambio | Tipo | Subfase |
|---|---|---|
| Biblioteca de sesión/protocolo/eventos, daemon `dawai-core`, named pipe, `CoreClient`, comandos `session.*`/`control.*`, specs ampliadas, tests | **Aditivo** (nuevos módulos/targets) | 2B.1–2B.2 |
| `Dispatcher` transaccional: ejecución interna sin reentrada, batch con una publicación/revisión/entrada de undo, snapshot lazy/solo mutaciones, rollback completo o acotado documentado, publicación de error del motor | **Estructural controlado** (semántica interna; contratos externos compatibles + tests) | 2B.1/2B.2 |
| `CallContext`/`LogEntry`/`CommandSpec`/`ParamSpec` ampliados (campos opcionales: sessionId, clientId, operationId, expectedRevision, unidad/rango/ejemplos/reversibilidad) | **Aditivo** (campos opcionales; no rompe clientes) | 2B.1/2B.2/2B.8 |
| Seguridad: corregir override de permisos en `serve`, actor/confirm en MCP/fachadas, puente de extensiones autenticado/serializado, `allowDir` revocable por sesión, validación de `entry`/default scan | **Estructural ligero + cambio de comportamiento de seguridad** (documentar y aprobar) | 2B.1/2B.2 |
| Publicación RT-safe: snapshot inmutable compilado, swap lock-free/epoch, reclamación diferida, edición de plugins en hilo creador, sin allocs en callback, `outputPeak` corregido | **Estructural** (motor/Wasapi; requiere tests de audio/estabilidad) | 2B.1 (base) + 2B.4/2B.6/2B.10 |
| `Project` v8 con `graphs`/routing/FX/Sound Grid, migraciones explícitas, fixtures versionados | **Estructural de formato** (lectura compatible 1..7; escritura v8 condicional) | 2B.4–2B.7 |
| Motor de grafos `dawgraph`, compilador/ejecutor, presets/subgrafos, comandos `graph.*` | **Aditivo** (nueva librería + comandos nuevos) | 2B.4/2B.8 |
| Routing/FX/Sound Grids y editores `GraphCanvas`/`Dawai.Modular` | **Aditivo** (nuevas vistas/módulos; no reemplazan las vistas definitivas de Fase 3) | 2B.5–2B.7 |
| `CommandTransport` + `InProcessTransport`/`IpcTransport`, modelos Qt con eventos, reconexión | **Estructural en `src/ui/bridge`** manteniendo fachada actual de `DispatcherClient` y QML | 2B.2 |
| Biblioteca DSP compartida `dawdsp` y adopción por EffectChain/grafos | **Estructural de refactor interno** con tests de paridad/audio | 2B.6–2B.7 |
| Control Manual/Copilot/Autopilot compartido, aprobaciones, revocación, Take Control, timeline/replay visual | **Aditivo** sobre sesión/eventos + cambios de UX AI Producer | 2B.9 |
| Win32 GUI (`daw-gui`), CLI standalone, contratos existentes, 516 tests | **No se toca / se preserva**; `daw-gui` sigue compilando hasta el gate de Fase 8 | Todo 2B |

---

## 6. Riesgos principales y mitigaciones (resumen)

| Riesgo | Prob. | Impacto | Mitigación / fase |
|---|---|---|---|
| Condiciones de carrera/UB al compartir `Dispatcher` o reentrar (`batch`, extensiones, jobs) | Alta | Alto | Hilo único por sesión; ejecución interna no reentrante; eliminar llamadas cross-thread; fix data races de jobs; tests de estrés y concurrencia (2B.1/2B.2) |
| Glitches/uso de memoria/plugins destruidos en hilo RT al publicar snapshots o cambiar grafos en reproducción | Alta | Alto | Snapshots inmutables compilados, swap lock-free con reclamación diferida, buffers preasignados, editores fuera del hilo RT, tests de swap y de instrumentación RT (2B.1/2B.4/2B.6) |
| Crash/colgado por plugins in-process o ventanas nativas en daemon headless | Alta | Alto | Aislar escaneo (ya existe), endurecer timeouts; evaluar host de plugins en proceso separado; no prometer editores nativos en daemon hasta validarlos; tests con fixtures CLAP/VST3 (2B.1/2B.6/2B.10) |
| Brecha de permisos (serve override, MCP actor/confirm, extension bridge sin auth) | Alta | Alto | Permisos de servidor por sesión/cliente; named pipe con ACL; eliminar overrides; aprobaciones ligadas a operación/revisión; tests de seguridad (2B.1/2B.2/2B.9) |
| Pérdida de compatibilidad de proyectos/clientes | Media | Alto | Lector 1..8, campos opcionales, fixtures por versión, pruebas MCP/API/SDK/CLI existentes; fachadas standalone; versionado de protocolo (2B.2/2B.4+) |
| Inconsistencia de eventos/backpressure/resync | Media | Medio | Journal con `seq`+`revision`, ring acotado, `resync_required`+snapshot, límites de cola y coalescing, tests de reconexión/gap (2B.2) |
| Grafos inválidos, ciclos/feedback inestable, PDC incorrecto, zipper noise al cambiar topología | Media | Medio | Validación estricta, compilador con detección de ciclos/feedback explícito, límites/limitador en feedback, rampas/crossfade, PDC generalizado y tests comparativos (2B.4–2B.7) |
| Explosión de alcance (editores visuales + motor + IA + plugins en una sola iteración) | Alta | Medio | Subfases independientes con commit/informe/aprobación; 2B.1/2B.2 primero; motores antes que UI; módulos mínimos funcionales antes que cantidad (2B.7) |
| Coste de rendimiento del daemon (diff/serialización/IPC/eventos) | Media | Medio | Reducir snapshots por comando, diff por dominio, batching, coalescing, límites; benchmarks y presupuestos (2B.2/2B.10) |
| Licencias/dependencias (SQLite, VST3/CLAP, VST2/Nexus, APIs LLM) | Media | Alto | Revisar licencias antes de incorporar; no descargar SDK propietarios ni eludir protecciones; LLM opcional fuera de 2B; documentar en fases futuras (2B.10/Fase 9+) |
| Tests de audio dependientes de hardware/tiempos inestables | Media | Medio | Backend de audio inyectable/fake, tests deterministas offline, tests de hardware opcionales/etiquetados; separar smoke/integración/full (2B.10) |

---

## 7. Decisiones abiertas recomendadas antes de 2B.1

1. **Ciclo de vida del daemon:** recomendación: `dawai-core` persiste mientras tenga clientes, trabajos o reproducción activa; al desconectarse la GUI, la sesión sigue viva (proceso/audio si estaba activo) para permitir reconexión; timeout de inactividad configurable (`--idle-timeout`, por defecto desactivado o 30 min solo si no hay cambios sin guardar); cierre explícito `session.close`/`daemon.shutdown`. No autosave silencioso; journal/recuperación opcional en 2B.10.
2. **Transporte:** solo named pipe local Windows con ACL de usuario actual y sin red por defecto; abstracción para Unix domain sockets futura. ¿Se aprueba?
3. **Seguridad y compatibilidad de `daw serve`/MCP/extensions:** corregir el override de permisos de `serve` y las sobrescrituras `actor/confirm` de MCP; el puente de extensiones dejará de ser TCP sin auth (pasará a IPC autenticado o pipe heredado). Esto puede romper scripts que abusaban de la elevación de permisos; se documentará como corrección de seguridad y se actualizará el SDK.
4. **Editores de plugins en daemon headless:** en 2B.1 `plugin.open_editor` en daemon devolverá error honesto; los editores nativos se abordarán en 2B.6/2B.10 (host de plugins/ventana top-level con pump o editor de parámetros en GUI). ¿Se acepta esta limitación temporal?
5. **Routing/FX/Sound Grids y formato v8:** grafo explícito como fuente de verdad para nuevas capacidades, con conversión desde v7 y escritura v7 si no se usan features nuevas (recomendado) o subida siempre a v8. Confirmar política de retrocompatibilidad.
6. **Editores visuales modulares en 2B:** recomendación: construir superficies funcionales reales en 2B.5–2B.7 (no maquetas) sobre `GraphCanvas` Scene Graph y tokens A1; las vistas definitivas de Arrangement/Piano Roll/Mixer/Channel Rack/AI Producer siguen reservadas a Fase 3+. Si se prefiere reducir alcance, 2B.5–2B.7 entregarían motor+API+superficie mínima de validación y los editores visuales pasarían a Fase 3.
7. **SQLite para Sound Intelligence:** evaluar en fase futura (Fase 9/RI) sin dependencia obligatoria; empezar con JSON versionado/índice propio reconstruible. No descargar SDK de VST2/Nexus ni eludir licencias.
8. **Orden de ejecución:** confirmar 2B.1 → 2B.2 → (2B.3 y 2B.4 en paralelo o secuencial) → 2B.5 → 2B.6 → 2B.7 → 2B.8 → 2B.9 → 2B.10, con commits e informes independientes y pausas de aprobación tras 2B.1/2B.2 (cambios de núcleo) y antes de 2B.9/2B.10.

---

## 8. Conclusión

La auditoría confirma que DAWAI tiene una base funcional real y una suite de 516 checks que debe preservarse, pero que **la Fase 2B no es un añadido cosmético**: requiere convertir el `Dispatcher`, el motor y el puente Qt en un sistema compartido, seguro y RT-safe, y dotar al proyecto de un modelo de grafos modular. Los problemas P0 detectados (falta de autoridad compartida, reentrancia/races, revisiones/publicación inconsistentes, permisos auto-declarados, fallos de tiempo real/ciclo de vida de plugins) están localizados con evidencia y tienen un camino de corrección por subfases con cambios aditivos y estructurales acotados. El siguiente paso es revisar y aprobar `PHASE_2B_IMPLEMENTATION_PLAN.md` y autorizar únicamente la Fase 2B.1.
