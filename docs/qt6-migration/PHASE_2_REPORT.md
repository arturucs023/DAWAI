# PHASE_2_REPORT — Puente C++/QML, modelos reactivos y sistema de diseño

- **Fecha:** 2026-12-16
- **Rama:** `feature/qt6-migration` (sobre el commit de Fase 1 `b0e109d`; **commit independiente de Fase 2**: el que incorpora este informe).
- **Alcance ejecutado:** Fase 2 del plan (`MIGRATION_PLAN.md`) + incorporación de las decisiones estratégicas aprobadas por el usuario (filosofía del producto, arquitectura compartida, género, recursos, identidad provisional, IA futura).
- **Límite de alcance respetado:** **no se implementaron vistas definitivas** de Arrangement, Piano Roll, Mixer, Channel Rack ni AI Producer; no se modificó el núcleo (`dawlib`, motores, hosts de plugins, MCP/API/CLI/SDK, tests existentes ni GUI Win32: `git diff` sobre esas rutas = 0 archivos); no se simuló funcionalidad inexistente; no se avanzó a Fase 2A.

---

## 1. Resumen ejecutivo

1. **Puente C++/QML operativo en producción de desarrollo:** QML solo habla con controladores/modelos; `DispatcherClient` envía comandos asíncronos con prioridad/coalescencia/cancelación de pendientes a un `ControlWorker` que posee el `Dispatcher` y `WasapiEngine` en un `QThread` de control; las respuestas y callbacks vuelven siempre al hilo GUI. Cero QML en hilos de audio/control.
2. **Modelos reactivos reales:** `TrackListModel`, `ClipListModel` (+ `ClipFilterModel`), `MidiNoteModel`, `ToastModel`; `ProjectController` aplica `project.get` para refrescos completos y **refresco incremental solo del clip seleccionado** (`midi.get_clip`) tras editar notas, ignorando respuestas obsoletas por generación/epoch.
3. **Sistema de diseño reutilizable:** `Theme` (tokens con contraste validado, Inter embebida OFL 1.1, Lucide 48 iconos ISC/MIT vía item Scene Graph `SvgIcon`), 16 componentes QML reutilizables con estados/foco/teclado/`Accessible` y galería **solo desarrollo** (`--dev-gallery`).
4. **Validación real:** **516/516 checks del núcleo en 37 suites** sobre binarios recién compilados (Qt Release y core-only Release), **41 aserciones Qt/QuickTest en verde** (`tst_studio_smoke` 6, `tst_qml_shell` 13, `tst_bridge` 13, `tst_models` 9) + `dawai_studio_smoke`, y **5/5 tests CTest** (2,54 s). Incluye pruebas de concurrencia asíncrona, coalescencia/cancelación, cierre limpio con 500 solicitudes encoladas, timeout/cancelación del hook de editor sin deadlock, permisos/confirmación/dry-run, `allowDir`, persistencia de workspace y componentes QML.
5. **Compilación core-only sin Qt intacta** (sin `dawai-studio.exe` ni referencias Qt en cache; suite 516/516) y **despliegue en carpeta limpia** con `windeployqt` verificado (119 archivos, 96,6 MB; `--version`, `--smoke-test` y capturas reales con `PATH=C:\Windows\System32` y sin variables `QT_*`).
6. **Evaluación de arquitectura compartida:** se confirma que **hoy un cliente MCP externo y la GUI NO pueden operar sobre el mismo proyecto activo** (cada proceso posee su propio `Dispatcher`/`Project`; solo comparten archivos). Se documentan alternativas y se **solicita aprobación** antes de cualquier cambio de núcleo; la alternativa recomendada es un daemon local headless con IPC local, eventos incrementales, revisiones y permisos por sesión. Nada de esto se implementó en Fase 2.
7. **Capturas reales:** `docs/qt6-migration/phase2/shell-1280x760.png` (shell de validación con proyecto real de 6 pistas / 48 notas cargado en `dawai-studio.exe` desplegado en carpeta limpia) y `gallery-1280x860.png` (galería de componentes, solo desarrollo, datos DEMO etiquetados).

---

## 2. Decisiones estratégicas incorporadas (documentación)

