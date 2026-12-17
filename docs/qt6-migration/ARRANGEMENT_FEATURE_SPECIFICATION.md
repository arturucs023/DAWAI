# ARRANGEMENT_FEATURE_SPECIFICATION - Especificacion preliminar de edicion de Arrangement (roadmap)

- **Estado:** **especificacion preliminar / roadmap**. La Fase 2B.3 **no implementa** estas funciones de edicion; solo define el contrato de navegacion semantica (`SEMANTIC_NAVIGATION_CONTRACT.md`) y la superficie de validacion que muestra clips/pistas reales y actividad. No se ha escrito codigo de edicion de Arrangement, ni se ha copiado codigo, formato, recursos ni assets de ninguna DAW propietaria.
- **Objetivo:** fijar el lenguaje comun, el alcance funcional, las dependencias y el requisito de paridad MCP/API/CLI/SDK para que la futura implementacion de Arrangement (Fase 3+, con los cambios de nucleo que se aprueben) sea coherente con el modelo AI-Native, headless-first, compartido y v7→v8 cuando corresponda.
- **Regla de oro:** **toda operacion musical nueva debe tener equivalente en el nucleo/Dispatcher y por tanto en MCP, API JSONL, CLI y SDK**; la UI no puede ser la unica via. Las operaciones pasan por el hilo de control unico de la sesion (revision, `expectedRevision`, idempotencia, permisos, `confirm`, ChangeSet, `simulate`, journal), nunca por logica musical en QML.

---

## 1. Vocabulario y modelo de datos propuesto (a validar en 2B/3)

- **Pista (Track):** MIDI/audio/bus; contiene clips, instrumento, efectos, ganancia/pan/mute/solo/sends, automatizacion.
- **Clip:** region temporal en una pista (`startTick`, `lengthTicks`, contenido MIDI o referencia audio); puede tener fades, ganancia, pitch, warp/freeze, automation propia y estado link/unique.
- **Nota MIDI:** `id`, `pitch`, `startTick`, `lengthTicks`, `velocity`, `channel`, `probability` (v7 actual); futuras extensiones necesitaran version de formato.
- **Seccion/Region:** rango con nombre y color; **Marcador:** punto temporal; **Anotacion:** metadato de texto (no ejecuta nada).
- **Track Group:** agrupacion logica de pistas con estado compartido; **Arrangement Section:** agrupacion temporal de secciones.
- **Tempo Map / Time Signatures:** lista de cambios de tempo/compas en ticks (sustituira al tempo unico actual en una migracion de formato aprobada).
- **Undo/Redo:** sigue siendo historial unico de la sesion en el daemon; las operaciones de edicion deben ser transaccionales (un lote atomico = una entrada de undo cuando aplique).
- **Formato:** el proyecto actual es v7. Cualquier campo nuevo (fades avanzados, warp, comping, tempo map, etc.) requiere propuesta de formato v8/versionado y migracion aprobada; no se introduce de forma silenciosa en 2B.3.

---

## 2. Herramientas y operaciones de edicion (roadmap)

Cada fila indica: comportamiento esperado, dominio semantico para Live Follow, dependencia de nucleo/formato, y comandos equivalentes obligatorios en MCP/API/CLI/SDK (mismos nombres/params/resultados en `Dispatcher`).

### 2.1 Seleccion, Slice, Snap/Free, multi-cut y notas que cruzan cortes

