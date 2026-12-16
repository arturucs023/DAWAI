# PHASE 0 — Auditoría del repositorio y plan de migración (Qt 6 + QML)

- **Fecha:** 2026-12-16
- **Commit auditado:** `0791cb1` (`main`, árbol limpio)
- **Alcance de esta fase:** **solo auditoría y plan**. No se ha modificado código, CMake, tests ni la GUI. El único entregable son este informe y `MIGRATION_PLAN.md`.
- **Método:** inspección del código y documentación + verificación reproducible (configure/build CMake limpio en directorio temporal, suite de tests, `daw.exe info`) + revisión de licencias en fuentes oficiales (doc.qt.io / download.qt.io, Inter, Lucide) + medición de contraste WCAG de los tokens actuales.

---

## 1. Resumen ejecutivo

1. **El núcleo está sano y es reutilizable tal cual.** `dawlib` (C++20, sin dependencias de UI) compila limpio con MSVC 19.44 en ~48 s desde cero y la suite existente pasa **516 ok / 0 fallos (37 suites)**. Expone **164 comandos únicos** en un único `Dispatcher` con permisos, confirmación, undo/redo, dry-run, lotes atómicos, bitácora y trabajos en hilo aparte (`jobs.*`). No hace falta tocar WASAPI, VST3, CLAP, MIDI, DSP, PDC, MCP, API ni SDK.
2. **Hay dos GUIs Win32 y la activa es “DAWAI Studio”.** `src/gui_studio_main.cpp` (≈1.900 líneas, GDI owner-drawn, 1 lienzo, 9 vistas, build `daw-gui.exe`). La “GUI clásica” (`src/gui_main.cpp`, ≈5.260 líneas) ya **no se compila** y sirve como referencia funcional: usa **72 comandos** frente a **38** de Studio, con **41 comandos** que Studio no ofrece (grabación, undo/redo, pasos de Learn, tutor, sends, PDC, editor de plugins, edición de clips, cuantizar/swing, favoritos…).
3. **La GUI actual no cumple varios requisitos del encargo:** sin Qt/QML, sin Inter ni Lucide, **sin DPI awareness**, sin accesibilidad (UIA), API ANSI (`*A`) con textos UTF-8 (riesgo real de mojibake en mensajes con acentos), layout fijo en píxeles, sin paneles redimensionables, sin menús ni atajos completos.
4. **Reglas de arquitectura que la GUI actual ya viola y la nueva debe corregir:**
   - Play/Stop/Espacio, cambio de dispositivo y seek llaman **directamente a `WasapiEngine`** en vez de pasar por `dispatcher` (`transport.play/stop`).
   - El `CallContext` de la GUI concede **todos los permisos y `confirm=true` siempre**, incluidas operaciones destructivas.
   - Ninguna GUI llama a `Dispatcher::allowDir()` tras un diálogo de archivo: `project.load/save`, `library.add`, `render.*` **solo funcionan dentro del directorio de trabajo** (por eso las validaciones usan rutas relativas bajo el repo).
   - `refreshAll()` reejecuta lecturas de todos los tracks/clips (`track.list` + `clip.list` por pista + `midi.get_clip`/`clip.waveform` hasta 120 clips) tras cada edición, y `Dispatcher::execute()` hace snapshot completo del proyecto **en cada comando, incluidos los de lectura**. Con 13 pistas va sobrado; con 40+ pistas o clips densos no escala.
   - Detalles concretos: `DB::end()` hace `BitBlt` fijo de 1920×1200 (recorta en 4K); la automatización mapea todos los targets al rango −60..24 dB (incorrecto para pan/master/fxParam/send); el Rack deduce el pitch por el nombre de la pista; AI Producer escribe en `build/ai_master.wav` (ruta hardcodeada); FAV del Browser es placeholder; el tema claro no está validado; `library-db.json` y `learn-progress.json` se escriben junto al `.exe` (fallo silencioso si se instala en `Program Files`).
5. **Huecos de modelo del núcleo que la UI no debe simular:** no existen entidades de *escenas* (Session view), *patrones* (Channel Rack), *loop/cycle*, *metrónomo*, edición de compás ni *mover clip entre pistas/reordenar pistas*. El plan los trata con UI honesta (omitir o deshabilitar con motivo) o, si se aprueba, con comandos aditivos del dispatcher más adelante, nunca con controles decorativos.
6. **Entorno:** Windows 11 Pro (26300), Ryzen 7 7840HS, 31 GB RAM, RTX 4060 Laptop, 1920×1080, MSVC 2022 17.14.45 (ruta no estándar), CMake 4.4.4 (solo en carpeta temporal, no en PATH), Python 3.12.10, **Qt no instalado**, `aqtinstall` no instalado.
7. **Licencias:** Qt **6.12 LTS (6.12.1, nov-2026, soporte estándar hasta 30-09-2031)** es la versión objetivo; dual **comercial / LGPLv3 (o GPLv2/GPLv3 según módulo)**. Módulos esenciales + `QuickControls2`, `QuickLayouts`, `QuickDialogs2`, `Svg`, `Test`, `QuickTest` son LGPL/comercial. **Hay módulos solo GPL/comercial que deben evitarse** (Qt Graphs, Quick 3D, Quick Timeline, Virtual Keyboard, Qml Compiler, etc.). Inter es **OFL 1.1** y Lucide **ISC (+MIT)**; ambos compatibles con distribución, exigiendo incluir licencias. La decisión LGPLv3-dinámico vs comercial debe tomarse antes de distribuir (no bloquea Fases 1–7).

---

## 2. Línea base verificada (evidencia)

