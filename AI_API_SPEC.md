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

## Fase 6 (instrumentos/efectos nativos, composici��n, audio avanzado, bibliotecas)

- **Instrumentos nativos**: `instruments.list` (cat��logo con params y
  presets: poly/mono/bass/sub synths, drum-machine, sampler, piano y
  `builtin.synth` cl��sico), `instrument.set_native {trackId, instrumentId,
  preset?, sourcePath?}` (sampler: `sourcePath` WAV permitido),
  `instrument.set_params {trackId, params{nombre: valor}}`,
  `instrument.get_params` extendido. IDs de par��metro num��ricos estables.
- **Efectos nativos** (v�� `effects.add`/`effects.list`/`effects.set_param`
  con `paramId` = ��ndice 1-based del spec): limiter, gate, chorus,
  flanger, phaser, reverb (Freeverb), saturation, distortion, clipper,
  stereo-imager, transient-shaper, multiband-compressor, dynamic-eq,
  de-esser, tape. El compresor admite `sidechainTrackId` (��ltimo
  par��metro del spec; el renderer usa el buffer del bloque anterior).
- **Composici��n**: `midi.generate_chords {progression[], ticksPerChord,
  rootPitch}`, `midi.generate_melody {key, scale, seed, bars}`,
  `midi.generate_bass {rootPitch, pattern}`, `midi.generate_drums
  {pattern}`, `midi.arpeggiate`, `midi.humanize`, `midi.detect_key`,
  `midi.detect_chords`. Todo escribe notas reales validadas; la
  probabilidad es determinista por id de nota (offline = live).
- **Audio avanzado**: `audio.process_stretch {sourcePath, outputPath,
  tempoFactor 0.1..8, pitchSemitones -24..24}` (phase vocoder temporal,
  shift por resampleo), `analysis.transients {path}`,
  `analysis.stereo {path}` (correlaci��n, mid/side),
  `render.master {outputPath, targetLufs=-14, ceilingDbTp=-1}` =
  render + ganancia hacia LUFS objetivo (tope ��24 dB) + limiter de
  techo + dither TPDF en PCM16/24.
- **Bibliotecas de sonidos** (persistentes en `library-db.json` junto al
  exe o `DAWAI_LIBRARY_DB`; nunca copian ni modifican los originales):
  `library.list`, `library.add {path, name?}` (registra + escanea),
  `library.remove {libraryId}` (no borra archivos),
  `library.scan {libraryId?}` incremental (added/updated/removed/unchanged
  + duplicateGroups por hash+tam��o; rutas no disponibles marcadas
  `available=false`), `library.search {query, libraryId, tag,
  collectionId, favorite, format, min/maxDurationSeconds, sortBy,
  limit}` (sin filtros devuelve la biblioteca; sin biblioteca registrada
  usa el ��ndice de sesi��n de `library.index`), `library.get_metadata
  {path}` (con picos de forma de onda), `library.set_tags`,
  `library.set_favorite`, `library.set_metadata {bpm?, key?}`
  (correcci��n manual: las estimaciones dejan de marcarse estimadas y el
  escaneo las conserva), `library.preview`/`library.stop_preview`
  (delegan en `audio.preview`, motor separado),
  `library.get_collections`, `library.create_collection`,
  `library.add_to_collection`, `library.remove_from_collection`,
  `library.load_sample {path, trackId?, target=playlist|sampler,
  startTick?}` (sampler = `dawai.sampler:<ruta>` en pista MIDI; playlist
  crea pista de audio si falta). Formatos: WAV y AIFF decodificables;
  FLAC/MP3/OGG con metadatos de cabecera y `readable=false` honesto.
  BPM (autocorrelaci��n, 60..180) y tonalidad (croma Krumhansl-Schmuckler)
  son **estimaciones** marcadas como tales. Arquitectura preparada para
  embeddings sem��nticos futuros sin requerirlos.

Total de tools MCP expuestas: 161 en la build validada.