| Funcion | Comportamiento esperado | Dependencias | Contrato de comandos (MCP/API/CLI/SDK) |
|---|---|---|---|
| **Slice / Split** | Dividir clips (o seleccion multiple) en un tick o en multiples ticks; el clip izquierdo conserva `startTick` y acorta `lengthTicks`; el derecho nace con `startTick=corte` y `lengthTicks=resto`; ids nuevos estables; undo atomico. | Nucleo Arrangement, transacciones, ids. | `clip.split(trackId, clipId, atTick)`; **multi-cut** `clip.split_many(trackId, clipIds[], ticks[])` o `edit.slice(range, ticks[])`; `clip.split_at_playhead` equivalente via `atTick=position`. `simulate` devuelve preview de ids/tramos sin mutar. |
| **Snap / Free** | Snap configurable (bar, beat, 1/2..1/32, triplet, grid, eventos) frente a edicion libre; el snap es una preferencia de edicion/UI pero **los comandos del nucleo reciben ticks absolutos ya resueltos** (los agentes pueden usar ticks exactos o un parametro `snap` opcional con la misma funcion determinista del nucleo). | Preferencias UI (`WorkspaceState`) + helper de cuantizacion en nucleo para agentes. | Parametros opcionales `atTick`/`startTick` siempre absolutos; comando auxiliar `edit.resolve_snap(tick, grid)`/`edit.grid_info` de lectura; `midi.quantize` existente se mantiene. |
| **Notas que cruzan cortes** | Al cortar un clip MIDI en `T`: notas con `start < T < end` se recortan/duplican segun politica configurable (`split` parte la nota en dos con ids nuevos; `trim` deja la nota en un lado; `keep` conserva nota completa en un lado si cabe); nunca se pierde audio/nota silenciosamente. Para audio, el corte referencia offset de muestra/ticks. | Motor de split en nucleo; politica explicita y testeada. | `clip.split` acepta `notePolicy: "split"|"trim_left"|"trim_right"|"keep"`; `clip.split_many` aplica la misma politica; resultado indica notas divididas/recortadas. `simulate` permite revisar el efecto. |
| **Seleccion de rango / multi-clip** | Seleccion de rango temporal o de multiples clips/pistas para operar en bloque; seleccion es estado de presentacion del usuario (no del proyecto). Para agentes, los comandos reciben **listas de ids/rangos** explicitos (no dependen de la seleccion visual). | Modelo de seleccion de UI; comandos con arrays de ids/rangos. | Todos los comandos de edicion aceptan `clipIds[]`/`trackIds[]`/`range:{startTick,endTick}`; no existe "operar sobre la seleccion de la UI" como contrato de servidor. |

### 2.2 Herramientas de edicion: Select, Draw, Paint, Erase, Mute

| Herramienta | Comportamiento | Comandos/operaciones equivalentes |
|---|---|---|
| **Select** | Seleccionar notas/clips/pistas/rangos; en UI herramienta de raton; para agentes no hay "seleccion" en servidor: se opera por ids. | Sin mutacion; `project.get`/`track.get`/`midi.get_clip` para descubrir ids. |
| **Draw** | Crear nota/clip en rejilla o posicion libre (snap/free); crear clip vacio/audio. | `midi.add_note` existente; `midi.create_clip`, `audio.create_clip` existentes; `edit.draw_note(trackId, clipId, pitch, startTick, lengthTicks, velocity, channel, probability)` alias de `midi.add_note` solo si aporta semantica nueva; mantener un unico comando canonico. |
| **Paint** | Pintar notas repetidas en rejilla (drag); pintar eventos de automatizacion; pintar velocity/probabilidad. | `midi.paint_notes(clipId, pattern, startTick, steps, pitchMask, velocity...)` o `system.batch` de `midi.add_note`/`midi.update_note`; para automatizacion `automation.add_point`/nuevo `automation.paint_points`. Debe ser transaccional (un ChangeSet) y admitir `simulate`. |
| **Erase** | Borrar notas/clips/eventos bajo el cursor o seleccion; enmascarar por pitch/velocity/range. | `midi.delete_note` existente; nuevo `midi.delete_notes(clipId, filter/range)` transaccional; `clip.delete` existente (destructivo, confirmacion 2B.9); `automation.delete_point`. |
| **Mute** | Silenciar notas/eventos o clips/pistas (escuchar sin borrar). Pista ya tiene `mixer.set_mute`; para notas/clips se requiere modelo de mute por nota/clip. | Pista: `mixer.set_mute` existente. Nota/clip: futura propiedad `muted` (requiere formato v8): `midi.set_note_muted`/`midi.mute_notes` y `clip.set_muted`; no confundir con borrar. `simulate` y ChangeSet de propiedad. |

