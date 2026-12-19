# AI_PRODUCER_UX — Centro de control de producción IA (Fase 2A)

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Fecha:** 2026-12-17
- **Alcance:** diseño de experiencia del **AI Producer** como centro de control de producción IA (no un chatbot), prototipado en `src/design_preview/qml/AiProducerView.qml` + `AiSummaryPanel.qml` + `ActivityPanel.qml` + `JobsPanel.qml` + `HistoryPanel.qml` + `MasteringPanel.qml`. Incluye la UX prevista para la futura Fase 2B (núcleo compartido / daemon local headless) sin implementar nada de esa fase.
- **Estado tras aprobación de Fase 2A, 2B.2 y ejecución de 2B.3:** la dirección visual A1 Modular Dark quedó aprobada como tema por defecto (A2/A3 seleccionables), sin nuevo rediseño; el **prototipo `dawai-design-preview` sigue siendo DEMO aislado** y no se reutiliza como datos reales. La Fase 2B.3 (Live Agent Follow) se implementó en la superficie de validación de Studio: actividad real, clientes seleccionables, highlights, modos Live Follow/Overview/Free Navigation, pausa visual y estados honestos. Las secciones siguientes describen el prototipo visual y la UX futura; los modos compartidos Manual/Copilot/Autopilot, aprobaciones, Take Control/Resume, control/stop de agentes, undo atribuido y replay pertenecen a 2B.9/Fase 3 y no están implementados. La auditoría 2B.0 (`PHASE_2B_AUDIT.md`) y el plan (`PHASE_2B_IMPLEMENTATION_PLAN.md`) siguen siendo la referencia de alcance.
- **Regla de honestidad:** el prototipo **no** tiene conexión MCP/API real, **no** usa proveedor LLM, **no** ejecuta comandos, **no** crea cambios en el proyecto y **no** lanza jobs de render reales. Todo el estado es ilustrativo y local al prototipo; las etiquetas `DEMO`, «SIN EJECUCIÓN REAL», «SIN MCP REAL», «No conectado», «Ninguno (opcional)» y «Reglas · no LLM» lo hacen explícito en la propia interfaz.

---

## 1. Principios de producto aplicados

1. **AI-Native:** la producción asistida por agentes es una capacidad de primera clase de la UX, no un añadido tipo chat. El AI Producer es una consola de control con objetivo, plan, operaciones, cambios, aprobaciones, recursos, actividad, trabajos, evaluación, historial y errores.
2. **Model-Agnostic:** el proveedor de modelo es opcional (`Ninguno (opcional)` por defecto); el producto y el núcleo funcionan sin LLM. El prototipo muestra el selector de proveedor con opciones no disponibles/no configuradas y no simula conexión.
3. **Genre-Agnostic:** el objetivo de ejemplo es universal («equilibrar la mezcla: claridad en medios, control de picos y dinámica»); no hay términos de reggaetón ni de un género concreto. Las herramientas/permisos/recursos se expresan como operaciones generales de producción.
4. **Resource-Aware:** la sección de Recursos muestra el proyecto/fixture (pistas, clips, notas), instrumentos, efectos, plugins no escaneados y biblioteca no indexada; se indica explícitamente que Resource Intelligence queda fuera de Fase 2A y no se simula un índice semántico.
5. **Fully Editable / Human-in-the-loop:** en modo Copilot los cambios se proponen y requieren aprobación humana; el usuario puede aprobar/rechazar/restablecer la decisión, cancelar el lote o trabajos, y el historial/undo están previstos. En modo Manual la IA no propone ni ejecuta. En Autopilot (conceptual) solo ejecutaría pasos permitidos con límites, cancelación y undo.
6. **Headless-First y Local-First:** la GUI es un cliente de presentación; el estado y la ejecución reales vivirán en el daemon local headless (Fase 2B) y el Dispatcher; las credenciales/permisos serán locales y opcionales.
7. **Agentes MCP/API ciudadanos de primera clase:** la sección Agentes y conexiones lista explícitamente al orquestador local (prototipo), tutor local por reglas (no LLM), agentes MCP externos, agentes API/CLI y proveedor LLM opcional. En Fase 2 se constató que la GUI y los clientes MCP/API externos no comparten proyecto vivo; la sección lo refleja mostrando «No conectados» y remitiendo a Fase 2B.
8. **Tutor local ≠ LLM:** el tutor actual es un motor determinista de reglas (`tutor.ask`/`tutor.apply`), no un modelo de lenguaje. Aparece etiquetado «Reglas · no LLM» en el resumen y la actividad, y separado de los agentes/proveedor LLM.

---

## 2. Arquitectura de la información

### 2.1 Consola completa (vista central `AiProducerView`)

Se muestra cuando `centerEditor === "aiProducer"` (workspace **AI Production**, pestaña **AI Producer** o CLI `--view ai|aiProducer`). En workspace AI Production los paneles laterales están ocultos por defecto; la consola ocupa el centro y su toolbar escala con el resto de la vista.

