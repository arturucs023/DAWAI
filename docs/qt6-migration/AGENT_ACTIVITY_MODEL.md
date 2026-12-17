# AGENT_ACTIVITY_MODEL - Identidad, actividad agrupada, highlights y estado (Fase 2B.3)

- **Estado:** implementado en Fase 2B.3 en `src/ui/app/AgentActivityController.{hpp,cpp}` y `src/ui/models/AgentActivityModels.{hpp,cpp}`.
- **Principio:** solo hechos reales observados en la sesion compartida. No se inventa "pensando", "progreso", porcentajes, planes, exito de conflictos, cambios por simulaciones/replays ni highlights por cada nota de una rafaga.

---

## 1. Identidades y presencia

| Campo | Origen | Uso en Live Follow |
|---|---|---|
| `sessionId` | Servidor (`ses_...`) | Agrupa la sesion; se muestra abreviado en el puente |
| `connectionId` | Servidor (`conn_...`) | Trazabilidad de conexion |
| `clientId` | Servidor (`cli_...`) | Identidad logica reanudable; agrupa operaciones aunque el cliente reconecte |
| `actor` | Servidor (`client:<clientId>`) | Actor efectivo de eventos/ChangeSets; clave de seleccion y agrupacion |
| `profile` | Servidor (`owner`/`editor`/`restricted`) | Permisos efectivos; se muestra como metadato |
| `label` | Cliente (<=128) | Metadato declarado; se sanea y acota a 64 caracteres para mostrar; **no** prueba identidad/permisos |
| `opId` | Cliente | Se muestra como detalle de operacion / batchId; no se usa para identidad |
| `revision`, `eventSeq` | Servidor | Orden autoritativo, dedupe y detalle; no se mezclan |

`session.clients` (RPC, capability `clients.v1`) devuelve todos los clientes logicos de la sesion con `connected` y `activeConnections`; el cliente Studio se marca `isLocal` usando la identidad recibida en `sessionInfoChanged`. La UI distingue "Este Studio (local)" de clientes externos. Si un cliente externo se desconecta, `connected=false` se muestra como "Desconectado" (hecho real); no se deduce nada mas.

**Etiquetas no confiables:** `sanitizeClientLabel` elimina caracteres de control y bidi, `< > & "`, colapsa espacios y trunca a 64 caracteres. QML muestra siempre texto plano; no se interpreta HTML ni se construyen rutas/comandos con etiquetas. Los textos de actividad se generan con nombres de pista/clip del proyecto y comandos conocidos; nunca se ejecuta nada a partir de texto mostrado.

---

## 2. Fuentes de eventos y deduplicacion

| Fuente | Cuando | Tratamiento |
|---|---|---|
| `ProjectController::changeSetAppliedEvent` | Tras aplicar el ChangeSet a los modelos y revalidar seleccion | Fuente **unica** de actividad de mutaciones confirmadas; genera highlights y navegacion (segun politica) |
| `DispatcherClient::eventReceived` tipo `command` | Fallos, conflictos, `simulate`, replay idempotente, comandos no mutantes (transporte, save, render, jobs, ...) | Actividad con resultado real; sin highlights de modificacion; `Conflict` puede generar highlight `Conflict`; nunca navega |
| `DispatcherClient::eventReceived` tipo `session`/`permission` | Attach/detach/close, emision de tokens/grants | Actividad de sesion/permisos con descripcion acotada (sin rutas/tokens sensibles) |
| `ProjectController::snapshotAppliedEvent` | Carga inicial, resync, cambio de proyecto, reconexion | Limpia highlights, actualiza grupo `Resync`, sincroniza caches; **no** inventa operaciones ni navega |
| `DispatcherClient::resyncRequired` | Gap/eviccion/desconexion de stream/reset | Limpia highlights, grupo `Resync` pendiente; se actualiza al llegar el snapshot |
| `DispatcherClient::eventHistoryReceived` | Journal recuperado al conectar | Grupos `historical=true`; nunca highlights/navegacion/cliente seguido; dedupe al llegar en vivo |
| `DispatcherClient::sessionClientsReceived` | Presencia | Modelo de clientes; valida seleccion; no crea actividad |

