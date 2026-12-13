# UI_VISUAL_VALIDATION — Validación visual real del rediseño

Fecha: 2026-12-13 · App ejecutada de verdad (no maqueta): `build/daw-gui.exe` con `build/validation/p7_live/reggaeton_clasico.daw.json` (13 pistas, 18 compases). Suite C++: **516 ok, 0 fallos**. Todas las capturas en `docs/redesign2/`, 1920×1000, tomadas en sesiones agrupadas (apertura → 9 vistas → cierre).

## Vistas validadas (qué se ve y qué funciona en cada captura)

| Vista | Captura | Verificado |
|---|---|---|
| Session | `ui_session_1920.png` | 13 filas con color/M-S/fader/pan; celdas con mini-notas reales; PLAY en verde; status PLAYING/BAR |
| Arrangement | `ui_arrangement_1920.png` | Zoom-fit al cargar; regla 1-18; clips con mini-notas; playhead |
| Piano Roll | `ui_piano_final_1920.png` | Notas reales del clip auto-seleccionado; lane de velocities; herramienta Dibujar; zoom vertical Ctrl+rueda |
| Mixer | `ui_mixer_fx_1920.png` | 13 strips + MASTER; faders/pan/M-S reales; **panel FX visible** (saturation en Kick + botones +EQ/+Comp/+Rev) |
| Rack | `ui_rack_final_1920.png` | 16 pasos por pista MIDI, módulo de compás (patrón dembow visible en Kick) |
| Automation | `ui_automation_1920.png` | +Master/+Gain funcionales; lienzo de puntos |
| Library | `ui_library_1920.png` | Registro persistente (vacío aquí: la DB de la GUI es propia) + botón Registrar carpeta |
| AI Producer | `ui_aiproducer_1920.png` | Evaluar/Dembow/Groove/Master ejecutan dispatcher real y registran |
| Learn | `ui_learn_1920.png` | 6 lecciones reales con índice; clic inicia |

## Controles sin solapamiento / textos

- Barra superior: PLAY/STOP/REC/TEST/RENDER/SAVE/LOAD/tema/AJUSTES/tempo reagrupados sin colisión (corregido tras la 1ª ronda: el display de tempo solapaba tempo−).
- Pestañas con contadores (SESSION (13)); sin recortes a 1920.
- Diálogo Ajustes: lista de dispositivos WASAPI reales + tema + cierre.

## Interacciones verificadas en código (vía dispatcher)

Play/Stop/Espacio, tempo ±, preview Enter, insertar (doble clic), M/S, faders (drag), pan, crear/borrar notas, velocity lane, groove/quantize no (no hay botón: se hace desde AI/Rack), rack toggle, automation add, library.add (diálogo carpeta), FX add/bypass/remove, AI Evaluar/Dembow/Groove/Master, learn.start, save/load/render.master, TEST SALIDA, cambio de dispositivo con republicación.

## Rendimiento

Repintado a 12,5 Hz por timer + medidores reales; sin parpadeo (doble búfer, `WM_ERASEBKGND` suprimido). Proyecto de 13 pistas fluido en las capturas.

## Limitaciones conocidas (no se declaran terminadas)

1. Tema claro: existe en código pero sin validar contraste → queda en oscuro por defecto.
2. Categoría FAV del Browser: sin implementar (placeholder honesto: no filtra).
3. Editores de plugins VST3/CLAP: no hay ventana embebida (se abre con `plugin.open_editor` del motor si el plugin la expone; la Studio no la incrusta). Workaround: API/MCP.
4. Sin menú principal nativo ni atajos más allá de Espacio/1-9/T/Supr.
5. Escalado Windows >100 %: fuentes en px fijos; a 150 % se ve pequeño pero usable (pendiente DPI-awareness).
6. Waveforms de audio en clips: pendientes (los clips de este proyecto son MIDI; `clip.waveform` existe en el motor y el código de pintado está listo).