### 2.3 Slip Editing, Stretch, Range/Razor

| Funcion | Comportamiento | Dependencias | Contrato obligatorio |
|---|---|---|---|
| **Slip Editing** | Desplazar el contenido interno de un clip (notas/audio) sin mover su posicion/limites; en MIDI desplaza notas dentro del clip (con wrap/truncado configurable); en audio cambia `offsetTicks`/offset de muestra; reversible. | Nucleo clips MIDI/audio; para audio offsets no destructivos; formato. | `clip.slip(trackId, clipId, deltaTicks, mode)` con `mode: "shift"|"wrap"|"trim"`; en audio actualiza `offsetTicks`; resultado/ChangeSet con notas o clip actualizados; `simulate` soportado. |
| **Stretch** | Cambiar duracion de clip/notas manteniendo pitch (MIDI: escala tiempos; audio: time-stretch; puede usar `audio.process_stretch` offline existente para WAV, pero la operacion viva de clip requiere motor/render o referencia). | Audio stretch en tiempo real offline/worker; MIDI stretch determinista; formato y calidad. | `clip.stretch(trackId, clipId, ratio, algorithm, preservePitch)` o `clip.resize` + `midi.stretch`; para audio devuelve job/render result si es offline; `simulate` para preview; nunca bloquear hilo GUI/RT. |
| **Range / Razor** | Seleccionar rango temporal (entre marcadores o con razor) y aplicar operaciones al rango: cortar en dos bordes, aislar, borrar, silenciar, duplicar, insertar, eliminar; feedback visual de rango. | Modelo de rango en UI; en servidor los comandos reciben `startTick,endTick`; utilidades de rango en nucleo. | `edit.range_*` o reutilizar `clip.split`/`edit.delete_time`/`edit.duplicate_time` con `range`; `clip.split_many` en los bordes; `edit.extract_range`/`edit.crop_range` para aislar; todo transaccional y con `simulate`. |

### 2.4 Fades, crossfades, ganancia/pitch de clip

| Funcion | Comportamiento | Contrato obligatorio |
|---|---|---|
| **Fades** | Fade in/out (curva lineal/exponencial/equal-power) en clips de audio; en MIDI puede ser fades de velocity/expresion (futuro). `clip.set_fades` existe en v7 para audio (ticks basicos); extender con `curve` y validacion. | `clip.set_fades(trackId, clipId, fadeInTicks, fadeOutTicks, curveIn, curveOut)`; `simulate`; para MIDI `midi.fade_velocity(clipId, from, to, curve)` futuro. |
| **Crossfades** | Al solapar clips de audio en la misma pista, crossfade automatico/manual con curva; el render debe aplicarlo de forma determinista; no ocultar clipping. | `clip.set_crossfade(trackId, clipAId, clipBId, curve, lengthTicks)` o `clip.auto_crossfade`; must be reflected in offline render and snapshot; ChangeSet de ambos clips. |
| **Clip Gain** | Ganancia no destructiva por clip (dB/lineal) aplicada antes de la mezcla; en audio y MIDI (escala velocity si se indica). | `clip.set_gain(trackId, clipId, gainDb)`; render lo aplica; ChangeSet `clip.updated`; `simulate`. |
| **Clip Pitch** | Transposicion no destructiva de audio (pitch-shift manteniendo duracion) y de notas MIDI (semitonos); limitar rango y documentar artefactos/calidad. | `clip.set_pitch(trackId, clipId, semitones, preserveDuration)`; MIDI actualiza notas via diff; audio usa motor de pitch/time-stretch; `simulate` y job/worker si es costoso. |

