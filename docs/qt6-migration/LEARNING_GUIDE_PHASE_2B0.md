# LEARNING_GUIDE_PHASE_2B0 — Guía para entender la auditoría de Fase 2B

- **Fecha:** 2026-12-17
- **Para quién es esta guía:** para ti, aunque no hayas programado nunca un daemon, IPC, grafos de audio o motores en tiempo real. Explica con palabras sencillas **qué se ha hecho en la Fase 2B.0**, **por qué**, **qué problemas reales se encontraron** y **cómo se piensa construir la Fase 2B**.
- **Qué NO es esta guía:** no es un manual de C++ ni de Windows. Los términos técnicos se explican en lenguaje llano y se recogen en el glosario final.
- **Importante:** la Fase 2B.0 es **solo auditoría y plan**. No se ha creado todavía el daemon, ni el protocolo IPC, ni los grafos modulares, ni se ha tocado el núcleo. Las Fases 3+ (vistas definitivas) tampoco se han iniciado.

---

## 1. Qué hemos hecho en esta subfase (en una frase)

Hemos revisado a fondo el código real de DAWAI para responder a una pregunta: **¿qué habría que cambiar para que la interfaz gráfica, un agente MCP, la API, el CLI y el SDK puedan trabajar a la vez sobre el mismo proyecto vivo, con audio seguro, grafos modulares y capacidades de IA en tiempo real?** El resultado son dos documentos (`PHASE_2B_AUDIT.md` y `PHASE_2B_IMPLEMENTATION_PLAN.md`) y esta guía.

Lo que **sí** hemos hecho:

- Leer toda la documentación de las fases anteriores y el código real del núcleo, audio, plugins, MCP/API, puente Qt, tests, CMake y CI.
- Ejecutar la línea base de compilación/pruebas y guardar los logs en `docs/qt6-migration/phase2b0/logs/`.
- Identificar problemas concretos con referencia a archivo y línea (no suposiciones).
- Proponer una arquitectura objetivo y un plan por subfases (2B.1 a 2B.10), con alternativas, riesgos, dependencias y criterios de aceptación.

Lo que **no** hemos hecho (a propósito):

- No hemos modificado ningún archivo de código, CMake ni tests.
- No hemos implementado el daemon ni el protocolo IPC.
- No hemos tocado el formato de proyecto ni el motor de audio.
- No hemos iniciado la Fase 3 ni hemos hecho otro rediseño visual.

---

## 2. Línea base: ¿cómo sabemos de qué partimos?

Antes de tocar nada hay que saber qué funciona. En esta máquina y con este commit (`dadaad8`, rama `feature/qt6-migration`) se comprobó:

| Prueba | Resultado real | Dónde está el log |
|---|---|---|
| CTest Release (Qt) | 8 de 8 tests en verde (35,94 s) | `docs/qt6-migration/phase2b0/logs/ctest-release.txt` |
| CTest Debug (Qt) | 8 de 8 tests en verde (427,41 s) | `docs/qt6-migration/phase2b0/logs/ctest-debug.txt` |
| Suite del núcleo sobre build Qt Release | 516 checks correctos, 0 fallos, 37 suites | `core-tests-qt-release.{txt,json}` |
| Suite del núcleo sobre build core-only (sin Qt) | 516 checks correctos, 0 fallos, 37 suites | `core-tests-core-release.{txt,json}` |
| `daw.exe info` | 164 comandos, formato de proyecto 7 | `daw-info.json` |

**Idea clave:** tenemos una red de seguridad de 516 comprobaciones automáticas. Cualquier cambio de las próximas subfases debe mantenerlas en verde y añadir pruebas nuevas para lo que se construya.

### 2.1 Cómo reproducir la línea base

Abre PowerShell en la carpeta del proyecto (`C:\Users\artur\Documents\projects\DAW`):

```powershell
# 1) Configurar/build (si no están ya) los tres modos
cmake --preset windows-qt-release
cmake --build --preset qt-release --parallel 8
cmake --preset windows-qt-debug
cmake --build --preset qt-debug --parallel 8
cmake --preset windows-core-release
cmake --build --preset core-release --parallel 8

# 2) CTest Qt (necesita Qt en PATH y modo offscreen para no abrir ventanas)
$env:PATH = "C:\Qt\6.12.1\msvc2022_64\bin;$env:PATH"
$env:QT_QPA_PLATFORM = "offscreen"
ctest --test-dir build\qt-release -C Release --output-on-failure

# 3) Suite del núcleo en los dos builds (Release)
python scripts\run_tests.py --exe build\qt-release\Release\daw_tests.exe --level full --jobs 4 --report "$env:TEMP\core-qt.json"
python scripts\run_tests.py --exe build\core-release\Release\daw_tests.exe --level full --jobs 4 --report "$env:TEMP\core-core.json"

# 4) Información de herramientas y capacidades
.\build\qt-release\Release\daw.exe info
```

*Nota:* `daw.exe info` escribe JSON; en PowerShell puedes redirigirlo a un archivo. En los tests offscreen aparecen avisos de fuentes (`QFontDatabase`/`Context2D`) que son ruido conocido del entorno sin fuentes de sistema, no fallos.

---

## 3. ¿Cómo es DAWAI hoy? (dibujo mental)