| Entregable | Archivo | Contenido |
|---|---|---|
| Principios arquitectónicos del producto | `docs/qt6-migration/PRODUCT_ARCHITECTURE_PRINCIPLES.md` | Filosofía definitiva **AI-Native, Model-Agnostic, Genre-Agnostic, Resource-Aware, Fully Editable, Headless-First, Local-First**; LLM opcional; evaluación del proyecto compartido; identidad provisional centralizada sin cambiar el nombre; relación con la migración gráfica. |
| Diagrama de comunicación y evaluación compartida | `docs/qt6-migration/COMMUNICATION_DIAGRAM.md` | Diagramas Mermaid/ASCII del estado real Fase 2 (GUI Qt, MCP, API, CLI, SDK, motor) y de la alternativa con daemon local; propiedad/ciclo de vida del Dispatcher; serialización; sincronización agentes↔GUI; comunicación entre procesos; notificaciones incrementales; revisiones; conflictos; undo/redo compartido; cancelación; seguridad/permisos; separación audio/control; alternativas A–D y solicitud de aprobación. |
| Evolución hacia producción independiente del género | `docs/qt6-migration/GENRE_AGNOSTIC_EVOLUTION.md` | Conservación de `examples/reggaeton_producer.py` como PoC/banco de pruebas; componentes reutilizables; herramientas musicales universales parametrizables (composición, ritmo, armonía, melodía, bajo, diseño sonoro, arrangement, mezcla, mastering, análisis); conocimiento creativo desde el modelo del usuario; no-productores por género, sin datasets/KB gigantes/hardcode/descargas; plan R0–R5 independiente de la migración; **no implementado**. |
| Arquitectura de inteligencia sobre recursos | `docs/qt6-migration/RESOURCE_INTELLIGENCE_ARCHITECTURE.md` | Diseño futuro de índice local de samples/loops, instrumentos nativos, plugins VST3/CLAP, presets, efectos, MIDI, rasgos acústicos y capacidades; `ResourceDescriptor`; extracción en background; herramientas `resource.stats/search/similar/describe/pick/reindex/capabilities`; filtros/similitud/top-K local; reducción de tokens; permisos y Local-First; fases RI-0…RI-4; **no implementado**. |
| Integración futura de IA (LLM) opcional | `docs/qt6-migration/AI_INTEGRATION_FUTURE.md` | Actualizado con el carácter opcional (Model-Agnostic) frente al tutor actual basado en reglas; proveedores externos/locales, tool calling, propuestas/dry-run/undo/historial/costes/credenciales; **no implementado**. |
| Plan de migración actualizado | `docs/qt6-migration/MIGRATION_PLAN.md` | Fase 2 marcada como ejecutada; §1.1 decisiones estratégicas; §2.10 estado del puente; estado de ejecución y próximo paso (Fase 2A pendiente de aprobación); §12 IA futura. |

---

## 3. Arquitectura implementada en Fase 2

### 3.1 Hilos, propiedad y flujo asíncrono

```
QML (hilo GUI) → AppController / ProjectController / TransportController (hilo GUI)
   → DispatcherClient::request(command, params JSON, RequestOptions, callback)
      [cola cliente: pending map + coalescencia por clave + CancelToken + contadores]
      → QCoreApplication::postEvent(ControlWorker, CommandEvent, prioridad)
ControlWorker (QThread de control): initialize() crea Dispatcher + WasapiEngine + hooks
   → PermissionPolicy.build(dispatcher, command, options) → CallContext
   → (grantDirectory → allowDir) → Dispatcher.execute() [hilo control]
   → replyReady(BridgeReply{id, ok, resultJson, error, stateVersion, durationMs}) [queued signal]
   → telemetryUpdated(posición, playing, tempo, outputPeak, audioReady, sr, canales, device, error) 30 Hz
DispatcherClient::onReply (hilo GUI): actualiza stateVersion/contadores → callback → replyFinished
   → modelos/controladores actualizan Q_PROPERTY/dataChanged → QML
```

- **Propiedad:** `ControlWorker` se crea sin parent, se mueve al `QThread` de control y crea allí `Dispatcher`, `WasapiEngine` principal y preview, timer de telemetría y hooks. Se destruye dentro del hilo (`shutdown()` + `quit()` + `finished → deleteLater`).
- **Sin bloqueos GUI→worker:** prohibido `BlockingQueuedConnection` desde GUI. `PluginEditorBridge` usa un functor encolado al hilo GUI + `EditorGate` con mutex + `EditorCallState` con timeout y `abortFlag`; `waitForEditorCall()` se prueba con timeout, cancelación y éxito. Al apagar, el worker invalida el gate antes de destruir el engine; un functor tardío ve `engineValid=false` y no toca el engine.
- **Cierre seguro:** `DispatcherClient::stop()` marca `closing`, cancela pendientes (callbacks locales `cancelled`), activa `abortFlag`, encola `shutdown` y espera el join del hilo; no usa `terminate()`. `AppController::~AppController` llama `stop()` antes de destruir los hijos; `main` llama `controller.stop()` tras `app.exec()`. Probado con ráfaga de 500 solicitudes encoladas (<5 s, worker detenido, `pendingCount=0`).
- **Cancelación cooperativa:** `cancelPending()` marca tokens; el worker comprueba `token->cancelled` antes de ejecutar y salta solicitudes obsoletas sin respuesta; callbacks locales se entregan una sola vez en el hilo GUI. Una solicitud ya iniciada en el worker termina normalmente (el `Dispatcher` es serial) — documentado como límite.
- **Coalescencia:** misma `coalesceKey` sustituye la solicitud pendiente anterior (callback anterior resuelto como `cancelled`, `notifyOnError=false`); útil para arrastres, búsquedas y refrescos repetidos. `coalescedCount`/`completedCount`/`pendingCount` se exponen como `Q_PROPERTY`.
- **Permisos y confirmación:** `PermissionPolicy` parte de `read, edit, file, export`, `confirm=false`; solo con `RequestOptions.confirmedDestructive` se añade `delete` + `confirm` para comandos que lo requieran; `userConfirmed` permite `confirm=true` sin `delete` (p. ej. `project.load` sobre proyecto no vacío); `simulate` pasa dry-run. Probado con `midi.delete_note`, `track.delete`, `project.load` y `transport.set_tempo` simulado.
- **Rutas permitidas:** `grantDirectory` en una solicitud se aplica en el worker antes del comando; `grantDirectory()` público encola `AllowDirEvent` con prioridad alta; `initialAllowedDirs` se aplica en `initialize()` (usado por `--project`). Probado que `project.save` fuera del cwd falla con `PERMISSION_DENIED` y funciona tras concesión explícita.
- **Errores:** `BridgeReply` conserva `code/message/field/stateVersion/notifyOnError`; `AppController` convierte errores no cancelados en `ToastModel` (errores reales con código); los errores cancelados por coalescencia no generan toast.
- **Hooks centralizados:** `publish` al `WasapiEngine` (baseDir de la carpeta del proyecto), `play/stop/isPlaying/positionTicks/seekTicks/deviceName/sampleRate/outputDevices/setMonitorRing`, `previewPlay/Stop/IsPlaying` (motor preview perezoso), `openEditor/closeEditor` (vía `PluginEditorBridge`) y `capturePluginState`.
- **Telemetría y medidores:** `ControlWorker::emitTelemetry()` (timer en hilo control, 25–33 ms) lee solo atómicos del `WasapiEngine` (`outputPeak`, `positionSamples`, `isPlaying`) y estado del proyecto en su hilo; `MeterBridge` (hilo GUI) aplica ataque instantáneo, caída 12 dB/s y peak-hold 800 ms; `TransportController` reenvía propiedades a QML. QML nunca toca el engine.
- **Ciclo de vida WasapiEngine:** creado/arrancado/reemplazado/detenido únicamente en el worker; `EditorGate` protege el acceso excepcional del hilo GUI para editores; el engine se destruye tras detener el hilo RT y antes de salir del worker.

