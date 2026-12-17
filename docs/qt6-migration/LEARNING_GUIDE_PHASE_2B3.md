# LEARNING_GUIDE_PHASE_2B3 - Guia de aprendizaje de Live Agent Follow

Esta guia explica, desde cero y con el codigo real, como funciona la Fase 2B.3: ver en DAWAI Studio lo que hacen agentes externos (MCP/API/SDK/CLI/OpenCode) sobre una sesion compartida de `dawai-core`, sin que la GUI mute el proyecto ni ejecute comandos por ellos.

---

## 1. Que problema resuelve

En 2B.2 la GUI ya recibia ChangeSets incrementales y actualizaba sus modelos. Pero el usuario no tenia una forma clara de **seguir** el trabajo de un agente: saber que cliente hizo que, que pista/clip/parametro cambio, ver el contexto musical sin perder su propia navegacion y distinguir simulaciones, conflictos y errores reales.

2B.3 anade una capa de **presentacion** (no de control):

- identifica clientes por `actor/clientId/profile` emitidos por el servidor y separa el Studio local de los externos;
- consume eventos reales y los convierte en **actividad agrupada**, **highlights temporales** y **solicitudes de navegacion semantica**;
- ofrece tres modos (`Live Follow`, `Overview`, `Free Navigation`), superficies de seguimiento y **pausa visual** con prioridad humana;
- recuerda que el agente sigue trabajando aunque pauses la vista; **no hay boton de detener agente** (eso sera 2B.9);
- no obliga a usar ninguna IA/proveedor concreto: cualquier cliente de la sesion es observable y no se infiere si es un LLM.

Idea clave: **el daemon sigue siendo la unica autoridad; los modelos Qt aplican los cambios; Live Follow solo decide como mostrarlos.**

---

## 2. Piezas nuevas (mapa mental)

| Pieza | Archivo | Que hace |
|---|---|---|
| Contratos de navegacion | `src/ui/app/SemanticNavigation.{hpp,cpp}` | Define `EditorTarget`, `FollowMode`, `FollowSurface`, `HighlightKind`, `ActivityKind`, `ActivityResult`, `SemanticNavigationRequest`. No depende de QML. |
| Controlador | `src/ui/app/AgentActivityController.{hpp,cpp}` | Orquesta actividad, presencia, agrupacion, highlights, modos, pausa, navegacion y resync. |
| Modelos de actividad | `src/ui/models/AgentActivityModels.{hpp,cpp}` | `AgentClientModel`, `ActivityTimelineModel`, `ActivityFilterModel`, `HighlightListModel`; saneado de etiquetas y limites. |
| Vista MIDI real | `src/ui/items/MidiPreviewItem.{hpp,cpp}` | Dibuja las notas reales del `MidiNoteModel` (pitch/tiempo/velocity) y refleja el highlight. |
| Superficie de validacion | `src/ui/qml/FollowValidationSurface.qml` + `Main.qml` | Selector de modo/cliente/superficie, pausa visual, highlights, contextos, timeline con filtros. No es UI final de Fase 3. |
| Arnes de demo | `src/ui/main.cpp` (`--validation-control`) | Canal local de archivo solo para el script de evidencia; pide capturas/estado y acciones de presentacion equivalentes a la UI. |

---

## 3. Recorrido de un evento, paso a paso

### 3.1 Un agente MCP crea una pista