| Comprobación | Resultado |
|---|---|
| `git status` | Limpio en `main` (`0791cb1`). 597 archivos versionados. 123 `.obj` sueltos en la raíz ignorados por `.gitignore` (ruido de compilación, no versionado). |
| Configure CMake limpio (dir temporal, `Visual Studio 17 2022`, x64) | OK en **2,7 s**; MSVC 19.44.35230.0, Windows SDK 10.0.26100. |
| Build Release limpio (`--parallel 8`) | **OK en 48,5 s**; genera `daw.exe`, `daw-gui.exe`, `daw_tests.exe`, `daw-test.clap`, `daw-test-vst.vst3`. Avisos: `C4477` ×2 en `gui_studio_main.cpp:1015` (`snprintf %d` con `int64_t`) y 8× `MSB8029` (por compilar en directorio temporal). |
| Suite completa (`build/daw_tests.exe`) | **516 ok, 0 fallos**, 37 suites. |
| Suite sobre binario recién compilado (subconjunto smoke: `json,validation,transport`) | **34 ok, 0 fallos**. |
| `daw.exe info` | Devuelve JSON válido con `info` y `capabilities`; sin dispositivo en ese proceso (`audioEngineAttached:false`), postura honesta. |
| CI (`.github/workflows/ci.yml`) | Windows runner, CMake Release, `scripts/run_tests.py` (FULL en push, selectivo en PR), smoke `daw.exe info`. **No instala Qt ni compila/prueba GUI.** |
| Validación visual histórica | Scripts ad-hoc en `build/` (ignorados) + capturas en `docs/redesign2/`, `docs/redesign3/`, `docs/phase6/`, `docs/phase7/`. Dependen de `build/validation/*.daw.json` generados fuera del repo. |

**Conclusión de línea base:** el proyecto compila y pasa tests; cualquier cambio de la migración debe preservar estos números y añadir sus propias pruebas.

---

## 3. Inventario del repositorio

### 3.1 Código y tamaño

| Área | Archivos clave | Tamaño / notas |
|---|---|---|
| Núcleo / dispatcher | `src/core/Project.{hpp,cpp}` (785 líneas cpp), `src/core/Commands.{hpp,cpp}` (**5.989 líneas cpp**, 207 hpp) | Modelo de proyecto v7, validación, serialización, 164 comandos, hooks de transporte, jobs, learn, library, extensiones. |
| Audio / DSP | `src/audio/*` (24 archivos) | `Wasapi`, `Render` (986), `Effects` (1.134), `NativeInstruments`, `TimeStretch`, `AudioFile`, `Pdc`, `Loudness`, `Mp3`, `Recording`, `Analysis`, `Wav`. |
| Plugins | `src/plugins/ClapHost.*` (366 cpp), `Vst3Host.*` (926 cpp), `WorkerProcess.hpp` | Hosts CLAP/VST3 + escaneo aislado en proceso `daw.exe` worker. |
| AI / MCP | `src/ai/McpServer.*` (173 cpp) | JSON-RPC stdio sobre el mismo dispatcher. |
| CLI | `src/main.cpp` (361) | `mcp`, `serve`, `render`, `info`, `script`, workers de escaneo. |
| **GUI activa** | `src/gui_studio_main.cpp` (~1.901) | Win32 GDI owner-drawn; 9 vistas; estado global estático; `enum`/statics + un `wndProc`. |
| **GUI clásica** | `src/gui_main.cpp` (~5.258) | Win32 con controles; **no incluida en CMakeLists ni en `scripts/build.ps1`**; referencia funcional. |
| Tests | `tests/tests.cpp` (3.235) + 2 fixtures plugins | Suite monolítica propia (37 suites, 516 checks); sin tests de UI. |
| SDK / ejemplos | `sdk/python/*`, `examples/*.py` | Cliente JSONL/MCP, extensiones. |
| Build | `CMakeLists.txt` (93 líneas) + `scripts/build.ps1` (195) | **Dos builds paralelos** (ver §3.2). |
| Docs | `README.md`, `ARCHITECTURE.md`, `DESIGN_SYSTEM.md` (v2), `UI_AUDIT.md`, `UI_REDESIGN_REPORT.md`, `UI_VISUAL_VALIDATION.md`, `AI_API_SPEC.md`, `docs/01..05`, `PHASE_*_REPORT.md` | Útiles pero **parcialmente desactualizadas** (ver §3.4). |

Total aproximado: **22.400 líneas** en `src/` + 3.235 en `tests/tests.cpp`.

### 3.2 Sistema de compilación (hallazgos)

- `CMakeLists.txt`: `cmake_minimum_required(3.20)`, `project(ai_native_daw CXX)`, C++20, **solo Windows**. Targets: `dawlib` (STATIC), `daw`, `daw-gui` (WIN32, `src/gui_studio_main.cpp`), `daw_test_vst3`, `daw_test_clap`, `daw_tests` + `add_test`. Sin `install()`, sin `CMakePresets.json`, sin manifiesto de aplicación (DPI/UTF-8), sin recursos, sin Qt, sin empaquetado/deploy.
- `scripts/build.ps1`: build artesanal paralelo a CMake (reutiliza `build/obj/*.obj`, invalida por fecha de cualquier cabecera, enlaza a mano). Compila `src/gui_studio_main.cpp` y `tests/tests.cpp`; **no compila `gui_main.cpp`**. Genera y ejecuta `build/build.cmd`. Es el build que produjo `build/daw-gui.exe` y `build/daw_tests.exe` auditados.
- **Riesgo:** dos definiciones de build que ya divergen (p. ej. CMake no lista `gui_main.cpp`, `build.ps1` no usa CMake). La migración debe unificar en CMake + presets y dejar `build.ps1` como wrapper (o deprecarlo).
- `scripts/run_tests.py` mapea cambios → suites. Reglas relevantes: `src/gui_main.cpp` → suelo smoke; **`src/gui_studio_main.cpp`, `src/ui/**`, `src/qt/**` no existen en el mapa** (un cambio en la GUI no dispararía nada específico); `CMakeLists.txt` y `scripts/build.ps1` fuerzan FULL. Habrá que añadir reglas para la UI Qt y sus tests.

