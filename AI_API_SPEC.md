# AI_API_SPEC — AI Control Layer (contrato)

> Lo descrito como «actual» está implementado y probado en el repo.
> Lo «objetivo» requiere las fases del roadmap; nada se promete sin prueba.

## 1. Superficies

| Superficie | Estado | Uso |
|---|---|---|
| MCP por stdio (initialize, tools/list, tools/call, ping) | **[actual]** | Agentes MCP externos |
| API local JSONL (`daw serve`) | **[actual]** | Scripting, tests, IPC ligero |
| CLI (`daw render/info/mcp`) | **[actual]** | Automatización simple |
| SDK embebido (dispatcher como librería C++) | **[actual parcial]** | Lo usa la GUI y los tests; falta empaquetado/documentación pública |
| Scripting embebido (Python tipo FL) | **[objetivo]** | Equivalente al MIDI scripting de FL pero sobre el dispatcher completo |

## 2. Contrato de comando (actual, verificado)

Sobre: `{id, command, params, permissions[], simulate?, confirm?}` →
respuesta `{id, ok, result|error{code,message,field}, stateVersion}`.
Cada herramienta: nombre estable `categoría.acción`, descripción,
inputSchema JSON, permiso requerido, flags destructivo/mutante.
MCP mapea 1:1 (78 herramientas hoy; `tools/list` las enumera todas).

Categorías actuales: system, project, track, midi (CRUD+cuantizar/
transponer/escalar), audio clips, clip (move/duplicate/split/delete),
transport, mixer (+sends), automation (gainDb/pan), marker/region/group,
render (offline+stems), analysis (resumen/WAV), history, plugin
(scan/list), instrument (set_clap/set_synth/get_params/set_param),
library (index/search).

## 3. Semántica garantizada (actual)

- **Validación total previa** + rollback por comando si algo falla.
- **Lotes atómicos**: `system.batch` = todo o nada, 1 entrada de historial,
  error con índice del fallo.
- **Dry-run** (`simulate`): ejecuta sobre copia y devuelve el resultado
  que produciría sin tocar proyecto ni disco.
- **Permisos** por categoría (read/edit/delete/export/file) + confirmación
  explícita para destructivos; rutas restringidas a directorios permitidos.
- **Historial** undo/redo (snapshots; incremental en objetivo).
- **Verificabilidad**: el agente puede re-consultar el estado completo;
  `stateVersion` detecta cambios ajenos.

## 4. Límites honestos y evolución

- `transport.play` sin dispositivo → `TRANSPORT_ERROR` (nunca éxito fingido).
- Herramientas inexistentes → `UNSUPPORTED`; `system.capabilities` declara
  por fase qué hay y qué no (VST3 host, MP3, grabación: no disponibles).
- Objetivo: eventos/suscripciones de cambios, operaciones largas
  cancelables (render/análisis con progreso), SDK versionado para terceros
  con permisos por extensión (§9 de la spec: aislamiento sandbox + registro).

## 5. Comparación con el scripting de FL Studio

FL expone Python para controladores (callbacks por eventos, índices
posicionales de canal/mixer) — potente para hardware, pero no es una API de
proyecto transaccional pensada para agentes: las posiciones cambian al
reordenar y no hay ids estables ni lotes atómicos con rollback. Nuestro
contrato cubre ese hueco; el scripting embebido objetivo reutiliza el
mismo dispatcher para no duplicar lógica.

## 6. Fase 5 (Browser/Automation/Learn) — operaciones añadidas

Verificadas por GUI+API+MCP (`docs/redesign3/validate_remaining.py`, informe
`PHASE_5_REMAINING_MODULES_REPORT.md`):

- **Browser**: `library.index {directories}` (recursivo, metadatos WAV:
  path/name/readable/sampleRate/channels/duration) y `library.search
  {query}` sobre el último índice. Plugins: `plugin.scan` (workers
  aislados) + `plugin.list`. Sin motor de audio en el proceso,
  `audio.preview` devuelve `TRANSPORT_ERROR` (nunca éxito fingido).
- **Preview**: `audio.preview {path}` / `audio.preview_stop` /
  `audio.preview_status` — motor WASAPI separado del transporte principal
  (hook `TransportHooks.previewPlay/Stop/IsPlaying`, instalado por la GUI;
  en `serve --no-audio` no hay hook y el error es honesto).
- **Automatización**: targets `gainDb|pan|fxParam|masterGainDb|sendDb`.
  `masterGainDb` usa `trackId=0`; `sendDb` usa `effectId=busTrackId` y
  exige un envío previo (`mixer.create_send`). Curvas
  `linear|smooth|step`. El motor evalúa gain/pan/fxParam por bloque,
  master por bloque y sends por bloque (verificado por render con ratios
  de pico). `mixer.set_master_gain {gainDb}` persiste en el formato v6
  (`masterGainDb`, ausente en v≤5 = 0 dB).
- **MIDI**: `midi.duplicate_notes`, `midi.swing_notes` (ver §2).
- **Learn/Tutor**: `learn.list` incluye `level` (Principiante/Intermedio,
  6 lecciones); `tutor.ask {question, module?}` devuelve `mode`
  (explicar/recomendar), `context` (tamaño del proyecto, módulo, último
  pico/render, master) y `problems` (deteo real de clipping/canales
  calientes/mutes); `tutor.apply` ejecuta propuestas con los permisos
  del llamante y actor `tutor` en bitácora.

Total de tools MCP expuestas: 130 en la build validada.
