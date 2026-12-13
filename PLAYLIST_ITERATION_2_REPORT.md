# PLAYLIST_ITERATION_2_REPORT — Playlist profesional (iteración visual 2)

Fecha: 2026-12-13. Alcance: **solo la Playlist** (`arrWndProc` en
`src/gui_main.cpp`) y un comando nuevo en el dispatcher (`clip.resize`).
Motor de audio, modelo de proyecto y arquitectura AI-Native intactos:
toda interacción pasa por `exec()` → `Dispatcher`. No se ha tocado ningún
otro módulo en esta iteración.

## 1. Auditoría previa (estado tras el rediseño 1)

- Regla con números de compás, pero sin subdivisiones diferenciadas ni
  marcadores; rejilla uniforme.
- Cabeceras solo con nombre/tipo y botones M/S; sin volumen/pan, sin armado
  y sin indicador de actividad.
- Previews de clips mínimos (puntos de 3×2 px para MIDI; líneas finas para
  audio con waveform de 140 buckets).
- Sin redimensionado de clips, sin multi-selección, sin duplicar/borrar
  desde la Playlist (había que irse a otros módulos), sin zoom vertical.
- Doble clic en un clip existente no hacía nada útil.

## 2. Qué se ha implementado

### Timeline
- Números de compás según la firma real (`960·num·4/den` ticks) y líneas de
  **tres niveles**: compás (fuerte), tiempo (media) y corchea (tenue, solo
  si el zoom da espacio: >48 px por tiempo).
- **Marcadores** reales del proyecto (`marker.list/create/delete`):
  bandera + línea vertical + nombre en la regla. Botón «Marcador» en la
  barra de la Playlist (crea en el playhead), clic derecho sobre una
  bandera para eliminarlo.
- Clic en la regla = **playhead** (`transport.set_position`, snap al tiempo).
- Contador de compases visibles a la derecha de la regla.

### Cabeceras de pista (190 px, funcionales)
- Franja de color, nombre, tipo (midi/audio) y tres botones: **M** (mute),
  **S** (solo) y **R** (armar para grabar: el botón Grabar graba la pista
  armada; el armado es estado de sesión GUI porque el modelo de proyecto
  no tiene campo «arm» — limitación documentada abajo).
- **Slider de volumen** en la cabecera (−60…+6 dB, arrastre →
  `mixer.set_gain_db` con el valor en el LCD de estado).
- **Control de pan** (punto sobre carril −1…+1 → `mixer.set_pan`).
- **LED de actividad** por pista alimentado por `trackPeaksSnapshot()`.

### Clips
- **MIDI**: barras de notas con posición, longitud y altura reales
  (antes: puntos sin longitud).
- **Audio**: waveform **rellena** (polígono con los 512 buckets de
  `clip.waveform`, antes 140 líneas), nombre de archivo y **duración en
  segundos** (`loop_tono.wav 4.0s`).
- Degradado en tres bandas (luz superior/sombra inferior), selección con
  borde blanco, **multi-selección con Ctrl+clic**, nombre + duración.
- **Color configurable por clip**: clic derecho cicla una paleta de 12
  colores; al volver al color de pista se borra la entrada. Se persiste en
  `%LOCALAPPDATA%\DAWAI\gui-prefs.json` (vista GUI; el modelo de proyecto
  no tiene campo de color de clip y no se ha tocado).

### Interacción
- **Mover**: arrastre de uno o varios clips (`clip.move`, con snap).
- **Redimensionar**: arrastre del borde derecho (cursor diagonal WE al
  pasar sobre el borde, línea de preview durante el arrastre) →
  **nuevo comando `clip.resize`** (espejo de `clip.move` para MIDI y audio,
  mínimo 240 ticks, recorte no destructivo).
- **Duplicar**: botón o Ctrl+D (`clip.duplicate`, ids nuevos).
- **Borrar**: botón o Supr (`clip.delete`).
- **Editar**: doble clic en clip MIDI abre el Piano Roll con ese clip;
  doble clic en audio muestra nombre/duración/inicio en el LCD; doble clic
  en vacío crea clip de un compás con snap.