### 2.5 Glue/Merge, Consolidate, Linked/Make Unique

| Funcion | Comportamiento | Contrato obligatorio |
|---|---|---|
| **Glue / Merge** | Unir clips contiguos o solapados de una pista en uno solo conservando contenido/posiciones/fades (audio: referencia/render interno; MIDI: une notas); validar mismo tipo/pista; undo atomico. | `clip.glue(trackId, clipIds[])` / `clip.merge`; devuelve id nuevo y elimina/absorbe antiguos; ChangeSet atomico; `simulate` con preview de ids. |
| **Consolidate** | Renderizar un rango/pista/cadena de efectos a un nuevo clip de audio (o clip MIDI congelado) sin destruir originales por defecto; requiere render offline/worker y permisos de archivo; documentar calidad/pdc. | `clip.consolidate(trackId, startTick, endTick, options, targetTrackId?)`; genera WAV en dir permitido + clip de audio; puede ser `jobs.start` si es largo; `simulate` no escribe archivo (validacion). |
| **Linked / Make Unique** | Duplicar clips/notas como instancias enlazadas (editar una actualiza todas) o independientes; en v7 `clip.duplicate` crea ids nuevos sin enlace. El enlace requiere formato/version nuevo y reglas de consistencia/undo. | `clip.duplicate(..., linked:true|false)` retrocompatible (`linked` default false); `clip.make_unique(clipIds[])` rompe enlaces creando copias independientes; `clip.set_link`/`clip.unlink`; ChangeSet con ids/estado de enlace; `simulate`. |

### 2.6 Track Groups, Arrangement Sections, Ripple, Insert/Remove/Duplicate Time

| Funcion | Comportamiento | Contrato obligatorio |
|---|---|---|
| **Track Groups** | Agrupar pistas para edicion/mezcla coordinada (mover, mutear, solo, volumen relativo, color); el proyecto v7 ya tiene `groups` y `group.assign`; ampliar semantica de edicion grupal sin romper v7. | `group.create/list/delete/assign` existentes; nuevos `group.set_flags/group.fold` y operaciones que acepten `groupId` o se apliquen por lote atomico; cambios de pista via `track.update`/`mixer.set_*`; `simulate`. |
| **Arrangement Sections** | Secciones con nombre (Intro/Verse/Chorus) con rango, color, repeticion/orden; editar secciones y mover/duplicar bloques; los marcadores/regiones ya existen parcialmente (`marker.*`, `region.*`). | `section.create/update/delete/list/reorder/duplicate`; relacion con markers/regions en snapshot; ChangeSet tipado; `simulate` y undo unitario. |
| **Ripple** | Edicion con desplazamiento automatico de clips/eventos posteriores al insertar/borrar/mover/duplicar (ripple delete/insert/move) por pista o proyecto; debe ser determinista, reversible y claramente indicada en preview. | `edit.ripple_delete(range/clipIds, scope)` o `clip.delete(..., ripple:true)`; `edit.ripple_insert(startTick,length,scope)`; `edit.ripple_move`; resultado incluye entidades desplazadas; `simulate` obligatorio antes de aplicar en agentes (recomendado). |
| **Insert Time / Remove Time / Duplicate Time** | Insertar silencio/compas en un rango (todos los clips/automatizacion/marcadores posteriores se desplazan); eliminar rango (recorta/elimina y compacta); duplicar rango (copia clips/eventos y desplaza posteriores); scope pista/proyecto/track group. | `edit.insert_time(startTick, lengthTicks, scope)`; `edit.remove_time(startTick, endTick, scope)`; `edit.duplicate_time(startTick, endTick, times, scope)`; todos devuelven mapa de desplazamientos/replicas y un unico ChangeSet (o `requiresRefresh` si excede limites); `simulate` con resumen. |

### 2.7 Markers, Protected Regions, Annotations, Clip Automation