### 3.2 Componentes C++ creados (`src/ui/`)

| Archivo | Responsabilidad |
|---|---|
| `bridge/BridgeTypes.hpp` | `RequestOptions`, `BridgeReply`, `CancelToken`, `RequestPriority`; metatype Qt de `BridgeReply`. |
| `bridge/PermissionPolicy.{hpp,cpp}` | Construcción del `CallContext` mínimo por comando/opciones; `delete`+`confirm` solo tras aprobación; consultas de spec. |
| `bridge/PluginEditorTypes.{hpp,cpp}` | `EditorGate`, `EditorCallState`, `waitForEditorCall()` (timeout/cancelación/éxito) sin `BlockingQueuedConnection`. |
| `bridge/ControlWorker.{hpp,cpp}` | Dueño de `Dispatcher`, `WasapiEngine` principal/preview, hooks, `CommandEvent`/`AllowDirEvent` con prioridad, ejecución serializada, reply, telemetría 30 Hz, editor con gate, apagado limpio. |
| `bridge/DispatcherClient.{hpp,cpp}` | Fachada asíncrona en hilo GUI: `start/stop`, `request`, `requestObject`, `grantDirectory`, `cancelPending`, cola pre-init, coalescencia, tokens, contadores, `stateVersion`, `Q_PROPERTY` de estado/audio/contadores, callbacks en hilo GUI. |
| `app/AppController.{hpp,cpp}` | Raíz de composición; posee cliente, editor bridge, meter, toasts, workspace, project y transport controllers; `start/stop`; errores del dispatcher → `ToastModel`. |
| `app/ProjectController.{hpp,cpp}` | Modelos de proyecto, selección de pista/clip, `loadProject` (grant dir + confirmación), `createTrack` (upsert incremental desde resumen), `refreshAll` (`project.get` con generación/coalescencia), notas incrementales (`midi.get_clip`), edición de notas de prueba (add/delete) sin refresco completo, `selectFirstTrackAndClip`. |
| `app/TransportController.{hpp,cpp}` | Propiedades de transporte/audio/meter; acciones reales `transport.play/stop/set_position/set_tempo` y `transport.get`; nunca llama al motor. |
| `app/MeterBridge.{hpp,cpp}` | dB/lineal, ataque/caída 12 dB/s/peak-hold 800 ms, posición conocida o lógica; snapshot de transporte. |
| `app/WorkspaceState.{hpp,cpp}` | Estado de presentación persistente en `QSettings` (vista, tema oscuro validado, geometría, paneles, dispositivo preferido) con límites/clampeo y señales; nunca escribe en el proyecto. |
| `app/PluginEditorBridge.{hpp,cpp}` | Objeto de contexto en hilo GUI con `EditorGate` para ejecutar `openEditorFor/closeEditorFor` encolados desde el worker. |
| `app/StudioResources.{hpp,cpp}` | Registro idempotente de la fuente Inter desde recursos del módulo QML (OFL 1.1). |
| `models/TrackListModel.{hpp,cpp}` | `QAbstractListModel` de pistas (12 roles), reset desde `project.get`, upsert incremental desde resumen de `track.create/update`. |
| `models/ClipListModel.{hpp,cpp}` | `QAbstractListModel` de clips MIDI/audio (9 roles) + `ClipFilterModel` (`QSortFilterProxyModel` por `trackId`) con `roleNames` del origen. |
| `models/MidiNoteModel.{hpp,cpp}` | `QAbstractListModel` de notas del clip seleccionado (8 roles), reset desde `midi.get_clip`; `clipId` propiedad. |
| `models/ToastModel.{hpp,cpp}` | Cola de toasts (id, mensaje, severidad, código), TTL con `QTimer::singleShot`, `dismiss`, límite de visibles. |
| `items/SvgIconItem.{hpp,cpp}` | Item Scene Graph (`QQuickItem` + `QSGSimpleTextureNode`) registrado como `SvgIcon`; rasteriza Lucide SVG recoloreando `currentColor` a textura por DPR con caché local de imagen. |

