# PHASE_2A_REPORT — Visual Design & UX (dirección Modular A1 / A2 / A3)

- **Fecha:** 2026-12-17
- **Rama:** `feature/qt6-migration` (sobre Fase 2, commit `24a73b3`; **commit independiente de Fase 2A**).
- **Estado:** **Fase 2A ejecutada y entregada para revisión/aprobación del usuario.** No se inicia la Fase 3 hasta que el usuario apruebe explícitamente una dirección visual (**recomendación: A1 Modular Dark**) o una fusión concreta de elementos.
- **Alcance ejecutado:** diseño y prototipado real en Qt 6 + QML de la dirección **Propuesta A — Modular** con tres variantes (**A1 Modular Dark**, **A2 Modular Creative**, **A3 Modular Minimal**) compartiendo arquitectura; prototipos de Arrangement, Piano Roll, Channel Rack, Mixer, Device Rack, AI Producer (+ Automatización y paneles contextuales); workspaces persistentes; UX de AI Producer; sistema de diseño v3; capturas en 1280×720 / 1920×1080 / 2560×1440 y DPI 100/125/150/200 %; documentación y tests Qt.
- **Límites de alcance respetados:** **no se implementaron vistas definitivas de producto**; **no se modificó el núcleo** (`src/core`, `src/audio`, `src/plugins`, `src/ai`, `src/json`, `src/main.cpp`, `third_party`, CLI/API/MCP/SDK); **no se modificó el puente C++/QML de Fase 2** (`src/ui/bridge`, `src/ui/app`, `src/ui/models`, `src/ui/main.cpp`, `src/ui/qml/**`); **no se tocó la GUI Win32** (`daw-gui`); no se implementó daemon compartido (Fase 2B), ni proveedores LLM, ni Resource Intelligence, ni evolución genre-agnostic completa, ni renombrado de DAWAI; no se simularon audio, MCP/LLM, render ni cambios en proyectos.
- **Cambio menor en test existente:** se corrigió un defecto de uso tras liberación (*use-after-free*) en `tests/qt/tst_bridge.cpp::cleanShutdownWithQueuedBurst` (comprobaba `workerThread->isRunning()` después de destruir el `DispatcherClient`; en Release pasaba por casualidad, en Debug colgaba hasta el watchdog de QTest). No cambia código de producto; ver §4.3.

---

## 1. Resumen ejecutivo

1. **Prototipo real aislado `dawai-design-preview`:** target CMake de desarrollo (no instalado ni desplegado) + librería estática `dawai_preview_ui` con módulo QML propio `Dawai.DesignPreview`, controlador C++ `PreviewController` y 48 archivos QML. Reutiliza Inter, Lucide (`SvgIcon`) y `registerStudioFonts` del módulo `Dawai.Studio`; añade 42 iconos Lucide nuevos (90 en total). Se ejecuta con `--variant/--view/--workspace/--bottom/--right/--size/--scale/--screenshot/--fixture/--delay` o de forma interactiva (restaura última variante/workspace/layout).
2. **Tres variantes visuales dentro de la dirección Modular:** A1 (oscuro neutro de alta densidad y contraste, acento naranja), A2 (ciruela cálido, color de pista más presente, radios ligeramente mayores), A3 (gris frío minimalista, paneles sin borde, clips planos, colores de pista apagados). Misma arquitectura, componentes y distribución; solo cambian tokens/flags en `PTheme.qml`.
3. **Prototipos obligatorios completos y navegables:** Arrangement, Piano Roll, Channel Rack, Mixer, Device Rack y AI Producer, además de Automatización, navegador (categorías/plugins no escaneados/búsqueda/filtros/favoritos/preescucha), editor de clips, cadena de dispositivos, instrumentos, efectos, mixer compacto e inspector pista/clip. Datos DEMO etiquetados + notas reales del fixture `tests/fixtures/phase2_demo.daw.json` (6 pistas MIDI, 6 clips, 109 notas, 128 BPM) + 2 pistas de audio DEMO explícitamente marcadas.
4. **Workspaces y layout:** Production, Composition, Sound Design, Mixing, AI Production, Mastering y Custom; paneles redimensionables, ocultables, maximizables y restaurables; guardado/restablecimiento por workspace en `QSettings` aislado; barra de desarrollo solo de prototipo (F2); evaluación de docking y decisión (divisores propios + presets, sin dependencias nuevas).
5. **AI Producer como centro de control (no chatbot):** consola de tres columnas con objetivo, plan, operaciones, cambios propuestos, agentes/conexiones (orquestador local de ejemplo, tutor local por reglas —no LLM—, MCP/API no conectados, proveedor LLM ninguno opcional), recursos, permisos, aprobaciones, evaluación, actividad, trabajos, historial y errores; modos conceptuales Manual/Copilot/Autopilot; panel derecho resumen; UX futura Fase 2B documentada. Sin conexión MCP/LLM simulada; estados de aprobación/cancelación locales y probados.
6. **Sistema de diseño v3 y revisión crítica:** tokens con contraste medido, suelo de 9 px tras auditar textos de 8 px, `text3` ajustado a ≥ 4,5:1 sobre `bg2`, un solo acento funcional, 8 colores de pista fijos por variante, componentes reutilizables `P*` y reglas de composición. Se corrigieron durante la revisión desbordes en paneles estrechos, vacíos en pantallas grandes (Arrangement/Channel Rack/Device Rack/AI/navegador), el waveform de osciladores del sintetizador, el monitor/macros de Device Rack, el escalado responsivo de AI Producer y la ayuda modal con teclado.
7. **Evidencia visual real:** **73 capturas** generadas desde el ejecutable Release con `scripts/capture_phase2a.py` (54 vistas = 3 variantes × 6 vistas × 3 resoluciones; 6 de DPI 100/125/150/200 % + extras; 13 de estados/workspaces/paneles), manifiesto con SHA-256 en `docs/qt6-migration/phase2a/captures/manifest.json` (≈14,2 MB, 0 fallos).
8. **Validación técnica:** build **Release** y **Debug** completos de Qt; CTest **Release 8/8** y **Debug 8/8**; nuevos tests `tst_design_preview_controller` (8 passed) y `tst_design_preview_ui` (16 passed: variantes, workspaces, todos los editores/paneles, interacciones AI Producer, persistencia/reset, ayuda F1/Esc, 3 resoluciones); **516/516 checks del núcleo en 37 suites** sobre `qt-release` y `core-release`; **core-only sin Qt** compilado (`daw.exe`, `daw-gui.exe`, `daw_tests.exe`, sin targets Qt); CI no ejecutada en GitHub Actions desde este entorno.
9. **Recomendación:** aprobar **A1 · Modular Dark** como dirección visual base (con posibles matices selectivos de A3/A2), o elegir A2/A3/fusión. La decisión y la aprobación explícita corresponden al usuario; este informe se detiene aquí sin iniciar Fase 2B/3.