```
┌───────────────────────────────────────────────────────────────────────────────┐
│ Toolbar (38 px lógicos): [Manual|Copilot|Autopilot] │ Proveedor: Ninguno (opcional) │ + Nuevo objetivo │
│                                       descripción del modo · badge [SIN EJECUCIÓN REAL] │
├───────────────────────────┬───────────────────────────┬───────────────────────┤
│ COLUMNA 1                 │ COLUMNA 2                 │ COLUMNA 3             │
│ OBJETIVO [DEMO]           │ AGENTES Y CONEXIONES       │ EVALUACIÓN [MÉTRICAS DEMO] │
│ PLAN PROPUESTO [4 pasos]  │ [SIN MCP REAL]            │ ACTIVIDAD [LOG DE EJEMPLO] │
│ OPERACIONES [COLA DEMO]   │ RECURSOS [FIXTURE REAL + DEMO] │ TRABAJOS [DEMO] │
│ CAMBIOS PROPUESTOS [2 pendientes] │ PERMISOS [POLÍTICA DEMO] │ HISTORIAL [DEMO LOCAL] │
│                           │ APROBACIONES [1 pendiente] │ SIN ERRORES ACTIVOS   │
└───────────────────────────┴───────────────────────────┴───────────────────────┘
```

- **Escalado responsivo:** el contenido interno usa `uiScale = clamp(1.0, min(1.8, min(width/1060, height/620)))` con `scale` y origen superior izquierdo para mantener densidad y legibilidad en pantallas grandes (1.0 en 1280×720; ~1,55 en 1920×1080; 1,8 en 2560×1440), con scroll horizontal si el ancho lógico < 1000 px y vertical si el alto lógico < 560 px. En la captura 1280×720 la consola ocupa tres columnas de ~414 px lógicas con todas las secciones visibles.
- **Paneles de columna:** superficie `bg1` con borde `lineSoft` (A3 sin borde por tokens), secciones separadas por hairlines de 1 px; cabeceras de sección con título en 9 px DemiBold + `PBadge` de contexto; sin tarjetas web.
- **Toolbar:**
  - `PSegmented` `Manual | Copilot | Autopilot` (por defecto **Copilot**). Descripciones:
    - *Manual:* «Solo control manual; la IA no propone ni ejecuta.»
    - *Copilot:* «Propone plan y cambios; requieren tu aprobación.»
    - *Autopilot:* «Ejecutaría pasos permitidos con límites, cancelación y undo.»
    Al cambiar se actualiza el modo local y se muestra toast «Modo X — conceptual, sin ejecución real en el prototipo».
  - `PSelect Proveedor`: `Ninguno (opcional) | Modelo local (no disponible) | API externa (no configurada)`. El valor permanece en «Ninguno (opcional)»; al elegir otra opción se cierra el popup y se avisa «Proveedor LLM — no configurado; integración opcional fuera de Fase 2A».
  - Botón `Nuevo objetivo` (icono `clipboard-list`): aviso DEMO sin efecto.
  - A la derecha: descripción del modo activo + `PBadge` amarillo `SIN EJECUCIÓN REAL`.

### 2.2 Panel derecho resumen (`AiSummaryPanel`, modo `aiProducer`)

Pensado para tener el control IA a mano sin abandonar otra vista. Se abre desde el riel del panel derecho (icono `brain`), CLI `--right aiProducer` o toggle de workspace. Contenido en columna con scroll:

1. Badge `SIN CONEXIÓN REAL`; «Modo de producción» + `PSegmented` Manual/Copilot/Autopilot (estado local propio) + descripción.
2. Filas de conexión: `Proveedor LLM → Ninguno (opcional)`; `Agentes MCP / API → No conectados (Fase 2B)`; `Tutor local → Reglas · no es un LLM` (azul).
3. `OBJETIVO`: caja con el objetivo de ejemplo (2 líneas).
4. `PLAN PROPUESTO`: 4 mini-filas con estado a la derecha (`Listo`, `Propuesto`, `Aprobación`, `Pendiente`) y texto «4 pasos · sin ejecutar».
5. `APROBACIONES`: «1 pendiente»; caja «Aplicar 2 cambios propuestos a la mezcla / Volumen Melodía · Envío Voz guía»; botones `Aprobar` y `Rechazar` (aviso local DEMO; no alteran la consola central).
6. `ACTIVIDAD RECIENTE`: 3 líneas con hora y punto de color + botón `Ver toda la actividad` (cambia el panel derecho a Actividad).
7. `TRABAJO EN CURSO`: «Renderizar master», `62 % (DEMO)`, barra de progreso.
8. Acciones: `Abrir consola AI Producer` (lleva la consola completa al centro) y `Cancelar lote (DEMO)` (aviso).
9. Nota: «Prototipo sin ejecución real: MCP/LLM no conectados; el tutor local usa reglas. La consola completa está en la vista AI Producer.»

### 2.3 Toolbar/estado en otras vistas

El estado de conexión/proveedor también se refleja en el panel de Actividad (log de ejemplo) y en el job de ejemplo de Trabajos; la consola central es la fuente principal de la UX de AI Producer. Los modos del resumen derecho y de la consola central son estados locales independientes del prototipo (no hay backend que los sincronice).

---

## 3. Especificación sección por sección (consola central)

