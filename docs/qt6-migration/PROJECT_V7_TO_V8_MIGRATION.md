# Migración de proyecto v1..v7 → RoutingGraph v8 (en memoria)

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Fase:** 2B.5 Routing Grid
- **Implementación:** `projectFromDocumentJson` / `buildRoutingGraphFromLegacy` (`src/core/Project.cpp`, `src/core/RoutingGraph.cpp`)
- **Objetivo:** todo proyecto histórico v1..v7 se abre de forma determinista con un `RoutingGraph` canónico en memoria; el escritor conserva v7 cuando no hay pérdida y usa v8 cuando el routing avanzado lo requiere.

## 1. Regla general

Al cargar un documento con `formatVersion` 1..7:

1. Se valida el proyecto legacy (incluye `tracks[].sends`, `effects.params.sidechainTrackId` y, según versión, campos v4..v7).
2. Se ejecuta `buildRoutingGraphFromLegacy(p)` para derivar el grafo en memoria.
3. Se valida el resultado (`validate(p)` incluye `validateRoutingGraph`).
4. Se conserva `p.filePath` y el resto del modelo sin pérdida de instrumentos, efectos, plugins, automatización, clips, notas, marcadores, regiones ni grupos.

La migración **no** reescribe el archivo en disco: solo construye el modelo en memoria. El siguiente guardado aplica la política de escritura v7/v8.

## 2. Algoritmo determinista de construcción legacy → RoutingGraph

Entrada: `Project` con `tracks` (en orden), `sends` y `effects.params.sidechainTrackId`.
Salida: `RoutingGraph` con `schemaVersion: 1`, `graphId: "project.routing"`, `nextConnectionSeq: 1`.

1. **Nodo master** `master` (`kind: master`, `trackId: 0`).
2. Para cada pista `t` (en el orden de `p.tracks`):
   - `kind = bus` si `t.kind == TrackKind::Bus`; si no `track`.
   - `id = bus.<t.id>` o `track.<t.id>` (canónico).
   - `metadata = {}`.
3. Para cada pista `t` (en orden):
   - **Conexión directa al master:**
     - pista normal: `id = direct.<t.id>`, `source = track.<t.id>`, `target = master`, `kind = direct`, `gainDb = 0`, `enabled = true`, `sendMode = post_fader`, `targetEffectId = 0`.
     - pista bus: `id = busmaster.<t.id>`, `source = bus.<t.id>`, `target = master`, resto igual.
   - **Sends** (`t.sends`, en orden): para cada `SendRef { busTrackId, gainDb }`:
     - si `busTrackId` corresponde a una pista existente: `id = send.<t.id>.<busTrackId>`, `source = <nodo de t>`, `target = <nodo de busTrackId>`, `kind = send`, `gainDb = send.gainDb`, `enabled = true`, `sendMode = post_fader` (v7 no distinguía pre/post), `targetEffectId = 0`.
     - si la pista destino no existe se omite (el proyecto legacy ya habría sido rechazado por validación).
   - **Sidechain** (`t.effects` en orden): para cada efecto con `kind == "compressor"` que tenga `params.sidechainTrackId`:
     - `srcTrack = llround(sidechainTrackId)`; si `srcTrack != 0` y existe pista fuente:
       - `id = sidechain.<srcTrack>.<t.id>.<effect.id>`, `source = <nodo de srcTrack>`, `target = <nodo de t>`, `kind = sidechain`, `gainDb = 0`, `enabled = true`, `sendMode = post_fader`, `targetEffectId = effect.id`.
     - efectos que no son compresor o sin sidechain se ignoran para routing.
4. Orden de `connections`: por pista, primero su direct/busmaster, luego sus sends, luego sus sidechains. El orden es reproducible y las claves se comparan ordenadas por id cuando hace falta.

### 2.1 Ejemplo v7

```json
{
  "formatVersion": 7,
  "project": {
    "id": 1, "nextId": 10,
    "tracks": [
      { "id": 2, "kind": "midi", "name": "Lead",
        "sends": [{ "busTrackId": 4, "gainDb": -6.0 }],
        "effects": [{ "id": 6, "kind": "compressor", "params": { "sidechainTrackId": 3 } }] },
      { "id": 3, "kind": "midi", "name": "Drums" },
      { "id": 4, "kind": "bus", "name": "Bus", "sends": [] },
      { "id": 5, "kind": "bus", "name": "Other", "sends": [] }
    ]
  }
}
```

Deriva en memoria:

