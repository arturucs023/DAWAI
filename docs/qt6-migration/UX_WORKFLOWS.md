# UX_WORKFLOWS — Flujos, estados, menús y atajos del prototipo (Fase 2A)

- **Fecha:** 2026-12-17
- **Alcance:** flujos de usuario y comportamiento de los prototipos `dawai-design-preview` (A1/A2/A3). Describe lo que **realmente hace** el prototipo (estado local/DEMO) y lo que se especifica para el producto (Fase 3+), separando ambos explícitamente.
- **Regla de honestidad:** el prototipo no reproduce audio, no habla con el Dispatcher, no lee/escribe proyectos del usuario, no escanea plugins y no conecta MCP/LLM. Cualquier acción sin efecto real lo indica mediante etiqueta/microcopy/aviso `DEMO`; los controles sin capacidad muestran motivo o estado deshabilitado.

---

## 1. Mapa del shell

```
┌──────────────────────────────────────────────────────────────────────────────┐
│ Barra dev de prototipo (26 px, F2)  — solo herramienta de desarrollo          │
│ [PROTOTIPO 2A] DAWAI Design Preview · dev | A1·A2·A3 | Vista | Guardar | Reset │
├──────────────────────────────────────────────────────────────────────────────┤
│ Top bar de producto (40–44 px)                                                │
│ Menú · D DAWAI · Proyecto DEMO/estado · Undo/Redo · Transporte (Play/Pausa/  │
│ Stop/Rec) · BPM · POS · Snap/Cuant. · Master meter · Toggles paneles · Workspace│
├───────────────┬──────────────────────────────────────────────┬───────────────┤
│ Navegador     │ Pestañas de editor central                    │ Panel derecho  │
│ (ocultable,   │ [Arrangement][Piano Roll][Channel Rack][Mixer]│ (pestañas:     │
│ redimension.) │ [Device Rack][Automatización][AI Producer]    │ Inspector pista│
│ Categorías,   ├──────────────────────────────────────────────┤ / clip, AI     │
│ búsqueda,     │ Editor central (DEMO)                         │ Producer,      │
│ filtros,      │                                              │ Actividad,     │
│ resultados,   ├──────────────────────────────────────────────┤ Trabajos,      │
│ preescucha    │ Panel inferior contextual (ocultable, max.)   │ Historial,     │
│ DEMO          │ Piano Roll · Dispositivos · Instrumentos ·    │ Masterización) │
│               │ Efectos · Mixer · Clip · Automatización        │                │
├───────────────┴──────────────────────────────────────────────┴───────────────┤
│ Status bar (22 px): DEMO · resumen fixture real · Prototipo Fase 2A · tamaño  │
├──────────────────────────────────────────────────────────────────────────────┤
│ Toast (sobre status, 2,4 s) — avisos de acciones DEMO                          │
└──────────────────────────────────────────────────────────────────────────────┘
```

- **Divisores arrastrables:** izquierda (4 px), derecha (4 px), horizontal entre editor y panel inferior (4 px). Hover ilumina el divisor (`lineStrong`), arrastre en `accent`.
- **Ocultar/mostrar:** toggles de la top bar (panel izquierdo, inferior, derecho); botones de cierre en las cabeceras del navegador y del panel inferior/derecho. El estado de visibilidad se recuerda por workspace.
- **Maximizar/restaurar:** panel inferior (ocupa todo el alto del centro bajo las pestañas; botón `maximize`/`minimize`) y panel derecho (ocupa todo el ancho del área de contenido; botón en su cabecera). Restaurar devuelve el estado anterior.
- **Foco visible:** todos los controles focusables muestran anillo de 2 px `focus`. Los tooltips aparecen tras ~450 ms.

---

## 2. Flujos principales (estado real del prototipo)

### 2.1 Abrir y explorar

