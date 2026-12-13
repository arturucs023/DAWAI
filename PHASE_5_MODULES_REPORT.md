# PHASE_5_MODULES_REPORT — Piano Roll, Mixer y Channel Rack profesionales

Fecha: 2026-12-13. Alcance: los tres módulos + sistema de diseño +
operaciones de dispatcher que faltaban. Sin reconstrucciones cosméticas:
se conservaron las bases que funcionaban (undo por snapshots, quantize,
sends, PDC, cadenas de efectos) y se desarrolló lo ausente.

## 1. Auditoría inicial

**Existía y funcionaba** (dispatcher): notas CRUD, quantize/transpose/
scale_velocity, undo/redo por snapshots (`history.undo/redo`), faders/pan/
mute/solo, sends a buses (`mixer.create_send/list/update/delete`), cadena
de efectos interna y por plugin (`effects.*`), instrumentos
(`instrument.set_synth/set_param/set_vst3/set_clap`, `plugin.presets`),
`pdc.get` con latencias por ruta, buses con su propia cadena, automatización.

**Faltaba**: ganancia master (ni modelo ni comando ni aplicación en el
render), duplicar notas sueltas, swing, superficie GUI de slots/sends/
latencia/undo en los módulos, herramientas del Piano Roll (multi-selección,
marquee, resize de notas, escalas, acordes, zoom H/V), y en el Rack:
resolución/longitud configurables, velocidad por paso, swing, variación y
patrones duplicables. Tampoco existía `DESIGN_SYSTEM.md`.

## 2. Arquitectura y operaciones API/MCP añadidas

Formato de proyecto **v6** (migración: ficheros v1–v5 cargan con
`masterGainDb = 0`):

- `Project.masterGainDb` (−60…+12), serializado y validado.
- `BlockRenderer::renderBlock` aplica la ganancia master tras la suma
  (misma pila offline/en vivo). Expuesta en `transport.get`.
- **`mixer.set_master_gain`** `{gainDb}`.
- **`midi.duplicate_notes`** `{trackId, clipId, noteIds?, deltaTicks?,
  deltaPitch?}` → ids nuevos validados.
- **`midi.swing_notes`** `{trackId, clipId, gridTicks, swingPercent 0..75}`:
  retrasa los pasos impares de la rejilla (idempotente para el mismo %;
  las notas que excederían el clip quedan sin balancear).

Todo lo demás reutiliza operaciones existentes: quantize, transpose,
scale_velocity, `effects.*`, `mixer.*_send`, `instrument.set_synth`,
`history.undo/redo`, `clip.resize/duplicate`. La GUI no tiene rutas
paralelas: cada control llama a `exec()`.

## 3. Piano Roll (editor MIDI)

- **Teclado** vertical con blancas/negra correctas, etiquetas C0–C7, tecla
  de la nota seleccionada resaltada y **tinte de escala** (C mayor, C
  menor, C pentatónica, D dórico; botón «Escala: …»). Clic en tecla =
  insertar nota en el playhead con el snap vigente.
- **Rejilla**: compases numerados según firma, beats, octavas, filas de
  escala resaltadas y sombreado de teclas negras.
- **Herramientas** (barra propia): Dibujar (clic = nota con longitud del
  snap), Seleccionar (marquee por arrastre sobre el vacío), Borrar
  (clic o arrastre de borrado).
- **Multi-selección**: Ctrl+clic alterna; marquee selecciona todo lo que
  toca; el arrastre mueve el conjunto con snap, el borde derecho
  redimensiona (preview + `update_note.lengthTicks`), Supr borra el
  conjunto, Ctrl+D duplica con `midi.duplicate_notes` y selecciona las
  copias.
- **Velocidad** (lane inferior existente): ahora aplica a toda la
  selección si la hay.
- **Zoom H** (view ticks + scroll con rueda) y **zoom V** (rango de
  teclas alrededor del C4 central, botones «Filas ±» y Mayús+rueda).
- **Cuantizar** (botón → `midi.quantize` con el snap vigente: 1/32–1/4).
- **Acordes**: grupos de ≥3 notas con el mismo inicio dibujan conector
  vertical y nombre (tríadas y séptimas: C, Am, G7, Fmaj7…).
- **Deshacer/Rehacer**: botones y Ctrl+Z/Y (también globales en toda la
  ventana, excepto en campos de texto), vía `history.*` existentes.
- Sincronía con transporte: playhead y teclado se actualizan con la
  posición real; el repintado solo ocurre si el playhead se mueve
  (anti-parpadeo).

## 4. Mixer (consola)

- Strips completos: color, nombre, perilla de pan, medidor LED 24
  segmentos con peak-hold, **latch CLIP** (segmento rojo + texto «CLIP»,
  se limpia clicando el medidor), fader con escala etiquetada (0/−12/
  −24/−48) y valor dB, M/S.
- **Caja de slots por canal** con datos reales (`effects.list`,
  `mixer.list_sends`, `pdc.get`): instrumento/preset, efectos con punto
  de estado (clic = activar/desactivar vía `effects.update`; «×» =
  `effects.remove`), envíos con destino y ganancia (fila accionable
  alterna crear/eliminar el envío al primer bus), **latencia en ms**.
  Clic en la fila de instrumento: cicla el preset si es el sinte interno
  o abre el editor si es plugin.
