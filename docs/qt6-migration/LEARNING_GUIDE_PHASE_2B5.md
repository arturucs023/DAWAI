# Guía de aprendizaje — Fase 2B.5: Routing Grid

Esta guía explica, desde cero, qué se construyó en la Fase 2B.5 de DAWAI: un **Routing Graph** real y autoritativo en el proyecto (formato v8), su ejecución en el motor de audio con PDC y sidechain, los 16 comandos `routing.*`, el editor **Routing Grid** sobre Qt Quick Scene Graph y su integración con Live Follow. No requiere leer todo el código para entenderlo, pero cada sección cita los archivos clave para profundizar.

---

## 1. La idea en una frase

Antes de 2B.5, el enrutamiento de DAWAI vivía en campos legacy (`tracks[].sends` y `effects.params.sidechainTrackId`) y el motor legacy de buses. En 2B.5 el enrutamiento pasa a ser un **grafo explícito** (`Project.routing`) que:

1. es la **única fuente de verdad** editable;
2. se guarda en **formato v8** (o v7 si no hay pérdida) sin duplicar datos;
3. se **compila con `dawgraph`** reutilizando validación, orden topológico y PDC del motor modular de 2B.4;
4. se **ejecuta en `BlockRenderer`** tanto en WASAPI real como en render offline, con buses, Returns, sends pre/post-fader, sidechain a compresores y medidores reales;
5. se **edita desde Routing Grid** (Qt/QML + Scene Graph) y desde **MCP/API/CLI/SDK** con los mismos comandos `routing.*`, revisiones, undo/redo y ChangeSets;
6. se **sigue en vivo** con Live Follow (navegación, highlights, pausa/reanudar, resync/reconnect).

---

## 2. Piezas nuevas de un vistazo

```text
src/core/
├── RoutingGraphModel.hpp/.cpp   modelo puro: RoutingGraph, RoutingNode, RoutingConnection, límites
├── RoutingGraph.hpp/.cpp        normalización, migración legacy, validación dominio, proyección legacy,
│                                conversión a GraphDocument, v7 representable
├── Project.hpp/.cpp             kFormatVersion = 8, lectura v1..v8, escritura v7/v8, sin duplicar sends/sidechain
├── Commands.cpp                 handleRouting() con los 16 comandos routing.*; handleBatch/Library/Extensions/Learning;
│                                dispatchCommand() + validación central de invariante con rollback
└── session/ChangeSet.cpp        diffRoutingGraph(): cambios routing_node/routing_connection

src/audio/
├── RoutingPlan.hpp/.cpp         compileRoutingPlan() (RoutingGraph -> CompiledGraph dawgraph);
│                                diffHotRoutingParams() (hot params vs publicación completa)
├── Pdc.hpp/.cpp                 trackLatencySamples()/chainLatencySamples() reutilizables
├── Render.hpp/.cpp              BlockRenderer: ejecución topológica del plan, sidechain post-FX/pre-fader,
│                                PDC por arista, niveles reales por nodo, cola SPSC 1024 + rampas 5 ms
├── Effects.hpp/.cpp             CompressorProcessor con buffer sidechain preasignado y copia sin allocs
└── Wasapi.cpp                   publish(): hot params o snapshot; crossfade 10 ms + retirada diferida;
                                 routingEngineInfoJson()/routingLevelsJson()

src/graph/
├── RoutingNodes.cpp             4 descriptores/runtime nativos: routing.track/bus/return/master (total 27)
├── BuiltinNodes.cpp             registro de los nodos routing.*
├── NodeRegistry.cpp             catálogo de 27 tipos
├── GraphCompiler.cpp            routing.master reconocido como salida de audio
└── GraphValidation.cpp          validación de dominio Routing mediante el validador genérico

src/ui/
├── app/RoutingController.hpp/.cpp   fachada reactiva: describe/levels/latency/engine, selección, acciones
├── items/GraphCanvasItem.hpp/.cpp   canvas Scene Graph (QSGGeometryNode), nodos/cables/puertos/medidor/marquee/
│                                    búsqueda/zoom/pan/atajos/contexto
├── qml/components/GraphCanvas.qml   base reutilizable + etiquetas Inter de nodos visibles
├── qml/RoutingGridSurface.qml       editor/shell: toolbar, estado, inspector, diálogo Bus/Return, menú, Live Follow
├── app/AgentActivityController.*    ActivityKind::Routing, highlights routing, navegación, follow focus
├── app/SemanticNavigation.*         EditorTarget::RoutingGrid disponible, routingId/routingEntityType
├── main.cpp                         acciones de arnés de validación, captura, resize, frame timing
└── qml/Main.qml / FollowValidationSurface.qml  integración del editor y pestaña de validación

tests/
├── tst_routing.cpp              33 funciones, 509 checks C++ sin Qt
├── tst_routing_live.cpp         43 checks WASAPI real (playback, medidores, hot, topología, retirada)
├── qt/tst_routing_ui.cpp        5 tests Qt (superficie, canvas, error, Live Follow, resoluciones, sin medidores falsos)
└── python/test_routing_sdk.py   44 checks SDK/CLI/API/MCP reales
```

