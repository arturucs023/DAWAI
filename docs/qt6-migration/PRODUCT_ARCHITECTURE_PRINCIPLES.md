# PRODUCT_ARCHITECTURE_PRINCIPLES — Principios arquitectónicos definitivos de DAWAI

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Estado (actualizado 2026-12-18 tras Fase 2B.4):** documento estratégico aprobado como guía para la evolución del producto. La Fase 2 de la migración Qt implementó el puente/presentación (`PHASE_2_REPORT.md`); la **Fase 2A fue aprobada por el usuario** (dirección A1 Modular Dark por defecto; A2/A3 seleccionables; sin otro rediseño). **Fases 2B.0, 2B.1, 2B.2 y 2B.3 ejecutadas y aprobadas**: daemon `dawai-core`, sesión compartida entre clientes y Live Agent Follow de presentación. **Fase 2B.4 (Modular Graph Engine) ejecutada el 2026-12-18 y pendiente de aprobación**: existen `dawgraph` (C++20 sin Qt, validación/compilador/runtime RT-safe, subgrafos/presets/serialización propia, publicación con reclamación diferida) y `dawdsp` mínimo, con 23 nodos nativos reales y contratos de descriptores para agentes; en 2B.5 se integra el RoutingGraph en `Project` v8, motor WASAPI/render offline, MCP/API/CLI/SDK y Qt (Routing Grid); `dawgraph` sigue siendo base para FX/Sound Grid (2B.6–2B.8). No existen todavía Musical/Sound/Vocal Intelligence, Vocal Production, Native Plugin Suite profesional, indexación inteligente de recursos, integración LLM obligatoria, evolución genre-agnostic completa ni Fase 3. El formato de proyecto es **v8** (se escribe v7 si no hay perdida); los `GraphDocument` independientes usan `schemaVersion: 1`. Las subfases 2B.6–2B.10 y la Fase 3 requieren aprobación explícita. **Actualizacion 2B.5 (2026-12-18):** Routing Grid ejecutada y pendiente de aprobacion: `Project.routing` es la fuente unica de enrutamiento (formato v8; v7 si no hay perdida), integrada en `BlockRenderer`/WASAPI/render offline con PDC, sidechain, hot params/crossfade y niveles reales; 180 comandos (`+16 routing.*`), Routing Grid Qt sobre Scene Graph reutilizable y Live Follow con `EditorTarget::RoutingGrid`. No se han iniciado 2B.6-2B.10 ni Fase 3.
- **Relación con otros documentos:** `MIGRATION_PLAN.md` (plan de migración visual/técnica y roadmap 2B/9–12), `COMMUNICATION_DIAGRAM.md` (diagramas y evaluación de clientes concurrentes), `GENRE_AGNOSTIC_EVOLUTION.md`, `RESOURCE_INTELLIGENCE_ARCHITECTURE.md`, `AI_INTEGRATION_FUTURE.md`, `PHASE_0_AUDIT.md`, `PHASE_1_REPORT.md`, `PHASE_2_REPORT.md`, `PHASE_2A_REPORT.md`, `PHASE_2B_AUDIT.md`, `PHASE_2B_IMPLEMENTATION_PLAN.md`, `MODULAR_GRAPH_ARCHITECTURE.md`, `MODULAR_DSP_ARCHITECTURE.md`, `GRAPH_NODE_DESCRIPTOR_SPECIFICATION.md`, `GRAPH_SERIALIZATION_SPECIFICATION.md`, `GRAPH_RUNTIME_AND_LATENCY.md`, `MUSICAL_INTELLIGENCE_ARCHITECTURE.md`, `VOCAL_PRODUCTION_ARCHITECTURE.md`, `VOCAL_INTELLIGENCE_ARCHITECTURE.md`, `NATIVE_PLUGIN_SUITE_FUTURE.md`.

---

## 1. Filosofía definitiva del producto

DAWAI no es un DAW convencional con funciones de inteligencia artificial añadidas. Es una **infraestructura de producción musical diseñada para ser operada completamente por agentes de IA**, con una interfaz gráfica profesional para el control manual. La GUI es una vía de acceso más, no el centro del sistema.

### 1.1 AI-Native