### 3.3 Tests y validación

- `tests/tests.cpp`: harness propio (`--list`, suites con nivel smoke/integration/full). 37 suites, 516 checks. Cubren núcleo, audio, DSP, plugins con fixtures propios, MCP/API, jobs, extensiones, learning, library, project-publish, etc.
- **No hay ningún test de GUI** (ni Win32 ni, por supuesto, Qt). `run_tests.py` no tiene suite de UI.
- Validación visual histórica: scripts Python en `build/` (ignorados) que lanzan `daw.exe serve` para generar proyectos, lanzan `daw-gui.exe` y toman capturas con automatización de escritorio; las capturas finales viven en `docs/redesign*/`. No es reproducible desde un checkout limpio sin regenerar `build/validation/*.daw.json`.
- CI no ejecuta GUI ni capturas.

### 3.4 Documentación: fuente de verdad y deriva

- Vigentes y útiles: `DESIGN_SYSTEM.md` (v2, tokens y reglas), `UI_AUDIT.md`, `UI_VISUAL_VALIDATION.md`, `AI_API_SPEC.md` (contrato, aunque cifra «161 tools» y hoy hay **164** comandos únicos), `ARCHITECTURE.md` (principios).
- Desactualizada: `docs/05-roadmap-status.md` afirma que VST3 no carga, MP3 y Recording no existen y automatización solo cubre gain/pan; el código actual sí los implementa (fases posteriores). No usar `docs/05` como fuente de verdad; sí el código y los informes `PHASE_6/7`.

---

## 4. Núcleo C++ y contratos relevantes para la UI

### 4.1 Modelo de proyecto (`Project` v7)

Entidades reales disponibles para la UI: `Track` (`Audio|Midi|Bus`, `gainDb` −60..24, `pan` −1..1, `mute`, `solo`, `color`, `instrument` con preset/params/estado, `effects` internos y plugins, `sends` a buses, `midiClips` con notas con `probability`, `audioClips` con `sourcePath/offset/fades`), `Marker`, `AutomationLane` (targets `gainDb|pan|fxParam|masterGainDb|sendDb`, curvas `linear|smooth|step`), `Region`, `TrackGroup`, `tempoBpm`, `timeSig*`, `sampleRate`, `loopEndTick`, `pdcEnabled`, `masterGainDb`, `filePath`.
**No existen** entidades de escenas/patrones/loop activo/metrónomo/tempo map.

### 4.2 Dispatcher: inventario y semántica

- **164 comandos únicos** en `buildSpecs()` (`src/core/Commands.cpp:424-767`). Familias (nº aprox.): `midi` 21, `library` 17, `mixer` 10, `audio` 7, `clip` 8, `automation` 6, `effects` 6, `track` 6, `project` 5, `learn` 7, `plugin` 8, `instrument` 7, `recording` 5, `render` 4, `jobs` 4, `transport` 5, `transport`+`marker`/`region`/`group` 3/3/4, `analysis` 5, `history` 3, `events` 3, `activity` 2, `pdc` 2, `tutor` 2, `extensions` 5, `system` 3, `instruments`/`music`/`sound` 1 cada una.
- Cada comando tiene permiso (`read|edit|delete|export|file`), flags `destructive`/`mutating` y esquema estricto (campos desconocidos rechazados).
- `execute()`: valida permiso y confirmación (`confirm:true` para destructivos); **siempre** toma snapshot completo previo (`projectToJson`) y copia undo/redo aunque el comando sea de solo lectura; en fallo restaura; en éxito mutante hace `stateVersion++` y llama `afterMutation()` → hook `transport.publish(project)`.
- `system.batch`: atómico, un undo, un publish; útil para ediciones multi-nota / multi-paso desde la UI (evita N rebuilds del renderer).
- `simulate` (dry-run) y `history.undo/redo` (snapshots JSON, tope 100) disponibles.
- **No es thread-safe**: `project_`, historial, `subscriptions_`, `allowedDirs_`, etc. son miembros sin mutex. Solo `appendLog/logSince` y los `jobs_` tienen mutex. Debe ejecutarse siempre desde **un único hilo de control**.
- `jobs.start` (`render.wav|render.mp3|analysis.wav`): copia el proyecto, lanza `std::thread`, reporta `progress` y `cancel`; no muta el proyecto. Es la vía correcta para operaciones largas desde la UI. **`render.master`, `render.offline`, `render.stems`, `library.scan`, `plugin.scan`, `project.load` (recarga plugins), `sound.analyze_samples`, etc. son síncronos y pueden bloquear**.
- `events.subscribe/poll/unsubscribe` y `activity.list/summary`: bitácora/eventos consultables; la GUI no necesita polling si el puente conoce cada comando que ejecuta.
- **Rutas permitidas:** el `Dispatcher` arranca con `allowDir(".")` (directorio de trabajo). Los comandos con rutas (`project.save/load`, `library.add/index`, `audio.create_clip`, `plugin.scan`, `render.*`, `jobs.start`, `instrument.*` con sampler, etc.) exigen que la ruta esté bajo un directorio permitido (`pathAllowed`). `allowDir` es público.

### 4.3 Hooks de transporte (`TransportHooks`) y motor