### 3.3 Sistema de diseño QML (`src/ui/qml/`) y recursos

- **`theme/Theme.qml`** (singleton QML): superficies `bg0/bg1/panel/panel2/panel3`, `line`, `lineStrong #737A90` (bordes interactivos ≥3:1), `grid`, `overlay`; texto `text/textSecondary/textDisabled`; semánticos `accent/accentHover/accentMuted/green/blue/red/redFill/yellow`; 8 colores fijos de pista y función `trackColor`; tipografía Inter (tamaños display 24, título 13, cuerpo 13, caption 11, micro 10, numérico 11); espaciado 4/8/12/16/24, radios 4/6/8, alturas 26/22, barra superior 44, status 24; movimiento 90/120/150 ms, toast 2500 ms, medidor 12 dB/s y 800 ms; `severityColor`.
- **16 componentes reutilizables** en `src/ui/qml/components/`: `DButton` (primary/secondary/ghost/danger/toggle, icono Lucide, compacto, tooltip, foco, deshabilitado), `DIconButton`, `DTab`, `DPanel`, `DSectionHeader`, `DSplitView`, `DFader` (arrastre vertical, rueda, flechas/Home/End, Shift ×10, doble clic reset, `moved/committed`, accesible como Slider), `DKnob` (arrastre, rueda, teclado, doble clic reset, Canvas de arco/aguja), `DMeter` (segmentos + peak-hold, vertical/horizontal, un solo Canvas sin delegates), `DToast` (severidad/código), `DToastLayer` (ListView animado sobre `ToastModel`), `DSearchField` (icono Lucide, limpiar, `accepted/cleared`, sin filtrado propio), `DDialog` (modal, aceptar/cancelar, variante destructiva), `DTooltip`, `DStatusBar`, `DEmptyState` (icono, título, descripción, acción opcional real).
- **Recursos embebidos:** `src/ui/assets/fonts/InterVariable.ttf` + `OFL.txt`; `src/ui/assets/icons/lucide/*.svg` (48 iconos) + `LICENSE`; aliases de recursos relativos al módulo `Dawai.Studio` (`:/qt/qml/Dawai/Studio/...`). Licencias copiadas también a `licenses/Inter-OFL.txt` y `licenses/Lucide-LICENSE.txt` y desplegadas.
- **Galería de desarrollo (`dev/ComponentGallery.qml`):** abierta solo con `--dev-gallery`/`--gallery`; **no es una vista de producto** ni se enlaza desde el flujo normal. Muestra tokens/tipografía/iconos, botones/tabs/iconos, controles de producción con valores **DEMO etiquetados** (sin audio ni proyecto reales), búsqueda/diálogo/toasts/estado vacío/split/panel. Etiqueta visible «GALERÍA DEV · DATOS DEMO».
- **Shell de validación (`Main.qml`, `objectName: phaseTwoShell`):** pantalla de validación de Fase 2, explícitamente rotulada como no definitiva. Usa datos reales del proyecto cargado (`TrackListModel`, `ClipFilterModel`, `MidiNoteModel`), transporte real (`transport.play/stop`), medidor de salida real (`MeterBridge`), diagnóstico del puente (`ready`, `stateVersion`, `pendingCount`, `coalescedCount`, `completedCount`, audio/dispositivo/frecuencia, `refreshCount`), acción real «Añadir pista MIDI» (`track.create`), «Recargar proyecto» (`project.get`), estados vacíos honestos y `DToastLayer` para errores reales. Selecciona automáticamente la primera pista/clip al cargar para mostrar contenido real.

### 3.4 Aplicación Qt (`src/ui/main.cpp`) y CMake

- `main.cpp`: flags `--version`, `--help`, `--project <ruta>`/posicional, `--no-audio`, `--dev-gallery`, `--screenshot <png>`, `--smoke-test`; registra Inter; en modo shell crea `AppController`, lo expone como contexto `app`, arranca el puente (`audio=true` por defecto, `false` con `--no-audio` o en `--smoke-test`), carga el módulo compilado `Dawai.Studio/Main`, carga el proyecto cuando el puente está listo, espera puente+proyecto antes de capturar en `--screenshot` y detiene el controlador antes de salir.
- `CMakeLists.txt` (sección Qt): `dawai_studio_ui` es una biblioteca estática con todo el puente/modelos/items + módulo QML `Dawai.Studio` (QML_FILES con aliases planos, `Theme` singleton, `SOURCES` con `SvgIconItem`, `RESOURCES` con fuentes/iconos); `dawai-studio` y los 4 tests Qt la enlazan junto con `dawai_studio_uiplugin` (necesario para recursos/registro en bibliotecas estáticas). El preset core-only no toca esta sección y sigue sin Qt.
- La CI (`ci.yml`) mantiene los dos jobs de Fase 1; el paso `ctest -R "tst_|dawai_studio_smoke"` incluye automáticamente `tst_bridge` y `tst_models`.