---

## 2. Entregables y ubicación

| Entregable | Archivo(s) | Contenido |
|---|---|---|
| Informe de fase | `docs/qt6-migration/PHASE_2A_REPORT.md` | Este documento: alcance, arquitectura, validación, capturas, límites, recomendación |
| Tres propuestas visuales | `docs/qt6-migration/VISUAL_DESIGN_PROPOSALS.md` | A1/A2/A3, racional, paletas, tipografía, formas, referencias, identidad provisional, alternativas descartadas, recomendación |
| Sistema de diseño vivo | `DESIGN_SYSTEM.md` (v3) | Tokens A1/A2/A3, contrastes medidos, tipografía, espaciado/radios, iconografía, inventario de componentes, estados, composición, accesibilidad, validación |
| Flujos y estados | `docs/qt6-migration/UX_WORKFLOWS.md` | Shell, flujos por vista/panel, menús, diálogos, toasts, estados vacío/error/cola, teclado/foco/accesibilidad, validación UX |
| Workspaces y arquitectura de layout | `docs/qt6-migration/WORKSPACE_ARCHITECTURE.md` | Layout, splitters, workspaces/defaults, persistencia QSettings, modos de paneles, resolución/DPI, evaluación de docking, límites |
| UX del AI Producer | `docs/qt6-migration/AI_PRODUCER_UX.md` | Centro de control (no chatbot), secciones, modos conceptuales, flujos, honestidad DEMO, Fase 2B futuro, pruebas |
| Guía didáctica | `docs/qt6-migration/LEARNING_GUIDE_PHASE_2A.md` | QML, componentes, tokens, layouts, C++/fixture, QSettings, Canvas/Scene Graph, AI Producer, decisiones, 7 ejercicios y glosario |
| Plan actualizado | `docs/qt6-migration/MIGRATION_PLAN.md` | Estado, Fase 2A ejecutada con resultados, Fase 3 pendiente de aprobación, próximo paso, §12 IA futura |
| Prototipo real | `src/design_preview/**`, `CMakeLists.txt` | `PreviewController.hpp/.cpp`, `main.cpp`, 48 QML en `src/design_preview/qml/`, módulo `Dawai.DesignPreview`, target `dawai-design-preview` |
| Recursos de iconos | `src/ui/assets/icons/lucide/*.svg` (42 nuevos) | Iconos Lucide adicionales (total 90) usados por los componentes P* |
| Pruebas Qt | `tests/qt/tst_design_preview_controller.cpp`, `tests/qt/tst_design_preview_ui.cpp` | Controlador fixture/DEMO/persistencia + UI real (variantes, workspaces, editores/paneles, interacciones, ayuda, resoluciones) |
| Script de capturas | `scripts/capture_phase2a.py` | Generación reproducible de las 73 capturas + manifiesto |
| Capturas y evidencias | `docs/qt6-migration/phase2a/` | `README.md`, `captures/` (54 + `manifest.json`), `dpi/` (6), `states/` (13), `logs/` |

---

## 3. Qué se implementó (arquitectura y alcance real)

### 3.1 Entorno aislado de prototipado

- **`src/design_preview/PreviewController.hpp/.cpp`:** controlador C++ `QObject` que carga el fixture real (ruta por defecto compilada `tests/fixtures/phase2_demo.daw.json`, o `--fixture`), parsea `project.tracks → midiClips → notes` en solo lectura y construye:
  - `tracks` (8 pistas: 6 MIDI del fixture con sus notas reales + 2 pistas de audio DEMO `Textura aérea` e `Impactos FX`, `isDemoSupplement=true`), con clips por pista (45 clips en total; 6 fuentes MIDI del fixture + audio DEMO);
  - `pianoRoll` (clip `Lead` de la pista Melodía: 16 notas, pitches 72–81, 7680 ticks, `fromFixture=true`);
  - `rackRows` (8 filas: Kick/Snare/Hi-Hat derivados de notas del fixture, Percusión, Bajo, Armonía, Lead, Voz guía; 32 pasos de semicorchea por fila, `activeSteps`);
  - `mixerChannels` (11 tiras: 8 pistas + Bus Rítmico + Bus Reverb + Master; inserts, envíos, pan, volumen, niveles dBFS/pico-hold DEMO; el fixture no trae mezcla/inserts, se etiqueta como demo);
  - `markers`/`regions` (Intro, Desarrollo, Clímax, Outro, 4 compases cada uno) y `automationPoints` (8 puntos DEMO de Master · Volumen);
  - `stats` (projectName «Demo Fase 2», tempo 128 BPM, 4/4, 48 kHz, 960 PPQ, 6 pistas/6 clips/109 notas del fixture, 2 pistas audio DEMO).
  - `loadValue`/`saveValue` (`Q_INVOKABLE`) sobre `QSettings(IniFormat, UserScope, "DAWAI", "DAWAI Design Preview")` con prefijo `DesignPreview/`.
  - Fallback con notas generadas si el fixture no existe (el prototipo sigue operativo; `fixtureLoaded=false`).