1. **Ejecución interactiva:** `dawai-design-preview.exe` sin argumentos abre la ventana 1280×720, restaura la última variante/workspace y el layout guardado (o los defaults de Production si no hay preferencias). Barra dev visible (F2 para ocultar), ayuda disponible con F1.
2. **Ejecución reproducible por CLI:** con argumentos (`--variant`, `--view`, `--workspace`, `--bottom`, `--right`, `--size`, `--scale`, `--fixture`, `--screenshot`, `--delay`) se aplican los valores indicados y los defaults del workspace, **sin** cargar layouts guardados (usado para capturas y validación).
3. **Cambiar variante:** `A1 | A2 | A3` en la barra dev. El tema (`PTheme`) se recalcula reactivamente; layout y estado se conservan. Se guarda `lastVariant` en preferencias.
4. **Cambiar vista central:** pestañas del centro (Arrangement, Piano Roll, Channel Rack, Mixer, Device Rack, Automatización, AI Producer) o selector «Vista» de la barra dev. El cambio se marca como cambio de workspace sin guardar.
5. **Cambiar workspace:** selector de la top bar → aplica los valores por defecto del workspace o su layout guardado (si existe). El punto naranja junto al selector indica cambios sin guardar.
6. **Guardar/restablecer workspace:** botones de la barra dev, menú principal (`Guardar workspace actual`, `Restablecer workspace`) o `Ctrl+Alt+S` / `Ctrl+Alt+R`. Guardar escribe el JSON en `QSettings`; restablecer borra el layout guardado y aplica los defaults.

### 2.2 Navegador (panel izquierdo)

1. **Explorar categorías:** 9 categorías (Samples, Loops, Instrumentos, Plugins VST3, Plugins CLAP, Presets, Efectos, Recursos MIDI, Favoritos) con contador dinámico. Al hacer clic se limpia la búsqueda y se muestran los elementos de la categoría (con el filtro activo).
2. **Buscar:** el campo filtra en vivo por nombre/subtítulo en todo el catálogo de ejemplo; el contador y el título de resultados se actualizan. Si no hay coincidencias aparece un estado vacío (`Sin resultados`, icono de lupa) con sugerencia.
3. **Filtrar:** segmentado `Todo | Favoritos | Recientes` combinable con categoría/búsqueda.
4. **Seleccionar y previsualizar:** clic en un resultado lo marca como seleccionado y actualiza la tarjeta de preescucha inferior (título, subtítulo, waveform determinista o texto «Sin previsualización de audio en el prototipo» para instrumentos/efectos/plugins no escaneados). El botón play/pausa alterna el estado visual y muestra un toast «Preescucha DEMO activada… (sin audio real)»; no se reproduce audio.
5. **Favoritos:** estrella por fila; alterna el favorito, actualiza el contador de Favoritos y la lista si procede. Clic derecho/doble clic: doble clic en un resultado muestra aviso «Cargar … — acción DEMO sin efecto real».
6. **Plugins VST3/CLAP:** las categorías muestran un elemento informativo «Sin plugins … escaneados» (no se simula escaneo ni catálogo). Etiqueta «sin índice real» junto a resultados.
7. **Cerrar:** botón `panel-left-close` de la cabecera o toggle de la top bar.

### 2.3 Arrangement

1. **Seleccionar pista:** clic en la cabecera de pista → actualiza pista/canal seleccionados en inspector, Device Rack, Mixer, etc.
2. **M/S:** toggles `M` (amarillo) y `S` (azul) por pista → estado compartido entre Arrangement, Channel Rack, Mixer, Mixer mini e Inspector (los clips con mute se atenúan).
3. **Seleccionar clip:** clic en un clip → borde blanco de 2 px + selección de pista; el panel inferior Clip y el Inspector reflejan el clip; el clip seleccionado por defecto es `Melodia:0` (Lead, compás 9).
4. **Mover playhead:** clic o arrastre en la regla de compases → actualiza la línea de playhead y la posición `POS` de la top bar; en el prototipo no mueve audio.
5. **Herramientas:** botones seleccionar/mover, dividir, duplicar, eliminar → cambian la herramienta activa y muestran aviso DEMO las que no son «seleccionar». Toggle `Regiones` muestra/oculta la franja de marcadores/regiones.
6. **Abrir clip:** doble clic en un clip MIDI → abre la vista Piano Roll en el centro (y aviso DEMO); doble clic en clip de audio → asegura el panel inferior modo Clip y muestra aviso.
7. **Menú contextual de clip (clic derecho):** «Abrir en Piano Roll (DEMO)» o «Abrir en editor de clips (DEMO)» según tipo, «Renombrar…», «Duplicar», «Dividir en el playhead», separador, «Eliminar clip» (peligro). Todas las acciones distintas de abrir muestran aviso DEMO sin modificar datos.
8. **Añadir pista (+):** aviso DEMO.
9. **Vacío/estados:** si no hubiera pistas, las vistas muestran estado vacío/estructura sin datos; el fixture siempre proporciona 8 pistas en el prototipo.