Imagina DAWAI como un estudio con varias puertas de entrada:

- **GUI Qt** (`dawai-studio.exe`) para el usuario.
- **GUI Win32** (`daw-gui.exe`) heredada.
- **MCP** (`daw.exe mcp`) para agentes de IA que hablan JSON-RPC por entrada/salida estándar.
- **API JSONL** (`daw.exe serve`) para scripts y SDK.
- **CLI** (`daw render`, `daw info`, `daw script`).
- **SDK Python** que lanza un `daw.exe serve` propio.

Hoy, **cada puerta crea su propio estudio privado en memoria**:

```text
Proceso A (GUI Qt)      → su Dispatcher → su Project → su WasapiEngine
Proceso B (daw mcp)     → su Dispatcher → su Project → su WasapiEngine
Proceso C (daw serve)   → su Dispatcher → su Project → su WasapiEngine
```

El único sitio donde se encuentran es el archivo `.daw.json` en disco. Si dos procesos guardan a la vez, el último pisa al otro. Un agente MCP **no puede ver** lo que estás editando en la GUI, ni al revés. Esto ya estaba documentado en Fase 2 como limitación; la auditoría lo ha confirmado en el código.

### 3.1 El `Dispatcher`: el cerebro de cada proceso

`Dispatcher` (`src/core/Commands.hpp` / `Commands.cpp`) es el objeto que:

- Guarda el proyecto activo (`Project`) y el historial de undo/redo.
- Tiene una lista de 164 comandos (`track.create`, `midi.add_note`, `render.offline`, etc.).
- Comprueba permisos (`read`, `edit`, `delete`, `export`, `file`).
- Ejecuta el comando, actualiza el proyecto, registra una entrada en la bitácora y llama a un hook `transport.publish` para avisar al motor de audio.

Es una pieza muy valiosa porque **toda** la lógica musical pasa por ahí; la UI y los agentes no tienen caminos secretos. Pero tiene una regla no escrita: **solo puede usarlo un hilo a la vez**. No tiene candados (mutex) que protejan el proyecto. En la GUI Qt eso se cumple porque hay un hilo de control dedicado (`ControlWorker`). En otros sitios (puente de extensiones, llamadas recursivas) esa regla se rompe.

### 3.2 El motor de audio y el hilo de tiempo real

`WasapiEngine` (`src/audio/Wasapi.cpp`) habla con Windows WASAPI para reproducir sonido. Tiene un **hilo de tiempo real** (RT) que cada pocos milisegundos debe llenar el buffer de audio. Ese hilo debe ser rápido y predecible: **no puede esperar candados, ni reservar memoria, ni abrir archivos, ni destruir plugins**.

Hoy el hilo RT usa un `BlockRenderer` publicado por el hilo de control. La idea es buena (el control prepara, el audio solo renderiza), pero la implementación tiene fugas:

- El hilo RT toma un `std::mutex` en cada vuelta.
- Al publicar un proyecto nuevo, el hilo de control cierra editores de plugins bajo ese mutex y el renderer antiguo puede destruirse en el hilo RT.
- `renderBlock` y algunos efectos/plugins reservan memoria dinámicamente.
- El cierre de ventanas de plugins VST3 se hace a veces desde un hilo distinto del que las creó (Windows lo prohíbe).

**Por eso la Fase 2B propone un snapshot inmutable de audio**: el hilo de control construye un plan completo y lo publica con un intercambio atómico (sin candado); el hilo RT solo lo lee; cuando hay que retirar el plan antiguo, se destruye más tarde en el hilo de control (reclamación diferida). Es como cambiar un disco en un tocadiscos sin parar el plato: el disco viejo se saca cuando ya nadie lo está leyendo.

### 3.3 El renderer y los grafos

Hoy el renderer es monolítico: recorre pistas, cadenas de efectos, fader, envíos a buses, buses y master en un orden fijo. No hay un modelo de "nodos conectados con cables". Para Routing Grid, FX Grid y Sound Grid se propone una librería nueva (`dawgraph`) con:

- **Nodos**: piezas (oscilador, filtro, EQ, compresor, pista, bus, master...).
- **Puertos**: entradas y salidas tipadas (audio mono/estéreo, MIDI, gate, pitch, modulación...).
- **Edges (cables)**: conexiones entre puerto de salida y puerto de entrada, validadas.
- **Compilador**: revisa que el grafo sea válido, ordena los nodos, calcula latencias y crea un plan inmutable.
- **Runtime RT-safe**: ejecuta el plan sin reservar memoria ni bloquear en el hilo de audio.

---

## 4. Los problemas más importantes que encontró la auditoría

Piensa en estos hallazgos como "luces rojas" que hay que arreglar antes de compartir el núcleo. En `PHASE_2B_AUDIT.md` están todos con archivo y línea; aquí explicamos los más importantes en lenguaje llano.

### 4.1 No hay jefe compartido

No existe un proceso que sea "el dueño único" del proyecto vivo. La solución propuesta es un **daemon local headless** llamado `dawai-core`: un programa sin ventana que se queda en segundo plano, tiene el `Dispatcher` y el motor de audio, y atiende a todos los clientes por una tubería local (named pipe).

### 4.2 El contador de versiones (`stateVersion`) no sirve como revisión de verdad

