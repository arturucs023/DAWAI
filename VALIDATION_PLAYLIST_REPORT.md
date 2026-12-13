# VALIDATION_PLAYLIST_REPORT — Validación funcional y visual de la Playlist

Fecha: 2026-12-13. Proyecto de prueba: `build/validation/proyecto.daw.json`
(generado por `docs/redesign2/gen_validation.py` vía `daw serve`), 6 pistas ·
4 compases · 120 BPM base. Ediciones de validación en copias separadas
(`api_test.daw.json`, `mcp_test.daw.json`) para no tocar el original.
Evidencia visual en `docs/redesign2/` (`val*.png`, `val2-*.png`).
Script integral reproducible: `docs/redesign2/validate_playlist.py`.

Además, esta entrega incluye el arreglo del **parpadeo** reportado por el
usuario: doble búfer GDI en los 6 lienzos + LCDs + `WM_DRAWITEM` (commit
`08005fb`), supresión de `WM_ERASEBKGND`, LCDs que solo se repintan si cambia
el texto y lienzos de posición que solo se repintan si el playhead se mueve.

## Proyecto de demostración

| Pista | Tipo | Color | Contenido |
|---|---|---|---|
| Lead | MIDI | naranja | Melodía 2 compases (notas de negra, vel. 90–120) + variación |
| Bajo | MIDI | turquesa | Octavos a lo largo de 4 compases (15 360 ticks) |
| Pad | MIDI | morado | Acordes largos de 4 notas (2 acordes) |
| Arpegio | MIDI | verde | Semicorcheas ascendentes/descendentes |
| Batería | MIDI | azul | Bombo (36) en negras, caja (38) en 2/4, hi-hat (42) |
| Loop | Audio | rosa | `loop_tono.wav` real (4 s, plucks con envolvente), clip desde el compás 2 |

Marcadores «Intro» (0) y «Estribillo» (7680); paneos/ganancias distintos;
lane de automatización en Lead. Render offline del proyecto: pico 1.07,
8 s — el contenido suena.

## Checklist de comportamiento (1–9)

| # | Comportamiento | Resultado | Evidencia |
|---|---|---|---|
| 1 | Clips MIDI representan sus notas | ✅ | Previews con posición/longitud/altura reales por pista (`val2-rows.png`: escalera de la melodía, líneas del Pad, semicorcheas del Arpegio) |
| 2 | Clips de audio con waveform real | ✅ | Polígono de 512 buckets de `clip.waveform`; envolvente de pluck visible en `loop_tono.wav` (`val2-initial.png`) |
| 3 | Regla: compases/tiempos/subdivisiones | ✅ | Números por compás (firma real), líneas fuertes/medias/tenues (16ªs cuando hay espacio), banderas de marcador |
| 4 | Zoom horizontal cambia escala | ✅ | Botón «+» ×2: vista de 8 a **4 compases**, pulgar de scrollbar proporcional (`val2-zoom.png`) |
| 5 | Zoom vertical cambia alto de pistas | ✅ | «Filas +» ×2 (42→58 px): previews más legibles (`val2-rows.png`) |
| 6 | Arrastrar/duplicar/redimensionar/eliminar | ✅ | Mover y resize por arrastre (iteración anterior + `val-resize.png`); duplicar con botón → 3er clip en Lead, `stateVersion` 18 (`val2-dup.png`); borrar → vuelve a 2 clips, versión 19 (`val2-zoom.png`) |
| 7 | Reproducción actualiza el cursor | ✅ | Playhead en tick 7905, LCD `128 BPM BAR 3.1`, MASTER y LEDs de cabecera en verde sonando (`val2-play1920.png`) |
| 8 | Persistencia al guardar/recargar | ✅ | Ediciones por API guardadas y recargadas en **proceso nuevo**: asserts sobre `clip.list`/`transport.get` (script §1) |
| 9 | Mismos cambios por API/MCP | ✅ | 5 asserts por `serve` JSONL + 4 asserts por **MCP stdio** (`_confirm` para delete), todo recargado y verificado |

Detalle de las ediciones validadas (script §1–2):

- **API**: `clip.resize` Lead→9600, `clip.move` Loop→7680,
  `clip.duplicate` Bajo@15360, `clip.delete` Arpegio, tempo→128.
  Tras reload en proceso nuevo: longitud 9600, audio@7680, Bajo ×2,
  Arpegio vacío, 128 BPM. ✅✅✅✅✅
- **MCP**: `clip.resize` audio→3840, `clip.duplicate` Lead@15360,
  `clip.move` Pad→3840, `clip.delete` Batería. Tras reload: audio 3840,
  Lead ×3, Pad@3840, Batería vacía. ✅✅✅✅

La sesión GUI de capturas cargó `api_test.daw.json` (el fichero editado por
API): se ven el resize (clip de 4,7 s solapando al siguiente), el duplicado
del Bajo en el compás 5, la fila Arpegio vacía, el Loop movido al compás 3 y
el tempo 128 — es decir, **lo que la API escribió es lo que la GUI pinta**.

## Verificación ejecutada

- Suite: **376 ok / 0 fallos** (build.ps1; incluye `clip.resize` ×3 checks).
- `validate_playlist.py`: 9/9 asserts (API + MCP con recarga).
- `verify_subprocess.py`, `examples/agents.py`, `mcp_agent.py`: OK (124 tools).
- CMake Release: 376/376 (iteración anterior; sin cambios de core desde entonces).
- Capturas GUI reales a 1280×720 y 1920×1080 (`val2-*.png`), con
  interacciones por mensajes sobre el lienzo (selección, duplicar, borrar,
  zooms, play) además de las de la iteración anterior (seek, resize, color).

## Limitaciones (sin simular nada)

- **Guardar desde la GUI** usa el mismo `project.save` del dispatcher
  (cubierto por tests y por el round-trip API→disco→GUI de esta validación);
  la automatización de capturas no pulsa el diálogo de archivo, así que la
  evidencia de persistencia es API/MCP→disco→recarga, no un «Guardar» GUI
  grabado. El botón existe y funciona con el mismo comando.
- El color por clip es preferencia de vista (`gui-prefs.json`), no viaja en
  el proyecto; el armado R es estado de sesión (ver informe de iteración 2).
- Previews MIDI: máx. 300 notas/clip muestreadas; waveform: 512 buckets.
- Solapes de clips permitidos al mover/redimensionar (sin validación de
  colisiones en el dispatcher).
- Doble búfer GDI elimina el parpadeo de repintado; persisten las
  limitaciones de la iteración visual 1 (sin framework gráfico, diámetros
  Ajustes/Bienvenida estándar).