### 2.4 Piano Roll (centro) y Piano Roll compacto (panel inferior)

1. **Selección:** herramienta Seleccionar (por defecto); clic en nota → borde blanco 2 px, tirador visible y resaltado en teclado (barra de acento en la fila del pitch) y en velocidades; clic en vacío deselecciona.
2. **Dibujar:** activar `+`; clic en la cuadrícula añade una nota local de 1/8 (480 ticks) en el pitch y semicorchea (240 ticks) más cercanos, con velocity 96; se selecciona automáticamente. Es estado local del prototipo (no guarda ni modifica el proyecto).
3. **Borrar:** activar papelera; clic sobre una nota la elimina localmente.
4. **Duplicar/eliminar por contexto:** clic derecho en una nota → «Duplicar nota» (añade copia +240 ticks) o «Eliminar nota» (peligro); ambos avisos/estado local DEMO.
5. **Zoom:** botones `–`/`+` y lectura `100 % / 125 % / 150 %`; el contenido usa `Flickable` horizontal cuando hay overflow (barra de scroll fina).
6. **Snap:** selector `Snap` sincronizado con el de la top bar (1/1…1/32) para la rejilla visual; el dibujo del prototipo usa la semicorchea del fixture.
7. **Velocidades:** carril inferior con barras por nota; clic en una barra selecciona la nota.
8. **Leyenda superior:** badge `MIDI`, `Melodía › Lead`, `2 compases`, número de notas (se actualiza al añadir/borrar).
9. **Panel inferior Piano Roll compacto:** representación Canvas de teclado, rejilla, notas y velocidades del clip; solo lectura.

### 2.5 Channel Rack e Instrumentos

1. **Seleccionar canal:** clic en una fila (cabecera/fondo) → resalta la fila (fondo `bg2` + tinte de pista); doble clic en un canal abre Device Rack para su pista (`channelActivated`).
2. **Activar/desactivar paso:** clic en cualquier celda de la rejilla de 32 pasos (1/16 en 2 compases) → alterna velocity 0 ↔ 96 localmente; los pasos activos usan color de pista con opacidad según velocity.
3. **M/S:** toggles por canal que actúan sobre la pista asociada (Kick/Snare/Hi-Hat comparten `Bateria`); sincronizados con el resto de vistas.
4. **Vol/Pan:** knobs locales por canal; doble clic restablece; rueda/arrastre/teclado.
5. **Reproducir/Pausar (DEMO):** recorre visualmente los pasos cada 110 ms con marco `focus` en la columna actual y cambia el icono/texto; no hay audio. `Limpiar` desactiva todos los pasos locales y detiene el recorrido (aviso DEMO). El knob `Swing` (0–60 %, por defecto 12 %) es local.
6. **Añadir canal:** aviso DEMO.
7. **Panel inferior Instrumentos:** mini Channel Rack 4×2 con tiras de 32 pasos; clic en una tarjeta selecciona el canal y sincroniza pista/canal seleccionados.

### 2.6 Mixer (centro) y Mixer compacto (panel inferior)