1. `daw.exe mcp --connect` envia `track.create` al daemon. El daemon ejecuta en el hilo de control, incrementa `revision`, calcula el diff antes/despues y anade un evento `changeset` al journal.
2. El `SessionEventStream` de Studio recibe el evento por su named pipe de eventos; `IpcWorker` lo reenvia al hilo GUI (`changeSetReceived` y `eventReceived`).
3. `ProjectController::applyChangeSetBytes` aplica el cambio a `TrackListModel` (y a clips/notas si procede) y emite `changeSetAppliedEvent`.
4. `AgentActivityController::onChangeSetApplied` parsea el ChangeSet **ya aplicado**:
   - identifica `actor/clientId` y actualiza `AgentClientModel`;
   - clasifica el cambio: topic `track`, campo `instrument` por defecto → `ActivityKind::Track` (no Device Rack);
   - construye un `ActivityGroup` con descripcion `"Pista \"Piano Agente\" creada"`, actor, revision, seq, opId y detalle;
   - crea highlights reales: `track` Created, `clip` Created si aplica, etc.;
   - genera un `SemanticNavigationRequest{target=Arrangement, trackId=...}` y lo aplica si el cliente es el seguido, el modo es Live Follow y no esta suspendido.
5. QML reacciona a los modelos y al controlador: la pista aparece en la izquierda con borde/simbolo de highlight, la franja de highlights muestra `+ Creado: Pista ...,` el contexto cambia a Arrangement y el timeline anade una fila con badge de cliente/resultado.

### 3.2 Un agente envia `simulate=true`

No hay ChangeSet ni revision nueva. El daemon emite un evento `command` con `ok:true` y `details.simulate:true`. Studio lo muestra en actividad con resultado **"Simulado (sin cambios aplicados)"**, severidad informativa y **sin highlights ni navegacion**. Si el comando falla por `STALE_REVISION`, el resultado es **Conflicto de revision** con la revision esperada/actual real; nunca se pinta como exito. Un replay idempotente se marca **Replay idempotente** y tampoco genera highlights nuevos.

### 3.3 Un lote de 200 notas

`system.batch` produce un unico ChangeSet con `batch:true`, `batchItems:200`, `batchId/opId` y 200 cambios de notas. `ProjectController` aplica las 200 notas al `MidiNoteModel` seleccionado; `AgentActivityController` genera **un solo grupo** `"200 notas creadas en Piano 01"` con `mergedEvents=1` y **un solo highlight agregado** `entityType="notes"` (no 200 highlights ni 200 animaciones). En QML se ve el badge `LOTE x200` y el highlight `+ Creado: 200 notas creadas en Piano 01`.

---

## 4. Agrupacion de rafagas: por que no se bloquea ni se anima por nota

Ademas de los lotes, un agente puede hacer cientos de `midi.update_note` seguidos. El controlador intenta fusionar cada evento confirmado con el **ultimo** grupo live de la cola si coinciden actor, tipo, comando y pista/clip, y si el timestamp del servidor esta dentro de `coalesceWindowMs` (800 ms por defecto, ventana deslizante). Cada fusion:

- suma contadores (`created/updated/deleted`), incrementa `mergedEvents`, actualiza `revision/eventSeq/ultimo timestamp`;
- reconstruye la descripcion agregada (`"400 notas modificadas en Bench Clip"`);
- actualiza el highlight agregado existente en lugar de crear uno nuevo;
- no introduce retraso artificial: se procesa al llegar.

Solo se fusiona con el final de la cola, preservando el orden autoritativo. Los lotes (`batch=true`) nunca se fusionan entre si para conservar su identidad transaccional. En los benchmarks: 1000 updates en capa Qt → 1 grupo y 999 fusiones (~36-59 ms totales); 400 updates reales por SDK → 1 grupo `"400 notas modificadas"` en Studio.

---

## 5. Highlights y accesibilidad

- Cada highlight tiene `entityType`/`entityId` estables (`track`, `clip`, `notes` con id de clip, `instrument`, `effect`, `mixer`, `automation`, `project`) y un `kind` (`created`, `modified`, `deleted`, `selected`, `conflict`; `pending` existe en contrato pero no se inventa).
- **Nunca solo color:** la UI muestra simbolo (`+ ~ - * !`) + etiqueta + descripcion, con tooltip de `eventSeq/revision`.
- Se limpian al borrar la entidad, al llegar un snapshot/resync, al expirar (`highlightDurationMs`) o al pasar a superficie `ActivityOnly`.
- `animationsEnabled`/`reduceMotion` se guardan en `WorkspaceState` (`QSettings`) y desactivan las animaciones QML; la informacion no depende de animacion.
- No hay highlights por simulated/replay/error/requiresRefresh/historico.