- **`src/design_preview/main.cpp`:** registra Inter (`registerStudioFonts`), crea `PreviewController` y lo expone como contexto QML `preview`; carga `Dawai.DesignPreview/Main`; conecta warnings QML a stderr; opciones CLI (`--variant`, `--view`, `--workspace`, `--bottom`, `--right`, `--size`, `--scale` antes de `QGuiApplication`, `--fixture`, `--screenshot`, `--delay`, `--help`, `--version`). Con argumentos construye `cliConfig` (aplica defaults + overrides sin layouts guardados) para capturas reproducibles; sin argumentos `Main.qml` restaura preferencias guardadas. `--screenshot` usa `QQuickWindow::grabWindow()` y sale con código 0/1.
- **`src/design_preview/qml/Main.qml`:** shell completo con barra dev (26 px, F2), `PTopBar`, área de contenido con navegador izquierdo, centro (pestañas + editor + panel inferior contextual), panel derecho, barra de estado, toast, ayuda modal, atajos (`F1`, `F2`, `Ctrl+Alt+S`, `Ctrl+Alt+R`, `Escape`), gestión de workspaces/dirty/persistencia, `cliConfig`, selección/mute/solo compartidos, reproducción visual del transporte sin audio y tooltips/microcopy honestos.
- **48 archivos QML** en `src/design_preview/qml/`: shell/tema (`PTheme`, `Main`, `PTopBar`, `PBadge`, `PButton`, `PIconButton`, `PToggle`, `PSelect`, `PSegmented`, `PSearchField`, `PSlider`, `PFader`, `PKnob`, `PParamKnob`, `PMeter`, `PProgress`, `PEmptyState`, `PContextMenu`, `PToast`, `PNotePattern`, `PWaveform`) + vistas (`ArrangementView`, `PianoRollView`, `ChannelRackView`, `MixerView`, `DeviceRackView`, `AutomationView`, `AiProducerView` + faceplates `DeviceFaceSynth/Drums/EQ/Dynamics/Time`) + paneles (`PBrowserPanel`, `PianoRollPanel`, `DeviceChainPanel`, `InstrumentsPanel`, `EffectsPanel`, `MixerMiniPanel`, `ClipEditorPanel`, `AutomationMiniPanel`, `RightPanel`, `InspectorPanel`, `AiSummaryPanel`, `ActivityPanel`, `JobsPanel`, `HistoryPanel`, `MasteringPanel`). `PSplitView.qml` y `PTextField.qml` se retiraron por no usarse.
- **CMake (`CMakeLists.txt`):** dentro de `if(DAWAI_QT_UI_ENABLED)`, librería estática `dawai_preview_ui` + `qt_add_qml_module(... URI Dawai.DesignPreview ...)` + ejecutable de consola `dawai-design-preview` (enlaza `dawai_preview_ui/plugin`, `dawai_studio_ui/plugin`, Qt Core/Gui/Qml/Quick/QuickControls2/Svg) + tests `tst_design_preview_controller` y `tst_design_preview_ui` registrados en CTest con `QT_QPA_PLATFORM=offscreen`. **No se añadió `install()`** (no se despliega). El bloque core-only no cambia.
- **Iconos:** 42 SVG Lucide adicionales descargados al mismo directorio (`menu`, `grip-vertical`, `power`, `lock`, `shield`, `clock`, `eye`, `zap`, `activity`, `panel-bottom`, `star`, `cpu`, `wifi`, `wifi-off`, `plug`, `unplug`, `list`, `chevron-up`, `arrow-up`, `arrow-down`, `external-link`, `link`, `refresh-cw`, `circle-x`, `circle-play`, `circle-pause`, `square-check`, `shield-check`, `key-round`, `send`, `terminal`, `workflow`, `brain`, `wand-sparkles`, `badge-check`, `clipboard-list`, `timer`, `gauge`, `maximize`, `minimize`, `panel-right-close`, `panel-left-close`); el GLOB ya existente de CMake los empaqueta en `Dawai.Studio`.

### 3.2 Vistas y funcionalidad de prototipo (resumen)