Hoy `stateVersion` sube cuando un comando mutante tiene éxito, pero:

- En un lote (`system.batch`) sube por cada subcomando y al final se recoloca a un valor intermedio.
- No se puede pedir "aplica esto solo si el proyecto sigue en la revisión 42" (no existe `expectedRevision`).
- No viaja en todas las respuestas (por ejemplo, MCP no lo devuelve).
- Si un subcomando de un lote falla, el proyecto se restaura pero el motor de audio puede quedarse con el estado intermedio publicado.

**Propuesta:** una revisión (`revision`) monotónica de sesión, una sola por operación confirmada, con `expectedRevision` opcional y error `STALE_REVISION` si el proyecto cambió mientras tanto. Así un agente puede hacer un dry-run sobre la revisión 42, pedir aprobación y aplicar solo si sigue en 42.

### 4.3 Los permisos se los puede dar el propio cliente

- `daw serve` lee un campo `permissions` en cada línea JSON y **sustituye** los permisos con los que se arrancó el proceso. Un cliente podría pedir `delete` aunque el proceso se lanzara solo con `read`.
- MCP permite pasar `actor`, `confirm` y `simulate` dentro de los argumentos de la herramienta.
- El puente de extensiones abre un puerto TCP local sin contraseña mientras se ejecuta una extensión; cualquier proceso local que lo encuentre podría usarlo.
- `allowDir` (lista de carpetas permitidas) solo crece y nunca se puede revocar; además el directorio de trabajo actual está siempre permitido.

**Propuesta:** el daemon es quien decide los permisos según la sesión y el cliente; se usan named pipes con ACL (solo el usuario actual), permisos revocables, aprobaciones explícitas ligadas a una propuesta y una revisión, y límites de uso. En modo standalone se corrige igualmente la elevación de permisos de `serve`.

### 4.4 Data races y reentrancia

- `Dispatcher` no tiene locks y hay al menos dos sitios donde se le llama desde hilos distintos o recursivamente: el puente de extensiones y `system.batch`/`tutor.apply`.
- Los jobs (tareas largas) escriben `state`, `error` y `result` sin lock mientras `jobs.status` los lee → comportamiento indefinido (puede corromper texto o tumbar el proceso).
- El timeout del editor de plugins no funciona si el plugin se bloquea dentro de la llamada de la GUI, porque esa llamada retiene un mutex que el timeout necesita para despertar.

**Propuesta:** un hilo de control por sesión que ejecuta todo en orden; los jobs publican su estado de forma segura; el editor se maneja con un protocolo sin bloqueos cruzados; el puente de extensiones encola en el hilo de control en vez de llamar directamente.

### 4.5 El audio y los plugins no son todavía RT-safe

Ya lo vimos en §3.2: locks en el callback, allocs, destrucción de plugins en el hilo RT, cierre de editores en hilo incorrecto. La Fase 2B.1 debe sentar la base de snapshot inmutable/reclamación diferida y las subfases de grafos deben mantener la regla de "cero locks/allocs/IO en audio".

### 4.6 Cada cambio reconstruye todo el renderer

Hoy cualquier cambio (incluso mover el playhead o tocar un fader) hace que el hilo de control reconstruya un `BlockRenderer` nuevo: copia el proyecto, vuelve a leer los WAV, carga/activa plugins, recalcula PDC y resetea el estado. Con proyectos grandes eso es lento y provoca cortes. En `system.batch` se hace varias veces.

**Propuesta:** publicar solo lo necesario, separar cambios de proyecto de cambios de transporte, compilar grafos de forma incremental/planificada y usar snapshots inmutables. El renderer legacy se conserva mientras se valida la paridad.

### 4.7 El formato de proyecto no tiene grafos ni routing general

El formato actual es v7 y es estricto: cualquier campo desconocido se rechaza. Para guardar grafos (Routing Grid, FX Grid, Sound Grid) hay que:

- Subir a `formatVersion` 8 y aceptar 1..8 al leer.
- Definir migraciones puras por versión y fixtures de prueba.
- Validar IDs, puertos, conexiones, ciclos y límites.
- Decidir si los proyectos sin grafos se siguen guardando en v7 (recomendado) o siempre en v8.

### 4.8 Hay documentación desactualizada

Algunos documentos raíz hablan de formato v2, 78/161 comandos o 170 checks, y niegan cosas que ya existen (VST3, MP3, grabación, LUFS). No bloquea la Fase 2B, pero hay que corregirlo en las subfases de documentación. La auditoría lo deja listado.

---

## 5. La solución propuesta, explicada sin jerga

### 5.1 El daemon local `dawai-core`

Es un programa C++20 sin Qt que se ejecuta en tu máquina. Contiene:

- Un **servidor de named pipe** (una "tubería" local de Windows con permisos solo para tu usuario).
- Un **SessionManager**: crea/abre/cierra sesiones y controla quién se conecta.
- Una **sesión por proyecto**: cada sesión tiene su propio hilo de control, su `Dispatcher`, su `Project`, su motor de audio, sus jobs y su journal de eventos.
- Clientes: la GUI Qt se conecta con un `IpcTransport`; `daw.exe mcp --connect` y `daw.exe serve --connect` actúan de puente para agentes y SDK; el modo standalone actual se conserva.