- Hooks existentes: `publish`, `play`, `stop`, `isPlaying`, `positionTicks`, `seekTicks`, `deviceName`, `sampleRate`, `outputDevices`, `setMonitorRing`, `openEditor`, `closeEditor`, `capturePluginState`, `previewPlay/Stop/IsPlaying`.
- `WasapiEngine`: hilo RT propio (MMCSS “Pro Audio”), snapshots inmutables (`published_`), renderer reconstruido **completo** en `publish()` (carga WAVs/plugins en el hilo llamante); `mutex_` se toma brevemente en cada vuelta del hilo de audio; `outputPeak()` y `positionSamples()` son atómicos; `trackPeaksSnapshot()` copia los picos por pista bajo mutex; `openEditorFor`/`closeEditorFor`/`capturePluginStateFor` operan sobre el renderer publicado.
- Hooks que **Studio no instala**: `openEditor`, `closeEditor`, `capturePluginState`, `outputDevices`, `setMonitorRing`; `previewPlay/Stop/IsPlaying` sí. El motor de preview es una segunda instancia de `WasapiEngine` que reproduce un WAV de un solo clip.
- **Riesgo preexistente a no agravar:** `publish()` llama `published_->closeAllEditors()` bajo lock mientras el hilo de audio puede seguir usando su `shared_ptr` local al renderer anterior fuera del lock; además `publish()` y las llamadas de edición/seek no están serializadas con el dispatcher. El puente debe serializar todo en el hilo de control y no añadir concurrencia nueva sobre el motor.
- `main.cpp` usa los mismos hooks en CLI (`attachAudio`); la GUI los replica con código casi idéntico (`attachHooks` en Studio). El puente Qt debe centralizar esta instalación en un único lugar.

### 4.4 Persistencia de estado de UI/servicios

- `learn-progress.json` y `library-db.json` se escriben por defecto **junto al ejecutable** (`currentExeDir()`), con override por variables de entorno `DAWAI_LEARN_PROGRESS` y `DAWAI_LIBRARY_DB`. `saveLearnProgress/saveLibraryDb` ignoran el error de escritura. En una instalación en `Program Files` (o con el `.exe` protegido) se pierde el progreso **silenciosamente**. El arranque Qt debería fijar esas variables a `QStandardPaths::AppDataLocation` antes de crear el `Dispatcher`.

---

## 5. Auditoría de la interfaz Win32 actual

### 5.1 Studio vs. GUI clásica

| | Studio (`gui_studio_main.cpp`) | Clásica (`gui_main.cpp`) |
|---|---|---|
| Estado | Activa (`daw-gui.exe` en CMake y `build.ps1`) | No compilada en CMake/`build.ps1`; solo referencia histórica |
| Tamaño | ≈1.901 líneas, un `wndProc`, estado global estático | ≈5.258 líneas, controles Win32 |
| Vistas | Session, Arrangement, Piano Roll, Mixer, Rack, Automation, Library, AI Producer, Learn; overlay Ajustes; sidebar Browser; status; toasts | Pestañas equivalentes con controles |
| Comandos usados | **38** distintos | **72** distintos |
| Solo en clásica | — | **41**: `automation.delete_point/update_point`, `clip.duplicate/move/resize`, `effects.add_plugin`, `history.undo/redo`, `instrument.set_clap/synth/vst3`, `learn.check/pause/reset/skip/state`, `library.index/load_sample/set_favorite`, `marker.create/delete`, `midi.duplicate_notes/quantize/swing_notes`, `mixer.create_send/delete_send/list_sends/set_master_gain/set_pan`, `pdc.get`, `plugin.open_editor/scan`, `recording.start/status/stop`, `render.offline`, `transport.get/play/stop`, `tutor.apply/ask` |
| Unión ambos | 79 comandos | 85 comandos del catálogo no usados por ninguna GUI |

### 5.2 Matriz por módulo del encargo

