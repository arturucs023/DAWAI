# 05 — Estado por fases y limitaciones conocidas

Actualizado tras cada verificación. «Hecho» exige prueba ejecutada (§23).
Ver evidencias en `docs/VALIDATION.md`.

| Fase | Alcance | Estado verificado |
|---|---|---|
| 0 — Especificación | Arquitectura, contratos, formato, plan de pruebas | **Hecho** (docs/01–05) |
| 1 — Core | Modelo v2 (migra v1), transporte, WASAPI, render WAV, API+MCP | **Hecho** (170 checks + subprocess + dispositivo real) |
| 2 — MIDI | API completa + piano roll GUI | **Hecho base**: CRUD, cuantizar, transponer, escalar velocity, split/move/duplicate; GUI añadir/mover/borrar notas. Sin zoom/calendario avanzado |
| F2 — Núcleo profesional mínimo | PDC, EQ/compresor/delay, Recording, MP3, LUFS BS.1770 | **Hecho** (241 checks): ver `PHASE_2_REPORT.md`. MP3 vía Media Foundation; LUFS con vectores derivados del estándar |
| 3 — Plugin Host | CLAP real; VST3 escaneo | **Parcial**: host CLAP verificado de punta a punta con fixture propio (scan, params persistidos, process con notas). VST3 solo se indexa (loadable=false). Sin plugins de terceros probados: no hay ninguno instalado en la máquina de desarrollo |
| 4 — Arrangement/Mixer/Automation | Clips, marcadores, regiones, grupos, buses/sends, automatización gain/pan (lineal/suave) | **Hecho base** con pruebas de suma en buses y automatización en render |
| 5 — Interfaz | GUI Win32: transporte, listas, piano roll, guardar/cargar/render | **Base hecha y capturada en pantalla**. Sin docking, temas, editores de audio/plugin ni biblioteca visual (la biblioteca sí existe por API: library.index/search) |
| 6 — AI Control | Registro, permisos, dry-run, batch atómico, undo/redo, MCP stdio, API JSONL | **Hecho** (paridad comprobada: GUI/MCP/CLI/tests usan el mismo dispatcher; 60+ herramientas) |
| 7 — Analysis/Rendering | WAV PCM16/24/float, stems, FFT, pico/RMS, clipping, silencios | **Hecho base**. LUFS = estimación no-gated etiquetada (no BS.1770). **MP3 pendiente** (no se declara) |
| 8 — Agentes | examples/agents.py (compositor/productor/mezcla/análisis) sobre la API | **Hecho**: genera proyecto + mezcla + informe reales (exit 0, peak>0 verificado) |
| 9 — Estabilidad | Escritura atómica, .bak, estrés 24×32 notas | **Parcial**: recuperación = atómico + backup. Pendiente: journal/autosave, aislamiento de plugins en proceso aparte, ASIO |

## Limitaciones conocidas — sin maquillar

- **VST3 no se carga todavía.** `plugin.scan` los indexa con `loadable:false`.
  No se promete compatibilidad VST3/CLAP de terceros (§8): el host CLAP está
  probado solo contra nuestro fixture `daw-test.clap` porque la máquina no
  tiene plugins instalados.
- **Sin aislamiento por proceso**: un crash de un plugin CLAP tumba el
  anfitrión (Fase 9 pendiente, explícito en la spec §8 como investigación).
- **MP3 no implementado**; render = WAV PCM16/24/float32 + stems.
- **Recording no implementado** (sin captura WASAPI todavía).
- **LUFS es estimación** no-gated sin ponderación K completa, etiquetada
  como tal en cada JSON (`loudnessNote`).
- Automatización solo para targets internos `gainDb`/`pan` (parámetros de
  plugin automatizables: previsto vía eventos CLAP, no expuesto aún).
- La publicación de grafo al hilo de audio reconstruye el renderer (y recarga
  plugins CLAP) tras cada mutación: correcto, no incremental.
- Historial por snapshots JSON (tope 100).
- Tempo/signatura únicos por proyecto (el formato admite listas a futuro).
- GUI mínima Win32: sin zoom de piano roll, sin arrastre multipista visual
  avanzado, sin editor de plugin (los parámetros CLAP se fijan por API).
- `daw serve` imprime logs a stderr; MCP usa stdout solo para protocolo.