### 5.2 Revisión, eventos y sincronización

Cuando un cliente hace un cambio:

1. La petición entra por el pipe y se encola en la sesión.
2. El hilo de control comprueba permisos y `expectedRevision`.
3. Ejecuta el comando en el `Dispatcher` (una transacción).
4. Asigna una nueva `revision` y calcula un **ChangeSet**: la lista de cambios por dominio (pista creada, notas modificadas, mezcla cambiada...).
5. Publica un snapshot de audio nuevo (fuera del hilo RT).
6. Añade eventos al `EventJournal` y los envía a los clientes suscritos con un número de secuencia (`seq`).
7. La GUI aplica solo los cambios recibidos a sus modelos; no recarga todo el proyecto.

Si un cliente se desconecta y vuelve, dice "me quedé en seq 120". El daemon le envía los eventos perdidos; si ya no están en el buffer, le pide que recargue un snapshot y continúe. Para reintentos seguros existe `opId`: si un cliente repite la misma operación con el mismo `opId`, el daemon devuelve la respuesta anterior sin volver a ejecutarla.

### 5.3 Seguridad y control humano/agente

- **Named pipe con ACL:** solo tu usuario puede conectarse; no se abre ningún puerto de red.
- **Permisos de servidor:** el cliente no puede auto-concederse permisos ni `confirm`. El perfil (Asesor/Copilot/Autopilot/Personalizado) se guarda en la sesión.
- **Rutas revocables:** cada permiso de carpeta tiene un id y se puede retirar.
- **Modos compartidos:** Manual / Copilot / Autopilot viven en la sesión, no en la ventana local. Todos los clientes ven el mismo modo.
- **Take Control:** el humano pasa a Manual; las nuevas mutaciones del agente se rechazan o quedan pendientes; lo que ya estaba en marcha termina de forma atómica o se cancela si es un job. No se puede parar el "pensamiento" de un agente MCP externo, solo lo que DAWAI recibe y ejecuta.
- **Aprobaciones:** en Copilot, un agente envía una propuesta; el daemon hace un dry-run, calcula el diff y la guarda. Un humano aprueba o rechaza. Al aprobar se ejecuta como un lote atómico con la revisión esperada y se puede deshacer.
- **Auditoría:** cada acción queda registrada con actor, cliente, sesión, operación y revisión. El historial/undo puede deshacer lotes de agentes.

### 5.4 Grafos modulares

Hay un solo motor (`dawgraph`) para tres experiencias:

- **Routing Grid:** cómo se conectan pistas, instrumentos, buses, envíos, sidechain y master. El grafo es el routing real que ejecuta el motor.
- **FX Grid:** efectos combinados en cadena o en paralelo (por ejemplo, Input → EQ → Compresor → Output, o Input → Splitter → Saturación/Reverb → Mixer → Output).
- **Sound Grid:** un sintetizador/sampler modular hecho de osciladores, filtros, ADSR, LFO, VCA, etc.; se guarda como un dispositivo de Device Rack.

El grafo se valida (puertos correctos, sin ciclos prohibidos, sin referencias rotas, parámetros en rango), se compila a un plan inmutable y se ejecuta en el hilo de audio sin reservar memoria ni tomar locks. Los editores visuales se dibujan con Scene Graph (un solo item C++ para nodos/cables, no miles de objetos QML) y usan el estilo A1 aprobado.

### 5.5 La biblioteca DSP compartida

Los 18 efectos internos y los instrumentos nativos actuales tienen algoritmos reales (biquads, compresión, delay, reverb, saturación, etc.) pero están mezclados con el renderer. Se propone extraerlos a `dawdsp` para que los usen el motor, FX Grid, Sound Grid, los analizadores y la futura Native Plugin Suite, sin duplicar código.

### 5.6 Líneas futuras (solo diseñadas, no implementadas en 2B)

- **Native Plugin Suite:** dispositivos nativos profesionales inspirados en la usabilidad de FabFilter, sin copiar código/marca/interfaz; futura evaluación de exportar a VST3/CLAP, no ahora.
- **Sound Intelligence:** índice local con descriptores acústicos medidos de samples, loops, presets, plugins, instrumentos y grafos; distingue medición/estimación/inferencia; nunca inventa métricas ni manda bibliotecas enteras a un LLM.
- **On-Demand Preset Intelligence:** analizar presets externos (caso Nexus 2/FXP/FXB) bajo demanda mediante render y análisis de audio; respetar licencias, no descargar SDK propietarios ni eludir protecciones; caché temporal por proyecto (prioritaria), persistente opcional o híbrida; borrar un proyecto nunca borra presets/librerías/plugins/samples externos.
- **Sound Compatibility:** evaluar compatibilidad tonal, solapamiento espectral, máscara, transitorios, estéreo, dinámica, función musical y contraste tímbrico con renders reales; separar técnica de valoración artística y no vender una puntuación heurística como garantía de calidad.

---

## 6. Archivos reales que importan en esta fase

### 6.1 Código actual que se auditó (no modificado)