- **Arrangement:** regla 1–16 con ticks, franja de marcadores/regiones, 8 pistas con cabeceras (nombre, instrumento, M/S, color), clips MIDI con `PNotePattern` (notas reales del fixture) y audio con `PWaveform` DEMO, selección, playhead arrastrable en regla, herramientas (seleccionar/dividir/duplicar/eliminar), toggle Regiones, menú contextual de clip (abrir Piano Roll/editor de clips, renombrar/duplicar/dividir/eliminar DEMO), doble clic abre Piano Roll (MIDI) o panel Clip (audio); alturas de fila fluidas.
- **Piano Roll:** teclado con etiquetas C4/C5/C6, rejilla de 2 compases (clip Lead real), selección de notas con tirador y resaltado en teclado, herramientas seleccionar/dibujar/borrar (dibujar/borrar local, duplicar por menú), snap sincronizado con top bar, zoom 100/125/150 % con `Flickable` horizontal, carril de velocidades, info `MIDI Melodía › Lead · 2 compases · N notas`; panel inferior Piano Roll compacto en Canvas.
- **Channel Rack:** 8 filas derivadas del fixture con 32 pasos (grupos de 4), toggles de paso locales, M/S compartidos, knobs Vol/Pan, Swing, botones Reproducir/Pausar (recorrido visual de pasos con marco de foco, sin audio) y Limpiar (estado local), añadir canal DEMO, doble clic abre Device Rack; panel inferior Instrumentos 4×2 con mini-tiras de 32 pasos.
- **Mixer:** 11 tiras con cabecera/nombre, inserts (3 slots), envíos (2 slots), pan, M/S, pozo de fader con `PFader` + `PMeter` (escala dB en Master y tiras ≥106 px), lectura dB; toggles Inserts/Envíos; selección sincronizada con inspector; doble clic abre Device Rack de pista o aviso en bus/master; anchos fluidos y scroll horizontal si no cabe; panel inferior Mixer compacto (medidor, lectura, slider, M/S).
- **Device Rack:** cadena por pista con tarjetas, línea de señal con etiquetas Entrada/Salida, añadir dispositivo (EQ/Compresor/Delay/Reverb/Limitador), mover/bypass/eliminar, preset local, faceplates interactivos (Synth con osciladores+mezcla+filtro+ADSR; Drums/Sampler con pads; EQ/EQ maestro con curva de 4 bandas; Dinámica compresor/multibanda/limitador con curva; Delay/Reverb con visualización), persistencia local de parámetros en memoria; en pantallas altas panel **Monitor de señal + Macros de interpretación** (espectro determinista reactivo a 4 macros y al dispositivo); modo Master en workspace Mastering (EQ maestro → Compresor multibanda → Limitador); paneles inferiores Dispositivos (tiles centrados) y Efectos (lista con bypass local).
- **Automatización:** 3 líneas (Master · Volumen con puntos DEMO del controller, Melodía · Volumen, Bajo · Corte de filtro), curvas rellenas, puntos seleccionables, doble clic añade punto local, botón/menú elimina, menú contextual, valor interpolado en playhead, rango y nº de puntos, playhead desde regla; panel inferior Automatización compacto.
- **AI Producer:** ver §3.3 y `AI_PRODUCER_UX.md`.
- **Navegador:** 9 categorías con contadores dinámicos, búsqueda en vivo, filtros Todo/Favoritos/Recientes, lista con icono/subtítulo/estrella, favoritos funcionales, preescucha DEMO con waveform o texto honesto para elementos sin audio, Plugins VST3/CLAP como «sin escanear» (no se simula escaneo), estado vacío sin resultados, métricas responsivas, cierre/ocultación.
- **Inspector:** pista (identidad, mezcla con sliders volumen/pan locales y M/S compartidos, instrumento/cadena con botón Abrir Device Rack, enrutamiento, clip seleccionado con Inspeccionar clip) y clip (identidad, inicio/duración/origen, contenido con preview, acciones Abrir en Piano Roll/Duplicar DEMO); estado vacío.
- **Paneles derecho:** AI Producer resumen, Actividad de agentes (filtros Todo/Tutor/Agentes/Trabajos; log de ejemplo con sistema/tutor/agente/job/error), Trabajos (en curso cancelable → cancelado local, en cola, completado, error de ejemplo con `PERMISSION_DENIED` y Reintentar DEMO), Historial (limpiar → estado vacío → restaurar), Masterización (objetivo de sonoridad `-14 LUFS streaming`, `-16 LUFS podcast`, `-23 LUFS broadcast`, `Personalizado`; métricas LUFS/True Peak/LRA de ejemplo; cadena Master; botones Abrir cadena Master en Device Rack / Analizar / Renderizar DEMO).
- **Todos los controles que no tienen efecto real lo indican** con microcopy/avisos `DEMO`/«sin efecto real»/«sin audio real»/estado deshabilitado con motivo.

### 3.3 AI Producer (resumen; detalle en `AI_PRODUCER_UX.md`)

