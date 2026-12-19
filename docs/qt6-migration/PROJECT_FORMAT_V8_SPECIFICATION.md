# Especificación del formato de proyecto v8 (Routing Graph)

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Fase:** 2B.5 Routing Grid
- **Constante:** `kFormatVersion = 8` (`src/core/Project.hpp`)
- **Formato legacy conservado:** `kLegacyFormatVersion = 7`
- **Lector:** acepta `formatVersion` 1..8 con migraciones deterministas a memoria.
- **Escritor automático:** emite **v7** si el proyecto es completamente representable en v7 sin pérdida; en caso contrario emite **v8**. `project.save` con `formatVersion: 7` explícito rechaza con `UNSUPPORTED` (sin escribir archivo) si habría pérdida; con `formatVersion: 8` escribe v8 siempre. `formatVersion` distinto de 7 u 8 se rechaza con `VALIDATION_OUT_OF_RANGE`.

## 1. Documento raíz

```json
{
  "formatVersion": 8,
  "project": {
    "id": 1,
    "name": "Proyecto",
    "nextId": 30,
    "tempoBpm": 120.0,
    "timeSignature": { "numerator": 4, "denominator": 4 },
    "sampleRate": 48000,
    "ppq": 960,
    "loopEndTick": 0,
    "pdcEnabled": true,
    "masterGainDb": 0.0,
    "tracks": [],
    "markers": [],
    "automationLanes": [],
    "regions": [],
    "groups": [],
    "routing": {
      "schemaVersion": 1,
      "graphId": "project.routing",
      "nodes": [],
      "connections": [],
      "nextConnectionSeq": 1
    }
  }
}
```

- Claves raíz permitidas: `formatVersion`, `project` (cualquier otra se rechaza con `PARSE_ERROR`).
- En **v8**, `project.routing` es obligatoria y las claves de `project` son las históricas más `routing` (`id`, `name`, `nextId`, `tempoBpm`, `timeSignature`, `sampleRate`, `ppq`, `loopEndTick`, `pdcEnabled`, `masterGainDb`, `tracks`, `markers`, `automationLanes`, `regions`, `groups`, `routing`).
- En **v1..v7**, `project.routing` no está permitida; el lector la rechaza por clave desconocida y la reconstruye en memoria desde `tracks[].sends` y `effects.params.sidechainTrackId` (ver `PROJECT_V7_TO_V8_MIGRATION.md`).

## 2. `project.routing`

| Campo | Tipo | Reglas |
|---|---|---|
| `schemaVersion` | entero | Debe ser `1`; otro valor → `UNSUPPORTED` en carga o `ROUTING_UNSUPPORTED_SCHEMA` en validación. |
| `graphId` | string | Identificador válido (`[A-Za-z_][A-Za-z0-9_.-]*`); por defecto `project.routing`. |
| `nodes` | array | Máximo `kMaxRoutingNodes = 2048`. |
| `connections` | array | Máximo `kMaxRoutingConnections = 8192`. |
| `nextConnectionSeq` | entero | `>= 1`; contador para generar IDs `route.<n>` sin colisiones. Si es `<= 0` se normaliza a 1 en lectura. |

### 2.1 Nodo de routing

```json
{
  "id": "track.2",
  "kind": "track",
  "trackId": 2,
  "metadata": { "ui": { "x": 40.0, "y": 30.0, "color": "#FF8F2B", "group": "drums", "collapsed": false } }
}
```

- Claves permitidas: `id`, `kind`, `trackId`, `metadata` (opcionales `trackId`/`metadata` en carga; el escritor emite todos).
- `kind`: `track` | `bus` | `return` | `master`.
- `trackId`: `0` solo para `master`; para el resto referencia una pista existente. No puede haber dos nodos referenciando la misma pista.
- Correspondencia de tipos: `track` → pista `midi` o `audio`; `bus`/`return` → pista `bus`; `master` → sin pista.
- `master` es obligatorio, único y su `id` debe ser exactamente `"master"`.
- IDs canónicos: `track.<trackId>`, `bus.<trackId>`, `return.<trackId>`, `master`.
- `metadata`: objeto JSON seguro (`isMetadataJsonAllowed`: sin NaN/Inf, profundidad/tamaño acotados, sin secretos ni código); su contenido es **solo visual** y no altera el hash acústico/plan DSP. Se permite preservar claves futuras/visuales bajo `metadata.ui` y otras claves seguras.
- El escritor solo emite nodos cuyo `trackId` exista y toda pista tiene exactamente un nodo (`normalizeRoutingGraph` garantiza master + un nodo por pista; el validador lo exige).