| Archivo | Qué contiene | Por qué importa |
|---|---|---|
| `src/core/Project.{hpp,cpp}` | Modelo de proyecto v7, validación, serialización | Es el formato que hay que ampliar a v8 con grafos |
| `src/core/Commands.{hpp,cpp}` | `Dispatcher`, 164 comandos, hooks, historial, jobs, permisos | Es el corazón que hay que hacer transaccional y compartir |
| `src/audio/Wasapi.{hpp,cpp}` | Hilo RT WASAPI y publicación de snapshots | Aquí están los problemas de locks/ciclo de vida |
| `src/audio/Render.{hpp,cpp}` | `BlockRenderer`, mezcla, instrumentos, plugins | Es el renderer monolítico que hay que hacer modular |
| `src/audio/Effects.{hpp,cpp}` | 18 efectos internos | Base de `dawdsp` y FX Grid |
| `src/audio/NativeInstruments.{hpp,cpp}` | Catálogo de instrumentos nativos | Base de Sound Grid |
| `src/audio/Pdc.{hpp,cpp}` | Compensación de latencia actual | Hay que generalizarla por edge en grafos |
| `src/audio/Analysis.{hpp,cpp}`, `Loudness.{hpp,cpp}` | Análisis y LUFS reales | Base de Sound Intelligence y analizadores |
| `src/plugins/Vst3Host.{hpp,cpp}`, `ClapHost.{hpp,cpp}` | Hosts de plugins | Editores, latencia, aislamiento |
| `src/ai/McpServer.cpp` | MCP stdio | Cliente/proxy que hay que conectar al daemon |
| `src/main.cpp` | CLI, `serve`, `mcp`, `render`, `info`, `script` | Puntos de entrada actuales |
| `src/ui/bridge/*` | `DispatcherClient`, `ControlWorker`, `PermissionPolicy` | Puente Qt que hay que abstraer con `CommandTransport` |
| `src/ui/app/ProjectController.cpp` | Refresco de modelos | Se cambiará a eventos incrementales |
| `src/ui/app/WorkspaceState.cpp` | Persistencia de presentación | Se mantiene |

### 6.2 Archivos nuevos que creará la Fase 2B.1 (propuesta)

- `src/core/session/SessionManager.hpp/.cpp`, `ProjectSession.hpp/.cpp`, `SessionTypes.hpp`, `ChangeSet.hpp`, `EventJournal.hpp`.
- `src/ipc/Transport.hpp`, `Protocol.hpp/.cpp`, `NamedPipeTransport_Win32.hpp/.cpp`.
- `src/daemon/main.cpp` (ejecutable `dawai-core`).
- `src/client/CoreClient.hpp/.cpp`.
- Tests nuevos en `tests/` y documentación `SHARED_CORE_ARCHITECTURE.md`, `IPC_PROTOCOL.md`, `PHASE_2B1_REPORT.md`, `LEARNING_GUIDE_PHASE_2B1.md`.

### 6.3 Documentos de esta fase 2B.0

- `docs/qt6-migration/PHASE_2B_AUDIT.md` — informe de auditoría.
- `docs/qt6-migration/PHASE_2B_IMPLEMENTATION_PLAN.md` — plan de todas las subfases.
- `docs/qt6-migration/LEARNING_GUIDE_PHASE_2B0.md` — esta guía.
- `docs/qt6-migration/phase2b0/logs/` — logs de línea base.
- `docs/qt6-migration/MIGRATION_PLAN.md` — roadmap actualizado.

---

## 7. ¿Cómo fluirá un comando en la arquitectura objetivo?

```text
Usuario/agente
   │  (1) petición: command + params + expectedRevision + opId
   ▼
Cliente (GUI Qt / proxy MCP / proxy API / SDK)
   │  (2) named pipe local (JSON con longitud)
   ▼
dawai-core → SessionManager → cola del hilo de control de la sesión
   │
   ├─ (3) comprobar sesión/cliente/permisos/approval/expectedRevision
   ├─ (4) Dispatcher::execute (tx atómica, sin reentradas)
   ├─ (5) diff antes/después → ChangeSet + nueva revision
   ├─ (6) compilar snapshot de audio → publicar (lock-free; RT lo adopta al bloque siguiente)
   ├─ (7) añadir eventos al EventJournal + responder al cliente
   └─ (8) enviar eventos a todos los suscriptores (GUI, agente, etc.)
   │
   ▼
Clientes aplican patches incrementales o piden snapshot si hay gap
```

El hilo de audio nunca aparece en los pasos 1–8 salvo el intercambio atómico de snapshot: solo ejecuta el plan compilado, sin locks ni memoria dinámica.

---

## 8. Cómo depurar y probar en esta fase (sin daemon todavía)

### 8.1 Ver la línea base del núcleo

```powershell
python scripts\run_tests.py --exe build\qt-release\Release\daw_tests.exe --level full --jobs 4
```

Si algo falla, el script imprime qué shard/suite falló; puedes ejecutar una suite concreta:

```powershell
.\build\qt-release\Release\daw_tests.exe --list
.\build\qt-release\Release\daw_tests.exe --only batch,persistence
```

### 8.2 Ver los tests Qt

```powershell
$env:PATH = "C:\Qt\6.12.1\msvc2022_64\bin;$env:PATH"
$env:QT_QPA_PLATFORM = "offscreen"
ctest --test-dir build\qt-release -C Release --output-on-failure
```