- **Modos conceptuales** `Manual | Copilot | Autopilot` (por defecto Copilot) con descripción y toast «conceptual, sin ejecución real»; no existe autonomía ni ejecución en ningún modo.
- **Conexiones honestas:** Orquestador local (prototipo) «Solo ejemplo»; Tutor local «Reglas · no LLM»; Agentes MCP externos «No conectados»; Agentes API/CLI «No conectados»; Proveedor LLM «Ninguno (opcional)»; badge `SIN MCP REAL` y `SIN EJECUCIÓN REAL`; selector de proveedor con opciones no disponibles que no cambian el valor y muestran aviso.
- **Secciones:** Objetivo (TextEdit local + chips Solo cambios locales / Aprobar antes de aplicar / Undo), Plan propuesto (4 pasos con estados Listo/Propuesto/Aprobación/Pendiente y pie «sin ejecutar»), Operaciones (4 filas con detalle y estado), Cambios propuestos (2 tarjetas diff antes→después que reflejan la decisión), Agentes y conexiones (nota sobre tutor por reglas y daemon local Fase 2B), Recursos (conteos reales del fixture + instrumentos/efectos/plugins no escaneados/biblioteca no indexada/Resource Intelligence fuera de 2A), Permisos (política DEMO + nota PermissionPolicy futura), Aprobaciones (Aprobar/Rechazar/Restablecer estado local con avisos, badges Aprobada/Rechazada), Evaluación (3 métricas ilustrativas + nota `music.evaluate` futuro), Actividad (log de ejemplo + Deshacer último deshabilitado con motivo + Cancelar lote local), Trabajos (render en curso 62 % cancelable → cancelado local, en cola, completado; sin archivos reales), Historial (4 entradas de ejemplo + pie), Errores/avisos (`SIN ERRORES ACTIVOS` + aviso de prototipo; errores reales mostrarán código y origen).
- **Responsive:** la consola usa un `Item` escalado con `uiScale = max(1.0, min(1.8, min(width/1060, height/620)))`; `Flickable` con scroll horizontal/vertical si el área lógica baja de 1000×560. Workspace AI Production oculta los paneles laterales por defecto (consola a pantalla completa del centro); el panel derecho de actividad puede mostrarse desde la top bar.
- **Panel derecho resumen (`AiSummaryPanel`)**: modo, conexiones, objetivo, plan, aprobaciones con botones, actividad reciente con enlace a Actividad, trabajo en curso, botones Abrir consola / Cancelar lote DEMO.
- **Pruebas de interacción:** `tst_design_preview_ui::aiProducerInteractions` pulsa Aprobar (estado `approved`), Restablecer (vuelve a vacío) y marca cancelación local; el resto de modos/paneles se renderizan sin warnings QML en `allEditorsBottomAndRightPanelsRender`.

### 3.4 Workspaces y persistencia (resumen; detalle en `WORKSPACE_ARCHITECTURE.md`)

- Layout con anchors + divisores propios (sin `QtQuick.Layouts` en shell/vistas, debido a un fallo observado de layouts anidados en Qt 6.12.1 y para control pixel-perfect). Tamaños con límites y defaults proporcionales al tamaño de ventana.
- 7 workspaces: Production (Arrangement + Clip + Inspector pista), Composition (Piano Roll + Instrumentos + Inspector clip), Sound Design (Device Rack + Piano Roll compacto + Inspector pista), Mixing (Mixer + paneles laterales ocultos + Inspector pista), AI Production (consola AI + paneles ocultos por defecto), Mastering (Device Rack Master + Automatización + panel Mastering), Custom (libre, guardable en `workspace.custom`).
- Persistencia en `QSettings` aislado: `workspace.<id>` (JSON con visibilidades, anchos, alto inferior, `centerEditor`, `bottomMode`, `rightMode`), `lastWorkspace`, `lastVariant`. Guardar/restablecer desde barra dev, menú principal, atajos `Ctrl+Alt+S`/`Ctrl+Alt+R`. Punto naranja de cambios sin guardar. Ocultar/mostrar, redimensionar, maximizar/restaurar paneles inferior y derecho.
- Modo CLI reproducible (`cliConfig`) que ignora layouts guardados; bootstrap interactivo que restaura última variante/workspace/layout. Pruebas automáticas de los 7 workspaces, persistencia entre sesión y reset.

---

## 4. Validación técnica (evidencia real)

> Todos los resultados siguientes se obtuvieron en este entorno Windows 11 + MSVC 2022 (19.44) + CMake 4.4.4 + Qt 6.12.1 (`C:\Qt\6.12.1\msvc2022_64`). Los logs están en `docs/qt6-migration/phase2a/logs/`. No se inventa ningún resultado; lo no ejecutado se indica en §7.

### 4.1 Compilaciones

| Build | Preset / comando | Resultado |
|---|---|---|
| **Qt Release** (todos los targets) | `cmake --preset windows-qt-release` + `cmake --build --preset qt-release --parallel 8` | **OK** — incluye `daw`, `daw-gui`, `dawlib`, `daw_tests`, `dawai_studio_ui/plugin`, `dawai-studio`, `dawai_preview_ui/plugin`, `dawai-design-preview`, tests de Fase 2 y nuevos |
| **Qt Debug** (todos los targets) | `cmake --preset windows-qt-debug` + `cmake --build --preset qt-debug --parallel 8` | **OK** — todos los targets Qt compilados en Debug (incluido `dawai-design-preview` y tests) |
| **Core-only Release** (sin Qt) | `cmake --preset windows-core-release` + `cmake --build --preset core-release --parallel 8` | **OK** — `daw.exe`, `daw-gui.exe` (GUI Win32 conservada) y `daw_tests.exe`; `dawai-studio.exe` y `dawai-design-preview.exe` no existen en `build/core-release`; sin targets Qt |
| **Preview Release / tests** | `cmake --build --preset qt-release --target dawai-design-preview tst_design_preview_controller tst_design_preview_ui --parallel 8` | **OK** |

### 4.2 Tests Qt / CTest