- **Dedupe:** `ProjectController` ignora ChangeSets con `seq <= ultimo`; `AgentActivityController` mantiene un anillo/set de hasta 1024 `seq` vistos (no crece sin limite) para descartar eventos repetidos. Los eventos crudos `type=="changeset"` se ignoran en `onRawEvent` porque ya se procesan tras aplicar.
- **Eventos de lectura:** los comandos de solo lectura (`*.get`, `*.list`, `midi.get_clip`, `analysis.*`, `events.*`, `history.list`, etc.) se ignoran para no llenar la actividad con refrescos internos de la GUI/agentes.
- **Comandos no mutantes relevantes:** `transport.play/stop/set_position`, `project.save`, `render.*`, `jobs.*`, `audio.preview*`, `plugin.open_editor/close_editor`, `session.*` se muestran como actividad sin highlights/navegacion (salvo los que generen ChangeSet real).
- **Comandos confirmados sin cambio efectivo:** un ChangeSet con `changes:[]` (p. ej. fijar la misma velocity) se registra como `"Sin cambios (<comando>)"` con severidad `muted`, sin highlights ni navegacion; no falsea modificaciones ni rompe la navegacion.

---

## 3. Clasificacion y resultado

- **`ActivityKind`:** derivado de topics/cambios y comando (`Track`, `Clip`, `Notes`, `Instrument`, `Mixer`, `Effects`, `Automation`, `Project`, `Transport`, `Jobs`, `Session`, `Permission`, `FileExport`, `Resync`, `Unknown`). `Notes` tiene prioridad si hay cambios de notas; `Instrument`/`Effects` antes que `Track` (que acompana al diff real con campos `instrument`/`effects`); `Mixer` cuando el comando es `mixer.*` o el diff de pista es solo de mezcla; `track.create` con instrumento por defecto del nucleo se clasifica `Track`.
- **`ActivityResult`:**
  - `Confirmed`: mutacion confirmada (ChangeSet) o comando no mutante correcto.
  - `Simulated`: evento `command` con `ok:true` y `details.simulate:true`; el proyecto no cambia, la revision no sube; nunca highlight/navegacion.
  - `Replay`: evento `command` con `idempotentReplay:true`; sin cambios nuevos; nunca highlight/navegacion.
  - `Error`: comando con `ok:false` y `errorCode` distinto de `STALE_REVISION`; se muestra codigo real (`PERMISSION_DENIED`, `VALIDATION_*`, etc.), `failedIndex` si existe; sin highlights/navegacion.
  - `Conflict`: `ok:false` con `errorCode:"STALE_REVISION"`; se muestra "Conflicto de revision: comando (esperada rX, actual rY)" usando `details.expectedRevision` y la revision del evento; **nunca se presenta como exito**; genera `conflictObserved` (toast) y un highlight `Conflict` sobre el contexto actual seguido (sin highlight de modificacion falso); no navega ni cambia el proyecto.
- **Structured error:** `ActivityGroup.errorCode`/`detail` y rol `errorCode` en QML; `opId`, `batchId`, `revision`, `eventSeq`, contadores `created/updated/deleted/totalChanges`, `detailsBounded` (lista acotada de lineas de detalle) accesibles en la fila expandida y en tooltips.

---

## 4. Agrupacion inteligente (coalescing)

Objetivo: cientos/miles de operaciones rapidas de notas (u otras) no convierten el timeline en ruido ni animan/cambian por cada nota; se preserva el orden autoritativo y la identidad de lotes.

- **Lote (`system.batch`):** un ChangeSet con `batch:true`, `batchItems:N`, `opId` (o `batchId` derivado `seq:<eventSeq>` si no hay opId) es **una sola transaccion de actividad**: `mergedEvents=1`, `batch=true`, `batchItems=N`; no se fusiona con eventos anteriores/posteriores. La UI muestra badge "LOTE xN" y el detalle conserva `lote de N comandos · batchId=...`.
- **Operaciones individuales rapidas:** si el grupo nuevo es `Confirmed`, no es batch y el **ultimo** grupo live de la cola tiene mismo `actor`, `kind`, `operation`, `primaryTrackId`, `primaryClipId` y `result=Confirmed`, y la diferencia de timestamp del servidor con el ultimo evento fusionado es `<= coalesceWindowMs` (defecto 800 ms, rango 0..10000; 0 desactiva), se fusiona en el grupo existente:
  - suma `created/updated/deleted/totalChanges` y los contadores primarios de la categoria dominante (p. ej. notas);
  - incrementa `mergedEvents`, actualiza `revision`, `eventSeq`, `lastTimestampMs` (ventana deslizante: una rafaga continua sigue agrupada);
  - reconstruye la descripcion agregada para notas (`"N notas creadas/modificadas/eliminadas en <clip>"`) o conserva la ultima descripcion con sufijo `(xN)`;
  - actualiza el highlight agregado de notas con la descripcion agrupada y el ultimo `eventSeq`;
  - `coalescedEvents` cuenta fusiones; no hay retraso artificial: cada evento se procesa al llegar y actualiza el grupo existente.
