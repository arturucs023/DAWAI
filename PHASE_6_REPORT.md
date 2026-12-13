# Informe de Fase 6 — Instrumentos/efectos nativos, composición avanzada, audio avanzado, bibliotecas y AI Producer

Fecha: 2026-12-13 · Rama: `main` · Suite completa: **498 ok, 0 fallos** · Tools MCP: **161**

## Resumen por bloque

### Bloque A — Modelo v7 y motor (commit `3196cf0`)
- `MidiNote.probability` (determinista por id de nota: offline = live) y
  fades de audio `fadeInTicks/fadeOutTicks` en el formato (opcionales al cargar).
- `clip.set_fades`, targets de automatización `masterGainDb`/`sendDb` y curva
  `step` evaluados por bloque en ambas rutas (directa y PDC).

### Bloque B — Instrumentos nativos (commit `072c4ee`)
Catálogo único `src/audio/NativeInstruments` (fuente de verdad para motor, GUI y API):
`dawai.poly-synth`, `dawai.mono-synth`, `dawai.bass-synth`, `dawai.sub-bass`,
`dawai.drum-machine`, `dawai.sampler:<ruta>`, `dawai.piano`, más el legacy
`builtin.synth`. Comandos `instruments.list`, `instrument.set_native`,
`instrument.set_params`, `instrument.get_params` extendido; automatización
`fxParam` sobre nativos. **Bug crítico corregido en esta fase:** `seekSample`
debe inicializar los campos nativos de la voz o `renderProject` suena legacy.

### Bloque C — Efectos nativos (commit `072c4ee`)
14 procesadores DSP reales tras `IEffect` (+`setParamNormalized`, sidechain por
buffer del bloque anterior): limiter, gate, chorus, flanger, phaser, reverb
(Freeverb), saturation, distortion, clipper, stereo-imager, transient-shaper,
multiband-compressor, dynamic-eq, de-esser, tape. Compresor con
`sidechainTrackId` como último parámetro del spec (índices estables).

### Bloque D — Composición generativa (commit `0f8d7ca`)
`midi.generate_chords/generate_melody/generate_bass/generate_drums`,
`midi.arpeggiate`, `midi.humanize`, `midi.detect_key`, `midi.detect_chords`.
Escriben notas reales validadas en el proyecto (nada simulado).

### Bloque E — Audio avanzado + Bibliotecas (commit `0cc0f37`)
- `audio.process_stretch` (phase vocoder temporal + pitch por resampleo;
  verificado: 440 Hz→440 Hz a x2 de duración, +12 semitonos→880 Hz).
- `analysis.transients`, `analysis.stereo` (correlación mid/side).
- `render.master`: render + normalización LUFS hacia objetivo (±24 dB) +
  limiter de techo true-peak + dither TPDF en PCM16/24.
- **Sistema de bibliotecas de sonidos** (entrega posterior, mismo bloque):
  registro persistente (`library-db.json`, `DAWAI_LIBRARY_DB`), escaneo
  incremental (nuevos/modificados/eliminados/duplicados por hash+size,
  rutas no disponibles marcadas), búsqueda con filtros combinables,
  etiquetas, favoritos, colecciones, metadatos (duración, sr, canales,
  bits, picos), BPM/tonalidad **estimados y etiquetados** con corrección
  manual (`library.set_metadata`), preview delegada en el motor separado,
  carga en Playlist/Sampler (`library.load_sample`). Formatos: **WAV y
  AIFF decodificables** (parser AIFF propio); **FLAC/MP3/OGG solo
  metadatos de cabecera** (`readable=false`, error honesto al cargar) por
  no incluir decodificadores — sin ffmpeg en el sistema de validación.
  Nunca copia ni modifica archivos del usuario; quitar una biblioteca no
  borra archivos. Arquitectura preparada para embeddings futuros.

### Bloque F — GUI (commit `d39301e`)
Browser: instrumentos nativos en la categoría Plugins (`[native]`, inserción
vía `instrument.set_native`); samples fusionan índice ad-hoc +
bibliotecas registradas, inserción/arrastre vía `library.load_sample`,
info con BPM/tonalidad estimados y sincronización de favoritos.
Mixer: clic en la ranura cicla presets de instrumentos nativos.

### Bloque G — Validación, AI Producer e informe (commits `fc840ba`, `5a24fe6`)
- **`build/gen_phase6.py`**: genera `build/validation/fase6.daw.json`
  (pad de acordes, lead, bajo, batería, sampler; todo por dispatcher).
- **`build/validate_phase6.py`**: **27/27 OK** — API: proyecto Fase 6,
  instruments.list, render finito, `render.master` (LUFS −16,0, TP −1,63),
  MP3, stretch x1,5, análisis estéreo/transitorios; bibliotecas:
  add/list/search/metadatos/tags/favoritos/colección, incremental
  added/duplicates/removed, load_sample sampler+playlist, persistencia
  entre procesos, remove sin borrar archivos; MCP: 161 tools, render y
  búsqueda desde agente externo sin GUI.
- **`examples/ai_producer.py`**: agente MCP externo de principio a fin
  (compositor→mezclador→mastering con `_actor`): crea el proyecto con
  generación musical, biblioteca y sampler, mezcla con efectos nativos,
  bucle render→análisis→ajuste, master a **−14,0 LUFS** y exporta
  WAV+MP3 + proyecto. Sin GUI.
- Capturas GUI de la sesión agrupada única: `docs/phase6/` (Playlist con
  Browser de nativos a 1280 y 1920, Browser de samples, Mixer 1920 con
  presets/efectos nativos visibles en las tiras).

## Incidencia relevante corregida durante la fase
El SVF del `poly-synth` estaba mal cableado (`filtLo += F*high` en vez de
`F*filtBand`): inestable a cutoff alto, con explosión a inf/NaN en renders
largos con el preset por defecto. Detectado por la validación de Fase 6
(peak `null` en JSON = NaN serializado). Corregido a SVF Chamberlin
correcto + clamp de `F`, con test de regresión (render de 4 s, peak finito).
Los tests cortos previos no lo detectaban porque la inestabilidad tarda
>1 s en explotar.

## Limitaciones honestas (sin cambios respecto a fases anteriores)
- Sin compatibilidad VST3/CLAP de terceros verificada (no hay plugins de
  terceros instalados en la máquina de validación); el hosting en tiempo
  real no está aislado en procesos hijos (el escaneo sí).
- Editor CLAP (`ext/gui`) no implementado.
- FLAC/MP3/OGG: solo metadatos en bibliotecas (sin decodificador integrado).
- BPM/tonalidad de biblioteca: estimaciones (autocorrelación / croma),
  etiquetadas como tales; corregibles con `library.set_metadata`.
- El limiter de `render.master` limita el pico de muestra al techo; el
  true-peak medido puede superarlo ligeramente (~0,25 dB inter-muestra).
- LUFS >2 canales asume orden L,R,C,Ls,Rs.
- Sin editor visual dedicado por instrumento nativo (parámetros vía
  API/MCP y ciclado de presets en Mixer/Browser).
- Búsqueda semántica por embeddings: arquitectura preparada, no implementada.

## Verificación
- Suite C++ completa: **498 ok, 0 fallos** (`daw_tests.exe`).
- Validación Fase 6 por API+MCP: **27/27 OK**.
- AI Producer por MCP: proyecto completo + WAV master (−14,0 LUFS) + MP3.
- Capturas GUI reales en `docs/phase6/`; la app se abrió una sola vez en
  sesión agrupada al final y se cerró inmediatamente.