---

## 6. Modos, superficies y prioridad humana

| Concepto | Donde vive | Idea |
|---|---|---|
| `LiveFollow` | `AgentActivityController::setFollowMode` | Cambia editor solo cuando cambia el dominio (Arrangement→Piano Roll→Device Rack→Mixer...) y selecciona pista/clip por id. |
| `Overview` | idem | Fuerza `activeEditor="overview"`; los cambios externos actualizan modelos/highlights/actividad pero no editor/seleccion. |
| `FreeNavigation` | idem | El usuario manda: editor, seleccion, zoom, scroll y contexto no se tocan; los modelos si se actualizan. |
| `FollowSurface` | `setFollowSurface` | `main_editor` (todo), `context_panel` (solo `followContext`), `highlights_only` (sin navegar), `activity_only` (solo actividad, limpia highlights). |
| Pausa por interaccion | `notifyManualInteraction(kind)` | Clic/cambio manual en Live Follow pausa temporalmente durante `interactionCooldownMs` y se reanuda sola. |
| Pausa manual | `suspendFollow/resumeFollow/toggleSuspend` | No expira sola; boton "Pausar seguimiento visual". Solo visual: no cancela operaciones ni detiene al agente. |
| Transicion de dominio | `applyNavigation` | Si misma pestaña y misma seleccion, no emite solicitud nueva ni anima. |

La UI llama `notifyManualInteraction` antes de acciones humanas reales (seleccion de pista/clip, cambio de pestana, transporte, crear pista). Si el usuario esta en Free Navigation u Overview no suspende porque no hay navegacion automatica que pausar.

---

## 7. Resync, duplicados, historial y limites

- **Duplicados:** `ProjectController` descarta `seq <= ultimo`; el controlador guarda hasta 1024 `seq` vistos. Un changeset crudo por `eventReceived` se ignora: se procesa solo desde `changeSetAppliedEvent`.
- **`requiresRefresh`/truncado:** se limpian highlights y se registra un grupo `Resync`; al llegar el snapshot se actualiza ese mismo grupo (`"Estado resincronizado desde snapshot"`), sin inventar operaciones por entidad. La demo y los tests verifican que un snapshot deja `highlightCount=0` y no navega.
- **Historial del journal:** al conectar se piden 80 eventos recientes; los grupos se marcan `historical=true` (badge HISTORIAL) y nunca navegan ni resaltan. Si luego llega el mismo evento en vivo, se promueve a live sin duplicar (dedupe por seq+operation+actor). No es un historial permanente ni auditoria/undo atribuido.
- **Limites:** actividad 200, highlights 256, clientes 32, `seq` vistos 1024, textos acotados; todos configurables dentro de rangos seguros. `WorkspaceState` guarda solo preferencias visuales (`follow/*`); el proyecto sigue en v7.

---

## 8. Modelo-agnosticismo, OpenCode y etica de la UI

- Cualquier cliente que hable con `dawai-core` (MCP, API JSONL, CLI, SDK Python/C++, OpenCode u otro) aparece por su actor/label. No se pregunta ni se infiere que modelo usa; no se afirma compatibilidad con proveedores no probados.
- La etiqueta del cliente es **no confiable**: se sanea (sin controles/HTML/bidi, max 64 chars) y se presenta como "etiqueta declarada"; no es prueba de identidad.
- El estado del cliente seguido solo muestra hechos verificables: conectado/desconectado/desconocido, ultima operacion/resultado/revision, numero de operaciones. No se muestran "pensando", porcentajes ni progreso inventado.
- En esta fase se probo OpenCode real v2.5.0 (CLI local + proveedor ya configurado en el entorno) contra `daw.exe mcp --connect`: OpenCode llamo `session.status` y `track.create` y la pista `"OpenCode Track"` aparecio en el snapshot de la sesion y en `session.clients` con label `OpenCode Agent` (evidencia `phase2b3/opencode_e2e.{json,log}`). Es una prueba puntual de este entorno, no una certificacion de todos los proveedores/modelos.