| Sección | Elementos mostrados (prototipo) | Estado real | Comportamiento / estados | Qué será en producto (Fases 2B/3/7) |
|---|---|---|---|---|
| **Objetivo** | Cabecera `OBJETIVO` + badge `DEMO` + hint «Editable en Fase 7»; `TextEdit` con «Equilibrar la mezcla de Demo Fase 2: claridad en medios, control de picos y dinámica.»; chips `Solo cambios locales`, `Aprobar antes de aplicar`, `Undo` | Texto de ejemplo editable localmente | Sin envío al backend; editable con ratón/teclado | Objetivo libre del usuario (texto/voz opcional), persistido en sesión; el orquestador lo descompone en plan; sin sesgo de género |
| **Plan propuesto** | Cabecera + `4 pasos` + hint «Sin ejecutar»; 4 filas con icono, título y `PBadge` de estado: `Listo` (verde, circle-check), `Propuesto` (azul, sparkles), `Aprobación` (amarillo, shield), `Pendiente` (neutro, clock) + pie «Ejemplo de plan para la UX; el orquestador real llegará con Fase 2B/7.» | Plan de ejemplo estático | Estados de paso como referencia visual; no se ejecuta nada | Pasos generados por agente/orquestador (o manuales) con estado real (`pendiente/en curso/requiere aprobación/hecho/error/cancelado`), dependencias, coste/duración estimada si aplica, botón cancelar/reintentar por paso, enlace a operaciones |
| **Operaciones** | Cabecera `OPERACIONES` + `COLA DEMO` + hint «Cancelables + undo»; 4 filas con nombre, detalle y estado a la derecha: `Analizar balance del master` (`Lista`, azul) / «Lectura · sin efectos secundarios»; `Ajustar volumen de Melodía` (`Aprobación`, amarillo) / «−1.5 dB propuesto · reversible»; `Enviar Voz guía a Bus Reverb` (`Aprobación`) / «−15.0 dB · usa un bus existente»; `Renderizar master` (`En cola`, neutro) / «WAV 48 kHz · destino por confirmar». Pie: «Cada operación mostrará comando, parámetros, estado y deshacer.» | Cola de operaciones de ejemplo | Estados estáticos; sin ejecución | Operaciones reales sobre comandos del Dispatcher (o del daemon): nombre legible, comando/parámetros, dry-run, estado, reversible/undo, cancelación cooperativa, errores con código, aprobación cuando la política lo requiera |
| **Cambios propuestos** | Cabecera + badge `2 pendientes` (o `Decisión tomada`) + hint «Antes → después»; 2 tarjetas con barra lateral de acento: «Melodía · Volumen −4.8 → −6.3 dB» y «Voz guía → Bus Reverb · −15.0 dB», con subtexto «Propuesta DEMO · no aplicada» (cambia a «· aprobada (DEMO)»/«· rechazada (DEMO)»); pie «Diff conceptual; aplicar solo con aprobación y undo disponible.» | 2 cambios propuestos de ejemplo | Reflejan el estado de aprobación local | Vista de diff antes/después por operación (valores, notas, clips, mezcla), agrupada por pista/objeto, con aprobación individual o conjunta, aplicación atómica vía `system.batch`/comandos + undo |
| **Agentes y conexiones** | Cabecera + badge `SIN MCP REAL`; 5 filas con icono, nombre y badge: `Orquestador local (prototipo)` → `Solo ejemplo` (neutro, workflow); `Tutor local · reglas` → `Reglas · no LLM` (azul, graduation-cap); `Agentes MCP (externos)` → `No conectados` (outline, plug); `Agentes API / CLI` → `No conectados` (outline, terminal); `Proveedor LLM` → `Ninguno (opcional)` (outline, sparkles). Pie: «El tutor local usa reglas (no es un LLM). MCP/API serán ciudadanos de primera clase con el daemon local (Fase 2B); hoy no comparten proyecto vivo con la GUI.» | Todo desconectado / ejemplo | Sin simular conexión; no hay sockets ni proveedores | Estado real de conexión del daemon local y de cada agente/sesión (conectado/desconectado/error/versión/capacidades), proveedor LLM opcional (local/remoto) con modelo seleccionado, salud, latencia/costes; tutor local por reglas visible como herramienta aparte; agentes MCP/API como clientes de primera clase con identidad y permisos |
| **Recursos** | Cabecera + badge `FIXTURE REAL + DEMO` + hint «Sin Resource Intelligence»; 6 filas clave/valor: `Proyecto` → `Demo Fase 2 (fixture real)` (dinámico del fixture); `Contenido MIDI` → `6 pistas · 6 clips · 109 notas`; `Instrumentos` → `Drum Machine, Bass Synth, Poly Synth, Samplers`; `Efectos` → `EQ, Compresor, Delay, Reverb (fixture + DEMO)`; `Plugins VST3 / CLAP` → `No escaneados en el prototipo` (text3); `Biblioteca / Recursos` → `No indexada (Resource Intelligence: fuera de 2A)` (text3) | Recursos declarados/estáticos + conteo del fixture | Sin índice ni escaneo | Recursos reales del proyecto (pistas, clips, instrumentos, efectos, plugins escaneados, presets), bibliotecas locales, índice de recursos con consultas selectivas top-K, filtros por capacidades; nunca volcar bibliotecas completas al contexto LLM |
| **Permisos** | Cabecera + `POLÍTICA DEMO`; 5 filas con icono, nombre y estado de color: `Lectura del proyecto` → `Permitido` (verde, eye); `Edición (notas, mezcla)` → `Requiere aprobación` (amarillo, sliders); `Archivo / proyecto` → `Solo directorios permitidos` (neutro, folder); `Render / exportación` → `Confirmar ruta` (neutro, send); `Eliminar` → `Confirmación reforzada` (rojo, trash). Pie: «Se aplicarán con la PermissionPolicy real del Dispatcher (Fase 3+).» | Política ilustrativa estática | Sin enforcement real en el prototipo | Política real de permisos por sesión/agente (lectura/edición/archivo/render/eliminar), alcance por pista/bus/proyecto, directorios permitidos con `allowDir`, confirmación humana para acciones destructivas, registro de concesiones y revocación |
| **Aprobaciones** | Cabecera + badge `1 pendiente` (cambia a `Aprobada`/`Rechazada` + tono) + hint «Humano en el bucle»; caja con título «Aplicar 2 cambios propuestos a la mezcla» y subtítulo «Volumen Melodía · Envío Voz guía · sin cambios reales»; botones `Aprobar` (acento, icono check) y `Rechazar` (ghost, x); tras decidir: caja con «Aprobado (DEMO)»/«Rechazado (DEMO)» + explicación y botón `Restablecer decisión` | Decisión local (`approvalState`: `""/approved/rejected`) | Botones probados en test UI (`aiProducerInteractions`); avisos «no se aplican realmente»; el estado se refleja en Cambios propuestos | Bandeja real de aprobaciones solicitadas por agentes/plan: contexto de cada operación (diff, recursos, riesgo/permiso), aprobar/rechazar individual o en lote, aprobación con condiciones (p. ej. solo lectura), vencimiento, registro de auditoría, aplicación real con undo al aprobar |
| **Evaluación / Métricas** | Cabecera `EVALUACIÓN` + badge `MÉTRICAS DEMO` + hint «music.evaluate futuro»; 3 filas con barra y valor: `Balance tonal` 0.78 (accent), `Rango dinámico` 7.4 dB (verde, 0.64), `Cohesión rítmica` 0.82 (azul); pie «Métricas ilustrativas; evaluador real y music.evaluate en Fase 7.» | Métricas estáticas de ejemplo | No hay análisis de audio real | Evaluación real vía comandos (`music.evaluate`, análisis de espectro/dinámica/ritmo/tonalidad) con historial antes/después de aplicar cambios, comparación con objetivos, explicaciones y umbrales; sin métricas inventadas ni sesgos de género |
| **Actividad** | Cabecera `ACTIVIDAD` + `LOG DE EJEMPLO` + hint «Tiempo real en Fase 2B/7»; 5 filas hora + punto + texto: aprobaciones esperando decisión (amarillo), orquestador/plan propuesto (azul), trabajos/render en curso (accent), tutor local reglas respuesta de ejemplo (azul), proveedor LLM ninguno configurado (neutro). Botones `Deshacer último` (deshabilitado, tooltip «No hay cambios aplicados en el prototipo») y `Cancelar lote` (→ `Lote cancelado`, deshabilitado). | Log de ejemplo + estado local de cancelación | Cancelar lote marca `jobCancelled`; deshacer deshabilitado con motivo | Flujo de eventos real del daemon/agentes (quién hizo qué, cuándo, sobre qué recurso, resultado, código de error), filtros, agrupación por sesión/agente, enlaces a operaciones/undo, cancelación real cooperativa |
| **Trabajos** | Cabecera `TRABAJOS` + `DEMO` + hint «Cancelables»; 3 filas: `Renderizar master` «En curso · 62 %» (accent) con botón `X` cancelar y barra 62 %; `Analizar muestras` «En cola · 0 %» barra 0; `Exportar stems` «Completado (DEMO)» verde 100 %. Cancelar job en curso → texto `Cancelado (DEMO)`, color neutro, botón deshabilitado, barra estable. | 3 jobs de ejemplo | Estado local; sin archivos reales | `jobs.start/status/cancel/list` reales con progreso, cancelación, cola, errores, rutas de salida elegidas por el usuario; integración con render/export/stems y notificaciones |
| **Historial** | Cabecera `HISTORIAL` + `DEMO LOCAL` + hint «Dispatcher en Fase 3+»; 4 entradas con icono: lectura fixture (sin cambios), workspace AI Production activado, plan de ejemplo generado (no ejecutado), aprobación pendiente de 2 cambios; pie «Historial local del prototipo; sin comandos reales ni undo de proyecto.» | Historial de ejemplo | Estático en la consola (el panel Historial derecho tiene limpiar/restaurar) | Historial real de comandos y acciones de IA con undo/redo compartido con el proyecto (Dispatcher), filtros por origen (manual/agente/tutor), detalle de parámetros y estado, enlaces a operación |
| **Errores / avisos** | Icono `shield-check` verde + «SIN ERRORES ACTIVOS»; texto: «Aviso: sin audio real, sin MCP conectado y sin proveedor LLM en este prototipo (DEMO). Los errores reales mostrarán código y origen.» | Estado informativo | Sin errores reales | Bandeja de errores/avisos reales con severidad, código, origen (operación/agente/plugin/dispositivo), acción sugerida/reintento, enlace a logs; en el panel Trabajos se muestra un ejemplo de error con `PERMISSION_DENIED` |