Documentos de esta fase: `PROJECT_FORMAT_V8_SPECIFICATION.md`, `PROJECT_V7_TO_V8_MIGRATION.md`, `ROUTING_COMMANDS_SPECIFICATION.md`, `ROUTING_GRAPH_ARCHITECTURE.md`, `ROUTING_RUNTIME_AND_LATENCY.md`, `ROUTING_GRID_ARCHITECTURE.md`, `ROUTING_GRID_UX.md`, `PHASE_2B5_REPORT.md`, `PHASE_2B5_INITIAL_AUDIT.md`.

---

## 3. El modelo de routing

### 3.1 Nodos

| Tipo | ID | Qué representa |
|---|---|---|
| `track` | `track.<trackId>` | Pista MIDI o de audio: instrumento + efectos + fader/pan + automatización. |
| `bus` | `bus.<trackId>` | Pista Bus: suma entradas, cadena de efectos, fader/pan; puede enviar a buses/Returns/master. |
| `return` | `return.<trackId>` | Pista Bus especializada para retornos (reverbs/delays, etc.). |
| `master` | `master` | Sumidero único; salida a WASAPI o WAV. |

Toda pista tiene exactamente un nodo. `master` siempre existe.

### 3.2 Conexiones

| Tipo | Va de → a | Semántica |
|---|---|---|
| `direct` | nodo → bus / return / master | Salida principal. Máximo una activa por origen; `replaceDirect:true` reemplaza. |
| `send` | nodo → bus / return | Envío paralelo con ganancia; `post_fader` (por defecto) o `pre_fader`. |
| `sidechain` | nodo → nodo de pista con compresor | Señal de control post-FX/pre-fader hacia un `compressor` (`targetEffectId`). |

### 3.3 ¿Por qué sidechain es "post-FX/pre-fader"?

La cadena de efectos de la fuente se procesa antes de extraer la señal de sidechain; el fader/pan y el mute/solo de la fuente **no** alteran el sidechain. Así el compresor reacciona a la señal procesada de la fuente, no a cómo esté mezclada en el master. Esto se verifica en `t12SidechainCompressionPreFaderAudio`: bajar el fader o mover el pan de la fuente no cambia la reducción de ganancia del compresor destino.

---

## 4. Del documento v7 al v8

### 4.1 Lectura de un v7

Un archivo v7 no tiene `routing`. El lector:

1. valida el proyecto legacy;
2. crea `master`;
3. crea un nodo por pista (`track.<id>` o `bus.<id>`);
4. añade un `direct`/`busmaster` al master por cada pista;
5. convierte cada `sends` en una conexión `send.<src>.<dst>` post-fader;
6. convierte cada `sidechainTrackId` de compresor en `sidechain.<src>.<dst>.<effectId>`;
7. guarda en memoria el grafo y sigue manteniendo `Track.sends`/`sidechainTrackId` como proyección derivada.

### 4.2 Escritura

- **v7** si el grafo se puede reconstruir desde los campos legacy sin pérdida (sin Returns, sin metadata visual, sin sends pre-fader, sin conexiones deshabilitadas/IDs personalizados, etc.).
- **v8** en caso contrario: guarda `project.routing` y **omite** `tracks[].sends` y `effects.params.sidechainTrackId`.
- Si pides `formatVersion: 7` y habría pérdida, el core responde `UNSUPPORTED` y no crea archivo.

### 4.3 Proyecciones legacy