### 8.3 Probar el CLI/API actuales

```powershell
# Ver capacidades y comandos
.\build\core-release\Release\daw.exe info

# API JSONL interactiva (sin audio para no abrir dispositivo)
@'
{"id":1,"command":"track.create","params":{"kind":"midi","name":"Prueba"},"permissions":["read","edit"]}
{"id":2,"command":"project.get"}
'@ | .\build\core-release\Release\daw.exe serve --no-audio
```

Observa en la respuesta el `stateVersion` y que cada proceso `serve` empieza con su propio proyecto vacío. Esa es la limitación que resuelve el daemon.

### 8.4 Problemas típicos y cómo diagnosticarlos

| Síntoma | Causa probable | Solución |
|---|---|---|
| `ctest` no encuentra Qt | Qt no está en `PATH` | Añade `C:\Qt\6.12.1\msvc2022_64\bin` (como en los comandos) |
| Avisos `QFontDatabase: Cannot find font directory` o `Context2D ... Inter` en offscreen | Entorno de tests sin fuentes del sistema; no es fallo | Ignorar; las capturas reales sí renderizan Inter |
| `daw.exe info` sale “raro” en PowerShell | Es JSON UTF-16/redirecciones de PowerShell | Redirige a archivo y ábrelo, o usa `cmd /c` |
| Suite `recording` tarda o se salta | Depende de dispositivo de entrada real; se omite si no hay | Normal; documentado en los tests |
| Un test falla tras cambiar el núcleo | Cambio de semántica o de formato | Ejecuta `run_tests.py --only <suite>` y revisa el log; no lo ignores |
| `dawai-studio` no arranca sin audio | WASAPI no disponible en el entorno | Usa `--no-audio` o `--smoke-test`; los tests usan audio desactivado |

**Cuando exista el daemon (2B.1):** se añadirán logs con `--log`, herramientas de cliente (`CoreClient`/`daw`), tests que levantan el proceso real con un pipe temporal, y utilidades para inspeccionar sesiones/eventos. Esta guía se ampliará en `LEARNING_GUIDE_PHASE_2B1.md`.

---

## 9. Conceptos técnicos explicados en sencillo

- **Proceso:** un programa en ejecución con su propia memoria. `dawai-studio.exe` y `daw.exe` son procesos distintos; no comparten variables.
- **Daemon:** programa sin interfaz que queda ejecutándose en segundo plano para dar servicio a otros programas.
- **Headless:** funciona sin ventana ni interfaz gráfica.
- **IPC (comunicación entre procesos):** mecanismo para que dos procesos se hablen. Aquí: **named pipe** de Windows.
- **Named pipe:** una tubería con nombre que vive en el sistema operativo; dos procesos abren extremos y se envían bytes. Con ACL se limita quién puede abrirla.
- **ACL (Access Control List):** lista de permisos de Windows que dice qué usuarios pueden acceder a un objeto (la tubería).
- **JSON-RPC / JSONL:** protocolos de texto con JSON; uno pide y otro responde. MCP usa JSON-RPC; `daw serve` usa una línea JSON por petición/respuesta.
- **Hilo (thread):** una línea de ejecución dentro de un proceso. Varios hilos comparten memoria, por eso hay que sincronizarlos.
- **Mutex / lock:** candado para que dos hilos no toquen lo mismo a la vez. Si el hilo de audio espera un candado, puede saltar el sonido.
- **Data race:** dos hilos acceden al mismo dato sin sincronización y al menos uno escribe; el resultado es indefinido.
- **Reentrancia:** una función que llama a otra que vuelve a entrar en la primera antes de terminar; puede romper invariantes.
- **Snapshot inmutable:** una copia completa del estado que no se modifica; se publica una nueva y se deja de usar la vieja.
- **Reclamación diferida:** no destruir un objeto viejo mientras el hilo de audio pueda estar usándolo; esperar a que el hilo de audio confirme que ya no lo usa y destruirlo en el hilo de control.
- **Tiempo real (RT):** en audio, un hilo que debe entregar muestras en un plazo fijo sin bloquearse ni reservar memoria.
- **Revisión (`revision`):** número que identifica una versión confirmada del estado de la sesión/proyecto.
- **Seq:** número de secuencia de los eventos de una sesión para poder reanudar sin perder ni duplicar.
- **ChangeSet:** conjunto de cambios de una operación, agrupados por dominio (pistas, notas, mezcla...).
- **expectedRevision / STALE_REVISION:** "solo aplica si el proyecto sigue en la revisión X"; si no, se rechaza limpiamente.
- **Idempotencia / `opId`:** si una petición se reintenta con el mismo identificador, se devuelve el resultado anterior en vez de ejecutarla dos veces.
- **Backpressure:** cuando un cliente es lento, no dejar que su cola crezca sin límite; limitar y/o resincronizar.
- **Snapshot / resync:** si un cliente se perdió eventos, se le envía una foto completa del estado y continúa desde ahí.
- **Grafo / nodo / puerto / edge:** un grafo es un conjunto de piezas (nodos) conectadas por cables (edges) entre entradas y salidas (puertos).
- **PDC (Compensación de retardo):** si una rama tarda más (por un plugin o lookahead), se retrasan las demás para que suenen alineadas.
- **Compilador de grafo:** revisa el grafo, calcula orden de proceso, buffers y latencias, y produce un plan listo para ejecutar.
- **Voice stealing:** cuando llegan más notas de las que caben en la polifonía, reutilizar la voz más antigua/adecuada con un fundido para que no haga clic.
- **PolyBLEP / anti-aliasing:** técnicas para que osciladores de onda cuadrada/sierra no generen ruido de aliasing.
- **DSP:** procesamiento digital de señal (filtros, compresores, reverb...).
- **Sound Intelligence:** índice local que describe sonidos por características acústicas medidas para que la IA elija por sonido y no solo por nombre.
- **Tutor local vs LLM:** el tutor actual es un motor de reglas determinista; no es un modelo de lenguaje. Un proveedor LLM externo/local es opcional y no se implementa en 2B.

