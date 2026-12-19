# GRAPH_SERIALIZATION_SPECIFICATION — Formato JSON de grafos y presets (Fase 2B.4)

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Fecha:** 2026-12-18
- **Estado:** implementado en `src/graph/GraphSerialization.{hpp,cpp}`.
- **Independencia:** este formato es **independiente del proyecto `.daw.json` v7**. No modifica `kFormatVersion = 7`, no se incrusta en campos v7 y no introduce el formato v8. La integración persistente de grafos en el proyecto corresponde a 2B.5+.
- **Versión:** `schemaVersion = 1` para grafos y `schemaVersion = 1` para presets.

---

## 1. Documento de grafo

```json
{
  "schemaVersion": 1,
  "graphId": "demo.main",
  "name": "Demo modular principal",
  "graphVersion": 1,
  "domain": "generic|routing|fx|sound",
  "processing": {
    "pdcEnabled": true,
    "maxBlockFrames": 512,
    "maxEventsPerBlock": 256
  },
  "nodes": [
    {
      "nodeId": "gainA",
      "typeId": "dsp.gain",
      "typeVersion": 1,
      "name": "Branch A Gain",
      "bypass": false,
      "parameters": {"gainDb": -6.0},
      "state": {},
      "metadata": {"ui": {"x": 120, "y": 80}}
    }
  ],
  "connections": [
    {
      "edgeId": "e1",
      "from": {"nodeId": "src", "portId": "out"},
      "to": {"nodeId": "gainA", "portId": "in"},
      "feedback": false,
      "feedbackGain": 1.0,
      "metadata": {}
    }
  ],
  "automation": [
    {
      "laneId": "laneGain",
      "nodeId": "gainA",
      "paramId": "gainDb",
      "points": [
        {"timeMs": 0.0, "value": 0.0, "curve": "linear"},
        {"timeMs": 10.0, "value": -6.020599913279624, "curve": "linear"}
      ]
    }
  ],
  "subgraphs": [
    {
      "subgraphId": "gain_stage",
      "subgraphVersion": 1,
      "name": "Gain Stage",
      "description": "",
      "metadata": {},
      "graph": {"nodes": [], "connections": [], "automation": []},
      "publicInputs": [
        {"portId": "in", "name": "In", "innerNodeId": "g", "innerPortId": "in"}
      ],
      "publicOutputs": [
        {"portId": "out", "name": "Out", "innerNodeId": "g", "innerPortId": "out"}
      ],
      "exposedParameters": [
        {"paramId": "level", "name": "Level", "innerNodeId": "g", "innerParameterId": "gainDb"}
      ]
    }
  ],
  "resources": [
    {"resourceId": "sample1", "kind": "audio", "uri": "...", "authorized": false}
  ],
  "metadata": {}
}
```

### 1.1 Campos y reglas

- **Raíz:** todas las claves son obligatorias salvo `name`, `graphVersion`, `domain`, `processing`, `automation`, `subgraphs`, `resources`, `metadata` que tienen default razonable; `nodes` y `connections` deben ser arrays (si faltan se tratan como vacíos en el parser, pero el documento serializado siempre los emite). Cualquier clave desconocida en cualquier nivel devuelve `GRAPH_UNKNOWN_FIELD`.
- **IDs:** `graphId`, `nodeId`, `edgeId`, `laneId`, `subgraphId` deben cumplir `[A-Za-z_][A-Za-z0-9_.-]{0,79}`. En subgrafos, los puertos/parámetros públicos usan la misma regla. No se admiten `/` en IDs de usuario (reservado para expansión).
- **Parámetros (`parameters`):** objeto `paramId -> valor JSON nativo`:
  - Float: número con parte decimal (el stringify emite `.0` para dobles enteros); no finito rechazado.
  - Integer: entero JSON.
  - Boolean: booleano.
  - Enum: string.
  El tipo esperado se valida contra el descriptor al validar/cargar; parámetros desconocidos/duplicados se rechazan.
- **`state`:** objeto JSON opaco opcional, persistente. No se serializa estado DSP transitorio (buffers, colas, acumuladores, punteros, handles). Límites de metadata/estado: profundidad ≤ 16, tamaño aproximado ≤ 64 KiB.
- **`metadata`:** objeto JSON separado para UI/notas; su profundidad/tamaño están limitados; no afecta al plan acústico ni al fingerprint. Mover un nodo no cambia la salida.
- **Conexiones:** `from` es salida (`nodeId`,`portId`), `to` es entrada; `feedbackGain` finito en `[-1,1]` si `feedback=true`; aristas de feedback deben formar parte de un ciclo y ser de audio (2B.4).
- **Automatización:** puntos con `timeMs` finito ≥ 0, estrictamente creciente; `value` finito y dentro del rango del parámetro; `curve` ∈ {`linear`,`step`}; no se permiten dos lanes para el mismo `(nodeId,paramId)`.
- **Subgrafos:** `graph` interno solo contiene `nodes`, `connections`, `automation` (no anidación recursiva de documentos; las instancias referencian `subgraph:<subgraphId>` dentro del mismo documento). `publicInputs`/`publicOutputs` mapean a puertos internos con dirección correcta; `exposedParameters` a parámetros internos existentes.
- **Recursos:** `resourceId`, `kind`, `uri`, `authorized` declarativo. La carga **no** confía en `authorized` del archivo: exige que el ID esté en `ValidationOptions.authorizedResourceIds`; si no, devuelve `GRAPH_RESOURCE_NOT_AUTHORIZED`. No se cargan recursos/plugins desde JSON.