### 2.2 Conexión de routing

```json
{
  "id": "send.lead.return",
  "source": "track.9",
  "target": "return.12",
  "kind": "send",
  "gainDb": -6.0,
  "enabled": true,
  "sendMode": "pre_fader",
  "targetEffectId": 0,
  "metadata": {}
}
```

- Claves permitidas: `id`, `source`, `target`, `kind`, `gainDb`, `enabled`, `sendMode`, `targetEffectId`, `metadata`.
- `kind`: `direct` | `send` | `sidechain`.
- `gainDb`: número finito en `[-60, 12]` (rechazo `ROUTING_GAIN_OUT_OF_RANGE`).
- `enabled`: booleano; las conexiones desactivadas se omiten del plan compilado y no cuentan para las reglas de unicidad de direct/sidechain/send activos, pero siguen presentes en el modelo.
- `sendMode`: `post_fader` (defecto) | `pre_fader`. Solo aplica a `send`; en `direct`/`sidechain` debe ser `post_fader`.
- `targetEffectId`: `0` para `direct`/`send`; en `sidechain` identifica un efecto **compressor** existente en la pista destino.
- `metadata`: objeto JSON visual seguro; opcional.

#### Reglas de dominio

| Regla | Código de error |
|---|---|
| `source` y `target` existen y son distintos | `ROUTING_INVALID_REFERENCE`, `ROUTING_SELF_CONNECTION` |
| `master` no puede ser origen | `ROUTING_INVALID_SOURCE` |
| Un nodo tiene como máximo **un** `direct` habilitado | `ROUTING_DIRECT_OUTPUT_EXISTS` (`routing.connect replaceDirect:true` reemplaza el existente) |
| `direct`/`send` no pueden apuntar a una pista (`track.*`) | `ROUTING_INVALID_TARGET` |
| `send` apunta a `bus.*` o `return.*`; no duplicar par origen→destino | `ROUTING_INVALID_TARGET`, `ROUTING_DUPLICATE_CONNECTION` |
| `sidechain` no apunta a `master`; destino compressor existente; una fuente activa por efecto destino | `ROUTING_SIDECHAIN_UNSUPPORTED_TARGET`, `ROUTING_SIDECHAIN_TARGET_NOT_FOUND`, `ROUTING_SIDECHAIN_DUPLICATE_TARGET` |
| Sin ciclos de audio con aristas activas | `ROUTING_CYCLE_DETECTED` (details `cyclePath`, `sourceNodeId`, `targetNodeId`, `edgeId`, `projectChanged:false`) |
| Límites de nodos/conexiones | `ROUTING_LIMIT_NODES`, `ROUTING_LIMIT_CONNECTIONS` |
| IDs duplicados/inválidos | `ROUTING_DUPLICATE_ID`, `ROUTING_INVALID_ID` |
| Campos incoherentes con el tipo | `ROUTING_INVALID_FIELD`, `ROUTING_INVALID_SEND_MODE` |
| Pista sin nodo / nodo master inválido | `ROUTING_TRACK_NODE_MISSING`, `ROUTING_MASTER_MISSING`, `ROUTING_MASTER_INVALID` |
| Metadatos no permitidos | `ROUTING_INVALID_METADATA` |

La validación de dominio reutiliza además `dawgraph::validateGraphDocument` sobre el `GraphDocument` de dominio Routing (tipos `routing.*`); los errores estructurales se reportan como `GRAPH_<code>` con detalles.

## 3. v8 sin duplicación de routing legacy

En un documento **v8**:

- Las pistas **no** incluyen `"sends"`.
- Los efectos **no** incluyen `"sidechainTrackId"` en `params`.
- Si un v8 contiene `tracks[].sends` no vacío o `params.sidechainTrackId != 0`, el lector lo rechaza con `PARSE_ERROR` (`"documento v8 no debe duplicar routing..."`).
- El lector, tras cargar `routing`, llama a `syncLegacyProjectionsFromRouting(tmp)`, de modo que en memoria `Track.sends` (solo sends a pistas `bus`) y `effects.params.sidechainTrackId` (solo compresores) existen como proyección derivada para efectos, render legacy y clientes históricos.
- `project.get` expone tanto `routing` canónico como las proyecciones legacy derivadas; no se persisten duplicadas.