- **Todas las operaciones musicales deben poder realizarse programáticamente** a través del contrato del `Dispatcher` (registro de comandos, validación, permisos, errores estables, `stateVersion`, transacciones y bitácora). Hoy son 164 comandos únicos y cada nueva capacidad debe nacer como comando (o extensión aditiva del contrato) con esquema y pruebas antes de tener UI.
- La paridad GUI/API/MCP/SDK/CLI es una invariante: la UI no dispone de atajos internos que un agente no pueda invocar; los agentes no tienen privilegios que la UI no pueda auditar.
- Las operaciones deben ser **verificables y componibles**: `simulate` (dry-run), `system.batch` atómico, undo/redo, historial de actividad y trabajos con progreso/cancelación (`jobs.*`).
- Los agentes trabajan mejor con **herramientas musicales de alto nivel parametrizables** (composición, ritmo, armonía, diseño sonoro, arrangement, mezcla, mastering, análisis) que con miles de microcomandos; el contrato debe ofrecer ambas capas sin duplicar lógica.

### 1.2 Model-Agnostic

- **Independencia absoluta de proveedor y modelo de IA.** El núcleo, el motor, el dispatcher y la experiencia de producción no dependen de ningún LLM, API externa, modelo local concreto ni credenciales.
- La IA es un **cliente opcional** del contrato: cualquier agente compatible con MCP/API/SDK o un futuro proveedor integrado (API externa o modelo local) utiliza las mismas herramientas. La integración nativa de proveedores LLM será opcional y desconectable (ver `AI_INTEGRATION_FUTURE.md`).
- El tutor actual (`tutor.ask`/`tutor.apply`) es un motor de reglas local y determinista, no un LLM; debe presentarse como tal. No se mezcla la lógica determinista del tutor con integraciones de modelos externos.
- La generación procedural existente (`midi.generate_*`, `sound.analyze_samples`, etc.) es determinista y local; no presupone modelos de IA.

### 1.3 Genre-Agnostic

- **Capacidad de producir cualquier género musical sin productores específicos por género.** DAWAI proporciona primitivas musicales universales y parametrizables; el conocimiento creativo y estilístico procede principalmente del agente/modelo elegido por el usuario.
- El productor de reggaetón actual (`examples/reggaeton_producer.py` y su base de conocimiento) se conserva como **prueba de concepto y banco de pruebas**, no como arquitectura obligatoria a replicar por género. Ver `GENRE_AGNOSTIC_EVOLUTION.md`.
- Se evitan: un productor independiente por género, datasets obligatorios, bases de conocimiento gigantes, miles de patrones hardcodeados, dependencias obligatorias de modelos y descargas masivas de recursos.

### 1.4 Resource-Aware

- La IA debe poder **descubrir, consultar y seleccionar recursos locales** (samples, loops, instrumentos nativos, plugins VST3/CLAP, presets, efectos, recursos MIDI, características acústicas y capacidades reales del motor) mediante filtros, rasgos medidos, similitud y búsquedas selectivas.
- Nunca se envían bibliotecas completas al contexto de un LLM: se consultan índices locales y se devuelven referencias/resúmenes acotados; se priorizan operaciones por lotes y herramientas de alto nivel para reducir tokens. Ver `RESOURCE_INTELLIGENCE_ARCHITECTURE.md`.

### 1.5 Fully Editable

- **Toda producción generada por una IA es editable manualmente.** Los agentes solo crean entidades reales del proyecto (pistas, clips, notas, automatizaciones, efectos, envíos) con ids estables; no hay blobs opacos ni estados paralelos.
- Las operaciones de agentes se agrupan en lotes atómicos (`system.batch`), quedan atribuidas en la bitácora (`actor`) y son deshacibles. Cualquier resultado debe poder abrirse, editarse, guardarse y reproducirse con los mismos comandos que usa la UI.

### 1.6 Headless-First

- **Funcionamiento completo sin necesidad de iniciar la GUI:** el núcleo (`dawlib`), el render offline, el dispatcher, MCP, API JSONL, CLI y SDK no dependen de Qt ni de la interfaz gráfica. La compilación `core-only` sin Qt es obligatoria y se mantiene en CI.
- La GUI Qt es un cliente de presentación; no implementa lógica musical y no es requisito para pruebas, render, agentes ni automatización. Los tests del núcleo se ejecutan sin Qt.