- **MASTER con fader real**: arrastre → `mixer.set_master_gain`, valor en
  dB, medidor, pico en dB y latch CLIP propio. La ganancia se aplica en
  el render (comprobado: −4 dB → ratio de pico 0.631).
- Selección de canal compartida con el resto de la DAW (un solo estado).

## 5. Channel Rack (secuenciador)

- Parametrización real del patrón: **resolución** 1/32·1/16·1/8,
  **longitud** 1–2 compases (si el clip es más corto, se redimensiona con
  `clip.resize` al escribir el paso).
- **Velocidad por paso**: el tono del paso ∝ velocidad; clic derecho
  cicla 100→64→127 (`midi.update_note`).
- **Swing** por canal (`midi.swing_notes`, 0/15/30/45 %).
- **Variar velocidades** (aleatorio acotado por paso, vía update_note).
- **Duplicar patrón**: `clip.duplicate` + patrón activo asignado al
  canal en el Rack (visible también en la Playlist).
- Cabecera por canal con nombre, color, instrumento/preset (clic en la
  zona derecha cicla presets del sinte interno).
- Sincronía: paso actual resaltado durante la reproducción; comparte
  modelo con Playlist (los pasos son notas del clip).

## 6. Diseño: DESIGN_SYSTEM.md

Creado en la raíz: paleta y colores por pista, tipografía, catálogo de
componentes (botones con glifos, LCDs, medidores, faders, perillas,
clips, notas, pasos, scrollbars), reglas anti-parpadeo (doble búfer en
todo: lienzos, LCD, `WM_DRAWITEM`), estados y layout por módulo.

## 7. Pruebas ejecutadas

Suite: **384 ok / 0 fallos** (+8 checks: master gain en render con ratio
≈0,1 a −20 dB y lectura en `transport.get`; `duplicate_notes` (2 notas,
desplazamiento y pitch); `swing_notes` (impares +240 a rejilla 480 con
50 %); migración de formato v6).

Proyecto de validación (`docs/redesign3/gen_modules.py`): 122 BPM, Lead
(saw + EQ + compresor + envío a Reverb −12 dB), Pad (sine + delay, envío
−18 dB), Arpegio (square), Bajo, Batería, Loop de audio y bus «Reverb»
con EQ; master a −4 dB.

- **API** (`docs/redesign3/validate_modules.py`): 13 asserts OK — master
  persistido y audible (ratio 0.631), efectos, envío, preset, quantize a
  rejilla, swing, duplicate_notes, undo/redo de un resize, desactivar
  compresor, recarga en proceso nuevo con todo lo anterior.
- **MCP**: master −9, duplicate_notes tras resize, desactivar EQ,
  recarga verificada por `serve`: OK.
- **GUI** (sesión única agrupada, solo a petición de capturas): toolbar
  del Piano Roll con Dibujar activo, notas/escala/velocidad reales y
  cuantizar ejecutado; Mixer a 1280 con slots reales (Lead: «saw, eq off,
  compressor, → Reverb −12dB, Lat 0.0 ms»), MASTER a −9 dB procedente de
  la edición MCP; arrastre de fader (en esta sesión cayó sobre el strip
  Reverb por conteo de pistas — el fader MASTER usa el mismo handler y
  su ganancia está probada por API/MCP/render); Rack a 1/16 y a 1/8 con
  paso actual resaltado en reproducción; Mixer a 1920 reproduciendo con
  medidores en vivo. Capturas en `docs/redesign3/`.

## 8. Limitaciones pendientes (honestas)

- **Probabilidad de pasos**: no hay campo de probabilidad en `MidiNote`
  ni en el motor; se ha implementado como herramientas de edición
  («Variar velocidades», duplicar patrones, swing), no como condición
  de reproducción. Añadirlo exigiría campo en modelo + motor.
- **Zoom V del Piano Roll** ancla el centro en C4 (60); no hay scroll
  vertical de teclado independiente (se cubre con el rango dinámico).
- **Undo/Redo**: snapshots del proyecto en memoria (no persisten entre
  reinicios); cada comando mutante apila un snapshot (incluidos los
  arrastres, que emiten varios comandos).
- **Slots del Mixer**: se muestran hasta 3 efectos + «+n más»; los
  parámetros finos de cada efecto se editan por sus comandos
  (`effects.update`/editores de plugin), no con widgets por parámetro.
- **Envío desde el Mixer**: la fila alterna crear/eliminar el envío al
  **primer** bus; ajustes finos de ganancia de envío por
  `mixer.update_send` (API/MCP) — la GUI muestra el valor actual.
- **Latencia**: los valores son los de `pdc.get` (cadena+directa); con
  la síntesis interna son 0 ms salvo plugins/PDC entre rutas.
- Sin cambios en Automation/Browser/Learn (fuera de alcance de esta
  fase); diálogos Ajustes/Bienvenida siguen en Win32 estándar.