## 4. Escritura automática y representabilidad en v7

`routingIsV7Representable(p)` devuelve `false` (y motivo) si:

1. `routing.schemaVersion != 1` o `graphId != "project.routing"`.
2. Algún nodo tiene `metadata` no vacía (p. ej. `metadata.ui` de layout/color).
3. Existe un nodo `Return` (v7 no tiene Returns).
4. Algún nodo o conexión no puede reproducirse exactamente por la reconstrucción legacy (`buildRoutingGraphFromLegacy`), comparando conjuntos ordenados por id:
   - nodos con distinto id/kind/trackId;
   - conexiones con distinto id/source/target/kind/gainDb/enabled/sendMode/targetEffectId;
   - número distinto de nodos/conexiones (p. ej. sends pre-fader, direct deshabilitado, bus-to-bus, Return, sidechain a efecto no representable).

Si es representable, el escritor automático (`projectDocumentToJson`) emite `formatVersion: 7` con `tracks[].sends` y `sidechainTrackId` proyectados (`projectBodyToJson(copy, includeLegacyRouting=true, includeRouting=false)`).

Si no es representable, emite `formatVersion: 8` con `routing` y sin campos legacy. Un `project.save` explícito con `formatVersion: 7` sobre un proyecto no representable falla con `UNSUPPORTED` y `field: "formatVersion"` sin crear/escribir el archivo.

## 5. Validación en carga

`projectFromDocumentJson`:

1. Valida claves raíz y `formatVersion` (1..8). Futuras versiones → `UNSUPPORTED`.
2. Valida claves de `project` según versión (`routing` solo en v8).
3. Parsea todas las entidades históricas con las mismas reglas v7 (rangos, tipos, IDs, referencias).
4. v8:
   - prohíbe `sends`/`sidechainTrackId` duplicados;
   - exige `routing`;
   - parsea `routing` con `routingGraphFromJson`: claves estrictas, `schemaVersion == 1`, tipos, `gainDb` finito, `sendMode`/`kind` conocidos, límites y metadata segura;
   - reconstruye proyecciones legacy;
   - `validate(tmp)` (incluye `validateRoutingGraph`).
5. v1..v7: `validate(tmp)` legacy y `buildRoutingGraphFromLegacy(tmp)`; `validate(tmp)` de nuevo.
6. `nextId > max(id)` de todas las entidades.
7. No muta `out` si hay error.

## 6. Persistencia atómica y protecciones (sin cambios)

`project.save` conserva:

- validación de ruta permitida (`allow-dir`/grants) y `PERMISSION_DENIED` fuera de ellas;
- lease cooperativo por ruta canónica (`PROJECT_LOCKED`);
- detección de modificación externa por huella (`EXTERNAL_MODIFICATION`);
- escritura atómica (temporal + reemplazo) y backup existente;
- `simulate` no escribe ni adquiere lease.

Los archivos v8 no se abren con builds v7 (el lector antiguo rechaza `formatVersion: 8` con `UNSUPPORTED`, sin corrupción).

## 7. Compatibilidad e invariantes

- `Project` en memoria siempre contiene un `RoutingGraph` normalizado (master + un nodo por pista); `normalizeRoutingGraph` preserva nodos Return, kinds, metadata y remapea IDs inválidos sin descartar el grafo.
- `Dispatcher` valida el invariante de routing tras cada mutación (incluidos subcomandos de `system.batch`) y hace rollback con error estructurado si se viola.
- El formato v8 no contiene estado editable duplicado de routing: una sola fuente (`routing`).

---

## Actualizacion Fase 2B.6 (2026-12-19)

v8 admite opcionalmente `project.fxGrids[]` (schemaVersion 1 propio) y `project.masterEffects[]`; `EffectDef kind="fxgrid"` usa `fxGridId` unico. El escritor solo emite esas claves si no estan vacias para preservar compatibilidad byte a byte de proyectos simples.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