---

## 9. Practica: reproducir y observar

```powershell
# 1) Compilar (core-only y Qt)
cmake --build --preset core-release --parallel 8
cmake --build --preset qt-release --parallel 8

# 2) Tests nuevos
.\build\qt-release\Release\tst_live_follow.exe
.\build\qt-release\Release\tst_live_follow_ui.exe
python tests\python\test_live_follow_core.py --exe-dir build\core-release\Release
python tests\python\test_live_follow_studio.py --exe-dir build\qt-release\Release

# 3) Demo real de 30 pasos (daemon + Studio + MCP + SDK + WASAPI + capturas)
python scripts\phase2b3_live_follow_demo.py --exe-dir build\qt-release\Release

# 4) Benchmarks y validacion completa
python scripts\phase2b3_bench.py --exe-dir build\qt-release\Release
python scripts\phase2b3_validate.py --stage release
python scripts\phase2b3_validate.py --stage debug
```

Para experimentar a mano: lanza `dawai-core.exe`, crea una sesion con Studio (`--connect --create-session`) y conecta `daw.exe mcp --connect` o el SDK Python. Observa en Studio:

1. la fila del cliente externo y su contador de operaciones;
2. como `track.create` → Arrangement, `midi.add_note` → Piano Roll, `mixer.set_gain_db` → Mixer, `instrument.set_params` → Device Rack;
3. como un `system.batch` de 200 notas produce un grupo y un highlight agregado;
4. como `simulate=true` aparece en actividad sin highlight; un conflicto aparece en rojo con `STALE_REVISION` y highlight `!`;
5. como Overview no mueve tu seleccion, Free Navigation no toca tu contexto y la pausa visual no detiene al agente.

---

## 10. Errores tipicos y lecciones

- **Procesar el ChangeSet antes de los modelos:** si navegas al recibir el evento crudo, QML puede abrir un clip que aun no existe en `ClipListModel`. Solucion: `ProjectController::changeSetAppliedEvent` como unica entrada de presentacion para ChangeSets.
- **Considerar el event stream como otra etiqueta:** en 2B.2 el stream se adjuntaba como `"<label>.events"` y sobrescribia la etiqueta del cliente logico. En 2B.3 se reutiliza la etiqueta real para que la presencia no muestre "DAWAI Studio.events".
- **Clasificar `track.create` como Device Rack:** el nucleo asigna un instrumento por defecto al crear pista MIDI y el diff incluye `instrument.created`; priorizar `Track` cuando el comando es `track.create` evita un salto semantico incorrecto.
- **Reenviar navegacion por cada nota:** si cada update del mismo clip emitiera `navigationRequested`/animacion, una rafaga de 400 notas generaria 400 eventos; solo se emite cuando cambia editor o seleccion, y el highlight agregado se actualiza en sitio.
- **No-op confirmados:** un `midi.update_note` con el mismo valor produce un ChangeSet sin cambios; si se tratara como Notes normal, romperia la agrupacion y navegaria sin motivo. Se registra `"Sin cambios"` sin highlights/navegacion.
- **Olvidar `--session` en Windows/Qt:** `QGuiApplication` consume opciones con guion simple y mutaba `argc/argv` antes de nuestro parser; por eso `dawai-studio --connect --session <sid>` fallaba con `SESSION_NOT_FOUND`. Se copian los argumentos originales antes de construir la aplicacion (regresion cubierta por `tests/python/test_live_follow_studio.py` y demo 2B.2 regenerada).
- **Congelar la UI con miles de notas:** el coste de ~30 ms por edicion individual en 20k notas viene del diff/historial del nucleo, no se oculta; la capa de presentacion agrupa/highlights sin bloquear el hilo RT y los benchmarks miden ambos lados (nucleo y presentacion).