- Solo se fusiona con la cola (no se reordenan grupos antiguos); si otro actor/contexto interviene, el siguiente evento crea un grupo nuevo. Esto preserva el orden autoritativo de la actividad.
- **Ejemplo medido:** 200 notas en un `system.batch` → un grupo `"200 notas creadas en Piano 01"` con `batchItems=200`; 1000 actualizaciones individuales rapidas → 1 grupo con `mergedEvents=1000` y 999 fusiones (benchmark `bench_live_follow`); 400 updates reales por SDK en Studio → 1 grupo `"400 notas modificadas en Bench Clip"` (399 fusiones).
- **Highlights:** nunca se crea un highlight por nota individual en rafagas; se usa un highlight agregado `entityType="notes"` con `entityId=clipId`, descripcion agrupada y caducidad temporal. Otros tipos de entidad usan ids estables (trackId, clipId, effectId, trackId de instrumento/mixer, lane id de automatizacion, projectId).

---

## 5. Highlights temporales

- **Modelo:** `HighlightListModel` clave `(entityType, entityId, kind)`, max 256 (16..1000 configurable); cada entrada: `serial`, `entityType`, `entityId`, `trackId`, `clipId`, `kind`, `actor`, `revision`, `eventSeq`, `expiresAtMs`, `description`.
- **Tipos:** `track`, `clip`, `notes` (patron de notas del clip), `instrument`, `effect`, `mixer` (entityId=trackId; 0=master), `automation` (lane id), `project`. `Selected` se anade al contexto seguido solo si no hay ya Created/Modified/Conflict para esa entidad. `Pending` no se crea (no hay estado pending por entidad en el protocolo 2B.3). `Conflict` se anade sobre el clip/pista en contexto (o `project`) sin tapar el highlight Created/Modified si existe: `find` prioriza Conflict > Pending > Created > Modified > Deleted > Selected.
- **Cuando se crean:** solo para cambios reales confirmados de un cliente seguido, con superficie distinta de `ActivityOnly`, y sin pausa visual. **Nunca** para `requiresRefresh`/truncado, `simulate`, replay, error, comando no mutante o historico. Los highlights de entidades no seguidas no se crean (pero la actividad de todos los clientes si se registra).
- **Limpieza:** al borrar una pista se eliminan todos los highlights de esa pista (`removeForTrack`); al borrar un clip los del clip/notas (`removeForClip`); al llegar un snapshot/resync se limpia todo; un temporizador coarse de 250 ms solo activo mientras hay highlights o suspension por interaccion elimina los expirados (`highlightDurationMs`, defecto 4500 ms, 200..60000). Al cambiar a `ActivityOnly` se limpia todo y no se crean nuevos.
- **Accesibilidad y animacion:** cada highlight muestra simbolo (`+ ~ - * ! ...`) + etiqueta textual (`kindLabel`) + descripcion; el color acompana, nunca es el unico indicador. `animationsEnabled=false` o `reduceMotion=true` desactivan las animaciones QML de highlights (`Behavior` de color/opacidad); la informacion textual y los simbolos permanecen.
- **Contratos futuros:** los highlights se exponen por `entityType`/`entityId` y `highlightFor` para que futuros editores (Piano Roll/Device Rack/Mixer/Automation/Grids) los consuman sin acoplarse a QML.

---

## 6. Timeline, filtros e historial

- `ActivityTimelineModel` (max 200 grupos, 10..1000 configurable) conserva los grupos en orden cronologico de llegada (mas reciente al final; la UI auto-desplaza al final salvo en `FreeNavigation`). Cada grupo tiene: `groupId`, `actor`, `clientId`, `clientLabel`, `isLocal`, `kind`, `operation`, `description`, `detail`, `result`, `revision`, `eventSeq`, `firstSeq`, `lastSeq`, `timestampMs`, `lastTimestampMs`, `batch`, `batchItems`, `batchId`, `opId`, `errorCode`, `created/updated/deleted/totalChanges`, `mergedEvents`, `trackId`, `clipId`, `historical`, `severity`, `detailsBounded`.
- **Filtros (`ActivityFilterModel`):** por cliente (`actor` o todos), por tipo de operacion (`kind` o todas) y por resultado (`confirmed/simulated/replay/error/conflict` o todos). Las opciones de cliente se actualizan con la presencia; la UI usa `QSortFilterProxyModel` sobre el timeline.
- **Historial vs live:** el journal en memoria del daemon (4096 eventos) se consulta acotado (80 eventos al conectar) para mostrar contexto reciente; esos grupos se marcan `historical=true` con badge HISTORIAL en QML y opacidad reducida. **No** se presentan como historial permanente, auditoria completa ni replay; no generan highlights, navegacion ni cambios de seleccion. Si un evento ya historico llega despues por el stream live, se promueve en su fila a live sin duplicar (dedupe por `eventSeq+operation+actor`).
- **Resync:** `onResyncRequired(reason)` limpia highlights y crea/actualiza un unico grupo `Resync` (`"Resincronizacion requerida: <reason>"`); `onSnapshotApplied` actualiza ese mismo grupo a `"Estado resincronizado desde snapshot"` con `rev`, `eventSeq`, pistas, clips y la nota "sin operaciones individuales inventadas"; incrementa `resyncCount` y registra `lastResyncReason`. Si el snapshot llega sin resync previo (carga inicial/reopen), se anade un grupo `Resync` live de control. No se crean grupos por entidades del snapshot.
- **Detalle acotado:** `detail` max 640 caracteres; `detailsBounded` max ~10 lineas de 140-220 caracteres; la UI permite expandir una fila para ver `detail`, `errorCode`, `batchId`, `opId`. `opId`/etiquetas se sanean/acotan; nunca se muestran tokens ni se ejecuta texto.