---

## 4. Modos conceptuales

| Aspecto | Manual | Copilot (por defecto del prototipo) | Autopilot (conceptual) |
|---|---|---|---|
| Quién inicia | Usuario | Usuario define objetivo; la IA propone | Usuario configura objetivo, límites y permisos; la IA ejecuta pasos permitidos |
| Propuestas | No hay propuestas de IA; el tutor por reglas puede orientar | Plan + operaciones + cambios propuestos requieren aprobación | Plan aprobado previamente; ejecución automática de operaciones dentro de la lista permitida |
| Aprobaciones | N/A | Cada cambio/operación relevante requiere aprobación humana | Solo excepciones (fuera de política, destructivas, coste elevado) o confirmaciones configuradas |
| Cancelación | Manual | Usuario puede cancelar lote/trabajos en cualquier momento | Cancelación disponible y cooperativa durante la ejecución; límites de tiempo/coste/pasos |
| Undo | Historial/undo del proyecto | Toda operación aplicada es reversible/undo | Igual, con auditoría; deshacer puede revertir un paso o un lote |
| Proveedor LLM | No necesario | Opcional (el orquestador puede ser local por reglas/sin LLM) | Opcional; nunca dependencia obligatoria |
| En el prototipo | Solo cambia el texto descriptivo y el estado local `aiMode`; no hay ejecución en ningún modo | Igual; el plan/cambios son de ejemplo | Igual; badge global `SIN EJECUCIÓN REAL` |