1. **Seleccionar tira:** clic en la cabecera/nombre → resalta la tira y sincroniza `selectedChannelId` (si es una pista, también pista seleccionada). Doble clic en cabecera → abre Device Rack de esa pista; en buses/Master muestra aviso (sin editor en el prototipo).
2. **Inserts:** 3 slots fijos alineados; los vacíos muestran «—». Doble clic en un insert con nombre → aviso «Abrir editor de … — DEMO».
3. **Envíos:** hasta 2 slots; muestra destino y nivel (`Reverb −12 dB`) o «Sin envíos».
4. **Pan:** knob local con lectura `C / Lxx / Rxx`.
5. **M/S:** toggles por tira (estado global de mute/solo compartido).
6. **Fader:** arrastre vertical/rueda/teclado/Home/End/doble clic reset; lectura de volumen en la base (`-4.8 dB`); rango −60..+6 dB; marca de 0 dB.
7. **Medidor:** PMeter vertical con zonas y peak-hold (niveles DEMO estáticos); escala dB visible en Master y en tiras anchas (≥ 106 px).
8. **Secciones:** botones `Inserts` y `Envíos` (activos por defecto) ocultan/muestran esas secciones y redistribuyen el alto del pozo de fader.
9. **Overflow horizontal:** con muchas tiras o ventana estrecha, `Flickable` horizontal con scrollbar fina.
10. **Mixer compacto (panel inferior):** columnas por canal con nombre, medidor horizontal, lectura, slider de volumen local, M/S y selección de canal.

### 2.7 Device Rack (centro; track o Master)

1. **Seleccionar pista:** `PSelect Pista` (oculto en modo Master) o doble clic desde Channel Rack/Mixer/Inspector; reconstruye la cadena de la pista (instrumento + efectos de sus inserts) y selecciona el primer dispositivo.
2. **Cadena:** fila centrada de tarjetas con línea de señal y etiquetas `ENTRADA DE PISTA` / `SALIDA · MASTER` cuando hay margen; cada tarjeta muestra icono, nombre, tipo, tipo de dispositivo/estado bypass, color funcional y punto de estado.
3. **Seleccionar dispositivo:** clic en tarjeta → carga su faceplate en el área inferior.
4. **Añadir dispositivo:** botón `+ Añadir dispositivo` o slot `Añadir` → menú contextual con EQ de canal, Compresor, Delay, Reverb, Limitador; se añade al final de la cadena (estado local DEMO) y se selecciona.
5. **Mover/bypass/eliminar:** botones en la cabecera del faceplate: `Activo/Bypass` (alterna y atenúa faceplate/tarjeta), `←`/`→` (reordena efectos; el instrumento queda fijado en la primera posición), papelera (elimina efectos, no el instrumento).
6. **Preset:** `PSelect Preset` (Inicial/Cálido/Amplio/Brillante) → cambio visual local con aviso DEMO (no altera parámetros reales).
7. **Faceplates:** cada tipo tiene controles interactivos locales (knobs arrastrables/rueda/teclado/doble clic) que actualizan curvas/lecturas en vivo: Synth (osciladores + mezcla + filtro + ADSR), Drums/Sampler (pads + voz), EQ/EQ maestro (curva + 4 bandas), Dinámica (compresor/multibanda/limitador), Delay/Reverb (ecos/cola + parámetros). Valores guardados en memoria del prototipo.
8. **Pantallas altas:** cuando el área de parámetros supera ~430 px (p. ej., 1920×1080 / 2560×1440) aparece el panel **Monitor de señal + Macros de interpretación** (espectro determinista que reacciona a Brillo/Espacio/Movimiento/Carácter y al dispositivo seleccionado; sin audio).
9. **Modo Master (workspace Mastering):** cabecera `MASTERING · Cadena de masterización (DEMO)`, cadena EQ maestro → Compresor multibanda → Limitador, faceplate EQ maestro y mismo comportamiento de bypass/mover/añadir.
10. **Panel inferior Dispositivos:** tiles compactos de la cadena de la pista seleccionada con doble clic DEMO; panel inferior Efectos: lista de inserts con descripción, toggle de bypass local y botón `Abrir Device Rack`.

### 2.8 Automatización (centro) y Automatización compacta

