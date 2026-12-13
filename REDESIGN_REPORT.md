# REDESIGN_REPORT — Rediseño profesional de la interfaz de DAWAI

Fecha: 2026-12-13. Alcance: rediseño visual y estructural completo de la GUI
(`src/gui_main.cpp`), más un comando de lectura nuevo en el dispatcher
(`clip.waveform`) para previews de audio reales. No se ha tocado el motor de
audio, MCP, SDK ni la arquitectura AI-Native: toda acción de la GUI sigue
pasando por `exec()` → `Dispatcher` (paridad GUI/API/MCP/SDK).

## 1. Auditoría del estado anterior

Defectos verificados con capturas antes de rediseñar:

- Botones y listboxes con aspecto Win32 blanco por defecto: el owner-draw no
  se aplicaba porque `GetClassNameA` devuelve `Button`/`ListBox` y el código
  comparaba con `strcmp` contra `BUTTON`/`LISTBOX` (nunca coincidía).
- Texto invisible en listboxes owner-drawn: sin el estilo `LBS_HASSTRINGS`,
  `LB_GETTEXT` devuelve el *item data* (el id numérico) en vez del texto.
  Diagnóstico confirmado volcando bytes (`got=8 [...]=02 00 00 00 ...`).
- Sin browser lateral: el Browser era una pestaña más a pantalla completa.
- Playlist sin regla de compases, sin zoom ni scroll: el lienzo escalaba todo
  el proyecto a la fuerza y las filas eran de 34 px sin cabeceras funcionales.
- Piano Roll sin teclado, sin regla superior y sin lane de velocidad.
- Mixer sin escala dB, sin strip MASTER y con medidores LED sin cablear
  (los picos por pista se añadieron en esta fase al `BlockRenderer`).
- Pestañas sin iconos y sin repintado del estado activo (al cambiar de
  workspace quedaban dos pestañas en naranja).
- LCD de tempo recortado (`120.0 BPM BAR 1.1` no cabía), mojibake en textos
  de ayuda, y etiquetas sin mapeo de workspace que quedaban ocultas
  (p. ej. «Tutor IA - pregunta:»).
- Proyecto de demostración con una sola pista: primera impresión vacía.

## 2. Sistema de diseño aplicado

Identidad propia (referencias de calidad FL Studio/Cubase/Studio One/Ableton,
sin copiar ninguna): superficie oscura por capas, acento naranja DAWAI,
color por pista como lenguaje constante en Playlist/Rack/Piano Roll/Mixer.

- **Paleta**: fondo `#1A1A20`, paneles `#282834`, texto `#E8E9EE`, acento
  `#FF7A1A`, rejilla `#3E3E4E` (+ tema claro conservado de fases anteriores).
- **Colores por pista** (8 colores cíclicos): franja de cabecera, clips,
  pasos del Rack, notas del Piano Roll, faders y previews usan siempre el
  color de su pista.
- **Tipografía**: Segoe UI (normal/bold), Segoe UI pequeña para escalas y
  teclas, Segoe UI 19 bold para el logo, Consolas bold en LCDs.
- **Componentes reutilizables** (GDI, sin framework — decisión de ingeniería
  vigente): `blendColor`/`roundRectFill` (degradados y bordes redondeados),
  botones owner-drawn con degradado en dos bandas, listboxes owner-drawn
  oscuras (`LBS_OWNERDRAWFIXED | LBS_HASSTRINGS`), LCD (`DawLCD`), medidor
  MASTER (`DawMasterMeter`), perilla de pan circular (-135°…+135°) con
  arrastre real, faders con marcas y escala, medidores LED de 24 segmentos
  verde/amarillo/rojo con peak-hold alimentados por el motor WASAPI en vivo
  (`trackPeaksSnapshot()` desde el hilo de audio).