| Funcion | Comportamiento | Contrato obligatorio |
|---|---|---|
| **Markers** | Crear/editar/borrar/reordenar marcadores temporales con nombre/color; `marker.create/list/delete` existen; anadir `marker.update`, `marker.move`, snap opcional. | `marker.create/update/move/delete/list`; ChangeSet `project.updated` (markers); `simulate`; permisos. |
| **Protected Regions** | Rangos protegidos que bloquean o avisan ante ediciones destructivas/automaticas (p. ej. un agente no puede borrar dentro sin aprobacion/forzar); deben aplicarse en el **nucleo** (servidor), no solo en UI. | `region.protect(regionId/range, lockMode)`; comandos de edicion rechazan o devuelven `PROTECTED_REGION` con detalle; `region.unprotect`; `simulate` indica conflictos; auditoria/activity. |
| **Annotations** | Notas/metadatos de texto en compases/clips (no se ejecutan ni renderizan audio); utiles para agentes/usuarios; texto acotado/saneado. | `annotation.create/update/delete/list` con `trackId/clipId/tick/range/text`; texto max acotado y sin HTML; ChangeSet `project.updated`/`clip`; `simulate`. |
| **Clip Automation** | Automatizacion ligada a un clip (ganancia/pitch/filtro/parametro) que se mueve con el clip y se repite con el; complementa automation de pista/proyecto existente (`automation.*`). | Modelo v8 con `automationScope:"clip"`; `automation.create_lane(scope:"clip", clipId, target, ...)`, `automation.add_point/update_point/delete_point` existentes extendidos; render y snapshot; ChangeSet tipado; `simulate`. |

### 2.8 Tempo Map y Time Signatures

| Funcion | Comportamiento | Contrato obligatorio |
|---|---|---|
| **Tempo Map** | Lista ordenada de cambios de tempo (`tick`, `bpm`, curva de rampa opcional) en lugar de un tempo global; afecta a reproduccion, render, conversion ticks↔segundos y metronomo; el tempo global actual sigue siendo el caso degenerado de un punto. | Formato v8 con `tempoMap[]`; comandos `tempo.get_map`, `tempo.set_map`, `tempo.add_point`, `tempo.update_point`, `tempo.remove_point` (compatibilidad: `transport.set_tempo` actualiza/crea el punto 0 o falla con guia si hay mapa); `project.get`/snapshot y render usan el mapa; `simulate` y validacion de rangos/orden. |
| **Time Signatures** | Lista de cambios de compas (`tick`, numerador, denominador); afecta a rejilla, compas, snap, metronomo y UI; el compas global actual es el caso base. | `timesig.get_map/set_map/add_point/remove_point`; snapshot/ChangeSet; render/transporte usan el mapa; `simulate`; tests musicales deterministicos. |

### 2.9 Futuro: Comping, Warp, Freeze

| Funcion | Comportamiento | Contrato obligatorio |
|---|---|---|
| **Comping** | Tomas/regiones alternativas de una pista (p. ej. voces) con seleccion de mejores tomas por compas y edicion no destructiva; requiere modelo de takes/lanes y render/mezcla. | Propuesta de formato v8; comandos `comp.*` (crear pista de comping, asignar tomas/regiones, seleccionar take por rango, flatten a clip); `simulate`, undo por edicion, render consistente. |
| **Warp** | Warp markers en audio (stretch no uniforme por segmentos) con preservacion de pitch; requiere motor de warp en worker/offline y formato de marcadores de warp; documentar calidad y coste. | `clip.warp_add_marker`, `clip.warp_move_marker`, `clip.warp_remove_marker`, `clip.warp_set_mode`; render offline/jobs; snapshot v8; `simulate`; nunca en hilo RT/GUI. |
| **Freeze** | Congelar pista/bus a audio para liberar CPU/plugins y consumir como clip/referencia, con opcion de descongelar/volver al estado vivo; requiere render fiable y cache por sesion. | `track.freeze(trackId, options)`, `track.unfreeze(trackId)`; genera/referencia WAV en dir permitido (job si largo), estado en proyecto v8, ChangeSet; render usa el freeze; `simulate` no escribe; permisos/archivo. |