### 3.5 Fixture reproducible

- `scripts/gen_phase2_demo.py` crea `tests/fixtures/phase2_demo.daw.json` (32.030 bytes) **exclusivamente con comandos del Dispatcher** vía `daw.exe serve --no-audio`: proyecto «Demo Fase 2» a 128 BPM, 6 pistas MIDI (Bateria, Percusion, Bajo, Armonia, Melodia, Voz guia), 6 clips y 48+ notas; sin datos ficticios en modelos. Usado para la captura del shell y pruebas manuales.

---

## 4. Resultados reales de compilación, pruebas y despliegue

### 4.1 Compilación (Release, limpia)

| Modo | Comando | Resultado |
|---|---|---|
| Qt Studio Release | `cmake --build --preset qt-release --clean-first --parallel 8` | **OK** (147,8 s; incluye generación QML/moc/qrc y enlazado de `dawai-studio`, `tst_studio_smoke`, `tst_qml_shell`, `tst_bridge`, `tst_models` y targets del núcleo). Configure sin warnings tras ajustar `OUTPUT_DIRECTORY` del módulo QML. |
| Core-only Release | `cmake --build --preset core-release --clean-first --parallel 8` | **OK** (50,2 s). `CMakeCache.txt`: `DAWAI_BUILD_QT_UI:STRING=OFF`, sin `Qt6_DIR`, sin `dawai-studio.exe`. |
| Wrapper + deploy | `.\scripts\build.ps1 -Mode qt -Deploy` | **OK**; `windeployqt` actualiza `build/qt-release/clean` con el nuevo ejecutable, recursos y `licenses/`. |

### 4.2 Suite del núcleo (sobre binarios recién compilados)

| Binario | Resultado | Log |
|---|---|---|
| `build/qt-release/Release/daw_tests.exe` | **516 ok, 0 fallos**, 37/37 suites, 20,6 s | `phase2/logs/core-suite-qt-release.txt` (+ report JSON) |
| `build/core-release/Release/daw_tests.exe` (sin Qt) | **516 ok, 0 fallos**, 37/37 suites, 19,8 s | `phase2/logs/core-suite-core-release.txt` (+ report JSON) |

Incluye las suites de compatibilidad MCP, API local, extensiones/SDK, scripting, plugins VST3/CLAP, persistencia, render, learning, library, etc.; al no modificarse el núcleo, se preserva la compatibilidad con todos los clientes. `dawlib`, `src/core`, `src/audio`, `src/plugins`, `src/ai`, `src/json`, `src/main.cpp`, fixtures C++ y GUI Win32 permanecen sin cambios (`git diff` = 0 archivos).

### 4.3 Pruebas Qt nuevas y existentes (hilo GUI, offscreen en CI/CTest)