- Nodos: `master`, `track.2`, `track.3`, `bus.4`, `bus.5`.
- Conexiones: `direct.2→master`, `send.2.4` (−6 dB post-fader), `sidechain.3.2.6` (targetEffectId 6), `direct.3→master`, `busmaster.4→master`, `busmaster.5→master`.
- `Track.sends` y `params.sidechainTrackId` siguen presentes en memoria como proyección legacy.

## 3. Migraciones v1..v7 (histórico preservado)

Las migraciones de campos de proyecto anteriores se mantienen intactas y se ejecutan antes de construir el routing:

- v1 → v2..v7: campos por defecto (p. ej. `masterGainDb = 0`, `pdcEnabled = true`, tiempos, etc.) según el lector existente.
- `sends` y `sidechainTrackId` ausentes se interpretan como vacío/0.
- Proyectos con plugins/efectos/instrumentos preservan estado (`pluginStateBase64`, `pluginClassId`, `pluginParams`, params de efectos) al pasar a memoria y al guardar en v8 (`t20PreservesInstrumentEffectsPluginsThroughV8`).

## 4. Ida y vuelta v7 → v8 → memoria

1. **Cargar v7** → grafo derivado canónico.
2. **Editar** (p. ej. crear Return, send pre-fader, bus-to-bus, metadata visual) → características no representables en v7.
3. **Guardar** → `projectFormatVersionFor(p)` devuelve 8; el documento contiene `formatVersion: 8`, `routing` completo, sin `sends` ni `sidechainTrackId` persistidos.
4. **Reabrir** → `routingGraphFromJson` reconstruye el grafo idéntico (comparación de nodos/conexiones ordenada) y `syncLegacyProjectionsFromRouting` reconstruye las proyecciones legacy en memoria (`sidechainTrackId` en el compresor, `sends` solo para `Send` a pistas `bus`).
5. **Latencia/plan** → `compileRoutingPlan` produce el mismo plan y latencia de salida antes y después de reabrir (verificado en tests y demo).

## 5. Escritura v7 sin pérdida

Un proyecto abierto de v7 y sin routing avanzado se guarda de nuevo en **v7**:

- sin Returns;
- sin metadatos visuales en nodos/conexiones;
- todas las conexiones representables por `buildRoutingGraphFromLegacy` con IDs canónicos;
- como máximo un direct al master por pista normal/bus, sends post-fader a buses y sidechain a compresores.

Si se fuerza `formatVersion: 7` y alguna condición no se cumple, `project.save` devuelve `UNSUPPORTED` con el motivo (p. ej. `"metadatos visuales de nodo no representables en v7"`) y **no** escribe archivo. No existe downgrade silencioso.

## 6. Casos límite y decisiones

- **Return en v7:** no existe; un proyecto con nodos `return.*` no es representable en v7.
- **Send pre-fader:** v7 solo guarda post-fader; no representable en v7.
- **Conexión deshabilitada:** v7 no guarda `enabled`; no representable en v7 salvo que el grafo reconstruido coincida (un direct deshabilitado no se reconstruye, por lo que fuerza v8).
- **ID de conexión personalizado:** si no coincide con el ID canónico legacy, no representable en v7.
- **Metadata visual:** cualquier metadata de nodo/conexión fuerza v8 (necesaria para layout/color del Routing Grid).
- **`nextConnectionSeq`:** no afecta representabilidad; si se escribe v7 se omite y al recargar vuelve a 1.
- **Migración determinista:** mismo v7 de entrada → mismo grafo en memoria (ids canónicos y orden reproducible), verificado por `t18LegacyV7AndV1MigrationDeterministic`.

## 7. Pruebas de referencia

- `t16ProjectV8RoundtripAdvanced` (roundtrip v8 con buses/Returns/sends pre-fader/deshabilitados/sidechain/metadata).
- `t17AutoWriterV7AndExplicitVersions` (auto v7, forzar v7/v8, rechazo v7 con pérdida).
- `t18LegacyV7AndV1MigrationDeterministic` (v7 y v1 → grafo canónico idéntico y válido).
- `t19V8RejectsDuplicatedLegacyAndMalformed` (v8 con `sends`/`sidechainTrackId`, claves desconocidas, schema no soportado).
- `t20PreservesInstrumentEffectsPluginsThroughV8` (plugins/efectos/instrumentos).
- Demo real: guardado v8, rechazo `UNSUPPORTED` de v7 con pérdida sin archivo, reapertura en sesión nueva con routing/latencia idénticos.

---

## Actualizacion Fase 2B.6 (2026-12-19)

v1..v7 se siguen leyendo y migrando deterministicamente. Proyectos con FX Grid, masterEffects o automatizacion fxgrid no son representables en v7: el escritor automatico elige v8 y `formatVersion:7` explicito devuelve `UNSUPPORTED` sin escribir archivo.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