| Test | Release | Debug | Notas |
|---|---|---|---|
| `daw_tests` (suite núcleo 516 checks) | **Passed** (22,92 s) | **Passed** (320,58 s) | También ejecutada con `run_tests.py` (ver §4.4) |
| `tst_studio_smoke` (Fase 2) | **Passed** (0,11 s) | **Passed** (0,56 s) | 6 assertions; sin cambios en Fase 2A |
| `tst_qml_shell` (Fase 2) | **Passed** (0,19 s) | **Passed** (0,77 s) | 13 assertions; QuickTest |
| `tst_bridge` (Fase 2) | **Passed** (0,82 s) | **Passed** (1,15 s tras corrección) | 13 passed; ver §4.3 (ejecución directa tras la corrección: 13 passed, 1,08 s) |
| `tst_models` (Fase 2) | **Passed** (1,11 s) | **Passed** (1,14 s) | 9 assertions |
| `dawai_studio_smoke` (Fase 2) | **Passed** (0,10 s) | **Passed** (0,50 s) | `dawai-studio --smoke-test` |
| `tst_design_preview_controller` (nuevo) | **Passed** (0,05 s) | **Passed** (0,17 s) | 8 passed (init + 6 tests + cleanup): fixture real, piano roll, rack, mixer/timeline, fallback, QSettings round-trip |
| `tst_design_preview_ui` (nuevo) | **Passed** (6,91 s) | **Passed** (64,79 s) | 16 passed (`init` + 14 tests + `cleanup`): carga/arrangement, variantes y diferencia visual, 7 workspaces, todos los editores + 7 paneles inferiores + 7 modos derechos + maximizar/ocultar, interacciones AI Producer, persistencia/reset entre sesiones, ayuda F1/Esc, 3 resoluciones (1280×720/1920×1080/2560×1440) |
| **CTest total** | **8/8 (100 %)** en 32,24 s | **8/8 (100 %)** en 389,67 s | Ver `logs/ctest-release.txt`, `logs/ctest-debug.txt` |

- **Logs individuales:** `logs/tst_design_preview_controller.txt` (8 passed, 23 ms) y `logs/tst_design_preview_ui.txt` (16 passed, 8,37 s; se omitieron del log las líneas `QWARN` repetitivas de Context2D/fuentes de Inter en entorno offscreen — mismas advertencias conocidas de Fase 2, sin impacto en el resultado; todos los `PASS`/`Totals` están presentes).
- **Warnings QML:** los tests capturan `QQmlApplicationEngine::warnings` y fallan si aparece cualquier warning QML; todas las vistas/estados recorridos terminan con lista vacía. Los avisos `QFontDatabase: Cannot find font directory .../lib/fonts` y `Context2D: ... Inter` aparecen solo en el entorno de test offscreen sin fuentes del sistema (Inter del módulo sí se registra y renderiza; en las capturas reales del ejecutable las etiquetas Canvas se dibujan correctamente, p. ej. C4/C5/C6, dB y compases).

### 4.3 Incidencia encontrada y corregida en `tst_bridge` (Debug)

- **Síntoma:** en la primera ejecución completa de CTest **Debug**, `tst_bridge` fallaba en `cleanShutdownWithQueuedBurst` (watchdog de QTest a los 300 s, exit `0xc0000409`). Release pasaba.
- **Diagnóstico (temporalmente instrumentado y revertido):** el trabajador se apagaba y unía correctamente (~80 ms); el bloqueo ocurría en la comprobación final del test **después de destruir `DispatcherClient`**: `workerThread` era un puntero a `client.m_thread` (miembro del cliente) y `QVERIFY(!workerThread->isRunning())` se ejecutaba fuera del ámbito del cliente, sobre un objeto ya destruido (comportamiento indefinido; Release «pasaba» por casualidad).
- **Corrección:** se movió `QVERIFY(!workerThread->isRunning())` dentro del ámbito, antes de destruir `client` (comprobación redundante con la ya existente y válida en ese punto). **No se modificó código de producto** (`src/ui/bridge/**` quedó intacto; la instrumentación temporal se revirtió con `git checkout`).
- **Verificación:** `tst_bridge` Debug → 13 passed, 0 failed, 1,08 s; CTest Debug completo → 8/8.

### 4.4 Núcleo (suite 516 checks) y core-only

- **`qt-release` (binario fresco):** `python scripts/run_tests.py --exe build\qt-release\Release\daw_tests.exe --level full --jobs 4 --report docs\qt6-migration\phase2a\logs\core-tests-qt-release.json` → **516 ok, 0 fallos, 37/37 suites** (`RESULTADO: 516 ok, 0 fallos | wall=19.1s`). Log `logs/core-tests-qt-release.txt`.
- **`core-release` (sin Qt, binario fresco):** mismo comando con `build\core-release\Release\daw_tests.exe` → **516 ok, 0 fallos, 37/37 suites** (`wall=19.9s`). Log `logs/core-tests-core-release.txt`.
- **Core-only sin Qt:** `build/core-release/Release/` contiene `daw.exe`, `daw-gui.exe`, `daw_tests.exe`; no contiene `dawai-studio.exe` ni `dawai-design-preview.exe`; `CMakeCache.txt` sin `Qt6_DIR`. La GUI Win32 sigue compilando.
- **Sin regresiones en MCP/API/CLI/SDK:** rutas no modificadas; las suites correspondientes (`mcp`, `mcp-acceptance`, `validation`, `acceptance`, etc.) están incluidas en los 516 checks verdes en ambos binarios.

### 4.5 Capturas reales (conteo y verificación)