### 1.7 Local-First

- **El motor y las operaciones musicales funcionan localmente**: proyecto, audio, plugins, biblioteca, aprendizaje y trabajos corren en la máquina del usuario sin requerir red ni servicios externos.
- Los datos del usuario (proyectos, bibliotecas, progreso de aprendizaje, preferencias) viven localmente; `DAWAI_LIBRARY_DB` y `DAWAI_LEARN_PROGRESS` se ubican en `QStandardPaths::AppDataLocation` en la app Qt (respetando variables de entorno existentes). La sincronización/cloud no es requisito del núcleo.
- Cualquier integración externa (LLM por API) es opcional, explícita, con consentimiento y gestión segura de credenciales; los modelos locales son una vía de primera clase.

---

## 2. Arquitectura compartida: un solo núcleo musical, múltiples vías de acceso

### 2.1 Estado actual (Fase 2)

- **Núcleo único:** `dawlib` contiene `Project` (única fuente de verdad), `Dispatcher` (validación, permisos, confirmación, dry-run, lotes atómicos, historial, bitácora, jobs), motores de audio/plugins y los servidores MCP/API. No existe un segundo motor musical ni lógica musical en QML.
- **Vías de acceso actuales:** CLI (`daw`), API JSONL (`daw serve`), MCP stdio (`daw mcp`), SDK/extensiones (procesos que hablan JSONL/MCP), GUI Win32 legacy y la nueva GUI Qt (Fase 2): QML → controladores/modelos → `DispatcherClient` → `ControlWorker` en hilo de control → `Dispatcher`/`WasapiEngine` → hilo RT de audio.
- **Aislamiento por proceso:** cada ejecutable (`daw.exe`, `daw-gui.exe`, `dawai-studio.exe`) crea **su propia instancia de `Dispatcher`** y su propio `Project` en memoria. La única comunicación entre ellos es el archivo `.daw.json` en disco (guardar/cargar manualmente). `events.subscribe/poll` y `activity.list` operan sobre la bitácora de la instancia local, no entre procesos.
- **En la GUI Qt (Fase 2):** el `Dispatcher` y `WasapiEngine` viven en un `QThread` de control dedicado (`ControlWorker`), con cola de eventos priorizada, coalescencia de solicitudes, cancelación cooperativa de pendientes, permisos mínimos y `allowDir` explícito; el hilo GUI solo usa modelos y callbacks. Esto prepara el terreno para un futuro cliente IPC, pero **no existe todavía transporte entre procesos**.

### 2.2 Evaluación: ¿pueden un cliente MCP externo y la GUI operar sobre el mismo proyecto activo?

**No.** Hoy no es posible que un cliente MCP externo (`daw.exe mcp`) y la GUI (Win32 o Qt) operen simultáneamente sobre el mismo proyecto activo en memoria:

1. Cada proceso tiene su propio `Dispatcher` y su propio `Project`; no hay propietario único compartido ni servicio al que conectarse.
2. `daw serve` y `daw mcp` no exponen un protocolo de conexión para clientes (son servidores de su propio proceso, no un daemon compartido).
3. No existe flujo de eventos incremental entre procesos (solo `stateVersion` local y bitácora local); un cambio externo no notifica a la GUI.
4. El historial undo/redo es por proceso; no hay pila compartida ni atribución entre clientes.
5. Los clientes MCP/API externos que editen el mismo archivo `.daw.json` compiten por última escritura (last-writer-wins) y pueden pisar cambios; no hay bloqueo, revisión base ni fusión.
6. Los permisos y `allowDir` se conceden por proceso y no se pueden delegar ni revocar centralmente.
7. La cancelación de operaciones largas (`jobs.cancel`) solo aplica al proceso que lanzó el trabajo.

Esta limitación es **de arquitectura del núcleo/servicio**, no de la GUI Qt. La Fase 2 no la resuelve ni debe simularla (no se añade un "MCP embebido" falso en QML). Los clientes externos pueden trabajar de forma **secuencial** sobre archivos del proyecto (un agente genera/edita y guarda; luego la GUI lo carga), pero no concurrentemente sobre el mismo estado vivo. Ver alternativas y solicitud de aprobación en `COMMUNICATION_DIAGRAM.md` y §2.4.