---

## 10. Ejercicios sencillos (sin tocar código)

### Ejercicio 1 — Comprobar que dos procesos no comparten proyecto

1. Abre una terminal y ejecuta `daw.exe serve --no-audio`.
2. Envía `{"id":1,"command":"track.create","params":{"kind":"midi","name":"Pista A"},"permissions":["read","edit"]}` y luego `{"id":2,"command":"track.list"}`. Verás una pista.
3. Cierra esa terminal y abre otra; repite `track.list` en un `serve` nuevo. Está vacío.
*Objetivo:* entender por qué hace falta un daemon compartido.

### Ejercicio 2 — Observar la limitación de `permissions` en `serve`

1. Lanza `daw.exe serve --no-audio --allow read`.
2. Envía un `track.create` **sin** campo `permissions` → debe fallar con `PERMISSION_DENIED`.
3. Envía el mismo `track.create` **con** `"permissions":["read","edit"]` → verás que funciona. Eso es la brecha SEC-1 que hay que corregir en 2B.1/2B.2.
*Objetivo:* entender que un contrato de seguridad no puede confiar en lo que el cliente se autoconcede.

### Ejercicio 3 — Leer un test de lote y pensar cómo falla

1. Abre `tests/tests.cpp` y busca `testBatchAtomic` (alrededor de la línea 192).
2. Localiza qué se comprueba del `system.batch` (atomicidad del proyecto).
3. En el código (`src/core/Commands.cpp`, `executeBatch`, alrededor de la línea 1116) busca `afterMutation()` dentro de `execute()` y al final del lote. ¿Cuántas veces se publica un lote de 3 subcomandos? ¿Qué pasa si el tercero falla?
*Objetivo:* aprender a relacionar un test con una carencia: aunque el test pase, puede haber un fallo de publicación no cubierto.

### Ejercicio 4 — Leer la lista de suites y qué cubre cada una

1. Ejecuta `.\build\qt-release\Release\daw_tests.exe --list`.
2. Elige 3 suites (`batch`, `pdc`, `sound-intel`) y mira su función en `tests/tests.cpp`.
3. Anota qué pruebas nuevas añadirías para: `expectedRevision` obsoleta, dos clientes, un grafo inválido y un swap durante reproducción.
*Objetivo:* pensar como auditor: qué falta y cómo se demuestra.

### Ejercicio 5 — Inspeccionar el formato de proyecto real

1. Abre `tests/fixtures/phase2_demo.daw.json` (es un proyecto v7 real).
2. Busca `"formatVersion"`, `"project"`, `"tracks"`, `"midiClips"`, `"notes"`.
3. Imagina dónde encajaría un objeto `"graphs": [{ "id": ..., "kind": "sound", "nodes": [...], "edges": [...] }]`. ¿Qué validaciones necesitarías? ¿Qué pasaría si un build antiguo intenta abrir ese archivo?
*Objetivo:* entender por qué hay que versionar el formato y mantener lectores antiguos.

### Ejercicio 6 — Medir el coste de un comando

1. Cronometra la suite completa del núcleo: `python scripts\run_tests.py --exe build\qt-release\Release\daw_tests.exe --level full --jobs 1`.
2. Piensa por qué `Dispatcher::executeInternal` hace `preSnap = snapshot()` (serializar todo el proyecto) incluso en un `track.list` (lectura), y cómo lo cambiarías sin romper el rollback.
*Objetivo:* entender la diferencia entre "funciona" y "escala".

### Ejercicio 7 — Escribir (en papel) un protocolo de handshake

1. Diseña 3 mensajes JSON para que un cliente se conecte al daemon: uno de saludo, una respuesta de bienvenida y una petición de comando.
2. Incluye versión de protocolo, id de petición, `sessionId` y `expectedRevision`.
3. ¿Qué error devolverías si el cliente pide una versión de protocolo no soportada?
*Objetivo:* practicar el diseño de contratos versionados.

---

## 11. Preguntas típicas de entrevista técnica (con respuesta orientativa)

1. **¿Por qué no basta con que la GUI y `daw mcp` guarden y lean el mismo `.daw.json`?**
   Porque no hay atomicidad entre ediciones concurrentes, no hay notificaciones semánticas ni revisión base, el último que guarda pisa al otro, no se comparte undo/redo ni permisos/confirmaciones, y los jobs/cancelaciones son por proceso.