```text
Project.routing (autoritativo)
      │ syncLegacyProjectionsFromRouting()
      ├── Track.sends           (solo Send activos a pistas Bus)
      └── EffectDef.params["sidechainTrackId"]  (solo en compresores destino de Sidechain activo)
```

El motor y los comandos históricos leen esas proyecciones; pero si editas por `routing.*`, el grafo manda y las proyecciones se recalculan. `project.get`/snapshot muestran ambas vistas para compatibilidad; el archivo v8 no las duplica.

---

## 5. Cómo se valida y compila

### 5.1 Validación de dominio

`validateRoutingGraph(p)` comprueba referencias, tipos, límites, metadata, direct único, sends, sidechain, ausencia de ciclos (DFS **iterativo** para no desbordar la pila con cadenas de 1024 nodos) y reutiliza `dawgraph::validateGraphDocument` para la estructura. Los errores se devuelven con código, mensaje, `nodeId`/`connectionId`/`field` y `details` (p. ej. `cyclePath`).

`Dispatcher` ejecuta esta validación tras **cada** comando exitoso (incluidos subcomandos de `system.batch`) y hace rollback si se rompe el invariante. Por eso un comando legacy que crearía un ciclo (p. ej. `mixer.create_send` en una dirección circular) también falla de forma transaccional.

### 5.2 Compilación con `dawgraph`

`routingGraphToGraphDocument` traduce el grafo a un `GraphDocument` con 4 tipos nativos nuevos (`routing.track`, `routing.bus`, `routing.return`, `routing.master`). `GraphCompiler` de 2B.4 hace el resto:

- orden topológico determinista;
- `inputArrivalSamples`/`outputArrivalSamples` por nodo;
- `compensationDelaySamples` por arista (PDC);
- fingerprint acústico (no depende de metadata visual);
- diagnóstico y límites de memoria/latencia.

`compileRoutingPlan` envuelve todo y devuelve el `CompiledGraph` + índice de pistas + latencia de salida.

### 5.3 PDC con un ejemplo

Supón una pista `Lead` con un compresor con `lookaheadMs = 10` a 48 kHz (latencia 480 muestras) que envía a `Return` y también sale directa al master. Otra pista `Drums` va directa al master sin latencia.

- `Lead`: `outputArrival = 480`.
- `Return` (sin latencia): `inputArrival = 480`, su arista directa al master también llega en 480.
- `Drums`: `outputArrival = 0`.
- Como el master recibe una señal en 0 y otra en 480, el compilador calcula `inputArrival(master) = 480` y añade 480 muestras de compensación a la arista `Drums → master`.
- La latencia de salida del plan es 480 muestras (10 ms a 48 kHz).

Con sidechain, si `Drums` alimenta el compresor de `Lead`, el `inputArrival` de `Lead` incluye la llegada de la fuente sidechain; si la fuente tiene latencia distinta, se compensa la arista sidechain o se retrasa la entrada de la pista (`inputDelay`) según el caso. Los tests `t13`, `t14` y `t15` lo comprueban con impulsos y márgenes de tolerancia pequeños.

---

## 6. Cómo suena: ejecución en `BlockRenderer`

`BlockRenderer::init` construye el runtime a partir del plan:

- `routingNodes_` en orden topológico con la pista asociada, `inputDelay` si aplica, y la referencia a la arista sidechain de cada efecto de la cadena.
- `routingEdges_` con su retardo de compensación (`compDelay`), ganancia con rampa, modo de envío y buffer de sidechain preasignado.
- buffers preasignados (`trackScratch`, `preFaderScratch_`, `masterMix_`, `edgeTmp_`, etc.), rampas de 5 ms y cola SPSC de 1024 `LiveParamOp`.

En cada bloque:

1. genera las fuentes (voces nativas, plugins, clips de audio, monitor) en `trackScratch` por pista;
2. recorre los nodos en orden topológico:
   - retrasa la entrada si es pista con PDC de llegada;
   - ejecuta la cadena de efectos/instrumento (la misma de antes; con sidechain si aplica);
   - guarda la copia pre-fader;
   - aplica fader + pan (ley de potencia constante: centro = `1/√2 ≈ −3.01 dB`) con automatización o rampa;
   - mide niveles reales del nodo;
   - reparte por cada arista saliente: direct/send/sidechain con su ganancia, retardo PDC y destino (master, bus/return o buffer sidechain);
3. aplica master gain/automatización y escribe la salida.