---

## 3. Requisitos transversales para toda operacion musical nueva

1. **Paridad de interfaces:** cada comando se registra en `CommandSpec` (nucleo) y queda disponible automaticamente en MCP (`daw.exe mcp`), API JSONL (`daw serve`), CLI (`dawai-client`) y SDK Python/C++ (`SharedSessionClient`/`CoreClient::request`). No se aceptan operaciones "solo UI".
2. **Sesion compartida:** ejecucion en el hilo de control unico del `ProjectSession`; `expectedRevision` opcional, `opId` idempotente, `simulate` obligatorio en comandos mutantes, permisos de servidor y `confirm=false` hasta 2B.9; **un ChangeSet derivado del estado autoritativo** (nunca construido desde parametros) y una sola revision por operacion/batch.
3. **Atomicidad y undo:** operaciones multi-entidad (`split_many`, `glue`, `insert/remove/duplicate time`, `quantize`, `consolidate` sobre varias pistas) deben ser transaccionales: todo o nada, un unico ChangeSet y una unica entrada de undo cuando corresponda; si el diff supera limites (`requiresRefresh`), el cliente resincroniza snapshot sin highlights parciales.
4. **Integracion con Live Follow:** los nuevos topics/cambios deben generar actividad/highlights/navegacion semantica usando ids estables; los lotes de cientos/miles de notas se siguen agrupando; las operaciones de edicion masivas no deben provocar miles de highlights por entidad; los rangos (`range`) y tipos nuevos deben tener `EditorTarget`/contrato documentado.
5. **Render y reproduccion:** fades/crossfades/ganancia/pitch/clip automation/tempo map/time signatures/comping/warp/freeze deben reflejarse en reproduccion y render offline de forma determinista; las operaciones costosas usan `jobs.*`/workers y nunca bloquean GUI/RT; no se oculta clipping (Float32 conserva headroom; PCM recorta; `normalize` explicito).
6. **Formato y compatibilidad:** v7 se conserva en 2B.3; cada campo nuevo requiere propuesta v8 con migracion, validacion de snapshots, compatibilidad de carga de v7 y tests de persistencia/render. Las features no soportadas deben responder error claro (`NOT_IMPLEMENTED`/`VALIDATION_*`) y nunca simularse.
7. **Seguridad:** textos de anotaciones/etiquetas se sanean y acotan; rutas solo en directorios permitidos (`PathGrants`); plugins/extensiones no ejecutan codigo desde QML; `confirm=false` y aprobaciones humanas para destructivos siguen reservadas a 2B.9.
8. **Tests:** por cada feature: tests unitarios de nucleo (incluido `simulate` sin mutacion y conflicto `STALE_REVISION`), tests de ChangeSet/eventos, tests SDK/MCP/API, test de render/round-trip cuando aplique, y demo/evidencia real con Studio/daemon; sin copiar codigo o assets de DAW propietarias. Las decisiones de UX se validaran contra `DESIGN_SYSTEM.md` y `UX_WORKFLOWS.md` (A1 Modular Dark, Inter, Lucide, accesibilidad).

---

## 4. Fases sugeridas (orden propuesto, no autorizado en 2B.3)

1. **Contratos y modelo de datos:** definir comandos, estructuras y extension de formato (v8) para tiempo/rango/secciones/clips; tests de contrato y `simulate`.
2. **Edicion basica de clips/notas:** split/slice, multi-cut con politica de notas que cruzan cortes, snap/free helper, Draw/Paint/Erase/Mute, Slip, fades/ganancia/pitch de clip, glue/merge.
3. **Tiempo y estructura:** markers/regiones protegidas/anotaciones, track groups/sections, ripple, insert/remove/duplicate time, tempo map y time signatures.
4. **Operaciones avanzadas:** linked/make unique, clip automation, consolidate, comping/warp/freeze (con jobs y render validado).
5. **UX de Arrangement de producto:** herramientas de edicion, seleccion/rango/razor, lanes, previews y accesibilidad, siempre espejo de comandos del nucleo; Live Follow semantico por rango/tipo.