**Importante:** los nombres de modo son conceptuales en Fase 2A. No existe autonomía real, ni proveedor, ni ejecución de comandos; la interfaz lo indica en toolbar, descripciones, avisos y pie de secciones.

---

## 5. Flujos UX detallados (prototipo y futuro)

### 5.1 Flujo «objetivo → plan → operaciones → aprobación → aplicar → reevaluar» (futuro)

1. **Definir objetivo:** el usuario escribe un objetivo en el `TextEdit` de Objetivo (con chips de restricciones: solo cambios locales, aprobar antes de aplicar, undo). En Fase 7 el objetivo se persiste en la sesión; el orquestador lo convierte en un plan de pasos.
2. **Plan:** cada paso tiene estado, resumen y operaciones asociadas; el usuario puede inspeccionar y editar/reordenar/eliminar pasos (en el prototipo es solo lectura).
3. **Operaciones y cambios:** cada operación muestra comando/parámetros y estado; los cambios que modifican el proyecto generan un diff antes/después y entran en la cola de aprobaciones (en Copilot). Las operaciones de solo lectura (`analysis.*`, evaluación) pueden marcarse como «Lista»/permitidas por política.
4. **Aprobación:** el humano aprueba/rechaza (individual o lote) en la sección Aprobaciones o en el panel de detalle; la decisión queda registrada en Actividad/Historial.
5. **Aplicación:** las operaciones aprobadas se ejecutan contra el Dispatcher/daemon (idealmente en lote atómico cuando procede) con progreso y posibilidad de cancelación; los errores devuelven código/origen y se muestran en la bandeja de errores.
6. **Evaluación:** tras aplicar, se ejecuta la evaluación real y se muestran métricas antes/después; el usuario puede deshacer (individual o lote) desde Actividad/Historial.
7. **Trabajos largos:** render/export/análisis se ejecutan como `jobs.*` con progreso, cancelación y estado visible en Trabajos; pueden superar la vida de una sesión de agente y quedar registrados.

### 5.2 Flujo de cancelación

- **Cancelar lote (prototipo):** botón en Actividad → `jobCancelled = true`; texto del job en curso pasa a `Cancelado (DEMO)`, color neutro, botón deshabilitado; toast «Trabajo cancelado (DEMO) — no existía un job real en ejecución». No hay efectos sobre el proyecto.
- **Cancelar trabajo (prototipo):** botón `X` del job en curso → mismo estado local.
- **Producto:** cada operación/job tendrá cancelación cooperativa; las ya iniciadas en el Dispatcher podrán terminar (límite conocido) o cancelarse si el comando lo soporta; la UI mostrará estados `cancelando` y `cancelado` y registrará el evento en Historial/Actividad. El lote cancelado no aplica los cambios restantes y mantiene undo para lo ya aplicado.

### 5.3 Flujo de error y reintento

- El prototipo muestra el patrón de error en el panel **Trabajos** (`JobsPanel`): tarjeta con barra roja, badge `Error (ejemplo)`, título `Importar stems (ejemplo)`, detalle con `PERMISSION_DENIED` y explicación («la ruta está fuera de los directorios permitidos. El prototipo no ejecuta la importación; se muestra el estado de error para diseño»), texto «Código y origen visibles; reintento con nueva ruta.» y botón `Reintentar (DEMO)` (aviso sin archivo real).
- **Producto:** los errores del Dispatcher (código + mensaje + campo) se muestran en toast/inline/bandeja con origen y acción de reintento o corrección (p. ej. elegir otra ruta con `NativeDialogService` + `allowDir`). No se ocultan ni se convierten en texto genérico.