El render offline (`renderProject`) y WASAPI usan exactamente el mismo `renderBlock`, así que el resultado offline y en reproducción comparten topología, PDC, gains y sidechain (mismo camino; las diferencias de dispositivo/monitorización son externas al plan).

### 6.1 Hot params frente a publicación completa

`diffHotRoutingParams(before, after)` decide si el cambio es "caliente" (no recompila plan):

- permitidos: `Track.gainDb/pan/mute/solo`, `masterGainDb`, `RoutingConnection.gainDb/sendMode` (misma topología).
- cualquier otra cosa (nodos, conexiones nuevas, enabled, efectos, automatización, clips, PDC, sample rate) → publicación completa.

Hot path: `WasapiEngine` encola `LiveParamOp` en la SPSC del renderer activo; el hilo RT las drena al inicio del bloque y aplica rampas de 5 ms. No hay allocations en la ruta nativa (test `t30` con detector global y benchmark real).

Publicación completa: se crea y prepara un nuevo `BlockRenderer` en el hilo de control; el hilo RT lo adopta en frontera de bloque y, si está reproduciendo, mezcla 10 ms el renderer antiguo y el nuevo con potencia constante (`sqrt(t)`/`sqrt(1−t)`). El antiguo se devuelve por cola lock-free y se destruye en el hilo de control. **No hay transferencia de estado DSP entre planes** (ni promesa de inaudibilidad).

---

## 7. Comandos `routing.*` en la práctica

Son 16: 7 de lectura (`describe`, `validate`, `list_nodes`, `list_connections`, `inspect`, `get_latency`, `get_levels`) y 9 de edición (`connect`, `disconnect`, `update_connection`, `set_send_gain`, `set_send_mode`, `set_connection_enabled`, `create_bus`, `create_return`, `update_node_metadata`). La especificación completa está en `ROUTING_COMMANDS_SPECIFICATION.md`.

Ejemplos con el SDK Python (patrón real de la demo):

```python
from dawai import SharedSessionClient

sdk = SharedSessionClient(pipe_name=pipe, token_file=token_file, session_id=sid,
                          session_token_file=session_file, label="Mi cliente")
sdk.connect_and_attach()

lead = sdk.call("track.create", {"kind": "midi", "name": "Lead"})["id"]
bus = sdk.call("routing.create_bus", {"name": "Drum Bus"})["id"]

# Direct de la pista al bus, reemplazando el direct al master
sdk.call("routing.connect", {
    "sourceNodeId": f"track.{lead}", "targetNodeId": f"bus.{bus}",
    "kind": "direct", "replaceDirect": True, "connectionId": "route.lead.bus"})

# Send pre-fader a un Return
ret = sdk.call("routing.create_return", {"name": "Space Return"})["id"]
sdk.call("routing.connect", {
    "sourceNodeId": f"track.{lead}", "targetNodeId": f"return.{ret}",
    "kind": "send", "sendMode": "pre_fader", "gainDb": -6.0,
    "connectionId": "send.lead.return"})

# Sidechain al compresor de la pista
comp = sdk.call("effects.add", {"trackId": lead, "kind": "compressor"})["id"]
sdk.call("routing.connect", {
    "sourceNodeId": f"track.{drums}", "targetNodeId": f"track.{lead}",
    "kind": "sidechain", "targetEffectId": comp})

# Error estructurado si intentamos un ciclo
resp = sdk.request("routing.connect", {
    "sourceNodeId": f"bus.{bus}", "targetNodeId": f"track.{lead}",
    "kind": "direct", "replaceDirect": True})
assert not resp["ok"]
print(resp["error"]["code"], resp["error"].get("details"))
```

Con `SharedSessionClient.request(...)` puedes añadir `expected_revision=...`, `op_id="..."`, `simulate=True` para aprovechar el contrato de sesión 2B.1/2B.2. En MCP conectado (`daw.exe mcp --connect`) las mismas herramientas aparecen en `tools/list` y `tools/call`; también en `daw serve --connect` y en el `Dispatcher` standalone.

---

## 8. El Routing Grid en Qt

### 8.1 Flujo de datos