---

## 2. Carga, guardado y errores

Funciones principales:

- `graphDocumentToJson(doc)`, `serializeGraphDocument(doc, pretty)`.
- `graphDocumentFromJson(root, doc, errors)` — parseo estructural estricto, sin registro.
- `saveGraphDocumentToFile(path, doc, pretty, errors, maxBytes=4 MiB)`.
- `loadGraphDocumentFromString/FromFile/…` → `GraphLoadResult { ok, document, validation }` (parseo + validación completa contra `NodeRegistry`).
- `migrateGraphJson(root, errors)` — punto de entrada de migraciones; en 2B.4 solo acepta `schemaVersion == 1`; cualquier otro/missing devuelve `GRAPH_UNSUPPORTED_SCHEMA` y **no** intenta interpretar el resto. Futuras migraciones puras `vN→vN+1` se encadenarán antes de validar.
- Ficheros: comprobación de tamaño previa y posterior (`GRAPH_FILE_TOO_LARGE`) y errores de IO (`GRAPH_IO_ERROR`). No se ejecuta código ni se resuelven rutas/URIs de recursos automáticamente.

Errores estructurados: mismos códigos de `GRAPH_NODE_DESCRIPTOR_SPECIFICATION.md`/`PHASE_2B4_REPORT.md`; el parser añade `GRAPH_PARSE_ERROR`, `GRAPH_UNKNOWN_FIELD`, `GRAPH_LIMIT_STRING`, `GRAPH_FILE_TOO_LARGE`, `GRAPH_IO_ERROR`. El detalle de error de validación incluye `graphId/nodeId/edgeId/portId/paramId` y `details` cuando aplica.

---

## 3. Presets

`GraphPreset`:

```json
{
  "schemaVersion": 1,
  "presetId": "preset.demo_main",
  "name": "Demo Main Preset",
  "description": "...",
  "metadata": {},
  "graph": { "...": "GraphDocument completo schemaVersion 1" }
}
```

- `makePresetFromGraph(graph, presetId, name, description)`.
- `instantiatePreset(preset, graphId, name)` copia el grafo para una nueva identidad y debe validarse antes de compilar/publicar.
- `graphPresetToJson` / `graphPresetFromJson` (estricto, `GRAPH_UNSUPPORTED_SCHEMA` si versión distinta de 1).
- `saveGraphPresetToFile` / `loadGraphPresetFromFile` (valida el grafo embebido contra el registro; límites de tamaño).
- En 2B.4 el preset es una **plantilla de grafo completo**; no se aplica sobre un grafo existente ni se publica como herramienta mutante (`graph.save_preset`/`load_preset` figuran como contratos futuros no expuestos en `GraphApi`). Los presets de nodos/parámetros y su integración con dispositivos modulares son líneas futuras.

---

## 4. Ejemplos y evidencia

- `docs/qt6-migration/phase2b4/graphs/demo_main.graph.json`
- `docs/qt6-migration/phase2b4/graphs/pdc_impulse.graph.json`
- `docs/qt6-migration/phase2b4/graphs/feedback.graph.json`
- `docs/qt6-migration/phase2b4/graphs/subgraph_demo.graph.json`
- `docs/qt6-migration/phase2b4/graphs/invalid_cycle.graph.json`
- `docs/qt6-migration/phase2b4/presets/demo_bright_preset.json`
- `docs/qt6-migration/phase2b4/contracts/node_descriptors.json`
- `docs/qt6-migration/phase2b4/contracts/graph_tool_contracts.json`

Round-trip, rechazo de campos desconocidos/versión futura, archivo grande, preset inválido y reproducción equivalente están cubiertos por `tests/tst_graph.cpp` (`serialization/presets`, `subgraphs/expansion`) y por la demo (`09_serializacion`..`11_reproduccion_equivalente`).

---

## Actualizacion Fase 2B.6 (2026-12-19)

`GraphDocument` dominio Fx se persiste dentro de `FxGridInstance` (v8) con `schemaVersion` propio 1; los presets FX usan un documento versionado independiente con `dependencies`/`compatibility`.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