### 2.3 Lo que la Fase 2 sí aporta a la arquitectura compartida

- **Contrato de comandos independiente del transporte:** las solicitudes son `(command, params JSON, contexto de permisos, opciones)` y las respuestas `(ok, result JSON, error, stateVersion, duración)`. Ese mismo sobre es el que usan la API JSONL/MCP y el que puede viajar por IPC sin duplicar lógica.
- **Hilo de control único y serialización:** un solo lugar ejecuta el `Dispatcher`; las prioridades/coalescencia/cancelación de pendientes y el cierre limpio están resueltos para el cliente en proceso.
- **Estado de presentación desacoplado:** modelos `QAbstractItemModel` + controladores no tocan el `Project`; el refresco es por dominio y respeta generaciones/epochs (respuestas obsoletas ignoradas).
- **Manejo de errores homogéneo:** códigos estables del dispatcher → toasts/estado, sin éxito fingido.
- **Permisos mínimos y confirmación explícita:** política centralizada (`PermissionPolicy`) reutilizable como base para sesiones IPC/agentes.
- **Núcleo intacto y headless:** `dawlib`, MCP/API/CLI/SDK no se modificaron; la suite de 516 checks sigue verde y la compilación core-only no depende de Qt.

### 2.4 Qué requiere el proyecto compartido en vivo (para aprobación futura; NO implementado en Fase 2)

| Capacidad | Estado actual | Propuesta futura (requiere aprobación + tests) |
|---|---|---|
| Propiedad y ciclo de vida del Dispatcher | Uno por proceso | **Daemon local headless** (`dawai-core`/servicio) dueño de uno o varios `Dispatcher` por proyecto abierto; la GUI se conecta como cliente; modo embebido en proceso se conserva para uso offline/standalone |
| Serialización concurrente | `Dispatcher` no thread-safe, ejecutado en un único hilo de control por proceso | Un único hilo de control por proyecto en el daemon; todas las conexiones encolan solicitudes; orden total de comandos |
| Sincronización agentes externos ↔ GUI | Inexistente (solo archivos) | Protocolo IPC local autenticado (named pipe Windows con ACL de usuario / loopback opcional) con solicitudes y **flujo de eventos** por suscripción |
| Notificaciones incrementales | `stateVersion` local + bitácora; sin push ni parches | `revision` monotónica + `ChangeSet` por tópicos (project/track/clip/notes/mixer/transport/library/jobs/engine) con seq reanudable; modelos GUI aplican parches; agentes se suscriben |
| Revisiones y conflictos | Sin control de concurrencia entre procesos | Precondición opcional `expectedRevision` en comandos/lotes; GUI y agentes envían su revisión base; si es obsoleta → `CONFLICT_STALE` y recarga/re-dry-run; previews locales optimistas con commit revisado |
| Undo/redo coherente entre clientes | Pila por proceso | Pila única en el daemon con entradas atribuidas a `actor`/sesión; acciones de agentes como lote atómico deshacible por el usuario; política de undo global vs selectivo a decidir y probar |
| Cancelación de operaciones prolongadas | `jobs.*` local (render.wav/mp3/analysis.wav); comandos síncronos no cancelables | `jobs.*` con progreso/cancelación por `jobId` a través del protocolo; ampliar kinds (p. ej. render.master) de forma aditiva; cancelación cooperativa de solicitudes en cola por id |
| Seguridad y permisos | `CallContext` por proceso; `allowDir` sin revocación | Identidad de conexión + perfil de permisos (asesor/copiloto/personalizado), handshake de versión/capacidades, confirmación destructiva con token explícito de la sesión, concesión de rutas por sesión con revocación, rate-limit, auditoría por actor/conexión; pipe local solo usuario actual; sin exposición de red por defecto |
| Hilo de audio vs control | Audio RT en hilo propio de `WasapiEngine`; control en worker; QML nunca en audio | El daemon es dueño del motor y su hilo RT; el hilo RT sigue aislado (solo render desde snapshots); telemetría por atómicos y publicación acotada por eventos; los clientes nunca tocan el motor |
| Motor sin Qt / Headless | `core-only` y suites sin Qt | El daemon y todo el protocolo viven en C++20 sin Qt; Qt solo aporta el cliente visual |