1. **Seleccionar línea:** clic en cabecera o en el área de una línea → resalta cabecera/fondo y actualiza el toolbar (`Master · Volumen`, etc.).
2. **Seleccionar punto:** clic cerca de un punto (radio ~12 px) → punto resaltado (relleno claro, radio mayor); clic lejos deselecciona.
3. **Añadir punto:** doble clic sobre una línea → inserta punto en el compás/valor calculados, reordena y muestra aviso «estado local DEMO».
4. **Eliminar punto:** botón papelera del toolbar (habilitado si hay punto seleccionado) o menú contextual → elimina y avisa.
5. **Menú contextual de línea (clic derecho):** «Añadir punto aquí», «Eliminar punto seleccionado» (deshabilitado si no hay selección), «Suavizar curva (DEMO)» (aviso sin efecto).
6. **Lectura de valores:** la cabecera de cada línea muestra el valor interpolado en la posición del playhead (`-1.2 dB`, `1608 Hz`), rango y número de puntos; el playhead se mueve desde la regla.
7. **Panel inferior Automatización:** curva Master compacta con rejilla, etiquetas de dB y compases y línea de playhead.

### 2.9 Editor de clips (panel inferior)

- Muestra identidad del clip seleccionado (nombre, badge MIDI/AUDIO, pista, origen fixture/audio DEMO), filas de propiedades (inicio, duración, notas/contenido, origen), botón `Abrir en Piano Roll` (MIDI; abre editor) o `Ajustar audio (DEMO)` (aviso), y caja de vista previa con `PNotePattern` o `PWaveform`.
- Sin clip seleccionado: `PEmptyState` «Ningún clip seleccionado».

### 2.10 AI Producer (centro + panel derecho)

El detalle completo está en `AI_PRODUCER_UX.md`. Flujos básicos del prototipo:

1. **Modos:** segmentado `Manual | Copilot | Autopilot` en el toolbar; cambia el modo local (por defecto Copilot) y muestra descripción + aviso «conceptual, sin ejecución real». En el panel resumen derecho el modo es independiente y también local.
2. **Proveedor:** `Proveedor: Ninguno (opcional)`; al elegir otra opción el popup se cierra sin cambiar el valor y muestra aviso «no configurado; integración opcional fuera de Fase 2A».
3. **Nuevo objetivo:** aviso DEMO. El objetivo es un `TextEdit` editable localmente.
4. **Aprobar/Rechazar:** botones de Aprobaciones → cambian el estado local (`approved`/`rejected`), actualizan textos/badges y muestran `Restablecer decisión`; aviso «no se aplican realmente».
5. **Cancelar lote / Deshacer último:** `Deshacer último` deshabilitado con tooltip de motivo; `Cancelar lote` marca el lote local como cancelado, deshabilita el botón y actualiza el estado del trabajo en curso (`Cancelado (DEMO)`).
6. **Cancelar trabajo:** botón `X` del job en curso → mismo estado local cancelado + aviso.
7. **Panel derecho AI Producer (resumen):** muestra modo, conexiones (proveedor/agentes/tutor), objetivo, plan, aprobaciones (Aprobar/Rechazar con aviso local), actividad reciente, trabajo en curso y botones `Abrir consola AI Producer` (lleva la consola completa al centro) y `Ver toda la actividad` (cambia el panel derecho a Actividad). `Cancelar lote (DEMO)` avisa.
8. **Actividad de agentes (panel derecho):** filtros `Todo | Tutor | Agentes | Trabajos` que filtran el log de ejemplo; cada fila muestra hora, título, badge, detalle y categoría; incluye eventos de sistema (proveedor no configurado, MCP/API sin sesión, fixture leído, workspace activado), tutor por reglas, plan del orquestador, job en curso y error de permisos de ejemplo.
9. **Trabajos (panel derecho):** lista de ejemplo con job en curso cancelable (62 %, botón Cancelar → estado «Cancelado» local), en cola (0 %), completado (100 %) y error de ejemplo con `PERMISSION_DENIED`, botón `Reintentar (DEMO)` y explicación; nota aclaratoria de que no hay jobs reales.
10. **Historial (panel derecho):** 5 entradas de ejemplo; `Deshacer (DEMO)` deshabilitado con motivo; `Limpiar historial (DEMO)` vacía la lista y muestra estado vacío + `Restaurar ejemplo`; avisos locales.
11. **Masterización (panel derecho):** selector de objetivo de sonoridad (`-14 LUFS (streaming)`, `-16 LUFS (podcast)`, `-23 LUFS (broadcast)`, `Personalizado`) con aviso; métricas de ejemplo; cadena master con subtextos; botón `Abrir cadena Master en Device Rack` (aplica workspace Mastering); `Analizar sonoridad (DEMO)` y `Renderizar master (DEMO)` con avisos; nota de que no se escriben archivos.