| Test | Resultado | Qué cubre |
|---|---|---|
| `tst_studio_smoke` (`tests/qt/tst_studio_smoke.cpp`) | **6 passed, 0 failed** (102 ms) | Versión Qt 6.12.1 enlazada; recursos embebidos (Inter, OFL, icono Lucide, LICENSE, `Main.qml`); registro de Inter; rasterizado de `SvgIcon` recoloreado y no transparente; carga del módulo `Dawai.Studio/Main` con `AppController` real y puente sin audio hasta `ready`, `phaseTwoShell`/título. |
| `tst_qml_shell` (`tests/qml/tst_shell.qml` + `tst_components.qml`, QuickTest) | **13 passed, 0 failed** (101 ms) | Galería instanciada desde módulo compilado; `Theme` (Inter, accent, colores de pista, severidad); botones/estados/click/deshabilitado; `DIconButton`; `DTab`; `DSearchField`; `DFader` teclado (flechas/Home/End), arrastre, doble clic reset y señales; `DKnob` teclado + tecla no gestionada; `DMeter` normalización/clipping; `DToast`; `DEmptyState`; `DStatusBar`; `DPanel`; `DDialog` open/close. (El fallo inicial de interacción se debió a que QuickTest requiere `visible: true` en el `TestCase` y `keyClick(key)` sin item; corregido en las pruebas.) |
| `tst_bridge` (`tests/qt/tst_bridge.cpp`) | **13 passed, 0 failed** (783 ms) | Round-trip y afinidad (worker en otro hilo, callbacks en hilo GUI, `stop()` une el hilo); solicitud antes de iniciar/tras cerrar (`INVALID_OPERATION`/cancelada); errores (`UNSUPPORTED`, `VALIDATION_OUT_OF_RANGE`, `stateVersion` intacto); permisos/confirmación (`midi.delete_note`/`track.delete` denegados sin confirmación, permitidos con `confirmedDestructive`), `simulate` sin mutar; `allowDir` (`project.save` fuera del cwd denegado, concedido con `grantDirectory` y `grantDirectory()`), `project.load` sin `userConfirmed` → `CONFIRMATION_REQUIRED`; **coalescencia de 250 `transport.set_tempo`** (coalescidas>0, todas las callbacks una vez, estado final = último valor, todas en hilo GUI); **cancelación de 200 lecturas encoladas** (callbacks canceladas/ok una vez, worker sano); **cierre limpio con 500 solicitudes encoladas** (<5 s, hilo detenido, idempotente); **hook de editor sin deadlock** (`plugin.open_editor/close_editor` retornan rápido sin motor) + `waitForEditorCall` timeout/cancelación por `abortFlag`/éxito; **12 `track.create` + 40 `set_tempo` asíncronos concurrentes** (todas en hilo GUI, `project.get` final coherente con `stateVersion` = 12 y tempo final 129); `PermissionPolicy` directa. |
| `tst_models` (`tests/qt/tst_models.cpp`) | **9 passed, 0 failed** (1059 ms) | Fixture real por dispatcher; carga de proyecto → `projectName`, 2 pistas/2 clips, roles y proxy por pista, selección de clip carga 2 notas reales, cambio de pista limpia selección; **edición de notas incremental** (`midi.add_note`/`delete_note` → `midi.get_clip` solo del clip seleccionado, `refreshCount` y resets de track/clips sin cambios, estado del dispatcher coincide); `createTrack` upsert incremental sin `project.get`, snapshot `stateVersion`; **error real** `transport.play` sin audio → toast `TRANSPORT_ERROR`; solicitud coalescida cancelada no genera toast; **carga de proyecto inexistente** → toast `IO_ERROR` y modelo intacto; `TransportController` sin audio (tempo 132.5, seek 1920, play falla honestamente sin cambiar `playing`, stop no genera error) y **MeterBridge** (dB −6.02, posición conocida, decaimiento <−6.1 y >−12 tras 140 ms, hold≥display, snapshot); `WorkspaceState` persistencia/clampeo/señales/tema claro normalizado; **`refreshAll` doble se coalesce** (un solo refresco, `stateVersion` intacto). |
| `dawai_studio_smoke` (`dawai-studio.exe --smoke-test`) | Exit 0: `SMOKE OK DAWAI Studio 0.1.0 (Qt 6.12.1, modulo QML Dawai.Studio, puente listo, shell Fase 2)` | Arranque real del ejecutable, módulo QML y puente sin audio. |
| CTest Qt (`ctest --test-dir build/qt-release -C Release -R "tst_\|dawai_studio_smoke"`) | **5/5 pasan** (2,54 s) | Integra los 4 ejecutables de test + smoke del ejecutable con `QT_QPA_PLATFORM=offscreen` y `PATH` con Qt. |

> Logs completos en `docs/qt6-migration/phase2/logs/` (`tst_*.txt`, `core-suite-*.txt`, `ctest-qt-release.txt`, `clean-folder-run.txt`).

### 4.4 Despliegue en carpeta limpia

- `build/qt-release/clean`: **119 archivos, 96,6 MB**; `bin/` (exe, `qt.conf`, DLLs Qt, `d3dcompiler_47.dll`, `vc_redist.x64.exe`), `plugins/`, `qml/`, `licenses/` con `GPL-3.0.txt`, `LGPL-3.0.txt`, `Inter-OFL.txt`, `Lucide-LICENSE.txt`, `NOTICE.md`.
- Verificado con `PATH=C:\Windows\System32;C:\Windows` y sin variables `QT_*` (log `clean-folder-run.txt`):
  - `dawai-studio.exe --version` → exit 0 (`Qt 6.12.1`, build `6.12.1`, MSVC 2022 x64).
  - `dawai-studio.exe --smoke-test` → exit 0 (`SMOKE OK ... puente listo, shell Fase 2`).
  - Capturas finales **generadas desde el ejecutable desplegado en la carpeta limpia**: `shell-1280x760.png` con `--project <fixture>` (audio real iniciado: `Altavoces (Artur)`, 48000 Hz, 6 pistas/6 clips/48 notas, `stateVersion 1`, contadores reales) y `gallery-1280x860.png` con `--dev-gallery`.

### 4.5 Capturas reales

| Archivo | Contenido |
|---|---|
| `docs/qt6-migration/phase2/shell-1280x760.png` | Shell de validación Fase 2 ejecutándose desde carpeta limpia con el fixture real `tests/fixtures/phase2_demo.daw.json`: barra de transporte compacta con Play/Stop reales, posición/teclas/BPM, medidor OUT real, estado de audio/dispositivo, `stateVersion`; panel izquierdo «Proyecto/Pistas» (6 pistas), panel central «Clips de la pista» (Beat principal, 48 notas) y lista de notas reales con velocity, panel derecho «Puente C++/QML» (diagnóstico y acción real Recargar proyecto), barra de estado y aviso explícito de que no es una vista definitiva. |
| `docs/qt6-migration/phase2/gallery-1280x860.png` | Galería de componentes (solo desarrollo): tipografía Inter y tokens de color, iconos Lucide, botones/tabs/icon-buttons con estados, DFader/DKnob/DMeter/DPanel con valores **DEMO etiquetados**, búsqueda, diálogo demo, toasts info/error/OK, estado vacío real, SplitView y tooltip; cabecera «GALERÍA DEV · DATOS DEMO». |