**Alternativas evaluadas (detalle en `COMMUNICATION_DIAGRAM.md`):** (A) daemon local headless como núcleo compartido — recomendado y coherente con Headless-First/AI-Native; (B) servidor embebido en la GUI con attach de agentes — útil como paso intermedio pero subordina la sesión compartida a que la GUI esté abierta; (C) sincronización por archivo/eventos — insuficiente (sin atomicidad, permisos, undo ni notificaciones); (D) statu quo — solo aceptable para sesiones aisladas. La **auditoría 2B.0** (`PHASE_2B_AUDIT.md`) verificó el estado real del código y los riesgos P0 (Dispatcher no thread-safe/reentrante, `stateVersion` sin precondiciones, permisos auto-declarados, RT no seguro, renderer reconstruido entero, ausencia de `CommandTransport`), y el **plan 2B** (`PHASE_2B_IMPLEMENTATION_PLAN.md`) detalla cómo construir A por subfases (2B.1 daemon/IPC → 2B.2 sincronización → 2B.3 Live Follow → 2B.4–2B.8 grafos modulares/API → 2B.9 control humano/agente → 2B.10 validación), con named pipes locales/ACL, revisión/ChangeSets, snapshots inmutables RT-safe y cambios aditivos/estructurales acotados. **Nada de esto está implementado aún; cualquier cambio en el núcleo requiere aprobación explícita y se hará de forma aditiva o estructural controlada, con pruebas de contrato para todos los clientes.**

---

## 3. Identidad provisional y centralización

DAWAI es un nombre provisional. **No se cambia todavía.** Para que un futuro renombrado no rompa proyectos, API/MCP/SDK, configuraciones, identificadores internos ni bibliotecas del usuario, se establece:

1. **Separación nombre visible vs identificadores estables.** Los identificadores persistidos (formato de proyecto `.daw.json`/`formatVersion`, nombres de comandos `categoria.accion`, campos JSON, claves de entorno `DAWAI_LIBRARY_DB`/`DAWAI_LEARN_PROGRESS`, DB de biblioteca, formato de progreso de Learning, protocolo MCP/API, nombres de extensiones) se consideran **contratos compatibles** y no se cambian al renombrar la marca.
2. **Punto único de identidad (a introducir en Fase 3+):** un módulo `Identity` en C++ (`src/ui/app/Identity.hpp` o equivalente en el núcleo para CLI/MCP) con `productName`, `productSlug`, `companyName`, `applicationId`, `settingsOrganization`, `settingsApplication`, `dataDirName`, `projectExtension`, `mcpServerName`, `apiVersion`; CMake define los valores una sola vez (`DAWAI_PRODUCT_NAME`, `DAWAI_ORG_NAME`, etc.) y QML los recibe vía `AppController`/propiedades (`app.productName`, `app.version`). Hoy hay literales repartidos («DAWAI», «DAWAI Studio», organización `DAWAI`, app `DAWAI Studio`, dominio `dawai.local`) que se centralizarán antes de tocar el nombre.
3. **Alias de compatibilidad:** un futuro renombrado mantendrá los nombres antiguos como alias de lectura (variables de entorno, claves de `QSettings`, extensiones de archivo, nombres de recursos) y una migración automática no destructiva; el nombre nuevo será la capa de presentación (UI, documentación, ejecutable/instalador, título de ventana, firma).
4. **Marca y assets:** nombre visible, logotipo/wordmark, iconos de aplicación, textos de «Acerca de» y metadatos del instalador viven en recursos de presentación (`Theme`/`AppIdentity`), no incrustados en la lógica del dispatcher ni en el formato de proyecto.
5. **Compatibilidad de bibliotecas:** el `library-db.json` y las rutas de usuario no dependen del nombre comercial; cualquier cambio de carpeta usará migración/alias, nunca pérdida de datos.
6. **Regla para código nuevo (Fase 2 en adelante):** no introducir nuevos literales de marca fuera de los puntos de identidad; los existentes se irán sustituyendo de forma mecánica en Fase 3 sin cambiar comportamiento. En la Fase 2 se mantiene el nombre actual en todos los binarios, QML, configuración y documentación.

---

## 4. Relación con la migración gráfica

La migración Qt (Fases 1–8) y la evolución de producto (núcleo compartido, genre-agnostic, resource intelligence, LLM) son **líneas de desarrollo coordinadas pero independientes**:

- La migración gráfica avanza por fases aprobadas (Fase 2A de diseño visual antes de vistas definitivas) y **no introduce lógica musical ni un segundo motor**; vive en `src/ui/` sobre `dawlib`.
- Las capacidades de producto (daemon compartido, índice de recursos, herramientas universales, proveedores LLM) se diseñan en estos documentos; cualquier cambio de núcleo se propone por separado con alternativas, impacto y pruebas, y no se mezcla con la UI sin aprobación.
- El diseño de la capa de presentación (controladores, modelos, `DispatcherClient`, `PermissionPolicy`, toasts de error, `WorkspaceState`) ya está orientado a que el transporte in-process pueda sustituirse por un cliente IPC sin reescribir QML/modelos (solo el adaptador de transporte y las notificaciones incrementales).

---

## 5. Resumen de documentos estratégicos

| Documento | Contenido |
|---|---|
| `PRODUCT_ARCHITECTURE_PRINCIPLES.md` | Este documento: principios, evaluación de compartición, identidad provisional. |
| `COMMUNICATION_DIAGRAM.md` | Diagramas actuales y objetivo, alternativas, solicitud de aprobación para núcleo compartido. |
| `GENRE_AGNOSTIC_EVOLUTION.md` | Evolución desde el productor de reggaetón (PoC) hacia herramientas musicales universales. |
| `RESOURCE_INTELLIGENCE_ARCHITECTURE.md` | Descubrimiento e indexación local de recursos, consultas selectivas y ahorro de tokens. |
| `AI_INTEGRATION_FUTURE.md` | Integración opcional de LLM (proveedores, tool calling, propuestas/dry-run/undo/costes/credenciales). |
| `MIGRATION_PLAN.md` | Plan de fases de la migración Qt (Fases 0–2, 2A, 2B.0–2B.3 ejecutadas/aprobadas; 2B.4 ejecutada pendiente de aprobación; 2B.5–2B.10 y Fase 3 no iniciadas) |
| `MODULAR_GRAPH_ARCHITECTURE.md`, `MODULAR_DSP_ARCHITECTURE.md`, `GRAPH_RUNTIME_AND_LATENCY.md`, `GRAPH_NODE_DESCRIPTOR_SPECIFICATION.md`, `GRAPH_SERIALIZATION_SPECIFICATION.md` | Motor modular `dawgraph`/`dawdsp` implementado en 2B.4 (base sin integración aún en Project v8/motor/MCP). |
| `MUSICAL_INTELLIGENCE_ARCHITECTURE.md`, `VOCAL_PRODUCTION_ARCHITECTURE.md`, `VOCAL_INTELLIGENCE_ARCHITECTURE.md`, `NATIVE_PLUGIN_SUITE_FUTURE.md` | Especificaciones preliminares futuras (Fase 9/10): no implementadas en 2B.4. |

## Actualizacion 2B.5 - Routing Graph como ciudadano de primera clase

- **AI-Native / paridad:** las 16 herramientas `routing.*` (total 180) existen por igual en Dispatcher, `daw mcp --connect`, `daw serve --connect`, SDK Python, CLI y UI Qt; la UI no tiene atajos internos sobre el routing.
- **Fully Editable:** el grafo (`nodos`, `conexiones`, `metadata.ui`) se edita desde Routing Grid y desde agentes con los mismos comandos, undo/redo, `simulate`, `expectedRevision`/`opId` y `system.batch`; las proyecciones legacy son derivadas, no una segunda fuente.
- **Headless-First:** `dawgraph`/routing viven en `dawlib` C++20 sin Qt; `dawai-core` ejecuta sesiones con routing real sin GUI y `renderProject` offline usa el mismo `BlockRenderer`.
- **Resource-Aware:** los descriptores nativos `routing.*` (27 tipos totales) y `routing.describe` exponen capacidades reales y limites honestos (sin E/S hardware, sin feedback, sidechain solo compresor) para agentes.

---

## Actualizacion Fase 2B.6 (2026-12-19)

Principios: FX Grid reutiliza `dawgraph`/`dawdsp`/Shared Core/Session/Live Follow; toda mutacion pasa por Dispatcher y permisos; la UI es cliente sin estado musical duplicado.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