### 2.11 Inspector de pista / clip (panel derecho)

- **Pista:** identidad (nombre, badges MIDI/AUDIO/AUDIO DEMO, instrumento), Mezcla (sliders de Volumen y Pan locales + valores; toggles Mute/Solo sincronizados con el estado global), Instrumento y cadena (nombre + hasta 2 inserts + botón `Abrir Device Rack`), Enrutamiento (Salida Master; Entrada MIDI/Audio según tipo; Envíos reales del fixture o «Sin envíos»), Clip seleccionado (resumen + `Inspeccionar clip` que cambia el panel derecho a modo clip).
- **Clip:** identidad + badges; Tiempo y estructura (inicio, duración, origen); Contenido (notas/rango o waveform DEMO + preview); Acciones DEMO (`Abrir en Piano Roll` si MIDI, `Duplicar clip` con aviso); nota de que no se modifica el proyecto.
- **Slider de volumen/pan:** arrastre/rueda/teclado/doble clic reset; al soltar (`committed`) muestra aviso con el nuevo valor y «DEMO, sin cambios reales/sin audio».

---

## 3. Menús, diálogos, notificaciones y estados

### 3.1 Menú principal (top bar)

| Grupo | Elemento | Atajo | Comportamiento en prototipo |
|---|---|---|---|
| Proyecto | Nuevo proyecto | Ctrl+N (mostrado) | Aviso DEMO; no crea archivo |
| Proyecto | Abrir… | Ctrl+O | Aviso DEMO; no lee archivo |
| Proyecto | Guardar | Ctrl+S | Aviso DEMO; no modifica proyecto |
| Edición | Deshacer | Ctrl+Z | Reduce el indicador visual de historial local y avisa «sin cambios reales» |
| Edición | Rehacer | Ctrl+Shift+Z | Aumenta el indicador visual y avisa |
| Workspace | Guardar workspace actual | Ctrl+Alt+S | Guarda layout en `QSettings` y limpia el punto de cambios |
| Workspace | Restablecer workspace | Ctrl+Alt+R | Borra layout guardado, aplica defaults y avisa |
| Ayuda | Atajos del prototipo | `?` (mostrado) / F1 | Abre el diálogo de ayuda |

*Los atajos Ctrl+N/O/S/Z de transporte/edición de proyecto se muestran como referencia de producto; en el prototipo no están enlazados globalmente (solo F1, F2, Ctrl+Alt+S/R, Escape).*

### 3.2 Diálogo de ayuda (`Popup` modal)

- Centrado sobre overlay oscuro (`#A6000000`), fondo `bg2`, borde `lineStrong`, radio `panelRadius`, 560×404 px.
- Contenido: título, introducción (entorno aislado, DEMO, sin audio/Dispatcher/MCP), columna de atajos/gestos, columna de variantes/workspaces, nota de alcance y botón `Cerrar`.
- Apertura: F1, menú principal o botón Ayuda; cierre: Escape, clic fuera o `Cerrar`. Al abrirse, el foco pasa al contenido del popup para que Escape funcione.

### 3.3 Menús contextuales (`PContextMenu`)

- Clip (Arrangement), nota (Piano Roll), línea (Automatización), añadir dispositivo (Device Rack), opciones de dispositivo/etiquetas.
- Estilo: fondo `bg2`, borde `lineStrong`, radio `panelRadius`, ancho ~214 px; hover `hover`; acción peligrosa en `red`; atajo a la derecha; check a la derecha; separadores de 7 px.
- Se abren en la posición del cursor con ajuste para no salirse del área del panel; cierran con Esc o clic fuera; elemento deshabilitado no reacciona y aparece atenuado.