| # | Módulo | Estado real en Studio | Faltantes / problemas | Comandos reales ya disponibles |
|---|---|---|---|---|
| 1 | **Transporte** | Top bar con Play/Stop, Rec (solo muestra mensaje «usa la API»), TEST SALIDA, Render, Save, Load, tema, Ajustes, tempo ±; display OUT real; estado con BAR/beat/BPM/OUT; atajos Espacio, 1-9, T, Supr | Play/Stop **saltan el dispatcher**; sin grabación real; sin undo/redo; sin loop/metrónomo (no existen en core); sin edición de compás; sin diálogo de render con progreso/cancelación; sin master fader | `transport.*`, `recording.*`, `history.*`, `project.*`, `render.offline/mp3/master/stems`, `jobs.*`, `mixer.set_master_gain`, `recording.list_devices` |
| 2 | **Arrangement** | Regla de compases, pistas, clips con mini-notas/waveform (48 buckets, máx. 120 clips), marcadores, playhead clicable, zoom rueda, selección y borrado de clip | Sin arrastrar/mover, resize, split, duplicar, multiselección, fades, crear clip de audio desde UI, zoom visible, regions/groups; wave/notas cacheadas con presupuesto fijo y recargadas en cada refresh | `clip.move/resize/split/duplicate/delete/set_fades/waveform`, `marker.*`, `region.*`, `group.*`, `audio.create_clip`, `midi.create_clip` |
| 3 | **Piano Roll** | Teclado C2–C5, rejilla 1/16, notas (brillo por velocity), herramienta Dibujar/Borrar, lane de velocity (arrastre), scroll, zoom vertical Ctrl+rueda, playhead | Sin arrastrar/redimensionar notas, multiselección, copiar/pegar, cuantizar, swing, transponer, escalar velocity, humanizar, probabilidad, resaltado de escala, snap configurable; pitches limitados 36..71; sin preview auditivo | `midi.add_note/update_note/delete_note/duplicate_notes/quantize/swing_notes/transpose/scale_velocity/humanize/groove_humanize/clear_clip`, `midi.detect_key/chords` |
| 4 | **Mixer** | Strips con fader/pan/M-S, medidor real por pista, MASTER solo medidor, panel FX (añadir/eliminar/bypass **solo** eq/compressor/reverb) | Sin master fader, sin parámetros de efectos, sin plugins VST3/CLAP, sin editor de plugins, sin sends/buses, sin PDC visible, sin instrumento editable; el layout fijo recorta con muchas pistas | `mixer.*` (incl. `set_master_gain`, sends), `effects.list/add/remove/update/response/add_plugin`, `instrument.get_params/set_params/set_param/presets`, `plugin.*`, `pdc.*` |
| 5 | **Channel Rack** | Rejilla de 16 pasos por pista MIDI; clic añade/borra nota (startTick = paso×240, pitch deducido por nombre de pista: Kick→36, Snare→38, resto 60); crea clip si falta | Sin selector de clip/patrón (no hay patrón en core), pitch por heurística de nombre (frágil), sin velocity por paso, sin selección de instrumento por fila, sin preview; el botón derecho «borrar fila» del rótulo no existe en código | `midi.add_note/update_note/delete_note`, `midi.create_clip`, `system.batch`, `instruments.list`, `instrument.set_native/set_clap/set_vst3/set_synth` |
| 6 | **Library / Browser** | Sidebar con categorías INST/DRUMS/FX/SAMPLES/FAV, búsqueda por texto en `label`; doble clic inserta, clic/Enter preview; vista Library registra carpeta y lista bibliotecas/colecciones | FAV **no implementado** (placeholder); filtros DRUMS/FX por heurística de texto; sin búsqueda por tags/colecciones/favoritos/duración/formato; sin escaneo incremental, quitar biblioteca, editar tags/BPM/tonalidad; sin plugin.scan/lista de plugins; sin drag&drop; preview solo para samples | `library.*` (17), `audio.preview*`, `instruments.list`, `instrument.set_native`, `plugin.scan/list` |
| 7 | **Automatizaciones** | Lista de lanes; crear lane máster o gain de pista seleccionada; clic en lienzo añade punto | **Mapeo de valor fijo −60..24 para todos los targets** (incorrecto en pan/master/fxParam/send); sin editar/borrar puntos, sin curvas, sin elegir parámetro de efecto/send, sin puntos arrastrables | `automation.*` (6), `effects.list` |
| 8 | **AI Producer** | 4 botones (Evaluar, Dembow, Groove, Master) y log de texto; campo de «nota» sin acción | No usa `tutor.ask/apply` (la clásica sí); acciones fijas sin parámetros; **`render.master` escribe en `build/ai_master.wav`** (ruta relativa hardcodeada, falla fuera del repo); sin `jobs.*`/progreso; no hay chat real | `tutor.ask/apply`, `music.evaluate`, `midi.generate_*`, `sound.analyze_samples`, `render.master`, `jobs.*`, `activity.*` |
| 9 | **Learning** | Lista de 6 lecciones, clic inicia (`learn.start`) | Sin `learn.state/check/skip/pause/reset`, sin paso actual ni postcondición, sin progreso, sin tutor; regresión respecto a la clásica | `learn.*` (7), `tutor.ask` |
| 10 | **Ajustes de audio** | Overlay con lista de dispositivos de salida (máx. 6) y toggle de tema; clic reinicia el motor directamente | Sin dispositivos de entrada, sin formato real (sr/canales), sin PDC, sin persistencia (tema y dispositivo se pierden), sin TEST SALIDA dentro de ajustes, no cierra con Esc, sin scroll; el motor compartido WASAPI no soporta selección de buffer/ASR (no debe simularse) | `recording.list_devices`, `pdc.get/set_enabled`, `system.info`, `transport.get`, hooks `outputDevices`, `deviceName`, `sampleRate` |

**Transversal:** no hay undo/redo visible, ni menú principal, ni diálogo de confirmación para destructivos (el `ctx` lleva `confirm=true`), ni estados de carga, ni historial de errores/toasts (los errores desaparecen al siguiente repintado y se truncan a 90 caracteres), ni tooltips, ni foco de teclado navegable, ni escalado DPI, ni accesibilidad.

### 5.3 Hallazgos técnicos de la GUI actual (para no repetirlos)

