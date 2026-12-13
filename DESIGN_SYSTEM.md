# DESIGN_SYSTEM — Sistema de diseño de DAWAI

Identidad propia: superficie oscura por capas, acento naranja DAWAI, color
por pista como lenguaje constante. Referencias de calidad (FL Studio,
Cubase, Studio One, Ableton), sin copiar ninguna interfaz. Implementación
Win32/GDI a medida en `src/gui_main.cpp` (sin framework gráfico; decisión
de ingeniería vigente documentada en `ENGINEERING_DECISIONS.md`).

## Paleta

| Token | Valor | Uso |
|---|---|---|
| `bg` | `#1A1A20` | Fondo de lienzos y ventana |
| `panel` | `#282834` | Paneles, cabeceras, strips |
| `panelDark` | `#20222C` | Sidebar e inserts (vía `WM_CTLCOLOR*`) |
| `text` | `#E8E9EE` | Texto principal |
| `accent` | `#FF7A1A` | Identidad DAWAI: logo, pestaña activa, playhead de edición |
| `sel` | `#FFAA28` | Selección, peak-hold, marcadores |
| `grid` | `#3E3E4E` | Rejillas y bordes |
| `danger` | `#F05050` | Grabación, clipping, mute activo |
| `midi/audio` | azul/verde | Notas/clips por defecto (la pista manda con su color) |

**Colores por pista** (8 cíclicos, `kTrackColors`): naranja, turquesa,
violeta, verde, azul, rosa, ámbar, celeste. Se usan en cabeceras de
Playlist, clips, pasos del Rack, notas del Piano Roll y faders del Mixer.
Paleta extendida de clips (12, clic derecho en Playlist): los 8 anteriores
+ rojo, lima, celeste y lila (`kClipPalette`); la elección por clip es
preferencia de vista (`%LOCALAPPDATA%\DAWAI\gui-prefs.json`).

Tema claro conservado de fases anteriores (`kLight`), no expuesto aún en
la UI (limitación conocida).

## Tipografía

- **Segoe UI** normal (12 px lógicos): controles y texto general.
- **Segoe UI bold**: pestañas, cabeceras, nombres de pista/clip.
- **Segoe UI pequeña** (9 px): escalas dB, teclas del piano, latencias,
  duraciones, metadatos de slots.
- **Segoe UI 19 bold**: logo «DAWAI» (naranja, único texto display).
- **Consolas bold naranja**: LCDs (`DawLCD`): estado/posición y tempo.

## Componentes reutilizables

| Componente | Dónde | Estados |
|---|---|---|
| Botón owner-drawn (`WM_DRAWITEM`) | Toolbar, transporte, pestañas | normal/hover implícito/pressed (offset), activo (acento: pestaña y herramienta del Piano Roll), grabando (rojo), play (verde) |
| Glifos de transporte/pestaña | `WM_DRAWITEM` | Dibujados (triángulo/cuadrado/círculo; iconos por módulo) |
| Listbox owner-drawn oscura | Sidebar, lanes, lecciones | Selección naranja con texto oscuro; fondo alterno |
| LCD (`DawLCD`) | Estado inferior, tempo+compás | Solo repinta si cambia el texto |
| Medidor MASTER (`DawMasterMeter`) | Barra superior | 18 segmentos verde/ámbar/rojo desde picos reales |
| Perilla circular | Pan (Mixer/Playlist) | Indicador −135°…+135°, arrastre horizontal |
| Fader vertical | Mixer (+MASTER) | Marcas, escala etiquetada, handle con línea central |
| Medidor LED 24 seg. | Mixer | Verde/ámbar/rojo + línea peak-hold + segmento CLIP enlatado (clic para limpiar) |
| Clip (Playlist) | MIDI/audio | Degradado 3 bandas, preview real (notas / waveform), borde blanco si seleccionado, grip de resize |
| Nota (Piano Roll) | MIDI | Redondeada, brillo ∝ velocidad, borde blanco si seleccionada, agarre de resize |
| Paso (Channel Rack) | Secuenciador | Grupo de 4, paso actual con borde ámbar, tono ∝ velocidad |
| Scrollbars dibujadas | Playlist | Pulgar proporcional arrastrable |

## Reglas comunes

1. **Sin parpadeo**: todo lienzo pinta con doble búfer (`DoubleBuffer`:
   memDC + `BitBlt`), `WM_ERASEBKGND` suprimido, y las invalidaciones por
   temporizador solo ocurren si cambia el contenido (texto LCD, posición
   del playhead). Los medidores se repintan a 10 Hz porque cambian de
   verdad, pero siempre desde buffer.
2. **Sin controles decorativos**: botón, perilla, fader, tecla, paso o
   medidor siempre lee/escribe estado real vía `exec()` (dispatcher).
   El estado puramente de vista (zoom, herramienta, escala resaltada,
   color por clip) se documenta como tal y no altera el proyecto.