```text
QML RoutingGridSurface / GraphCanvas
        │ propiedades, señales, Q_INVOKABLE
        ▼
RoutingController (C++ hilo GUI)
        │ DispatcherClient → ControlWorker/IpcTransport
        ▼
Dispatcher (standalone) o ProjectSession (dawai-core)  ──► Bloqueo/validación/undo/publicación
        │ respuesta + ChangeSet (routing_node/routing_connection)
        ▼
RoutingController actualiza modelo (nodos/edges/valid/levels) ──► GraphCanvasItem repinta Scene Graph
```

- `GraphCanvasItem` dibuja en un solo `QSGGeometryNode` (rejilla, curvas, tarjetas, puertos, medidores, marquee, preview). `GraphCanvas.qml` solo superpone etiquetas Inter de nodos visibles.
- El inspector y la barra de herramientas emiten comandos reales (`routing.*`/`mixer.*`) y muestran errores reales; no hay controles decorativos.
- Los medidores y la actividad de cables usan `routing.get_levels` real; sin motor en vivo se muestra `available:false` (no valores falsos).
- Arrastrar un nodo persiste `metadata.ui` (solo visual). Crear una conexión arrastrando un cable ejecuta `routing.connect` y, si el core la rechaza (p. ej. ciclo), se muestra el error estructurado.

### 8.2 Por qué el canvas necesita RHI OpenGL

`GraphCanvasItem` usa `QSGGeometryNode` con `QSGVertexColorMaterial` personalizado. El backend **software** de Qt Quick (que es el que se usa en `offscreen`/sin RHI) no dibuja nodos QSG personalizados. Por eso:

- `src/ui/main.cpp` fija `QSG_RHI_BACKEND=opengl` si el usuario no lo forzó;
- la demo/evidencia arranca `dawai-studio.exe` con `QT_QPA_PLATFORM=windows` y `QSG_RHI_BACKEND=opengl`;
- las pruebas `tst_routing_ui` en `offscreen` verifican el controlador, propiedades, Live Follow y tamaños de ventana, no los píxeles del canvas; las capturas reales se toman con ventana real y RHI.

---

## 9. Live Follow sobre Routing Grid

1. Un agente (MCP/API/SDK) ejecuta `routing.connect`/`routing.create_bus`/etc.
2. El daemon genera un ChangeSet con `topic:"routing"` y cambios `routing_node`/`routing_connection`.
3. `AgentActivityController` lo convierte en una actividad `Routing` (`"Routing: N creados, M actualizados..."`), crea highlights reales y emite una `SemanticNavigationRequest` a `EditorTarget::RoutingGrid` con `routingId` y `routingEntityType`.
4. El shell activa el editor Routing Grid; `RoutingGridSurface.applyFollowFocus` espera a que el nodo/conexión aparezca en `RoutingController`, lo selecciona, centra y muestra `Live Follow: nodo ...`/`Live Follow: conexion ...`.
5. Si el usuario pulsa **Pausar follow**, se marca `suspended=true`; los cambios siguen aplicándose al modelo (la UI converge) pero no se navega ni se cambia el foco/contexto. Al pulsar Reanudar, la siguiente navegación real se aplica y el foco se actualiza.
6. `resync`/`reconnect` aplican snapshot completo, conservan el grafo válido y limpian highlights/contexto sin inventar operaciones.

---

## 10. Cómo ejecutar y probar

Requisitos del entorno: Windows x64, CMake presets `core-release`/`qt-release`/`core-debug`/`qt-debug` ya configurados, Qt 6.12.1 MSVC.

```powershell
# Núcleo + routing
cmake --build --preset core-release --target tst_routing tst_routing_live daw_tests --parallel 8
.\build\core-release\Release\tst_routing.exe          # 509 ok
.\build\core-release\Release\tst_routing_live.exe      # 43 ok (requiere dispositivo WASAPI; si no hay, skip honesto)

# Python SDK/CLI/API/MCP
python tests\python\test_routing_sdk.py --exe-dir build\core-release\Release   # 44 ok

# Qt
cmake --build --preset qt-release --target tst_routing_ui dawai-studio --parallel 8
.\build\qt-release\Release\tst_routing_ui.exe -o ui.txt,txt

# Demo real (daemon+Studio OpenGL+MCP+SDK, ~10 s, genera capturas/artefactos)
python scripts\phase2b5_demo.py --exe-dir build\qt-release\Release

# Benchmark (50/300/20k + escala 16/64/256/1024 + proceso real, ~2 min)
python scripts\phase2b5_bench.py --exe-dir build\qt-release\Release

# Validación completa (Release/Debug, CTest, demo, bench opcional)
python scripts\phase2b5_validate.py --stage all --demo --bench
```

