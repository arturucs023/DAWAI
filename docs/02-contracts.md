# 02 — Contratos: API local, MCP, permisos y errores (Fase 0/1)

## Principio de paridad

GUI, CLI, API local (JSONL) y MCP ejecutan **el mismo** `CommandDispatcher`
con el mismo registro de herramientas. Añadir una operación a la GUI sin
exponerla en el registro viola la especificación (§2.1) y lo detecta la
prueba de paridad (`tests`: todo comando del registro es invocable por MCP).

## Sobre del comando

```json
{"id": 7, "command": "midi.add_note",
 "params": {"trackId": 1, "clipId": 2, "pitch": 60, "startTick": 0, "lengthTicks": 480, "velocity": 100},
 "permissions": ["read", "edit"], "simulate": false, "confirm": false}
```

- `id`: correlación opaco del cliente (eco en la respuesta).
- `params`: objeto; validación estricta (tipos, rangos, campos desconocidos
  rechazados en Fase 1 para las herramientas con esquema cerrado).
- `simulate: true`: dry-run sobre una copia; devuelve el resultado que
  produciría sin mutar proyecto ni historial.
- `confirm: true`: necesario además de permiso para operaciones destructivas.

Respuesta:

```json
{"id": 7, "ok": true, "command": "midi.add_note", "result": { "...": "..." }, "stateVersion": 42}
```

`stateVersion` crece con cada mutación aplicada; las observaciones de estado
pueden compararlo para detectar cambios externos (eventos/pub-sub completos:
fase posterior; el contador es el contrato mínimo ya vigente).

Error:

```json
{"id": 7, "ok": false, "command": "midi.add_note",
 "error": {"code": "VALIDATION_OUT_OF_RANGE", "message": "...", "field": "pitch", "retryable": false}}
```

## Códigos de error estables (Fase 1)

| Código | Significado |
|---|---|
| `VALIDATION_MISSING_FIELD` | Falta un campo requerido |
| `VALIDATION_INVALID_TYPE` | Tipo JSON incorrecto |
| `VALIDATION_OUT_OF_RANGE` | Fuera de rango permitido |
| `VALIDATION_UNKNOWN_FIELD` | Campo no admitido por la herramienta |
| `NOT_FOUND` | Entidad inexistente (id) |
| `CONFLICT` | La operación viola una invariante (p. ej. nota fuera del clip) |
| `PERMISSION_DENIED` | Falta permiso de la categoría exigida |
| `CONFIRMATION_REQUIRED` | Operación destructiva sin `confirm:true` |
| `INVALID_OPERATION` | Operación no válida en el estado actual |
| `IO_ERROR` | Lectura/escritura de archivo |
| `PARSE_ERROR` | JSON o formato de proyecto inválido |
| `TRANSPORT_ERROR` | Fallo del motor de audio/transporte |
| `UNSUPPORTED` | Herramienta fuera del alcance de la fase (nunca simulada) |

## Permisos (§19)

Categorías: `read`, `edit`, `delete`, `export`, `file` (acceso a archivos),
`script`. Cada herramienta declara la suya. Destructivas = `delete` +
`confirm`. El servidor CLI local opera con un perfil explícito:
`serve --allow read,edit,export,file` (nunca «todo» por omisión para delete).
MCP usa el perfil del proceso servidor. Rutas: `file` restringe a la carpeta
del proyecto y a los directorios pasados con `--allow-dir` (Fase 1: carpeta
del proyecto + `--allow-dir` repetible); se resuelven rutas absolutas y se
rechazan escapes (`..`, symlinks fuera del árbol: `std::filesystem::weakly_canonical`
+ comprobación de prefijo; endurecimiento Fase 9).

## Lotes y transacciones

`batch` en la API local / herramienta `system.batch` en MCP:
`{"commands":[ sobre1, sobre2, … ]}`. Semántica **atómica** en Fase 1:
snapshot previo; si un comando falla se restaura el snapshot, se limpia el
historial añadido por el lote y el error incluye el `index` fallido.
El historial de un lote exitoso es **una** entrada (un undo lo revierte entero).

## MCP (stdio)

JSON-RPC 2.0, mensajes por línea (transporte stdio de MCP al uso):
`initialize` (negocia `protocolVersion`), `ping`, `tools/list`, `tools/call`,
`notifications/initialized`. Cada herramienta MCP ≡ un comando del registro:
nombre `categoria.accion`, `inputSchema` JSON-Schema generado desde la spec de
la herramienta, `annotations` (readOnly/destructive) derivadas de permisos.
Sin sesión iniciada, `tools/call` se rechaza tras `initialize` obligatorio
(la especificación del protocolo lo exige); se acepta también el flujo mínimo
de laboratorio documentado en tests.

La API local `serve` comparte dispatcher pero habla el sobre de §Sobre del
comando (no JSON-RPC/MCP): pensado para scripting y para el harness de pruebas.

## Registro de herramientas v1 (Fase 1)

Categorías de la especificación §14 cubiertas en v1 (resto: `UNSUPPORTED`
explícito en capabilities, jamás respuestas fingidas):

- `system`: info, capabilities, batch
- `project`: get, create (vacío), save, load
- `track`: list, get, create, update, delete, duplicate
- `midi`: create_clip, get_clip, list_clips, add_note, update_note, delete_note, clear_clip
- `audio`: create_clip (WAV), list_clips, delete_clip
- `transport`: get, set_tempo, set_position, play, stop
- `mixer`: get_channel, set_gain_db, set_pan, set_mute, set_solo
- `render`: offline (WAV + estadísticas)
- `analysis`: render_stats (sobre el último render / proyecto), project_summary
- `history`: undo, redo, list

## Decisiones (ADR breve)

- **ADR-001 Lenguaje**: C++20 nativo, sin framework de audio cerrado. ASIO no
  se enlaza (licencia Steinberg); WASAPI primero, ASIO vía puerto opcional.
- **ADR-002 Sin dependencias externas en Fase 1**: JSON propio, tests propios.
  JUCE/frameworks solo si una fase lo justifica y se licencia correctamente.
- **ADR-003 Historial por snapshots JSON**: simple, correcto y verificable;
  optimización incremental en Fase 4 si los perfiles lo exigen.
- **ADR-004 ID**: enteros monótonos persistidos (`nextId`) por proyecto;
  estables tras guardar/cargar. UUID globales solo si se fusionan proyectos
  entre sí (Fase 4).