- **Layout principal**: barra superior con logo DAWAI, transporte con glifos
  dibujados (▶/■/●), LCD de tempo+compás y medidor MASTER; fila de pestañas
  con iconos dibujados por módulo; **sidebar global** de 208 px siempre
  visible (Browser: escanear/insertar/indexar + listas de pista y clip);
  lienzo del workspace; LCD de estado inferior a todo el ancho.

## 3. Cambios por módulo (todo comportamiento real vía dispatcher)

### Playlist
- Regla superior con números de compás (según firma temporal real:
  compás = `960 * num * 4/den` ticks) y ticks de tiempo; línea de tiempo
  tenúa por beats y fuerte por compases; triángulo del playhead.
- Zoom (+/−/Ajustar, Ctrl+rueda), snap seleccionable (1/16–1/2, afecta a
  crear y mover clips), scroll con rueda (vertical / Shift horizontal) y
  barras de desplazamiento horizontal/vertical arrastrables.
- Cabeceras de pista con franja de color, nombre, tipo y **botones M/S
  funcionales** (`mixer.set_mute`/`set_solo`).
- Clips con degradado y **preview real**: notas MIDI dibujadas a su altura
  relativa y **forma de onda de audio** desde el nuevo `clip.waveform`
  (140 buckets cacheados por clip). Doble clic crea clip de un compás con
  snap; arrastrar mueve con snap (`clip.move`).

### Channel Rack
- Paso de semicorchea real (240 ticks a PPQ 960; antes 120 = fusa):
  16 pasos = 1 compás. Clic activa/desactiva la nota del paso
  (`midi.add_note`/`delete_note`), colores por canal, paso de reproducción
  resaltado, grupos de 4 separados.

### Piano Roll
- Teclado vertical dibujado (teclas blancas/negras, etiquetas C0–C7, tecla
  de la nota seleccionada resaltada). **Clic en una tecla inserta la nota
  en el playhead** (snap 1/8) vía `midi.add_note`.
- Regla superior con compases y nombre del clip (sin solapar el nº 1).
- **Lane de velocidad**: barras por nota; clic/arrastre ajusta la velocidad
  con `midi.update_note` en tiempo real.
- Sombreado de teclas negras, rejilla por compás/tiempo, notas redondeadas
  con brillo según velocidad.

### Mixer
- Strips de 112 px con cabecera de color, perilla de pan circular, fader
  con marcas y **escala dB etiquetada** (0/−12/−24/−48), medidor LED con
  peak-hold en vivo, M/S.
- **Strip MASTER** con medidor real (máximo de picos) y lectura dB. Sin
  fader: no existe ganancia master en la API y no se finge (etiqueta
  «(sin fader master)»).

### Automation
- Auto-rango vertical según los puntos de la lane (antes el rango completo
  −60…+6 dB dejaba la curva aplastada arriba). Curva, puntos y edición
  existentes sin cambios de comportamiento.

### Browser lateral (nuevo, siempre visible)
- Escanear plugins (workers aislados existentes), insertar
  instrumento/efecto en la pista seleccionada, indexar samples: mismas
  acciones de fases anteriores, ahora en la sidebar. Listas de PISTA y CLIP
  también en la sidebar (selección de canal/clip para Piano Roll, Rack,
  Mixer, Automation y grabación).

### Top bar y navegación
- Logo DAWAI, glifos de transporte (Reproducir verde, Grabar rojo al
  grabar), LCD `120 BPM BAR n.b` con la firma real, medidor MASTER en vivo,
  pestañas con iconos (playlist/rack/piano/faders/curva/«?») y repintado
  correcto del estado activo.

### Nuevo comando de dispatcher: `clip.waveform`
`{trackId, clipId, buckets=160}` → `{clipId, buckets, sampleRate, frames,
peaks[]}`. Resuelve la ruta como el render (relativa → carpeta del proyecto),
aplica permisos de directorio, lee el WAV con `readWav` y devuelve el pico
absoluto por bucket sobre el rango del clip (`offsetTicks` incluidas).
Errores honestos: `NOT_FOUND`, `CONFLICT` (clip MIDI),
`VALIDATION_OUT_OF_RANGE` (buckets), `PERMISSION_DENIED`, `IO_ERROR`.
Queda expuesto automáticamente en MCP/SDK (123 tools en `mcp_agent.py`).