### Navegación
- Ctrl+rueda: zoom horizontal; botones −/+/Ajustar.
- **Mayús+rueda: zoom vertical** (alto de fila 40–88 px) + botones Filas −/+.
- Rueda: scroll vertical; Mayús ya no desplaza en horizontal (ahora es zoom
  vertical; el scroll horizontal es la barra inferior arrastrable).
- Ajuste de escala (fit) calculado por compases completos del proyecto,
  incluidos los marcadores.

## 3. Validación con proyecto de prueba real

Generado con `daw serve` (script reproducido en
`docs/redesign2/gen_validation.py`): 6 pistas — Lead (melodía 2 compases +
variación), Bajo (octavos, 4 compases), Pad (acordes largos), Arpegio
(semicorcheas), Batería MIDI y Loop de audio (`loop_tono.wav`, 4 s
estéreo generado con envolvente pluck; render offline real con pico 1.07).
Panes/ganancias distintos por pista, marcadores «Intro»/«Estribillo» y lane
de automatización. La GUI abre el proyecto por argumento
(`daw-gui.exe proyecto.daw.json`, función nueva y reutilizable).

Capturas (`docs/redesign2/`, 1280×720 salvo `val-max.png` a 1920×1080):

| Archivo | Qué demuestra |
|---|---|
| `val-playlist.png` | 6 pistas con cabeceras M/S/R+volumen+pan+LED, previews MIDI reales por pista, waveform del loop con nombre y duración, marcadores en la regla |
| `val-seek.png` | Clic en la regla → playhead en tick 7680, LCD `BAR 3.1` |
| `val-marker.png` | Botón Marcador crea «Marca 3» en el playhead |
| `val-resize.png` | Arrastre del borde → clip Lead redimensionado (fit pasa a 5 compases) |
| `val-color.png` | Clic derecho → clip del Pad con color ciclado (persistido en gui-prefs.json) |
| `val-max.png` | 1920×1080: layout completo sin solapes ni recortes |

Interacciones probadas con mensajes reales sobre el lienzo (seek, resize
por arrastre del borde, clic derecho de color, botón Marcador); el resto
(duplicar/borrar/mover) comparte el mismo camino de comandos ya cubierto
por la suite.

## 4. Verificación ejecutada

- `scripts/build.ps1`: OK. Suite: **376 ok / 0 fallos** (+3 checks de
  `clip.resize`: MIDI ok 2880, rechazo <240, audio ok 960).
- `scripts/run_tests.py --level full`: 376/376 (30 suites).
- CMake Release: 376/376. `build/verify_subprocess.py`: sin fallos.
- `examples/mcp_agent.py`: **124 tools** MCP (nueva: `clip.resize`),
  canción y LUFS reales OK.
- Capturas a 1280×720 y 1920×1080 con el proyecto de validación,
  corregidos: tamaño de fila, solapes regla/marcadores y hint de atajos.

## 5. Limitaciones honestas

- **Armado (R)**: es estado de sesión de la GUI (el modelo de proyecto no
  tiene campo «arm» y esta iteración no debía tocarlo). El botón Grabar usa
  la pista armada si existe; el armado no se guarda en el proyecto.
- **Color por clip**: preferencia de vista persistida en
  `%LOCALAPPDATA%\DAWAI\gui-prefs.json` por `clipId`; no viaja en el
  fichero de proyecto (sin campo en el modelo) y los ids pueden no ser
  estables entre proyectos distintos (una entrada obsoleta es inofensiva:
  solo recolorea si el id coincide).
- **Marcadores en el mismo tick**: se permite crearlos (el dispatcher no lo
  impide); sus etiquetas pueden solaparse en la regla.
- **Preview MIDI**: máximo 300 notas por clip (muestreo por zancada);
  **waveform**: 512 buckets cacheados por clip (lectura completa del WAV en
  el primer pintado tras cargar).
- Solape de clips al redimensionar/mover: se permite (como en FL); el clip
  superior se dibuja encima. No hay validación de colisiones en el
  dispatcher (movimientos «flexibles» de fases anteriores).
- Zoom vertical acotado a 40–88 px de fila; el scroll horizontal fino es la
  barra inferior y Mayús+rueda cuando el proyecto no cabe en alto.