2. **¿Por qué un hilo de control por sesión en lugar de proteger el `Dispatcher` con un mutex?**
   Porque el `Dispatcher` tiene operaciones compuestas, handlers largos, hooks al motor e historial; un mutex no resuelve reentrancia ni orden de eventos y puede bloquear audio/UI. Un dueño único que serializa peticiones da orden total, sin locks en la lógica y eventos deterministas.
3. **¿Diferencia entre `revision` y `seq`?**
   `revision` identifica una versión confirmada del estado (se usa para conflictos `expectedRevision`); `seq` numera cada evento/notificación para reanudar la suscripción y detectar huecos. Varios eventos pueden compartir la misma `revision`.
4. **¿Qué es un snapshot inmutable y cómo se cambia sin cortar el audio?**
   Es un plan/estado de solo lectura publicado por el hilo de control. El hilo de audio lee un puntero atómico y adopta el nuevo snapshot en una frontera de bloque; el antiguo no se destruye hasta que el audio confirma que ya no lo usa (handshake de epoch), y se libera en el hilo de control. Así no hay locks ni destructores en RT.
5. **¿Por qué es peligroso llamar `closeAllEditors()` al publicar un proyecto nuevo?**
   Porque el hilo de audio puede estar renderizando con el renderer antiguo y sus plugins; cerrar/liberar el editor o el plugin a la vez es una data race/crash, y además `DestroyWindow` debe ejecutarse en el hilo que creó la ventana.
6. **¿Cómo evitarías que un agente aplique una propuesta si el usuario editó mientras tanto?**
   El agente hace dry-run sobre `revision N`; la propuesta guarda `baseRevision=N`; al aprobar se envía con `expectedRevision=N`; si la revisión actual no es N, el daemon devuelve `STALE_REVISION` sin ejecutar nada. El humano puede re-evaluar la propuesta.
7. **¿Qué es `opId` y cuándo se usa?**
   Es un identificador de operación para reintentos idempotentes. Si el cliente no recibió la respuesta por una desconexión y reenvía la misma petición con el mismo `opId`, el servidor devuelve la respuesta cacheada en vez de aplicar el cambio dos veces.
8. **¿Por qué un named pipe con ACL y no un servidor HTTP local?**
   Porque por defecto no queremos exponer red; el pipe es local, se protege con la ACL del usuario de Windows y evita abrir puertos/peticiones remotas. HTTP/loopback/TLS, si alguna vez se necesita, sería opt-in explícito y con autenticación.
9. **¿Qué debe tener un nodo de grafo para ser usable por humanos y agentes?**
   Un tipo estable/versionado, puertos tipados, parámetros con unidad/rango/defecto, capacidades (polifonía, latencia, offline), estado serializable, documentación y validación de conexiones; todo expuesto por API/MCP (`graph.describe`, `list_node_types`).
10. **¿Cómo se calcula el PDC en un grafo con ramas paralelas?**
    El compilador recorre el DAG, calcula la latencia acumulada de cada nodo/rama (lookahead de compresores, plugins, predelay de reverb, etc.) y añade líneas de retardo a las ramas más rápidas para alinearlas en el punto de suma; si cambia la topología en reproducción, se recalcula y se aplica con transición suave.
11. **¿Cómo se distingue una medición acústica de una estimación en Sound Intelligence?**
    Cada descriptor guarda procedencia: `measured` (calculado directamente de la señal, p. ej. RMS, bandas, true peak), `estimated` con confianza (p. ej. BPM/tonalidad/rol sugerido) o `inferred` (etiqueta inferida); además guarda método y versión del extractor para poder recalcular.
12. **¿Por qué no se puede prometer que "Take Control" detenga a un agente MCP externo?**
    Porque el razonamiento del agente ocurre fuera de DAWAI; solo se pueden controlar las peticiones que llegan al daemon y se ejecutan en él. Take Control impide nuevas mutaciones no autorizadas y cancela trabajos cooperativamente, pero no puede parar el proceso mental remoto.
13. **¿Qué probarías para asegurar que un cambio de grafo durante la reproducción no produce glitches ni corrupción?**
    Un test con backend de audio/reloj simulado o real que publica un grafo nuevo a mitad de bloque, verifica que el hilo de audio adopta el snapshot en frontera de bloque, que no hay allocs/locks en el callback (instrumentación), que la posición de transporte se conserva, que no se destruyen objetos en RT, que la salida es finita y sin discontinuidades fuertes, y que el grafo viejo se libera en el hilo de control.

---

## 12. Qué sigue

1. **Leer y aprobar** `PHASE_2B_AUDIT.md` y `PHASE_2B_IMPLEMENTATION_PLAN.md`, y confirmar las decisiones abiertas de la auditoría (§7): ciclo de vida del daemon, named pipe, correcciones de seguridad, editores de plugins en headless, política de formato v8/routing y alcance de editores visuales modulares.
2. Tras la aprobación, ejecutar **solo la Fase 2B.1 (Shared Core Daemon)**: daemon local, named pipe, sesión/hilo de control, transacción mínima, CoreClient, tests, informe y guía de aprendizaje propios.
3. No avanzar a 2B.2 ni a Fase 3 hasta completar y revisar 2B.1.

La Fase 2B.0 termina aquí: **auditoría hecha, plan escrito, sin tocar el código, esperando tu decisión.**