---

## 7. Estado del cliente seguido y "progreso" honesto

`followedClientStatus` y `followedClientStatusDetail` solo usan hechos verificables:

- estado `Conectado` / `Desconectado` / `Estado desconocido` desde `session.clients`;
- ultima operacion live del cliente seguido (`operation`, `resultLabel`, `revision`) o `"sin operaciones recientes"`;
- numero de operaciones observadas (`operationCount`) y perfil/etiqueta declarada como metadato.

**No se muestra** "pensando", "razonando", "componiendo", "planificando", porcentajes ni barras de progreso inventadas. No hay campo de "job en curso" de un agente si no existe un evento real de job; los jobs reales del proyecto se registran via eventos `jobs.*`/comandos y su estado vive en el nucleo. Cualquier metadata opcional futura (p. ej. agente declara modelo/proveedor o fase) sera un contrato aditivo explicito y opcional, nunca inferida por Live Follow.

**Pausa visual vs control del agente:** el boton "Pausar seguimiento visual" y `suspendFollow()/resumeFollow()` solo afectan a la presentacion (navegacion/highlights); no llaman al daemon, no cancelan operaciones y no existe boton/metodo de "detener agente" en 2B.3. El control compartido de agentes, aprobaciones, Take Control/Resume y replay/undo atribuido corresponde a 2B.9.

---

## 8. Cotas y configuracion

| Parametro | Defecto | Rango | Persistencia |
|---|---|---|---|
| `coalesceWindowMs` | 800 ms | 0..10000 (0 desactiva) | runtime (`configChanged`) |
| `highlightDurationMs` | 4500 ms | 200..60000 | runtime |
| `interactionCooldownMs` | 3000 ms | 200..60000 | runtime |
| `autoSuspendOnInteraction` | true | bool | runtime |
| `maxActivityEntries` | 200 | 10..1000 | runtime |
| `maxHighlightEntries` | 256 | 16..1000 | runtime |
| `animationsEnabled` | true | bool | `WorkspaceState` (`follow/animations`) |
| `reduceMotion` | false | bool | `WorkspaceState` (`follow/reduceMotion`) |
| modo / superficie / cliente / editor activo | live_follow / main_editor / auto / arrangement | enums | `WorkspaceState` (`follow/mode`, `follow/surface`, `follow/selectedClient`, `follow/activeEditor`) |

Otras cotas internas: 32 clientes, 1024 `seq` vistos, 640 nombres de pista y 2304 de clip en cache, 32 highlights por ChangeSet, 16 ids por categoria en un batch, 8 lineas en `detailsBounded` de cambio. Ningun texto de actividad puede exceder los limites indicados.

---

## 9. Seguridad y no-objetivos

- Sin ejecucion de comandos/rutas desde etiquetas o descripciones; sin apertura de URLs/archivos; sin evaluacion de expresiones; sin HTML.
- Sin lectura de tokens por la capa de presentacion (solo actor/clientId/profile/label y eventos ya autorizados por el daemon).
- Sin mutaciones desde `AgentActivityController` (`ProjectController` solo selecciona pista/clip en respuesta a navegacion aplicada; no modifica el proyecto).
- Sin persistencia del timeline/highlights (son estado de presentacion en memoria); el proyecto sigue en v7.
- Sin historial permanente/auditoria/undo atribuido ni replay visual: eso pertenece a 2B.9/Fase 3 y se documenta como futuro.