Salida esperada de los tests nuevos: `tst_routing` 509 ok, `tst_routing_live` 43 ok, `test_routing_sdk.py` 44 ok, `tst_routing_ui` 5 passed, demo 99 checks / 0 fallos. Las suites históricas deben seguir en 516 (`daw_tests`), 251 (`tst_daemon`), 145 (`tst_sync`), 309 (`tst_graph`), 34/29 Python y Qt 21/21 CTest.

---

## 11. Ejercicios propuestos

1. **Leer un v7 y guardar v7:** abre un proyecto simple v7, comprueba con `routing.describe` que hay un nodo por pista y un `direct` al master; guárdalo con `project.save` sin cambios → debe seguir siendo v7.
2. **Forzar v8:** crea un Return con `routing.create_return` y un send pre-fader; guarda → ahora v8; verifica que el JSON no tiene `"sends"` ni `"sidechainTrackId"` y que al reabrirlo `routing.describe` tiene los mismos nodos/conexiones y `routing.get_latency` la misma latencia.
3. **Ciclo y rollback:** encadena dos buses `A→B` y luego intenta `B→A` con `replaceDirect:true`. Observa `ROUTING_CYCLE_DETECTED` y `details.cyclePath`; comprueba que la revisión no cambió. Repite dentro de un `system.batch` junto a un `routing.update_node_metadata` y verifica que tampoco se aplicó la metadata.
4. **Hot param vs topología:** reproduce con WASAPI; llama `routing.set_send_gain` varias veces y compara `routing.inspect.engine.hotParameterUpdates`/`fullPublications`; luego crea un bus nuevo (`routing.create_bus`) y observa `topologyTransitions`, `retiredAfterFade` y `pendingRetired`.
5. **Sidechain pre-fader:** crea dos pistas con notas, añade un compresor a una, conecta sidechain desde la otra y compara el pico de salida con/sin sidechain y al bajar el fader de la fuente; la reducción debe mantenerse.
6. **Live Follow:** con Studio conectado y siguiendo a un agente MCP, ejecuta `routing.connect`/`update_node_metadata`; observa el foco y highlights; pausa el seguimiento, ejecuta otro cambio y comprueba que el modelo converge sin navegar; reanuda.
7. **Canvas:** mueve un nodo, cambia su color, crea una conexión arrastrando el puerto de salida al de entrada, usa `Ctrl+F` para buscar "Lead", `F` para ajustar y `Delete` para eliminar un cable; valida con `routing.describe` que todo se persistió/actualizó.
8. **Límites honestos:** inspecciona `routing.describe.capabilities` y comprueba que `hardwareInputs`/`audioFeedback` son `false`; intenta conectar sidechain a un efecto EQ y observa `ROUTING_SIDECHAIN_UNSUPPORTED_TARGET`.

---

## 12. Glosario

- **RoutingGraph:** grafo autoritativo de nodos y conexiones de audio del proyecto (`Project.routing`).
- **Proyección legacy:** `Track.sends` y `effects.params.sidechainTrackId`, derivados del grafo solo para compatibilidad en memoria/API.
- **`GraphDocument` dominio Routing:** representación intermedia compatible con `dawgraph` para validar/compilar.
- **PDC:** Plugin Delay Compensation; aquí también compensa lookahead de compresores y latencia de plugins.
- **`inputArrivalSamples`/`outputArrivalSamples`:** momento de llegada/salida de una señal a través del plan, usado para calcular compensaciones por arista.
- **Hot params:** cambios de ganancia/pan/mute/solo/master/gain y modo de send que se aplican al renderer activo vía SPSC + rampas de 5 ms sin recompilar.
- **SPSC:** cola Single-Producer Single-Consumer lock-free entre hilo de control y RT.
- **Crossfade de topología:** mezcla de 10 ms entre renderer antiguo y nuevo cuando cambia la topología; sin transferencia de estado.
- **ChangeSet:** diff autoritativo emitido tras una mutación; aquí incluye `routing_node`/`routing_connection`.
- **Scene Graph:** árbol de render de Qt Quick; `GraphCanvasItem` usa un único `QSGGeometryNode` para dibujar todo el grafo.
- **Shell de validación:** superficie Qt de esta fase (no UI final de producto), etiquetada como tal.
