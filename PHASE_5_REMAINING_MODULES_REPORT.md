# PHASE_5_REMAINING_MODULES_REPORT — Browser, Automation y Learning/Tutor

Fecha: 2026-12-13. Alcance: los tres módulos pendientes de la Fase 5 +
sistema de diseño ampliado + documentación (`AI_API_SPEC.md`,
`ONBOARDING_AND_LEARNING.md`, `DESIGN_SYSTEM.md`). Sin empezar la Fase 6.

## 1. Auditoría inicial

**Browser**: sidebar con escaneo de plugins (workers aislados),
`library.index/search` (WAV recursivo con metadatos) e inserción de
instrumento/efecto ya funcionaban. Faltaban: categorías/filtros en la GUI,
búsqueda instantánea, favoritos/recientes, info contextual, preview de
audio (no existía comando ni hook) y arrastrar samples a la Playlist.
No hay categorías de presets/loops/proyectos como tales en el modelo:
los «loops» son WAV indexables y los presets se gestionan por plugin
(`plugin.presets`) / presets del sinte interno.

**Automation**: lanes gainDb/pan/fxParam con evaluación real por bloque
en el motor (incl. fxParam de instrumento y de efectos), curvas
linear/smooth, editor GUI básico (punto a punto). Faltaban: target de
ganancia master, automatización de envíos, curva escalonada, snap,
multi-selección/duplicar/copiar/pegar de puntos y playhead en el editor.

**Learn/Tutor**: 3 lecciones verificables (`learn.*`), progreso
persistente, tutor con modos explicar/recomendar + `tutor.apply` con
permisos del llamante, bienvenida en primera ejecución. Faltaban:
niveles, más lecciones, análisis de problemas del proyecto, contexto por
módulo, indicador de progreso en GUI y línea de dispositivo en bienvenida.

## 2. Arquitectura y operaciones nuevas (dispatcher)

- **`audio.preview` / `audio.preview_stop` / `audio.preview_status`**:
  hooks nuevos en `TransportHooks` (`previewPlay/Stop/IsPlaying`). La GUI
  instala una **instancia WASAPI separada** que publica un proyecto de un
  clip y reproduce sin tocar el motor principal. Sin hook (serve
  `--no-audio`), `audio.preview` devuelve `TRANSPORT_ERROR` honesto.
  El handler valida ruta permitida y legibilidad WAV (`IO_ERROR`).
- **Automatización de master y sends**: targets nuevos `masterGainDb`
  (lane con `trackId=0`) y `sendDb` (`effectId=busTrackId`, exige envío
  previo). El motor los evalúa **por bloque**: master tras la suma
  (sustituye al valor estático en ese bloque), sends multiplicando la
  ganancia lineal por la curva (en la ruta directa y en la ruta con
  retardo PDC). Validación de proyecto ampliada (targets, rangos
  −60…+12, bus existente para sendDb, trackId 0 solo para master).
- **Curva `step`**: mantiene el valor hasta el siguiente punto
  (`automationLaneValueAt`), aceptada en add/update y en validación.
- **Tutor**: `tutor.ask {question, module?}` incluye en `context` el
  módulo, `masterGainDb`, conteos de clips de audio/efectos/envíos/
  lanes; y devuelve **`problems`** (detección determinista: pico del
  último render ≥0,99, canales >+6 dB, MIDIs con clips todos en mute,
  proyecto vacío, master ≤−30 dB) con resumen en la respuesta. Modo
  «ejecutar» sigue siendo `tutor.apply` (propuestas validadas contra el
  registro, mismo dispatcher, actor `tutor`).
- **Learn**: `LessonDef.level` (Principiante/Intermedio) expuesto en
  `learn.list`; 3 lecciones nuevas (`piano_roll_basics`,
  `effects_and_master`, `automation_master`) con predicados de
  postcondición reales (acorde ≥3 notas simultáneas, velocidad ≠100,
  envío creado, ganancia master ≠0, lane master con ≥2 puntos…).
  Formato de progreso compatible (sin cambios de esquema).

Cambios de modelo: ninguno salvo los targets de automatización
(reutilizan `target`/`effectId` existentes; sin migración de datos).

## 3. Browser (GUI)

Sidebar reorganizada profesionalmente: categorías **Plugins / Samples /
Favs / Recent** (botones chequeables), **buscador** con filtrado al
teclear, Escanear/Indexar, Insertar instrumento/efecto, lista owner-drawn
con metadatos (duración, latencia, «no cargable»), **panel de info**
(nombre, formato/duración, ruta), **Previsualizar** (samples, motor
separado) y **Favorito**. Favoritos y recientes persisten en
`gui-prefs.json` junto a los colores de clip (una sola escritura de
preferencias de vista). Doble clic: inserta (plugin) o previsualiza
(sample).