### 3.4 Toasts (`PToast`)

- Posición: centrado horizontal, 12 px sobre la status bar (`z` alto).
- Fondo `bg2`, borde `lineStrong`, icono `info` en `accent`, texto `text` 11 px, altura 30 px, fundido 110 ms, permanencia 2,4 s.
- Se usan para acciones DEMO, avisos de herramientas, selección de dispositivo, cambios de preset/volumen/pan, etc. No se usan para cada clic de mute/solo/selección/paso para evitar fatiga.

### 3.5 Estados vacíos, error, cola y deshabilitados

| Estado | Dónde se muestra | Comportamiento |
|---|---|---|
| Vacío (búsqueda) | Navegador sin resultados | `PEmptyState` con icono `search`, título y sugerencia de cambiar término/categoría |
| Vacío (historial) | Historial tras «Limpiar historial (DEMO)» | `PEmptyState` con `clock`, texto explicativo y botón «Restaurar ejemplo» |
| Vacío (clip) | Editor de clips sin selección | `PEmptyState` con `scissors` y explicación; en el prototipo siempre hay Lead seleccionado por defecto |
| Vacío (pista) | Inspector sin pista | `PEmptyState` con `sliders-horizontal` |
| Error de ejemplo | Trabajos → «Importar stems (ejemplo)» | Tarjeta con barra roja, badge `Error (ejemplo)`, texto con `PERMISSION_DENIED` y causa, código visible, botón `Reintentar (DEMO)` |
| En curso / cola / completado | Trabajos (demo) | Progreso determinista + textos 62 %/0 %/100 %, botón Cancelar en el activo |
| Deshabilitado con motivo | Deshacer último (AI), mover/eliminar dispositivo no aplicable, Deshacer en Historial, controles ya cancelados | Opacidad reducida; tooltip explica por qué |
| Sin conexión / no configurado | AI Producer, panel AI, Actividad | Badges «SIN EJECUCIÓN REAL», «SIN MCP REAL», «No conectado», «Ninguno (opcional)», «Reglas · no LLM» |

---

## 4. Teclado, foco y accesibilidad

### 4.1 Atajos globales

| Atajo | Acción |
|---|---|
| `F1` | Abrir/cerrar ayuda (Popup) |
| `Escape` | Cerrar ayuda/popups abiertos |
| `F2` | Mostrar/ocultar barra dev de prototipo |
| `Ctrl+Alt+S` | Guardar workspace actual |
| `Ctrl+Alt+R` | Restablecer workspace actual a defaults |
| `Tab` / `Shift+Tab` | Recorrer controles focusables (orden de declaración del QML) |

### 4.2 Controles

| Control | Teclado / gesto |
|---|---|
| Botones (`PButton`, `PIconButton`), toggles (`PToggle`) | Tab, Space/Enter (clic); tooltip al pasar; foco visible |
| `PSelect` | Clic/Espacio abre; opciones con ratón; ↑/↓ emiten selección anterior/siguiente; Esc/click fuera cierra |
| `PSegmented` | Tab por segmento; Space/Enter selecciona; ←/→ mueven selección |
| `PSlider`, `PFader`, `PKnob`, `PParamKnob` | Arrastre (vertical en fader/knob), rueda, ↑/→ +, ↓/← − (Shift ×10), Home mínimo, End máximo, doble clic reset (knob/fader) |
| Regla/playhead (Arrangement, Automatización) | Clic/arrastre para mover posición |
| Clips/notas/pasos/líneas | Clic selecciona/activa; doble clic añade/abre; clic derecho abre menú contextual |
| Navegador | Campo de búsqueda con foco, selección con ratón, estrella de favoritos clicable |

### 4.3 Accesibilidad implementada y pendiente