### 5.4 Flujo de conexión / agente (Fase 2B)

- **Hoy (prototipo y Fase 2):** Agentes y conexiones muestra «No conectados»; el proveedor LLM «Ninguno (opcional)»; el tutor local «Reglas · no LLM»; la nota remite al daemon local (Fase 2B). No hay botón «Conectar» que simule nada.
- **Futuro Fase 2B:** la consola/panel mostrará estado real de conexión con el daemon local (y agentes MCP/API conectados): `Conectado · sesión <id> · agente <nombre> · versión`, `Desconectado`, `Error de autenticación`, etc. Cada agente externo aparecerá como ciudadano de primera clase: identidad, capacidades declaradas, permisos concedidos, sesión activa, acciones propuestas/ejecutadas y vínculo con el proyecto vivo compartido. El proveedor LLM (si se configura) mostrará modelo, proveedor, estado, límites/costes; el tutor por reglas seguirá apareciendo separado.

---

## 6. Taller de honestidad: qué es real y qué es DEMO en el prototipo

| Elemento | Real en Fase 2A | DEMO / conceptual |
|---|---|---|
| Lectura del fixture `phase2_demo.daw.json` | `PreviewController` lee el archivo (solo lectura) y calcula pistas/clips/notas; Recursos muestra conteos reales del fixture | El proyecto abierto no se modifica ni se guarda |
| Objetivo, plan, operaciones y cambios | Estado visual/edición local del `TextEdit` (objetivo) | Todo el contenido es de ejemplo; no se ejecutan comandos |
| Agentes, MCP, API, tutor | Se etiqueta «Tutor local · reglas (no LLM)» como concepto correcto | No hay conexión MCP/API real ni sesión; «No conectados»; no hay proveedor LLM |
| Aprobaciones | Cambian el estado local y la UI (probado en test) | No aplican cambios reales; aviso explícito |
| Jobs | Estados locales y cancelación local (en consola y panel Trabajos) | No hay render/export real ni archivos escritos |
| Historial / Actividad / Evaluación | Estado local de filtros/limpieza/contadores | Entradas y métricas de ejemplo; no provienen de Dispatcher ni de audio |
| Permisos | Texto de política ilustrativo | La `PermissionPolicy` real se integrará en Fase 3+; se menciona explícitamente |
| Recursos | Conteo del fixture real | Instrumentos/efectos son etiquetas de ejemplo; plugins no escaneados; sin Resource Intelligence |

---

## 7. Accesibilidad, teclado y pruebas

- **Teclado/foco:** `PButton` Aprobar/Rechazar/Restablecer, cancelar job y demás controles son focusables por Tab, activables con Space/Enter y muestran foco visible de 2 px; el `TextEdit` de objetivo permite selección/edición con ratón y teclado; `PSelect` de proveedor admite ↑/↓; `PSegmented` de modo admite ←/→; tooltips explican acciones.
- **Accesibilidad semántica:** botones con texto/icono e `Accessible.name`; estados con texto y color; `PProgress` con `Accessible.role/name/description`; badges con texto.
- **Pruebas automatizadas (`tst_design_preview_ui`):**
  - `aiProducerInteractions`: abre el workspace AI, localiza `AiProducerView` (`objectName aiProducerView`), verifica `approvalState` vacío y `jobCancelled=false`; pulsa `Aprobar` (`aiApproveButton`) con `QTest::mouseClick` y comprueba `approvalState === "approved"`; pulsa `Restablecer decisión` (`aiResetDecisionButton`) y vuelve a `""`; marca `jobCancelled` y comprueba render sin warnings QML.
  - `workspacesApplyLayouts(ai)`: verifica que el workspace AI aplica `centerEditor=aiProducer`, paneles laterales ocultos por defecto y sin warnings.
  - `allEditorsBottomAndRightPanelsRender`: recorre todos los editores (incluido `aiProducer`) y todos los modos del panel derecho (incluidos `aiProducer`, `activity`, `jobs`, `history`, `mastering`) sin warnings y con imagen no vacía.
  - `helpShortcutOpensAndCloses`: abre la ayuda con F1, cierra con Escape.
  - `rendersAtThreeTargetResolutions`: renderiza la UI a 1280×720, 1920×1080 y 2560×1440.
- **Pruebas de controlador:** verifican lectura real del fixture (6 pistas, 6 clips, 109 notas), piano roll (16 notas del Lead), rack, mixer y persistencia aislada.

---

## 8. UX prevista para Fase 2B (daemon local headless) y dependencias

La Fase 2 documentó que **hoy la GUI y los clientes MCP/API externos no comparten proyecto vivo** (cada proceso posee su propio `Dispatcher`/`Project`; ver `COMMUNICATION_DIAGRAM.md`). Para que el AI Producer sea un centro de control real se propone (requiere aprobación y cambios de núcleo en su propia fase):