| ID | Hallazgo | Evidencia | Severidad |
|---|---|---|---|
| F-01 | Play/Stop/Espacio y cambio de dispositivo llaman a `WasapiEngine` directamente; se saltan `transport.play/stop` y su bitácora/permisos | `gui_studio_main.cpp:1325-1331,1790-1794,1306-1315` | P0 |
| F-02 | Todas las acciones usan `CallContext` con permisos `read,edit,delete,export,file` y `confirm=true` permanentes | `gui_studio_main.cpp:128-134` | P0 |
| F-03 | No se llama `allowDir()` tras los diálogos de archivo/carpeta → `PERMISSION_DENIED` fuera del cwd | grep `allowDir` en ambos GUIs: 0 resultados; `Commands.cpp:1273,1252` | P0 |
| F-04 | `refreshAll()` y `refreshClipContent()` hacen lecturas O(pistas+clips) y hasta 120 `midi.get_clip`/`clip.waveform`; cada comando del dispatcher copia el proyecto completo para snapshot | `gui_studio_main.cpp:165-323`; `Commands.cpp:1057-1070` | P0 (rendimiento) |
| F-05 | ANSI Win32 (`CreateWindowExA`, `TextOutA`, `DrawTextA`, `CreateFontA`) con literales UTF-8 del núcleo → mojibake probable en acentos (p. ej. errores «Información», «operación») | `gui_studio_main.cpp:361-372,1853-1861` | P1 |
| F-06 | Sin DPI awareness (sin manifiesto); píxeles y fuentes fijos; a 125/150 % Windows virtualiza y/o empequeñece | `CMakeLists.txt`; `WinMain` | P1 |
| F-07 | `DB::end()` copia siempre 1920×1200 px; en >1920×1200 recorta el área pintada | `gui_studio_main.cpp:340` | P1 |
| F-08 | Layout rígido por constantes (`kTopH=62`, `kSideW=238`, `kTrackRowH=62`, `sw=116`); sin paneles redimensionables; recortes con muchas pistas/ancho reducido | `gui_studio_main.cpp:75-76,757-759,1540-1541` | P1 |
| F-09 | Automatización con rango fijo −60..24 y tick = píxel×64 para todos los targets | `gui_studio_main.cpp:1671-1677,907-910` | P1 (funcional) |
| F-10 | Rack: pitch por nombre de pista (Kick/Snare) y solo primer clip; sin velocity | `gui_studio_main.cpp:1611-1640` | P1 |
| F-11 | AI Producer: ruta de salida `build/ai_master.wav` hardcodeada; sin tutor ni progreso | `gui_studio_main.cpp:1754-1756` | P1 |
| F-12 | `snprintf` con `%d` para `int64_t` (C4477 ×2); texto de estado puede corromperse/truncarse | aviso MSVC en `gui_studio_main.cpp:1015` | P2 |
| F-13 | `library.add` exige permiso `file` y ruta permitida; el diálogo de carpeta no lo concede → fallo fuera del cwd | `gui_studio_main.cpp:1688-1699` | P1 |
| F-14 | Progreso Learning y biblioteca se guardan junto al `.exe` y los errores de escritura se ignoran | `Commands.cpp:845-868,870-901` | P1 (despliegue) |
| F-15 | Sin tests de UI ni validación visual reproducible en CI | `tests/`, `.github/workflows/ci.yml`, `scripts/run_tests.py` | P1 |
| F-16 | Documentación con cifras/estados obsoletos (p. ej. 161 tools vs 164; `docs/05` niega VST3/MP3/Recording) | `AI_API_SPEC.md:143`, `docs/05-roadmap-status.md` | P2 |

---

## 6. Sistema de diseño actual y accesibilidad

`DESIGN_SYSTEM.md` v2 define paleta oscura (`bg0 #18191E`, `bg1 #1E2026`, `panel #23242C`, `panel2 #2B2D37`, `line #3A3D4A`, `grid #2E3140`, `text #E9EBF1`, `dim #9196A5`, `accent #FF8F2B`, `sel #FFB246`, `green #58CD82`, `blue #52A2F0`, `red #F05656`, 8 colores de pista), tipografía Segoe UI/Consolas, rejilla de 4 px, radios 4/6/8, un solo acento naranja, estados normal/hover/pressed/active/disabled/loading/error/success, componentes y animaciones (fundido 120 ms, toast 150 ms, medidor ataque instantáneo/caída 12 dB/s/peak-hold 800 ms).

**Contraste medido (WCAG 2.x, tema oscuro):**

| Par | Ratio | Evaluación |
|---|---|---|
| `text` / `bg0` | 14,72:1 | AAA |
| `text` / `panel` | 12,95:1 | AAA |
| `dim` / `panel` | 5,23:1 | AA texto normal |
| `dim` / `panel2` | 4,64:1 | AA justo |
| `accent` / `bg0` | 7,70:1 | AAA |
| `accent` / `panel` | 6,78:1 | AA/AAA |
| `bg0` sobre `accent` (botón primario) | 7,70:1 | AAA |
| `green` / `panel` | 7,70:1 | AAA |
| `red` / `panel` | 4,54:1 | AA justo (en `panel2` baja de 4,5) |
| `blue` / `panel` | 5,72:1 | AA |
| `sel` / `panel` | 8,61:1 | AAA |
| `line` / `panel` (borde no textual) | **1,43:1** | **Insuficiente** para límites de controles/foco (WCAG 1.4.11 pide ≥3:1) |

**Brechas frente al encargo:** tipografía Inter (no incluida), iconos Lucide (hoy glifos GDI de 12 px dibujados a mano), sin tokens de foco/overlay/selección de texto, sin tema claro validado, sin escalado DPI, sin accesibilidad (roles/nombres/orden de foco/teclado), textos truncados a caracteres en vez de a ancho medido, `line` demasiado tenue para bordes funcionales, estados `disabled` solo por color, sin “reduced motion”. El sistema v2 sirve como base de identidad, pero la implementación QML debe definir tokens de foco y bordes accesibles y validarlos con una herramienta de contraste en CI.

---

## 7. Rendimiento: diagnóstico y restricciones para QML

- **Bucle actual:** `SetTimer(80 ms)` → `InvalidateRect(NULL)` → repintado completo de la ventana en bitmap compatible + `BitBlt`. A 12,5 Hz funciona con 13 pistas (validado en `UI_VISUAL_VALIDATION.md`), pero no hay invalidación por regiones ni culling.
- **Datos:** `drawArrangement` recorre todos los clips por pista (`O(pistas × clips)`); `drawPiano` dibuja todas las notas; `trackPeaksSnapshot()` copia el vector de picos bajo mutex; `outputPeak()` es atómico. No hay Scene Graph ni GPU.
- **Acoplamiento comando→renderer:** cada mutación publica un `BlockRenderer` nuevo (recarga WAVs e instancia plugins). Arrastrar un fader con un comando por evento de ratón multiplicaría reconstrucciones del renderer; Studio lo evita actualizando solo el campo local y refrescando al soltar (pero luego dispara `refreshAll` completo).
- **Implicaciones para la migración (detalladas en el plan):** hilo de control dedicado para el `Dispatcher`; modelo de refresco incremental por dominio;Scene Graph (`QQuickItem` + `QSGGeometryNode`) para timeline, piano roll, automatización, waveforms y medidores; virtualización con `ListView`/`TableView` y modelos `QAbstractItemModel`; caché LRU de waveforms/resúmenes de notas; previews transitorias en presentación y un único commit al soltar; `system.batch` para ediciones múltiples; `jobs.*` para render/análisis; muestreo de medidores a 30 Hz; presupuesto objetivo: 60 fps en scroll/zoom con 50 pistas / 300 clips / 20.000 notas en el equipo de desarrollo (Ryzen 7 7840HS + RTX 4060), sin bloquear el hilo GUI con comandos.