3. **Color = identidad de pista** en todos los módulos; el color de clip
   es la única excepción (preferencia de vista, clic derecho).
4. **Densidad**: sidebar global de 208 px siempre visible; lienzos ocupan
   el resto; a 1280×720 todo es alcanzable sin scroll de ventana y a
   1920×1080 los lienzos se estiran (sidebar/listas con altura elástica).
5. **Estados claros**: activo = naranja DAWAI; seleccionado = borde
   blanco; grabando/armado = rojo; clipping enlatado = rojo hasta clic.
6. **Jerarquía**: barra superior (logo+transporte+LCDs) → pestañas con
   iconos → toolbar contextual del módulo → lienzo → LCD de estado.

## Layout por módulo

- **Playlist**: toolbar (zoom/snap/duplicar/borrar/marcador/filas) →
  regla con compases/subdivisiones/marcadores → filas con cabecera
  (nombre, M/S/R, volumen, pan, LED) → clips → scrollbars.
- **Piano Roll**: toolbar (Dibujar/Seleccionar/Borrar, Cuantizar, Escala,
  Snap, Duplicar, Deshacer/Rehacer, Zoom±, Filas±) → regla → teclado +
  rejilla → lane de velocidad.
- **Mixer**: strips de 112 px (color, nombre, pan, medidor, fader+escala,
  dB, M/S, caja de slots instrumento/efectos/envíos/latencia) + MASTER
  con fader real a la derecha.
- **Channel Rack**: toolbar (Resolución, Patrón, Swing, Variar,
  Duplicar patrón) → filas canal (nombre, preset) × pasos agrupados de 4.
- **Automation/Browser/Learn**: sin cambios de sistema en esta fase
  (Automation con auto-rango ya presente; Browser en la sidebar global).

## Ampliación Fase 5 restante (Browser/Automation/Learn)

Componentes nuevos, misma paleta/reglas (sin parpadeo, sin decorativos):

- **Browser** (sidebar): fila de categorías con botones de chequeo
  (Plugins/Samples/Favs/Recent, activo = naranja), buscador EDIT con filtro
  instantáneo (EN_CHANGE), botones Escanear/Indexar e Insertar
  instrumento/efecto (fuente tiny en 94 px), lista owner-drawn con
  metadatos (duración/latencia), panel de info contextual (3 líneas:
  nombre, formato/duración, ruta), botones Previsualizar (solo samples,
  motor separado) y Favorito (chequeable). Favoritos/recientes y colores
  de clip comparten `gui-prefs.json`.
- **Arrastrar samples**: subclass sobre la lista del Browser; al superar el
  umbral aparece una etiqueta flotante (WS_EX_TOPMOST, sin robar foco) que
  sigue al cursor; al soltar sobre el lienzo de Playlist se crea el clip en
  la fila destino con el snap vigente.
- **Automation**: toolbar propia (Lane master, Lane envío, Snap,
  Curva lineal/suave/escalonada, Duplicar pts, Copiar, Pegar, Deshacer/
  Rehacer). Puntos seleccionables (Ctrl+clic), selección múltiple con
  arrastre en conjunto, playhead sincronizado, targets legibles en la
  lista (Volumen, Paneo, Master ganancia, Envío -> Bus, FxP).
- **Learn**: lista con nivel entre corchetes y marca de completada;
  línea «Progreso: X de N lecciones completadas»; tutor con campo
  `module` (el módulo activo se adjunta al preguntar) y sección de
  problemas detectados; bienvenida con línea de dispositivo de audio.


## Fase 6 (GUI)

- **Browser > Plugins**: además de plugins VST3/CLAP escaneados, el
  catálogo de instrumentos nativos DAWAI (`instruments.list`) aparece
  mezclado con etiqueta `[native]` y su categoría en el panel de info.
  Insertar un nativo usa `instrument.set_native` sobre la pista
  seleccionada; Insertar efecto sobre un nativo explica que no aplica.
  El sampler nativo no se lista (se carga con un sample, ver abajo).
- **Browser > Samples**: al pulsar Indexar se fusionan el índice ad-hoc
  (`library.index` del exeDir) y las bibliotecas registradas
  (`library.search`, deduplicado por ruta). El panel de info muestra
  formato, BPM/tonalidad **estimados** (etiquetados), etiquetas y aviso
  si el formato es solo-metadatos. Insertar/arrastrar un sample de
  biblioteca usa `library.load_sample` (target playlist); los ad-hoc
  usan `audio.create_clip`. Favorito sincroniza con
  `library.set_favorite` cuando el sample está registrado.
- **Mixer > ranura de instrumento**: en instrumentos nativos DAWAI el
  clic cicla al siguiente preset (`instrument.set_native`, conservando
  el `sourcePath` del sampler); `builtin.synth` sigue ciclando
  sine/saw/square y los plugins abren su editor.
- Capturas de validación: `docs/phase6/` (Playlist+Browser nativos,
  Browser samples, Mixer 1920 con presets/efectos nativos).