### Demo de arranque
Segunda pista («Bajo GUI») y lane de automatización de gainDb en la pista
principal, creados por comandos como haría un agente: la primera pantalla
ya muestra carriles, canales y una curva reales.

## 4. Capturas reales (docs/redesign/)

| Archivo | Qué verificar |
|---|---|
| `rd3-playlist.png` (1280) | Sidebar, cabeceras con M/S, clips con previews, regla y zoom |
| `rd3-rack.png` (1280) | 2 canales, pasos 1/5/9/13 en semicorcheas, colores por canal |
| `rd3-roll.png` (1280) | Teclado C2–C5, regla, lane VELOCIDAD con barras |
| `rd3-mixer.png` (1280) | Strips con escala, MASTER con medidor en vivo reproduciendo |
| `rd3-auto.png` (1280) | Curva con auto-rango llenando el lienzo, lane seleccionada |
| `rd2-learn.png` (1280) | Lecciones (texto visible), paso, tutor con etiqueta |
| `rd3-max-playlist.png` (1920) | Layout estirado: sidebar, top bar y lienzos reaccionan |

Evaluación a 1280×720 y 1920×1080: jerarquía (logo/transporte → pestañas →
sidebar → lienzo → LCD), densidad útil sin paneles vacíos injustificados
(los únicos vacíos son listas honestamente vacías hasta escanear/grabar),
legibilidad de escalas con fuente pequeña, y estados (pestaña activa
naranja, clip seleccionado con borde blanco, botón Grabar rojo).

## 5. Verificación ejecutada

- `scripts/build.ps1`: OK.
- Suite completa: **373 ok / 0 fallos** (`daw_tests.exe`,
  `scripts/run_tests.py --level full` — 30 suites, 17,7 s wall,
  con 3 checks nuevos de `clip.waveform`: 48 buckets, pico del seno 0.8 y
  `NOT_FOUND`).
- CMake Release y Debug: 373/373 en ambas configuraciones.
- `build/verify_subprocess.py`: OK (sin fallos).
- `examples/agents.py`: OK (proyecto/mezcla generados por agentes).
- `examples/mcp_agent.py`: OK (123 tools MCP, canción con LUFS real).
- Inspección visual de los 6 módulos a 1280×720 y Playlist a 1920×1080,
  con reproducción en vivo para validar medidores LED y MASTER.

## 6. Limitaciones honestas (no se declara «terminado» lo que no está)

- La GUI sigue siendo Win32/GDI a medida (sin JUCE/Qt, decisión vigente):
  sin antialiasing de GPU ni escalado DPI por monitor en caliente; el
  layout usa píxeles fijos y está verificado a 1280×720 y 1920×1080. Con
  escalado de Windows 125 %/150 % el sistema rasteriza la ventana.
- Los diálogos Ajustes y Bienvenida conservan controles Win32 estándar
  (funcionales; no owner-drawn).
- El strip MASTER no tiene fader porque la API no expone ganancia master.
- El clic en el teclado del Piano Roll inserta en el playhead: no existe un
  comando de preview sonora de nota en el dispatcher, y no se simula sonido.
- Preview MIDI de la Playlist: máximo 300 notas por clip (muestreo por
  zancada); waveform de audio: 140 buckets cacheados por `clipId` (se
  limpia la caché al cargar proyecto).
- Las barras de desplazamiento de los EDIT del tutor son las nativas.
- La lista del Browser está vacía hasta escanear plugins o indexar samples
  (estado honesto, sin contenido decorativo).
- Sin control decorativo alguno: todo botón, perilla, fader, paso, tecla y
  medidor lee o escribe estado real a través del dispatcher.