- **Implementado:** `Accessible.name`, `role`, `description`, `focusable/checkable/checked` en componentes base; foco visible de 2 px `focus`; tooltips con explicación; contraste medido (ver `DESIGN_SYSTEM.md §3`); estados con texto además de color; tamaños objetivo principales 22–28 px.
- **Limitaciones/riesgo:** controles compactos de 18–20 px (M/S, toggles de pasos, iconos de riel de 22–24 px) son pequeños para motores de accesibilidad táctiles o de baja destreza; auditoría completa con Narrador/AccScope/Inspect y orden de tabulación exhaustivo quedan para Fase 8. No hay navegación por flechas entre notas/clips (solo selección por clic en el prototipo). El prototipo no implementa zoom de texto de sistema.

---

## 5. Validación de UX y adaptación

| Aspecto | Cómo se validó en Fase 2A | Resultado / nota |
|---|---|---|
| Resoluciones | Capturas 3 variantes × 6 vistas en 1280×720, 1920×1080, 2560×1440 (`captures/`) | Layouts revisados; se corrigieron vacíos y desbordes (Device Rack, Channel Rack, Arrangement, navegador, AI Producer) |
| DPI 100/125/150/200 % | Capturas con `--scale 1/1.25/1.5/2` (`dpi/`) y revisión de tamaños físicos | Qt escala fuentes/iconos/controles; el layout lógico se mantiene; sin recortes en las vistas revisadas |
| Paneles | Ocultar/mostrar, arrastrar divisores, maximizar/restaurar inferior y derecho, cambiar modos de panel | Funciona en todas las vistas; el estado se guarda por workspace |
| Workspaces | Defaults de los 7 workspaces, persistencia y restablecimiento (test `tst_design_preview_ui::workspacesApplyLayouts`, `workspacePersistenceAndReset`) | Verificado automáticamente; layout guardado en JSON aislado en el test |
| Teclado/foco | Prueba de F1/Escape (ayuda), componentes con foco/teclado; revisión de tooltips | La ayuda abre/cierra con teclado; componentes con `Accessible` y foco visible |
| Legibilidad/contraste | Auditoría de tokens y ajustes (8 px→9 px, `text3` ≥4,5:1); revisión de capturas | Texto principal/secundario/terciario y foco cumplen umbrales; `lineStrong` ≥3,19:1 |
| Estados | Navegador sin resultados, historial vacío, jobs error/cola/completado/cancelado, aprobaciones aprobado/rechazado/pendiente, ayuda, menús contextuales, toasts | Diseñados y verificados por revisión y/o pruebas; no todos tienen captura dedicada en el manifiesto |
| Pruebas no realizadas | Lector de pantalla real, zoom de texto del SO, pruebas de usuario con terceros, rendimiento de frames | Documentado en `PHASE_2A_REPORT.md`; se abordan en Fase 8 |

---

## 6. Reglas de interacción para Fase 3+ (producto)

1. **Cero controles decorativos:** en producto, cada botón/atajo ejecuta un comando real del Dispatcher o está deshabilitado con motivo. El prototipo puede mostrar estados DEMO únicamente como referencia visual y siempre etiquetados.
2. **Confirmación explícita:** acciones destructivas (eliminar pista/clip/nota/efecto, cargar proyecto sobre uno con cambios, render sobrescribiendo) piden confirmación con texto del elemento, acción primaria en `red` y opción cancelar; atajos peligrosos no se ejecutan sin foco/confirmación.
3. **Errores con código y origen:** el error del dispatcher se muestra en toast/inline con `code`, mensaje legible y campo/acción afectada; nunca se oculta con un texto genérico.
4. **Persistencia:** preferencias de presentación en `QSettings`/`WorkspaceState`; nunca en el proyecto. Guardar/cargar proyecto usará `NativeDialogService` + `allowDir` (ver `MIGRATION_PLAN.md` Fase 3).
5. **Proyecto compartido/agentes:** cuando exista daemon local (Fase 2B), la actividad de agentes y trabajos serán eventos reales con sesión/agente/revisión; las aprobaciones serán decisiones ligadas a operaciones concretas con undo; el tutor por reglas y los proveedores LLM opcionales se distinguirán siempre en la UI.
6. **Atajos de producto:** se definirán en Fase 3 (transporte, vistas, edición); el mapa del prototipo sirve como base y se documentará en la ayuda del producto.