1. **Daemon local headless** dueño del proyecto vivo y del `Dispatcher`/motor, con IPC local, sesiones, revisión monotónica y flujo de eventos incrementales.
2. **Clientes:** GUI Qt, agentes MCP, API JSONL, CLI y SDK se conectan como clientes del daemon; la GUI se suscribe a eventos y envía comandos con permisos por sesión. La UI de AI Producer consume el estado real de agentes/sesiones/permisos/operaciones/jobs/eventos.
3. **Contrato de la consola:** los campos de la tabla §3 («Qué será en producto») se mapean a eventos/comandos del daemon: conexión y agentes, plan/operaciones, aprobaciones, permisos, actividad, trabajos, evaluación, historial, errores. Los estados vacíos/sin conexión del prototipo sirven de base para los estados reales `desconectado/conectando/conectado/error`.
4. **Model-Agnostic:** el orquestador puede ser local (reglas/heurísticas) o usar un proveedor LLM opcional configurado por el usuario; el daemon no depende del proveedor; las credenciales se almacenan de forma segura y nunca en el proyecto.
5. **Seguridad y permisos:** sesiones con permisos explícitos (`read/edit/file/export/delete`, dry-run, directorios permitidos), confirmaciones humanas para acciones que la política exija, cancelación cooperativa, límites de coste/tiempo/pasos en Autopilot y auditoría completa en el historial/actividad.
6. **UX de desconexión:** si el daemon/agente cae, la consola muestra estado «Desconectado» con motivo y botón de reconexión; las operaciones en vuelo pasan a «interrumpida/desconocida» y no se simula éxito. El prototipo actual no implementa nada de esto: sus etiquetas «SIN MCP REAL» / «No conectados» / «Ninguno (opcional)» son el estado honesto de Fase 2A.

**Fuera de alcance de Fase 2A:** implementar el daemon, IPC, agentes reales, proveedores LLM, tool calling, ejecución de comandos desde la consola, Resource Intelligence y cambios de núcleo. Cualquier avance en esa línea requiere aprobación separada de su plan técnico.

---

## 9. Referencias

- `docs/qt6-migration/PRODUCT_ARCHITECTURE_PRINCIPLES.md` — principios AI-Native, Model-Agnostic, Genre-Agnostic, Resource-Aware, Fully Editable, Headless-First, Local-First; identidad provisional.
- `docs/qt6-migration/COMMUNICATION_DIAGRAM.md` — estado real de comunicación GUI/MCP/API/CLI/SDK y alternativas (daemon local).
- `docs/qt6-migration/AI_INTEGRATION_FUTURE.md` — integración futura opcional de LLM, tool calling, propuestas/dry-run/undo/costes/credenciales.
- `docs/qt6-migration/GENRE_AGNOSTIC_EVOLUTION.md` y `RESOURCE_INTELLIGENCE_ARCHITECTURE.md` — herramientas universales y recursos locales.
- `docs/qt6-migration/UX_WORKFLOWS.md`, `WORKSPACE_ARCHITECTURE.md`, `VISUAL_DESIGN_PROPOSALS.md`, `PHASE_2A_REPORT.md`.
- Capturas relacionadas: `docs/qt6-migration/phase2a/captures/<A1|A2|A3>/ai/<resolución>.png`, `states/right-ai-summary-A1-1280x720.png`, `states/right-activity-A1-1280x720.png`, `states/right-jobs-A1-1280x720.png`, `states/right-history-A1-1280x720.png`, `states/right-mastering-A1-1280x720.png`, `states/ai-with-activity-right-A1-1280x720.png`.

---

## Actualizacion 2B.3 - Live Agent Follow en la superficie de validacion (implementado, no UI final)

- **Observar sin controlar:** el Studio de validacion consume eventos reales de la sesion compartida (`AgentActivityController`), identifica clientes por `actor/clientId` emitidos por el servidor (Studio local vs externos) y muestra etiquetas declaradas saneadas como metadato, sin inferir si un cliente es una IA ni que proveedor/modelo usa.
- **Que se puede ver:** timeline de actividad agrupada (lotes como una transaccion, rafagas de notas fusionadas por ventana temporal), filtros por cliente/operacion/resultado, resultado real (`Confirmado/Simulado/Replay/Error/Conflicto`), detalle expandible con `opId/batchId/revision/eventSeq/errorCode`, highlights temporales con simbolo+texto (no solo color), contexto Arrangement/Piano Roll/Channel Rack/Device Rack/Mixer/Automation/Overview con datos autoritativos reales y vista MIDI basica (`MidiPreviewItem`).
- **Modos y prioridad humana:** Live Follow (cambia editor solo en transiciones de dominio; selecciona pista/clip por ids), Overview (vista general sin conmutar editor/seleccion), Free Navigation (modelos actualizados, contexto del usuario intacto); superficie de seguimiento en editor principal/panel contextual/solo highlights/solo actividad; pausa visual temporal por interaccion y pausa manual persistente. **La pausa es solo visual**: no cancela operaciones ni detiene al agente; no existe boton de stop/cancelar agente en 2B.3 (pertenece a 2B.9).
- **Estado y progreso honestos:** solo hechos verificables (Conectado/Desconectado/desconocido, ultima operacion/resultado/revision, numero de operaciones). No se muestran "pensando", porcentajes ni progreso inventado. No hay boton de "reanudar agente" ni Take Control (2B.9).
- **Simulacion/conflicto/historico:** `simulate=true` y replay idempotente no generan cambios ni highlights falsos; un conflicto `STALE_REVISION` aparece como conflicto real con highlight `Conflict`, nunca como exito; el historial recuperado del journal se marca como historial y no navega; un snapshot/resync limpia highlights y no inventa operaciones.
- **Preferencias y contrato:** preferencias visuales (`follow/mode`, `follow/surface`, `follow/animations`, `follow/reduceMotion`, `follow/selectedClient`, `follow/activeEditor`) en `WorkspaceState`/QSettings; formato de proyecto v7 sin cambios. Contratos futuros de navegacion para Routing Grid/FX Grid/Sound Grid/AI Producer reservados, no disponibles.
- **Capacidades pendientes del objetivo pianista de 3 minutos (registradas, NO implementadas en 2B.3):** CC64/sustain y half-pedal, articulaciones/keyswitches, tempo variable/tempo map y time signatures, performance expresiva (microtiming/dinamica por voz/pedal/fraseo), recursos de piano realistas (sampler multinivel con licencias compatibles o sintesis fisica), dinamica y fraseo a 3 minutos, evaluacion iterativa (metricas por pasaje, antes/despues, clipping real) y exportacion final sin clipping con true-peak/limitador explicito y verificacion. Detalle y contrato futuro en `ARRANGEMENT_FEATURE_SPECIFICATION.md` (seccion 5).
- **Evidencia real:** `phase2b3/` incluye demo de 30 pasos con daemon + Studio + MCP + SDK + WASAPI, capturas, `opencode_e2e.{json,log}` (OpenCode v2.5.0 real ejecuto `session.status` y `track.create` via MCP en este entorno) y benchmarks. No se afirma compatibilidad con proveedores/modelos no probados ni se presenta esta shell como AI Producer de producto.