---

## 8. Entorno de desarrollo y cadena de herramientas

| Elemento | Estado verificado |
|---|---|
| SO | Windows 11 Pro 26300, x64 |
| CPU / RAM | AMD Ryzen 7 7840HS (8C/16T) · 31,3 GB |
| GPU / pantalla | NVIDIA RTX 4060 Laptop + AMD Radeon 780M · 1920×1080 |
| Audio | Realtek HD Audio, NVIDIA HD Audio, AMD Audio, NVIDIA Virtual Audio (WASAPI compartido) |
| MSVC | 19.44.35230 (VS 2022 17.14.45 Build Tools) en ruta no estándar `C:\Users\artur\Documents\projects\roblox\rbx-executor\tools\vs` (vswhere la devuelve) |
| CMake | 4.4.4 en `C:\Users\artur\AppData\Local\Temp\opencode\cmake-4.4.4-windows-x86_64\bin` (**no está en PATH**; `build-cmake/CMakeCache.txt` apunta ahí) |
| Python | 3.12.10; `pip` disponible; **`aqtinstall` no instalado** |
| Qt | **No instalado** (ni `C:\Qt`, ni MSYS2, ni vcpkg) |
| Git | Repo limpio; `.gitignore` ignora `build/`, `build-cmake/`, `*.obj`, `*.log`, etc. |

**Consecuencia:** la Fase 1 requiere instalar Qt 6.12.1 MSVC 2022 x64 (Online Installer oficial con cuenta Qt, o `aqtinstall` desde espejos oficiales con verificación de integridad) con los módulos elegidos, poner CMake ≥3.25 en PATH (Qt recomienda 3.25; el proyecto declara 3.20) y actualizar CI para instalarlo.

---

## 9. Licencias y dependencias (revisión previa a seleccionar)

### 9.1 Qt 6 (versión objetivo 6.12 LTS — 6.12.1)

- **Versión:** Qt 6.12.1 está en `download.qt.io/official_releases/qt/6.12/6.12.1/` (índice del 23-11-2026); la documentación vigente es Qt 6.12; soporte estándar hasta **2031-09-30** según `qt-releases`. Soporta Windows 11 x64 con MSVC 2022 (y MSVC 2026); Windows 10 1809+ (6.12 será la última con soporte de Windows 10).
- **Modelo de licencia:** dual **comercial** u **open source LGPLv3** (los módulos indican LGPLv3 o GPLv2/GPLv3; la página de licencias de Qt cita LGPLv3/GPLv3). Con LGPLv3 se puede mantener cerrado el código de la aplicación si se cumple: enlace dinámico (DLLs oficiales de Qt, sin Qt estático), entrega del texto LGPLv3 y avisos de copyright, posibilidad real de que el usuario sustituya/relinkee las DLLs de Qt (no tivoización), disponibilidad del código fuente de Qt de la versión exacta (o oferta escrita), y no imponer términos que restrinjan esos derechos. Los parches LTS posteriores al inicial son solo comerciales; para seguridad a largo plazo con open source habría que reevaluar o comprar licencia comercial.
- **Módulos LGPL/comercial que usaremos:** `Core`, `Gui`, `Qml`, `Quick`, `QuickControls2`, `QuickDialogs2` (Qt Quick Dialogs), `QuickLayouts`, `Svg`, `Test` (tests C++) y `QuickTest` (tests QML). También son LGPL/comercial (pero **no necesarios**): `Widgets`, `Concurrent`, `Network`, `Multimedia`, `QuickWidgets`, `OpenGL`.
- **Módulos solo GPLv3/comercial (PROHIBIDOS en build open source cerrado):** Qt Canvas Painter, CoAP, **Qt Graphs**, GRPC, HTTP Server, Lottie Animation, MQTT, Network Authorization, **Qt Qml Compiler** (la librería `QQmlSA`; las herramientas de build tienen excepción GPL de Qt), **Qt Quick 3D**, Quick 3D Physics, **Qt Quick Timeline**, **Qt Virtual Keyboard**, Wayland Compositor. Qt Charts y Qt Data Visualization están obsoletos y no son LGPL (GPL/comercial) → **no usar**; gráficas propias con Scene Graph.
- **Herramientas:** Qt Creator/Design Studio son GPL/comercial (usables como herramienta); las utilidades de build (moc, rcc, qmlcachegen, qmlsc, qmllint, windeployqt) tienen GPLv3 + Qt GPL Exception 1.0, que permite compilar aplicaciones no GPL.
- **Terceros dentro de Qt:** desde Qt 6.8 hay SBOM SPDX; al distribuir hay que incluir los avisos de terceros de los módulos enviados (p. ej. FreeType FTL/GPLv2, HarfBuzz MIT, libpng, zlib, PCRE2 BSD, Yoga MIT, Catch2 BSL-1.0 en Qt Test, etc.). Se incluirá una pantalla «Acerca de / Licencias» con los textos.
- **Recomendación provisional:** Qt 6.12.1 **LGPLv3 con enlace dinámico** para desarrollo y validación; si el producto final es comercial cerrado y se quiere evitar la carga LGPL o tener parches LTS asegurados, **licencia comercial**. Decisión a confirmar por el titular antes de distribuir (no bloquea Fases 1–7).