---

## 5. Archivos modificados / creados y justificación

### 5.1 Modificados

| Archivo | Cambio | Motivo |
|---|---|---|
| `CMakeLists.txt` | Sección Qt ampliada: biblioteca estática `dawai_studio_ui` con puente/modelos/items + módulo QML `Dawai.Studio` (QML con aliases, Theme singleton, `SvgIconItem`, fuentes/iconos como recursos), `dawai-studio` enlaza lib+plugin, 4 tests Qt con CTest; core-only intacto. | Compilar el puente, QML y pruebas compartiendo el módulo compilado. |
| `src/ui/main.cpp` | Reescrito para Fase 2: `AppController`, flags `--project/--no-audio/--dev-gallery/--screenshot/--smoke-test`, registro de Inter, carga del módulo, espera puente+proyecto, parada ordenada. | Arranque real del shell de validación y evidencias reproducibles. |
| `src/ui/qml/Main.qml` | Sustituido el andamiaje estático de Fase 1 por shell de validación Fase 2 con datos/acciones reales y componentes del sistema de diseño. | Validar circuito QML↔controllers↔dispatcher y mostrar datos reales. |
| `tests/qt/tst_studio_smoke.cpp` | Prueba versión Qt, recursos, Inter, `SvgIcon`, carga de `Main` con `AppController` real. | Cobertura de humo del módulo y puente. |
| `tests/qt/quicktest_main.cpp` | Runner QuickTest con `QQuickStyle::Basic` antes de cargar QML. | Los componentes personalizan `background/contentItem`. |
| `tests/qml/tst_shell.qml` | Prueba instanciación de galería y registro de `Theme` desde el módulo compilado. | Prueba QML del módulo. |
| `licenses/NOTICE.md` | Inter y Lucide pasan de «previstos» a «incluidos» con textos de licencia. | Cumplimiento OFL 1.1 / ISC-MIT. |
| `docs/qt6-migration/MIGRATION_PLAN.md` | Fase 2 ejecutada, §1.1 decisiones estratégicas, §2.10 estado del puente, estado/próximo paso, IA futura opcional. | Plan actualizado tras Fase 2 y decisiones del usuario. |
| `docs/qt6-migration/AI_INTEGRATION_FUTURE.md` | Nota de carácter opcional (Model-Agnostic) y alcance no implementado. | Coherencia con la filosofía aprobada. |

### 5.2 Nuevos

- **Código Qt:** `src/ui/bridge/*` (4 pares/headers), `src/ui/app/*` (8 componentes), `src/ui/models/*` (4 modelos), `src/ui/items/SvgIconItem.*`, `src/ui/qml/theme/Theme.qml`, `src/ui/qml/components/*` (16 componentes), `src/ui/qml/dev/ComponentGallery.qml`.
- **Recursos:** `src/ui/assets/fonts/InterVariable.ttf` + `OFL.txt`; `src/ui/assets/icons/lucide/*.svg` (48) + `LICENSE`; `licenses/Inter-OFL.txt`, `licenses/Lucide-LICENSE.txt`.
- **Pruebas:** `tests/qt/tst_bridge.cpp`, `tests/qt/tst_models.cpp`, `tests/qml/tst_components.qml`, fixture `tests/fixtures/phase2_demo.daw.json`, generador `scripts/gen_phase2_demo.py`.
- **Documentación:** `docs/qt6-migration/PRODUCT_ARCHITECTURE_PRINCIPLES.md`, `COMMUNICATION_DIAGRAM.md`, `GENRE_AGNOSTIC_EVOLUTION.md`, `RESOURCE_INTELLIGENCE_ARCHITECTURE.md`, este `PHASE_2_REPORT.md` y `docs/qt6-migration/phase2/` (2 capturas + logs).

**No modificados:** `src/core/**`, `src/audio/**`, `src/plugins/**`, `src/ai/**`, `src/json/**`, `src/main.cpp`, `src/gui_main.cpp`, `src/gui_studio_main.cpp`, `tests/tests.cpp`, `tests/*.cpp` existentes (fixtures plugin), `third_party/**`, `sdk/**`, `examples/**`, `scripts/build.ps1`, `CMakePresets.json`, `.github/workflows/ci.yml` (el filtro CTest de Fase 1 ya incluye los nuevos tests).

---

## 6. Problemas encontrados y limitaciones pendientes