Cada fase requiere aprobacion explicita; 2B.3 no inicia ninguna.

---

## 5. Capacidades pendientes del objetivo "piano solo de 3 minutos con IA" (registro, no implementado en 2B.3)

El objetivo futuro sigue siendo que un agente/usuario pueda producir una pieza de piano solo de ~3 minutos con calidad expresiva y sin clipping. Estado actual (2B.2/2B.3): `dawai.piano` es un sintetizador nativo modelado basico; hay creacion de pistas/clips/notas/velocidad, render WAV/MP3 y evaluacion musical basica; **no** existen aun las capacidades expresivas necesarias. Quedan registradas como pendientes para fases futuras (no implementadas ni simuladas en 2B.3):

| Capacidad pendiente | Por que importa al piano de 3 minutos | Requisito futuro minimo |
|---|---|---|
| **Pedal sustain / CC64** | Legato, resonancia y frases pianisticas reales; sin pedal el piano suena seco. | Modelo MIDI con CC64/half-pedal (formato v8), interpretacion en `dawai.piano`/motor y render; comandos `midi.add_cc`/`midi.set_cc64` o equivalente con paridad MCP/API/SDK; test auditivo/render. |
| **Articulaciones / keyswitches** | Diferenciar staccato/legato/acentos/tenuto y tecnicas. | Contrato de articulaciones por nota/region, keyswitches o mapas de sample; render y snapshot; `simulate`. |
| **Tempo variable / rubato / tempo map** | Interpretacion musical humana, no metronomo fijo; encaja con Tempo Map (seccion 2.8). | Tempo map/curvas de tempo en v8, render y reproduccion; comandos `tempo.*`; evaluacion de timing. |
| **Performance expresiva** | Microtiming, dinamica por nota, voz, pedal y fraseo; no solo velocity estatica. | Modelo de expresion (timing offsets, curvas de velocity/dinamica, humanizacion controlada, CC continua/aftertouch), edicion y render deterministico; tests musicales. |
| **Recursos de piano realistas** | Un sintetizador basico no basta para calidad de piano de concierto. | Sampler multi-muestra con capas de velocity/round-robin/resonancia (recursos propios o con licencias compatibles, nunca assets propietarios), o sintetizador fisico mejorado; banco/registro de recursos y licencias. |
| **Dinamica y fraseo** | Arcos de tensión/relajacion, balance de voces, pedalizacion y rubato coherentes a 3 minutos. | Herramientas/analisis de dinamica y fraseo (curvas, auditoria de balance de voces), evaluacion iterative y edicion asistida; no basta una sola pasada. |
| **Evaluacion iterativa** | Medir densidad, balance entre voces, clipping, legato, variacion y forma; iterar sobre el resultado sin bucles ciegos. | Evaluador musical mas alla de `music.evaluate` actual: metricas por pasaje, comparacion antes/despues, deteccion de clipping real en render (peak/RMS/true-peak), criterios de aceptacion; ciclo proponer→render→evaluar→ajustar con aprobacion humana. |
| **Exportacion sin clipping** | Entregable final de 3 minutos debe tener headroom/true-peak controlado. | Render final con limitador/true-peak/normalizacion explicita, verificacion de clipping PCM16/Float32, metadatos de loudness/peak; `render.*`/`jobs.*` con paridad y evidencia. |

Estas capacidades no se implementan en 2B.3; cualquier trabajo futuro debe pasar por propuesta de formato/contrato, comandos MCP/API/CLI/SDK equivalentes, tests y aprobacion explicita, manteniendo la regla de no usar codigo ni assets propietarios.