**Arrastrar samples a la Playlist**: subclass sobre la lista; al
superar el umbral aparece una etiqueta flotante que sigue al cursor; al
soltar sobre el lienzo se crea el clip (`audio.create_clip`) en la pista
de audio destino con el snap vigente, o se explica el error si la fila no
es de audio. (No ejercitado en la sesión automatizada de capturas para
no mover el cursor real del usuario; el comando de destino está probado
por API/GUI de Playlist.)

## 4. Automation Editor (GUI)

- Toolbar propia: **Lane master**, **Lane envío** (al primer bus),
  **Snap** on/off (rejilla 480), **Curva** (lineal→suave→escalonada,
  aplicada a la selección), **Duplicar pts** (+1920 ticks), **Copiar/
  Pegar** (pegado anclado al playhead), Deshacer/Rehacer.
- Lista de lanes con etiquetas legibles (Volumen, Paneo, Master
  ganancia, Envío -> Bus, FxP) incluyendo las lanes master y de envío
  de la pista seleccionada.
- Canvas: playhead sincronizado, puntos seleccionados diferenciados,
  Ctrl+clic multi-selección, arrastre en conjunto con snap, Supr borra
  la selección, lectura de valor/tick en el LCD al arrastrar.

## 5. Learning System + Tutor (GUI)

- Lista con **nivel** entre corchetes y marca de completada; línea
  «Progreso: X de N lecciones completadas» actualizada al entrar.
- Bienvenida con línea de dispositivo de audio real.
- El tutor recibe el **módulo activo** (playlist/rack/piano/mixer/
  automation/learn) adjunto en cada pregunta.

## 6. Pruebas y resultados

Suite: **398 ok / 0 fallos** (+22 checks: master gain en render y
persistencia v6, curva step audible, lane master y sendDb audibles por
render, preview sin hook/con hook falso/status/stop, y niveles de
lecciones).

Validación integral (`docs/redesign3/validate_remaining.py`, 18 asserts):

- **API**: `library.index` encuentra `loop_tono.wav` con metadatos reales
  (4,0 s), búsqueda «loop», `plugin.scan` responde (0 clases: no hay
  plugins instalados en esta máquina — se documenta, no se simula),
  `audio.preview` sin motor → `TRANSPORT_ERROR` honesto y
  `preview_status` coherente.
- **Automatización audible por render**: lane master −12 dB constante
  (pico ×0,4 frente a estático −4 dB), lane sendDb −60 dB (pico menor
  que con bus activo), curva step con primera mitad a 0 dB.
- **Learn/Tutor**: 6 lecciones con nivel, `tutor.ask` con module y
  contexto real (≥7 pistas), `problems` presente, `tutor.apply` rechaza
  comandos no registrados.
- **Agente MCP externo** (sin GUI): descubre tools (130, incl.
  `audio.preview`, `mixer.set_master_gain`, `midi.swing_notes`),
  indexa la librería, carga el proyecto, crea la lane master con 2
  puntos y guarda; un `serve` nuevo recarga y verifica la lane.

Capturas GUI (sesión única agrupada, `docs/redesign3/rem-*.png`):
Browser con samples reales indexados y duraciones, info contextual,
favorito visible en la categoría Favs; Automation con su toolbar y
estado vacío legible (el proyecto cargado en la sesión no tenía lanes:
la curva master creada por MCP se verificó por API, no en captura);
Learn con niveles, progreso «0 de 6» y tutor con módulo. La preview de
audio se ejercitó desde la GUI (motor separado) sin evidencia audible
en captura (el LCD de estado lo sobrescribe el refresco de transporte
en 100 ms, comportamiento previo).

## 7. Limitaciones pendientes

- **Probabilidad/condiciones de reproducción**: no existen en el modelo
  (fuera de alcance sin tocar motor de reproducción de notas); el Rack
  cubre la variación con swing/duplicar/variar velocidades.
- **Presets/loops/proyectos como categorías propias del Browser**: los
  presets son por plugin/sinte (gestionados desde Mixer/Rack e
  `instrument.*`); los loops son WAV indexados en Samples; no hay
  explorador de proyectos recientes en disco (fuera del modelo actual
  de librería, que indexa WAV).
- **Arrastrar samples**: implementado y compilado, no ejercitado en la
  sesión automatizada (habría requerido mover el cursor real del
  usuario). El comando de destino (`audio.create_clip`) está probado.
- **Editar parámetros de efectos desde el Mixer**: los slots permiten
  on/off y quitar; los valores por parámetro se fijan por
  `effects.update` / editores de plugin (API), no con widgets por
  parámetro en el strip.
- **Envío desde Automation GUI**: «Lane envío» apunta al primer bus;
  múltiples buses se automatizan por API (`automation.create` con su
  `effectId`).
- Temas claros anteriores siguen sin exponerse en la UI.