1. **Proyecto vivo no compartido entre GUI y MCP/API externos:** confirmado y documentado; no implementado en Fase 2. El daemon local headless + IPC/eventos/revisiones/permisos por sesión requiere aprobación y cambios de núcleo (ver `COMMUNICATION_DIAGRAM.md`). Tampoco se implementaron las líneas genre-agnostic, índice de recursos ni proveedores LLM (solo diseño).
2. **Refresco completo en comandos estructurales:** `project.load`, `history.*`, `track.*`, `clip.*` refrescan con un único `project.get` en el worker; las ediciones de notas y `track.create` sí son incrementales. Las vistas de Fase 4+ deberán añadir refrescos por dominio más finos (canal individual, clip individual, cadena FX, lanes) y snapshots inmutables para items Scene Graph.
3. **Upsert de `track.create`:** `trackSummaryJson` del núcleo no incluye `color`; el modelo recién insertado queda con `color` vacío hasta una recarga completa (la UI usa `Theme.trackColor(index)`, no `color`, por lo que no afecta al shell). No se tocó el núcleo.
4. **Comandos síncronos largos y cancelación:** `render.master`, `plugin.scan`, `library.scan`, `render.offline/stems`, `project.load` con plugins, etc. siguen siendo síncronos en el worker y no cancelables una vez iniciados; `jobs.*` (render.wav/mp3/analysis.wav) tiene cancelación/progreso pero la UI de jobs es de Fase 3. `stop()` espera a que termine el comando en curso antes de cerrar; el test de cierre usa lecturas en ráfaga (500) y no un comando bloqueante largo.
5. **`allowDir` sin revocación:** las rutas concedidas permanecen permitidas durante toda la vida del proceso (el núcleo no tiene revocación); se concede el directorio del proyecto/archivo elegido y nunca discos completos. Cambio aditivo futuro si se aprueba.
6. **Motor/telemetría:** la Fase 2 solo expone `outputPeak`/posición/estado al shell; `trackPeaksSnapshot()` por pista y medidores por canal quedan para Mixer (Fase 4/6). El motor de preview (WAV) se implementó en hooks con arranque perezoso, pero la UI de preview no está expuesta ni se probó con audio real en tests Qt (solo error honesto sin dispositivo; el motor de audio real se validó en el arranque del shell y en la suite del núcleo).
7. **Editor de plugins:** `PluginEditorBridge`/timeout/cancelación están probados sin plugins reales (hook con motor ausente + helper aislado); la apertura/cierre de ventanas nativas CLAP/VST3 con fixtures y su convivencia con el hilo GUI se validará en Fase 6. El hook llama `openEditorFor` en el hilo GUI bajo `EditorGate`; `publish()` del núcleo sigue cerrando editores del renderer anterior (riesgo preexistente documentado, no se tocó el núcleo).
8. **Tema oscuro único:** el tema claro no se habilita; `WorkspaceState::loadDefaults` normaliza `theme` a `dark` aunque se guarde `light` (no validado). Colores/tokens con contraste medido en oscuro (texto ≥12,9:1, secundario ≥5,2:1, bordes interactivos `lineStrong` ≥3,2:1 sobre panel2).
9. **Componentes QML — límites conocidos:** `DFader` usa escala lineal en dB (rango −60..+24); `DKnob`/`DMeter` usan `Canvas` (un solo item por control, sin delegates por segmento; si Fase 8 exige más densidad se migrarán a Scene Graph); `DPanel` con hijos anclados requiere alto/preferredHeight explícito en layouts; `DDialog` cierra con Esc/click fuera sin emitir `rejected` (solo botones); `DToast` no tiene botón cerrar (TTL/gestión por modelo); accesibilidad básica (`Accessible.name/role/focusable`, foco por Tab, teclado en fader/knob/búsqueda) sin auditoría completa con lector de pantalla (Fase 8).
10. **Galería dev:** `--dev-gallery` incluye datos DEMO etiquetados y controles de demostración; está excluida del flujo normal y documentada como herramienta de desarrollo, pero el archivo QML viaja en el módulo compilado (no accesible sin el flag). No se añadió compuerta CMake dev-only separada.
11. **Tests/CI:** CI actualizada en Fase 1 con jobs core-only y Qt Studio; el filtro CTest ya ejecuta los nuevos tests, pero **no se ejecutó en GitHub Actions desde este entorno** (se validaron localmente los mismos comandos y el YAML). No se recompiló el preset Debug en Fase 2 (solo Release limpio); tampoco se añadieron tests golden de imagen (capturas reales revisadas visualmente; la comparación automática con umbral y resoluciones múltiples corresponde a Fase 2A/8).
12. **Aviso de fuentes Qt en tests offscreen:** `QFontDatabase: Cannot find font directory .../lib/fonts` aparece en arranques offscreen (Qt 6 no incluye fuentes); Inter se carga desde recursos del módulo y se renderiza correctamente en las capturas reales.
13. **Identidad:** el nombre sigue siendo «DAWAI»/«DAWAI Studio»; aún hay literales de marca en UI/recursos (p. ej. shell, QML) que deberán migrarse al punto único de identidad antes de un futuro renombrado (documentado en `PRODUCT_ARCHITECTURE_PRINCIPLES.md` §3).

---

## 7. Próximo paso

Detenerse a la espera de aprobación. **No se inicia la Fase 2A sin autorización del usuario.** Tras la aprobación, la Fase 2A — Visual Design & UX producirá tres propuestas visuales diferenciadas, identidad propia, prototipos de Arrangement, Piano Roll, Mixer, Channel Rack y AI Producer, distribución/espacios de trabajo, estados/menús/diálogos/notificaciones y adaptación a 1280×720, 1920×1080 y 2560×1440; las vistas definitivas (Fase 3+) se implementarán solo tras aprobar una dirección visual. Cualquier cambio de núcleo para el proyecto compartido entre clientes (alternativa A recomendada) o para las líneas genre-agnostic/recursos/LLM requiere aprobación separada de su plan técnico.