### 9.2 Activos de diseño y terceros existentes

| Activo | Licencia | Obligaciones / notas |
|---|---|---|
| **Inter** (tipografía) | SIL Open Font License 1.1 | Incluir `OFL.txt` y copyright; no vender la fuente por separado; si se modifica, no usar el nombre reservado (se enviará sin modificar). |
| **Lucide** (iconos SVG) | ISC; subconjunto derivado de Feather bajo MIT | Incluir `LICENSE` (ISC + MIT de Feather) y fijar versión; se vendoriza solo el subconjunto usado. |
| **VST3 SDK** (`third_party/vst3sdk`) | Steinberg VST3 License (dual GPLv3/propietaria) | Ya presente; la migración no lo altera. |
| **CLAP** (`third_party/clap`) | MIT | Ya presente con `LICENSE`; sin cambios. |
| Módulos Qt propuestos | LGPLv3/GPLv2/comercial | Ver §9.1. |

**Dependencias que NO se añaden:** Qt Multimedia (el audio es WASAPI propio; añade FFmpeg y peso/licencias), Qt Charts/Graphs/Quick 3D/Timeline/VirtualKeyboard/QmlCompiler/WebEngine/Network/SQL (no aportan y algunas son GPL-only), librerías de terceros para waveform/gráficos (Scene Graph propio).

---

## 10. Hallazgos priorizados

**P0 — bloquean la paridad y la arquitectura de la nueva UI**
- P0-1 Hilo de control único para `Dispatcher`/`WasapiEngine`; QML nunca toca el núcleo ni el hilo de audio (§4.2, §4.3).
- P0-2 Transporte, grabación y cambios de estado deben pasar por el dispatcher; eliminar llamadas directas a `WasapiEngine` desde la UI (F-01).
- P0-3 Contexto de permisos mínimo y confirmación explícita de acciones destructivas (F-02).
- P0-4 Gestión de rutas permitidas (`allowDir`) tras diálogos nativos y argumentos CLI (F-03, F-13).
- P0-5 Refresco incremental y caché; no repetir `refreshAll()` ni el snapshot por comando en el hilo GUI (F-04).
- P0-6 Completar los módulos ausentes en Studio con comandos reales: grabación, undo/redo, editor de plugins, parámetros de efectos/instrumentos, sends/buses, master fader, automatización completa, Learn completo, tutor/IA real, búsqueda/filtros reales de biblioteca (matriz §5.2).
- P0-7 Reglas de honestidad: nada de escenas/patrones/loop/metrónomo/ASIO/buffer si el núcleo no lo soporta; estados deshabilitados con motivo, no placeholders silenciosos.
- P0-8 Licencia Qt decidida antes de distribuir; build sin módulos GPL-only; activos Inter/Lucide con sus licencias.

**P1 — calidad profesional y rendimiento**
- P1-1 Scene Graph para timeline/piano roll/automatización/waveforms/medidores y virtualización de listas.
- P1-2 Sistema de diseño QML con tokens accesibles (bordes/foco ≥3:1), Inter, Lucide, estados completos, animaciones 120–150 ms, DPI y paneles redimensionables.
- P1-3 Caché de contenido de clips fuera del hilo GUI, invalidación por clip/estado.
- P1-4 Empaquetado de estado de UI/servicios en `AppDataLocation` (evitar escrituras junto al `.exe`, F-14).
- P1-5 Tests Qt (C++ y QML), capturas reproducibles en CI, fixture de proyecto versionado, rules de `run_tests.py`.
- P1-6 Corregir encoding (QString::fromUtf8), layout sin píxeles fijos, `BitBlt` 1920×1200 (desaparecen al sustituir la GUI).
- P1-7 Rendimiento de comandos largos: usar `jobs.*` donde exista; operaciones síncronas largas en el hilo de control con indicador honesto de ocupado (valorar comando aditivo/job para `render.master` más adelante).

**P2 — pulido**
- P2-1 Tema claro validado, reduced motion, personalización de atajos.
- P2-2 Corrección de documentación derivada (161 vs 164 tools, `docs/05`).
- P2-3 Retirada limpia de la GUI Win32 antigua tras el gate de paridad.

---

## 11. Decisiones abiertas (entradas para aprobar antes de Fase 1)

1. **Licencia Qt:** LGPLv3 con enlace dinámico (por defecto) vs. licencia comercial. Afecta a empaquetado, obligaciones legales y acceso a parches LTS.
2. **Versión Qt:** 6.12.1 LTS (recomendada) — confirmar que se instala con Online Installer (requiere cuenta Qt) o con `aqtinstall` (espejos oficiales, sin cuenta).
3. **Política de huecos del núcleo:** ¿la UI omite/deshabilita honestamente lo inexistente (escenas, patrones, loop, metrónomo, edición de compás, mover clip entre pistas) hasta que se aprueben extensiones aditivas del dispatcher? Recomendación: **sí** en Fases 1–6; evaluar extensiones aditivas (con tests) solo si se priorizan esas funciones.
4. **Rutas de datos de usuario:** fijar `DAWAI_LIBRARY_DB`/`DAWAI_LEARN_PROGRESS` a `%LOCALAPPDATA%`/`AppDataLocation` desde el arranque Qt (sin cambiar el núcleo). Confirmar.
5. **Nombre del ejecutable/target nuevo:** p. ej. `dawai-studio.exe` conviviendo con `daw-gui.exe` (legacy) hasta el gate de retirada.

Con estas decisiones, el siguiente paso es ejecutar la **Fase 1** descrita en `MIGRATION_PLAN.md` (integración Qt 6 + CMake, sin tocar el núcleo ni eliminar la GUI anterior).