- **Generador:** `python scripts/capture_phase2a.py --delay 700` → salida 0; manifiesto `docs/qt6-migration/phase2a/captures/manifest.json`: **73 capturas, 0 fallos** (`view` 54, `dpi` 6, `state` 13), todas con `stderr_empty=true`, tamaño de imagen verificado contra el metadato y SHA-256; **14,22 MB** totales. Log `logs/capture-phase2a.txt`.
- **Vistas:** `captures/<A1|A2|A3>/<arrangement|pianoRoll|rack|mixer|devices|ai>/<1280x720|1920x1080|2560x1440>.png` → 54 capturas.
- **DPI:** `dpi/arrangement-A1/scale-{100,125,150,200}.png` (1280×720, 1600×900, 1920×1080, 2560×1440 físicos), `dpi/devices-A1/scale-150.png` (1920×1080), `dpi/ai-A1/scale-200.png` (2560×1440) → 6 capturas; misma ventana lógica 1280×720, Qt escala fuentes/iconos/controles sin recortes.
- **Estados:** 13 capturas en `states/` (workspace Mastering en A1/A2/A3, paneles derechos Trabajos/Historial/Actividad/Masterización/AI resumen, paneles inferiores Efectos/Mixer/Dispositivos/Automatización, AI con actividad derecha).
- **Revisión visual crítica:** se inspeccionaron las capturas por variante/vista/resolución; correcciones aplicadas antes de la captura final: textos de 8 px eliminados (suelo 9 px), `text3` aclarado para ≥4,5:1, nombres de clips de audio DEMO acortados («Textura aérea», «Impactos FX») e instrumento «Audio (DEMO)», envíos del Mixer sin truncar (`Reverb −12 dB`), nombres de tira en A3 a 12 px, composición de `JobsPanel`/`MasteringPanel`/`HistoryPanel`/`ActivityPanel` sin solapes, tiles de `DeviceChainPanel` centrados, mezcla de osciladores en `DeviceFaceSynth`, monitor de señal + macros y faceplates adaptativos en `DeviceRackView` a pantallas altas, Cadena centrada con línea de señal, `AiProducerView` con escala responsiva y workspace AI con paneles laterales ocultos, Arrangement/Channel Rack llenando el alto, navegador con alturas proporcionales y corrección de la ayuda modal (Escape).
- **Capturas omitidas/limitaciones:** no se capturaron todos los estados interactivos (menús abiertos, hover, toasts, estados de aprobación aprobado/rechazado, historial vacío, jobs cancelado) como PNG dedicados; están implementados, documentados y/o cubiertos por pruebas (p. ej. aprobación AI y persistencia/reset en `tst_design_preview_ui`). El diálogo de ayuda se verificó con la prueba F1/Escape. No hay comparación golden automática con umbral (revisión visual + manifiesto).

---

## 5. Decisiones y alternativas descartadas

- **Dirección visual:** Propuesta A — Modular con tres variantes dentro de una sola app (descartadas tres apps separadas, tema claro/cinematic no validado, tarjetas web, botones grandes, multitud de acentos).
- **Prototipo aislado:** target `dawai-design-preview` + módulo `Dawai.DesignPreview` (no producto, no desplegado); no se usó el `DispatcherClient`/motor real para evitar riesgo y porque el objetivo es diseño/UX.
- **Datos:** fixture real en solo lectura + datos DEMO etiquetados; fallback si falta el fixture. Sin simular audio/MCP/LLM/render/plugins escaneados/Resource Intelligence.
- **Layout:** anchors + divisores propios + workspaces persistentes; se evaluó y descartó `QtQuick.Layouts`/`SplitView` para el shell (fallo observado de layouts anidados en Qt 6.12.1 y necesidad de maximizar/ocultar) y librerías de docking (KDDockWidgets/ADS/Widgets) por dependencias/licencias/complejidad; se reevaluará si el producto necesita undocking/multiventana.
- **AI Producer:** consola de control (no chat), modos conceptuales, distinción explícita tutor por reglas vs LLM, proveedor opcional, MCP/API no conectados; escala responsiva 1.0–1.8 en lugar de columnas gigantes con texto diminuto.
- **Textura/resolución:** el prototipo crece de forma responsiva (filas, tiras, faceplates, navegador, monitor/macros, escala AI) en vez de dejar grandes vacíos; en 1280×720 mantiene densidad compacta.
- **Recomendación de dirección:** A1 Modular Dark (ver `VISUAL_DESIGN_PROPOSALS.md §8`), con posibles matices de A3/A2; decisión final del usuario.

---

## 6. Archivos nuevos / modificados

### 6.1 Nuevos

- **Prototipo C++/QML:** `src/design_preview/PreviewController.hpp`, `src/design_preview/PreviewController.cpp`, `src/design_preview/main.cpp`, `src/design_preview/qml/*.qml` (48 archivos), `scripts/capture_phase2a.py`.
- **Iconos:** 42 SVG Lucide nuevos en `src/ui/assets/icons/lucide/` (total 90).
- **Tests:** `tests/qt/tst_design_preview_controller.cpp`, `tests/qt/tst_design_preview_ui.cpp`.
- **Documentación:** `docs/qt6-migration/PHASE_2A_REPORT.md`, `VISUAL_DESIGN_PROPOSALS.md`, `UX_WORKFLOWS.md`, `WORKSPACE_ARCHITECTURE.md`, `AI_PRODUCER_UX.md`, `LEARNING_GUIDE_PHASE_2A.md`.
- **Capturas/evidencias:** `docs/qt6-migration/phase2a/README.md`, `captures/**` (54 PNG + `manifest.json`), `dpi/**` (6 PNG), `states/**` (13 PNG), `logs/**`.

### 6.2 Modificados