---

## Actualización 2B.4 — Motor modular e introspección para agentes (sin UI nueva)

- **Sin cambios visuales ni de workspace:** 2B.4 no añade editores de nodos, Routing Grid, FX Grid, Sound Grid ni controles en AI Producer. Los destinos `RoutingGrid`/`FxGrid`/`SoundGrid` siguen no disponibles en `SemanticNavigation` y no se genera actividad ficticia.
- **Base real para agentes:** `dawgraph` aporta descriptores JSON versionados (`GraphNodeDescriptor`, puertos, parámetros con unidades/rangos/capacidades) consultables programáticamente (`graph.list_types` paginado, `graph.describe_type`) y operaciones reales de lectura `graph.describe`, `graph.validate`, `graph.compile` y `graph.inspect` sobre la librería (`GraphApi`). Los contratos de herramientas mutantes (`graph.create/add_node/connect/set_parameter/...`) están preparados con JSON Schema, permisos, simulación/`expectedRevision`/`opId`/ChangeSet futuros, pero **no expuestos** hasta que exista grafo autoritativo de proyecto (2B.5+) y exposición MCP/API (2B.8).
- **Honestidad:** no hay todavía herramientas `analysis.*` de Musical/Vocal Intelligence ni Suite nativa profesional; `analysis.passthrough` solo aporta Peak/RMS y la demo WAV usa `analyzeWav` existente. Las especificaciones futuras están en `MUSICAL_INTELLIGENCE_ARCHITECTURE.md`, `VOCAL_PRODUCTION_ARCHITECTURE.md`, `VOCAL_INTELLIGENCE_ARCHITECTURE.md` y `NATIVE_PLUGIN_SUITE_FUTURE.md`.
- **Privacidad/permisos:** los agentes externos siguen operando la sesión compartida con permisos de servidor (2B.1/2B.2/2B.3); 2B.4 no altera identidad, revisiones ni seguridad IPC.

## Actualizacion 2B.5 (Routing Grid y estado real del proyecto compartido)

- La brecha historica de esta seccion (GUI y agentes sin proyecto vivo compartido) quedo resuelta en 2B.1/2B.2 y se amplia en 2B.5: `dawai-core` mantiene la sesion/proyecto autoritativo, `Project.routing` es la fuente unica de enrutamiento y hay 180 comandos (`164` + `16 routing.*`) accesibles por MCP/API/CLI/SDK y UI.
- La actividad real de agentes incluye ahora `ActivityKind::Routing` con descripciones agregadas (`Routing: N creados, M actualizados, K eliminados`) y Live Follow navega a `RoutingGrid` con highlights/foco reales, pausa/reanudar, resync/reconnect. Los medidores/niveles de la UI son telemetria real (`routing.get_levels`); sin motor en vivo se reporta `available:false` (no se simulan medidores). Los datos del prototipo de AI Producer (`src/design_preview/qml`) siguen siendo DEMO aislados y no se reutilizan.
- Los modos compartidos Manual/Copilot/Autopilot, aprobaciones, Take Control/Resume, control/stop de agentes, undo atribuido y replay siguen siendo alcance de 2B.9/Fase 3 y **no** estan implementados. El tutor sigue siendo motor de reglas local (no LLM).

---

## Actualizacion Fase 2B.6 (2026-12-19)

FX Grid deja de ser contrato futuro: pestana `FX Grid`, Live Follow `fx_grid` y estado de dispositivo en Device Rack estan disponibles; Sound Grid/AI Producer siguen pendientes.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