- `CMakeLists.txt`: bloque de Fase 2A dentro de `if(DAWAI_QT_UI_ENABLED)` (`dawai_preview_ui` + módulo `Dawai.DesignPreview` + `dawai-design-preview` + `tst_design_preview_controller` + `tst_design_preview_ui` + CTest); sin cambios en core-only ni en targets de producto.
- `DESIGN_SYSTEM.md`: actualizado a v3 (Fase 2A, dirección Modular A1/A2/A3, tokens/contrastes/componentes/estados/validación). El v2 Win32 queda como histórico.
- `docs/qt6-migration/MIGRATION_PLAN.md`: estado con Fase 2A ejecutada, resultados, Fase 3 pendiente de aprobación, próximo paso y §12 actualizado.
- `tests/qt/tst_bridge.cpp`: corregido uso de `workerThread` tras destruir `DispatcherClient` en `cleanShutdownWithQueuedBurst` (ver §4.3). Sin cambios en `src/ui/bridge/**`.

**Sin cambios:** `src/core/**`, `src/audio/**`, `src/plugins/**`, `src/ai/**`, `src/json/**`, `src/main.cpp`, `src/gui_main.cpp`, `src/gui_studio_main.cpp`, `src/ui/bridge/**`, `src/ui/app/**`, `src/ui/models/**`, `src/ui/items/**`, `src/ui/main.cpp`, `src/ui/qml/**` (Fase 2), `tests/tests.cpp` y demás tests existentes, `tests/fixtures/*`, `third_party/**`, `sdk/**`, `examples/**`, `CMakePresets.json`, `scripts/build.ps1`, `.github/workflows/ci.yml`.

---

## 7. Limitaciones, riesgos y pruebas no ejecutadas

1. **Sin vistas definitivas ni lógica de producto:** el prototipo aislado no implementa edición real, audio, historial del Dispatcher, persistencia en proyecto, ni permisos reales; todo será Fase 3+ y requiere la aprobación visual.
2. **Sin daemon compartido (Fase 2B), LLM, Resource Intelligence ni renombrado:** el AI Producer muestra estados honestos de no conexión/ninguno opcional y tutor por reglas; la UX objetivo está documentada en `AI_PRODUCER_UX.md` §8. Cualquier cambio de núcleo requiere plan técnico y aprobación separada.
3. **Prototipo y `WorkspaceState`:** la persistencia usa una aplicación `QSettings` aislada («DAWAI Design Preview»); la migración a `WorkspaceState` de producto y la confirmación al cambiar de workspace con cambios sin guardar quedan para Fase 3. `Custom` no tiene «Guardar como…» con nombre (se guarda con `Guardar workspace actual` tras seleccionar Custom). El estado maximizado no se persiste.
4. **Docking:** no hay drag&drop de pestañas entre zonas ni undocking a ventanas flotantes; evaluación y camino futuro en `WORKSPACE_ARCHITECTURE.md §8`.
5. **Accesibilidad:** auditoría completa con Narrador/AccScope/Inspect, orden de tabulación exhaustivo, zoom de texto del sistema y revisión de objetivos compactos (toggles 18–20 px) quedan para Fase 8; el prototipo tiene `Accessible` básico, foco visible, teclado en controles, tooltips y contraste medido. No se probó con lector de pantalla real.
6. **Rendimiento:** no se midió frame time/CPU/memoria en scroll/zoom/drag ni con fixtures de estrés; los Canvas/delegados del prototipo no son la implementación definitiva (Scene Graph para elementos masivos en Fase 4+).
7. **Pruebas no ejecutadas / limitaciones de entorno:**
   - **GitHub Actions CI no se ejecutó** desde este entorno (solo local; se validaron los mismos comandos y los jobs de CI no cambiaron).
   - **Golden image comparison** con umbral automático no implementada (capturas reales revisadas visualmente + manifiesto con SHA-256).
   - **Estados interactivos no capturados todos como PNG** (ver §4.5); pruebas automáticas cubren algunos.
   - **Aviso de fuentes Qt en tests offscreen:** `QFontDatabase: Cannot find font directory .../lib/fonts` y `Context2D: ... Inter` en el entorno de test sin fuentes del sistema (Inter del módulo se registra y las capturas reales muestran etiquetas Canvas correctas); no afecta a resultados.
   - **Capturas en plataforma `offscreen`:** render real de Qt Quick con DPR=1; no se capturó con la ventana en el escritorio físico (se verificó que `grabWindow()` funciona también en plataforma Windows en pruebas iniciales, pero la evidencia final usa offscreen para tamaños exactos y reproducibilidad).
8. **Riesgos de diseño a decidir por el usuario:** A1 es la recomendación por contraste/legibilidad/neutralidad; A2 introduce más color (puede cansar en sesiones largas); A3 reduce contraste de superficies/estilos y algunos nombres largos se eliden antes a 1280 px. La fusión de elementos debe concretarse antes de Fase 3.

---

## 8. Recomendación y decisión solicitada

- **Recomendación:** aprobar **A1 · Modular Dark** como base visual de DAWAI Studio, con la posibilidad de incorporar de A3 la reducción de bordes en paneles secundarios y de A2 el tinte de cabecera por pista como opción de preferencia. Racional completo en `VISUAL_DESIGN_PROPOSALS.md §3/§8`.
- **Alternativas:** **A2 · Modular Creative** (identidad cálida, color de pista más visible) o **A3 · Modular Minimal** (máxima calma visual).
- **Decisión del usuario:** aprobar A1, A2, A3 o una fusión concreta. **No se inicia la Fase 3 ni la Fase 2B hasta esa aprobación explícita.** Los prototipos de Fase 2A no se envían en el producto final; los tokens aprobados se promocionarán al `Theme` de producto y el layout a `WorkspaceState` en Fase 3.
