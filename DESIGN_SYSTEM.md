# DESIGN_SYSTEM v3 — DAWAI Studio (Fase 2A · dirección Modular)

- **Fecha:** 2026-12-17
- **Estado:** guía viva de la **Fase 2A — Visual Design & UX** (prototipos). Sustituye como referencia visual al `DESIGN_SYSTEM v2` (Win32/GDI), que se conserva en el historial del repositorio y sigue describiendo la GUI Win32 heredada hasta su retirada (gate de Fase 8).
- **Alcance:** define los tokens, componentes, reglas de composición y estados usados por el entorno de prototipado `dawai-design-preview` (`src/design_preview/`, módulo QML `Dawai.DesignPreview`), con tres variantes dentro de la dirección **Propuesta A — Modular**: **A1 Modular Dark**, **A2 Modular Creative** y **A3 Modular Minimal**.
- **Importante:** estos tokens viven en `src/design_preview/qml/PTheme.qml` (prototipo aislado). **No son todavía el tema de producto**: la promoción al `Theme` de `src/ui/qml/theme/Theme.qml` (módulo `Dawai.Studio`) se hará en Fase 3 tras la aprobación explícita de la dirección visual. Las capturas y evidencias están en `docs/qt6-migration/phase2a/`.

---

## 1. Principios visuales

1. **El contenido musical es el protagonista.** Pistas, clips, notas, waveforms, curvas y medidores ocupan la mayor parte del área útil; los controles son compactos y se agrupan por función.
2. **Densidad profesional sin saturación.** Interfaz oscura de alta densidad, jerarquía por superficies y hairlines de 1 px; sin tarjetas web, sin sombras, sin gradientes decorativos, sin radios grandes, sin botones gigantes.
3. **Un solo acento funcional.** El acento naranja (o naranja-rojizo en A2 / ámbar en A3) marca estado activo, foco, selección, playhead y acciones primarias puntuales. El color de pista identifica pistas, clips e instrumentos; nunca es decoración aleatoria.
4. **Contraste y legibilidad medidos.** Texto principal ≥ 13:1, secundario ≥ 6:1, terciario ≥ 4.5:1 sobre el panel más claro (`bg2`); bordes interactivos `lineStrong` ≥ 3:1; foco ≥ 8.9:1. Los ratios están calculados en §3.
5. **Tres variantes, una arquitectura.** A1/A2/A3 comparten componentes, distribución y comportamientos; solo cambian tokens y unos pocos flags de estilo (radios, mayúsculas, tintes, opacidades de clip). No son tres aplicaciones.
6. **Honestidad de prototipo.** Todo dato no real aparece como **DEMO**; el fixture real de Fase 2 se etiqueta como tal; no se simula audio, MCP ni LLM. Los controles que solo existen como muestra visual lo indican en tooltip/microcopy o muestran estados vacíos/error explícitos.
7. **Idioma y tono.** Microcopy en español, breve, técnico y sin adornos; verbos en infinitivo/imperativo claro («Abrir en Piano Roll», «Guardar workspace», «Cancelar lote»); estados con motivo visible («No hay cambios aplicados en el prototipo»).
8. **Identidad provisional.** El nombre DAWAI se mantiene sin cambios; el logotipo es una marca tipográfica provisional (`D` en tile + wordmark `DAWAI`) centralizable en Fase 3.

---

## 2. Tokens de color (`PTheme.qml`)

Las tres variantes usan una paleta oscura neutra con matiz propia y 8 colores de pista fijos. Valores exactos:

| Token | A1 · Modular Dark | A2 · Modular Creative | A3 · Modular Minimal | Uso |
|---|---|---|---|---|
| `bg0` | `#131418` | `#15131A` | `#14161A` | Fondo de ventana / lienzos |
| `bg1` | `#191B20` | `#1C1924` | `#191C21` | Paneles, cabeceras, listas |
| `bg2` | `#202329` | `#25212F` | `#1F232A` | Controles, superficies elevadas |
| `inset` | `#0F1013` | `#100E15` | `#111317` | Pozos de fader, gráficos, campos, pestañas |
| `header` | `#17191E` | `#191621` | `#171A1F` | Barras superior/inferior y cabeceras |
| `hover` | `#232732` | `#2B2637` | `#242933` | Hover de filas/botones |
| `line` | `#2B2F38` | `#363045` | `#262B33` | Separadores de 1 px / bordes en reposo |
| `lineSoft` | `#22252D` | `#282334` | `#1E2229` | Hairlines internos y rejillas de fila |
| `lineStrong` | `#6C7588` | `#766D92` | `#667182` | Bordes de controles interactivos/foco de hover |
| `grid` | `#242832` | `#2B2639` | `#1F242C` | Rejilla musical |
| `gridStrong` | `#343A47` | `#413A55` | `#2C323D` | Compases / líneas fuertes de rejilla |
| `text` | `#E7EAF0` | `#F1EDF7` | `#E8ECF2` | Texto principal |
| `text2` | `#9AA2B3` | `#ADA4BD` | `#98A1B0` | Texto secundario / metadatos |
| `text3` | `#838A99` | `#8D869C` | `#848A97` | Texto terciario, ayudas, placeholders |
| `accent` | `#FF8A1F` | `#FF7A3D` | `#F28C3A` | Acento funcional (estado activo/selección/playhead) |
| `accentHover` | `#FFA84A` | `#FF9C6B` | `#FFB077` | Hover de acento |
| `accentSoft` | `#382516` | `#40261F` | `#2E241D` | Fondo de selección/activo suave |
| `accentOn` | `#14100B` | `#170D08` | `#15110D` | Texto/icono sobre relleno de acento |
| `focus` | `#FFB454` | `#FFB38A` | `#FFB680` | Anillo de foco de 2 px |
| `green` | `#58D08A` | `#5BD6A0` | `#6ACB9A` | Éxito, niveles sanos, lectura, permiso |
| `blue` | `#5AA7F5` | `#6EA8FF` | `#7DA9E8` | MIDI, información, agente/tutor |
| `yellow` | `#F0C24E` | `#F4C95D` | `#DDBF6A` | Aviso, aprobación pendiente, mute |
| `red` | `#FF6B6B` | `#FF6F7D` | `#F07878` | Peligro, error, clipping, eliminar |
| `pianoWhite` | `#B4BAC7` | `#AAB1BF` | `#9FA6B3` | Teclas blancas del Piano Roll |
| `pianoBlack` | `#1B1E25` | `#1D2029` | `#1D2026` | Teclas negras / filas negras |
| `pianoText` | `#14161B` | `#15171C` | `#121418` | Etiquetas C4/C5 sobre teclas blancas |
| `playhead` | `accent` | `accent` | `accent` | Línea de reproducción/posición |

### 2.1 Paletas de pista (8 colores fijos, nunca aleatorios)

| Slot | A1 | A2 | A3 |
|---|---|---|---|
| 0 · Batería / principal | `#FF8A1F` | `#FF8B3D` | `#E59A5B` |
| 1 · Textura / retorno | `#3EC4C4` | `#2ED3C6` | `#5FB8B8` |
| 2 · Armonía / Reverb | `#A370E0` | `#A57BFF` | `#9E86D9` |
| 3 · Voz guía | `#60CD78` | `#5FE08B` | `#6FBF8A` |
| 4 · Bajo | `#5694F5` | `#5B9BFF` | `#6E9EDB` |
| 5 · Melodía / Lead | `#EB78A5` | `#FF6FB5` | `#D984AC` |
| 6 · Percusión / Bus | `#EEC64E` | `#FFD04A` | `#D4B765` |
| 7 · Impactos FX | `#6EDCCD` | `#4FE3D0` | `#6CC4BA` |

Semántica: el color de pista se aplica a barra/chip de cabecera, borde y tinte de clip, cabecera de clip, notas MIDI, waveform, pasos del Channel Rack, líneas de automatización, knobs de canal y curvas de dispositivo. **No se usa para transmitir estado del sistema** (eso es acento/semánticos).

### 2.2 Flags de estilo por variante

| Token / flag | A1 | A2 | A3 |
|---|---|---|---|
| `sectionUppercase` | `true` | `false` | `false` |
| `panelBorderWidth` | `1` | `1` | `0` (solo hairlines) |
| `tintedTrackHeaders` | `false` | `true` (tinte de pista ~7 %) | `false` |
| `rowAccent` | `true` (barra lateral de 3 px) | `true` | `false` (chip de 3 px + marca de 2 px al seleccionar) |
| `clipFillAlpha` | `0.20` | `0.32` | `0.13` |
| `clipBorderAlpha` | `0.78` | `0.95` | `0.55` |
| `clipHeaderAlpha` | `0.34` | `0.58` | `0.20` |
| `waveFillAlpha` | `0.55` | `0.72` | `0.45` |
| `panelRadius` / `controlRadius` / `clipRadius` | `4 / 3 / 3` | `5 / 4 / 4` | `4 / 4 / 3` |
| `controlH` / `topBarH` | `24 / 40` | `25 / 42` | `26 / 44` |
| `fontBody` | `12` | `12` | `13` |
| `headerLetterSpacing` | `0.7` | `0.2` | `0.1` |

---

## 3. Contraste medido (WCAG 2.1)

Ratios calculados con luminancia relativa WCAG 2.1 sobre las superficies de cada variante (tras la revisión de Fase 2A, `text3` se aclaró para alcanzar ≥ 4.5:1 también sobre `bg2`):

| Variante | Token | Sobre `bg0` | Sobre `bg1` | Sobre `bg2` | Criterio |
|---|---|---|---|---|---|
| A1 | `text` | 15.27 | 14.30 | 13.06 | AAA |
| A1 | `text2` | 7.18 | 6.72 | 6.14 | AA/AAA |
| A1 | `text3` | 5.31 | 4.97 | 4.54 | AA texto normal |
| A1 | `accent` | 7.81 | 7.31 | 6.68 | AA/AAA |
| A1 | `focus` | 10.44 | 9.77 | 8.93 | AAA |
| A1 | `lineStrong` | 3.98 | 3.72 | 3.40 | ≥ 3:1 componentes UI |
| A1 | `green` / `blue` / `yellow` / `red` | — | — | 8.10 / 6.21 / 9.40 / 5.67 | AA/AAA |
| A2 | `text` | 15.96 | 14.99 | 13.61 | AAA |
| A2 | `text2` | 7.74 | 7.27 | 6.60 | AA/AAA |
| A2 | `text3` | 5.28 | 4.96 | 4.50 | AA texto normal |
| A2 | `accent` | 7.11 | 6.68 | 6.06 | AA/AAA |
| A2 | `focus` | 10.59 | 9.94 | 9.02 | AAA |
| A2 | `lineStrong` | 3.84 | 3.60 | 3.27 | ≥ 3:1 componentes UI |
| A2 | `green` / `blue` / `yellow` / `red` | — | — | 8.65 / 6.51 / 9.99 / 5.85 | AA/AAA |
| A3 | `text` | 15.28 | 14.41 | 13.30 | AAA |
| A3 | `text2` | 6.95 | 6.56 | 6.05 | AA/AAA |
| A3 | `text3` | 5.23 | 4.93 | 4.55 | AA texto normal |
| A3 | `accent` | 7.41 | 6.99 | 6.45 | AA/AAA |
| A3 | `focus` | 10.57 | 9.97 | 9.20 | AAA |
| A3 | `lineStrong` | 3.67 | 3.46 | 3.19 | ≥ 3:1 componentes UI |
| A3 | `green` / `blue` / `yellow` / `red` | — | — | 7.97 / 6.54 / 8.81 / 5.75 | AA/AAA |

- Texto principal y secundario superan ampliamente AA en todas las superficies; `text3` se usa solo como texto auxiliar no crítico y cumple AA normal sobre `bg2` tras el ajuste.
- `accentOn` sobre `accent`: A1 8.03:1, A2 7.38:1, A3 7.68:1.
- Colores de pista sobre `bg2`: mínimo 4.46:1 (A1), 5.14:1 (A2), 5.15:1 (A3); se usan además como elementos gráficos (≥ 3:1).
- Los grises de rejilla `grid`/`gridSoft` son deliberadamente de bajo contraste porque son decoración estructural no textual; los bordes de control usan `lineStrong`+relleno.
- **Nota de accesibilidad:** los medidores, curvas y estados no dependen solo del color: van acompañados de valor numérico, etiqueta, icono o texto de estado.

---

## 4. Tipografía

- **Familia:** Inter (variable, embebida en `src/ui/assets/fonts/InterVariable.ttf`, licencia OFL 1.1) mediante `daw::ui::registerStudioFonts()`; fallback del sistema si faltara. Los iconos usan Lucide SVG (ISC/MIT) renderizados por el item Scene Graph `SvgIcon` (90 iconos disponibles en el módulo compartido `Dawai.Studio`).
- **Roles y tamaños usados en el prototipo** (en px lógicos; escalan con DPI de Qt):

| Rol | Tamaño | Peso | Notas |
|---|---|---|---|
| Display / marca (`D`, títulos de diálogo) | 14–20 | Bold/DemiBold | Solo identidad y ayuda |
| Título de dispositivo / inspector | 13 | DemiBold | Jerarquía principal |
| Cuerpo / nombres de pista/canal | 12 (A3: 13) | DemiBold/Medium | Contraste alto |
| Controles / etiquetas de acción | 10–11 | Medium/DemiBold | Botones, pestañas, badges |
| Metadatos / descripciones | 9–10 | Normal/Medium | `text2`/`text3` |
| Etiquetas densas / micro | 9 | Medium/DemiBold | **Suelo de 9 px** en el prototipo tras la auditoría (se eliminaron los 8 px) |
| Valores numéricos | 9–13 | Medium/DemiBold | Inter con `font.features: {"tnum": 1}`; sin fuente mono adicional |

- **Reglas:** no usar mono para párrafos; números de tiempo/BPM/dB/Hz con cifras tabulares; mayúsculas con `letterSpacing` 0.4–0.7 solo en cabeceras de sección de A1/A2 (A3 evita mayúsculas); textos largos con `elide: Text.ElideRight` o `wrapMode: Text.WordWrap` según contexto; nunca recortar sin elipsis cuando falta espacio.

---

## 5. Espaciado, radios, bordes y elevación

- **Rejilla base:** 4 px. Paddings compactos 4/6/8/10/12; márgenes de panel 8–12; gaps entre secciones 4–8.
- **Radios:** controles 3–4 px; clips 3–4 px (A2 4); paneles 4–5 px. Máximo 5 px en el prototipo (sin «bubblegum»).
- **Bordes:** 1 px `line`/`lineSoft` en reposo; `lineStrong` en hover de controles; 2 px para selección de clip (blanco `text` en clips sobre color de pista) y anillo de foco (`focus`). A3 reduce bordes de panel (`panelBorderWidth = 0`) y separa solo con hairlines.
- **Elevación:** sin sombras ni desenfoque. Jerarquía = `bg0` (fondo) → `bg1` (paneles) → `bg2` (controles/selección) → `header` (barras) → `inset` (pozos y gráficos).
- **Divisores redimensionables:** líneas de 1 px centradas en un área de agarre de 4 px; hover `lineStrong`, arrastre `accent`.
- **Densidad:** barras 26 px (dev) / 38 px (toolbar AI escalada) / 40–44 px (top bar) / 22 px (status) / 28 px (pestañas de editor) / 26–28 px (cabeceras de panel). Objetivos de control: 24–28 px habituales, 18–23 px en toggles M/S compactos; los controles críticos de transporte usan 28 px.

---

## 6. Movimiento y feedback

- **Prototipo:** transiciones discretas: fundido de toast 110 ms, aparición/cierre inmediata de menús y popups; sin animaciones decorativas, sin rebotes, sin blur animado.
- **Feedback:** cambio de estado inmediato (hover/pressed/seleccionado), tooltip tras ~450 ms, aviso toast en la parte inferior (fondo `bg2`, borde `lineStrong`, icono info, duración 2400 ms) para acciones DEMO y avisos; los cambios de estado frecuentes (mute/solo, selección, pasos) no lanzan toast para no interrumpir.
- **Reglas heredadas para producto:** medidores con caída 12 dB/s y peak-hold 800 ms cuando existan medidores reales; sin animaciones en el hilo de audio; respetar «reducir movimiento» en Fase 8. En el prototipo los medidores muestran niveles estáticos DEMO con peak-hold dibujado.

---

## 7. Iconografía

- **Set:** Lucide (línea, trazo uniforme), empaquetado en `src/ui/assets/icons/lucide/` con `LICENSE`. El prototipo añadió 42 iconos al set de Fase 2 (total 90: `menu`, `grip-vertical`, `power`, `lock`, `shield`, `clock`, `eye`, `zap`, `activity`, `panel-bottom`, `star`, `cpu`, `wifi`, `wifi-off`, `plug`, `unplug`, `list`, `chevron-up`, `arrow-up`, `arrow-down`, `external-link`, `link`, `refresh-cw`, `circle-x`, `circle-play`, `circle-pause`, `square-check`, `shield-check`, `key-round`, `send`, `terminal`, `workflow`, `brain`, `wand-sparkles`, `badge-check`, `clipboard-list`, `timer`, `gauge`, `maximize`, `minimize`, `panel-right-close`, `panel-left-close`, más los 48 de Fase 2).
- **Tamaños:** 11–15 px en controles y cabeceras (contorno óptico 1,5–2 px); 12–13 px en botones de icono de 22–28 px.
- **Semántica:** `play/pause/square/circle` transporte; `piano` Piano Roll; `layout-grid` Channel Rack/pads; `sliders-horizontal` Mixer/EQ/Inspector; `cpu` Device Rack; `audio-lines` automatización/audio; `brain` AI Producer; `activity` actividad/dinámica; `clipboard-list` trabajos; `clock` historial; `gauge` mastering; `shield-check` sin errores; `circle-x` error; `plug/unplug` conexión; `graduation-cap` tutor por reglas; `sparkles` IA/propuestas; `timer` delay/jobs; `rotate-ccw/undo-2/redo-2` deshacer/rehacer/restablecer; `panel-*-close` ocultar paneles.
- **Reglas:** sin emojis, sin iconos de sistema mezclados, sin iconos sin función o tooltip; siempre color semántico o `text2`/`text3` (nunca más de un acento por zona).

---

## 8. Inventario de componentes

### 8.1 Base reutilizable (`src/design_preview/qml/P*.qml`, módulo `Dawai.DesignPreview`)

| Componente | Rol | Estados / teclado / notas |
|---|---|---|
| `PTheme` (singleton) | Tokens A1/A2/A3 + helpers `alpha`, `trackColor` | Reactivo a `variant`; `pianoWhite/Black/Text`; flags de estilo |
| `PButton` | Botón de texto con icono opcional (`default`, `ghost`, `accent`, `danger`, `quiet`) | Hover, pressed, selected, disabled, foco 2 px; tamaño normal/compact; tooltip; `Accessible.name` |
| `PIconButton` | Botón de icono Lucide (`ghost`, `surface`, `accent`, `danger`, `outline`) | 18–28 px; seleccionado/foco/disabled; tooltip/accessible |
| `PToggle` | Conmutable compacto (M/S, bypass, favoritos) | Controlado (`checked` externo); tonos accent/green/red/yellow/blue; tooltip; foco |
| `PSelect` | Desplegable compacto controlado con prefijo y opciones | Popup con check, teclado ↑/↓, cierre Esc/click fuera, `openUpward` para paneles inferiores; tooltip |
| `PSegmented` | Grupo de pestañas/segmentos con texto y/o icono | Controlado; `fullWidth`; flechas ←/→ entre segmentos; foco |
| `PSearchField` | Campo de búsqueda con lupa y limpiar | Texto, placeholder, foco 2 px, botón limpiar; `cleared()` |
| `PSlider` | Slider horizontal compacto | Riel empotrado, cap, teclado, rueda (±Shift ×10), doble clic reset, foco |
| `PFader` | Fader profesional vertical | Rango configurable (-60..+6 dB), marca 0 dB, relleno de nivel, arrastre/rueda/teclado/Home/End/doble clic reset, foco |
| `PKnob` | Knob rotativo con arco y aguja (Canvas) | Arrastre vertical, rueda, teclado, doble clic reset, foco; valores normalizados o con unidad |
| `PParamKnob` | Knob con etiqueta + lectura formateada | Usado en faceplates y macros; `onMoved/onCommitted` |
| `PMeter` | Medidor segmentado dBFS (vertical/horizontal) | Zonas verde/amarillo/rojo, peak-hold, tapa de clipping, escala dB opcional; estado estático DEMO en prototipo |
| `PProgress` | Barra de progreso fina determinista | Valor 0..1; estados en curso/completado/cancelado vía color; accesible |
| `PBadge` | Etiqueta compacta de estado/contexto (`DEMO`, `MIDI`, `Aprobación`, `Error`) | Tonos neutral/outline/accent/green/blue/yellow/red; compacta 9/10 px |
| `PContextMenu` | Menú contextual reutilizable | Items con icono, atajo, separador, peligro, deshabilitado, check; `openAt` con clamp; cierre Esc/click fuera |
| `PToast` | Aviso transitorio | Fundido 110 ms, 2400 ms, icono info, `Accessible.AlertMessage` |
| `PEmptyState` | Estado vacío | Icono en círculo, título, descripción; usado en navegador sin resultados, historial vacío, inspector sin selección |
| `PNotePattern` | Vista previa de notas MIDI (Canvas) | Dinámica en rango de pitch; repite patrón si el clip es mayor que la fuente; colores de pista |
| `PWaveform` | Forma de onda determinista DEMO (Canvas) | Derivada de `seed`; no lee audio real; declarada como audio DEMO |
| `PTheme`-based shell | `PTopBar` | Menú principal, proyecto+DEMO, undo/redo, transporte, BPM, posición, snap/cuantización, master, toggles de paneles, workspace; 1280 px mínimo validado |

### 8.2 Vistas y paneles del prototipo

| Archivo | Función | Notas clave |
|---|---|---|
| `Main.qml` | Shell modular, workspaces, splitters, ayuda, atajos, toast, barra dev | Layout con anchors + splitters propios (sin QtQuick.Layouts); CLI `cliConfig`; persistencia QSettings; `uiScale` solo en AI Producer |
| `PTopBar.qml` | Barra superior de transporte/estado | Proyecto, estado DEMO, undo/redo, play/pausa/stop/rec, BPM/POS, Snap/Cuant., master meter, toggles de paneles, selector workspace, menú principal |
| `PBrowserPanel.qml` | Navegador izquierdo | 9 categorías (Samples, Loops, Instrumentos, Plugins VST3/CLAP —no escaneados—, Presets, Efectos, Recursos MIDI, Favoritos), búsqueda, filtros Todo/Favoritos/Recientes, lista, favoritos, preescucha DEMO con waveform; métricas responsivas |
| `ArrangementView.qml` | Editor Arrangement | Regla, marcadores/regiones, 8 pistas (6 fixture + 2 audio DEMO), cabeceras con M/S, clips MIDI con mini-notas y audio con waveform, selección, playhead arrastrable en regla, menú contextual de clip, herramientas select/dividir/duplicar/eliminar |
| `PianoRollView.qml` | Editor Piano Roll | Teclado con etiquetas C, 2 compases (Lead del fixture), notas seleccionables, herramientas seleccionar/dibujar/borrar, dibujar/borrar local, duplicar por menú, Snap, zoom 100/125/150 %, carril de velocidad, menú contextual de nota |
| `PianoRollPanel.qml` | Panel inferior Piano Roll compacto | Canvas único: teclado + rejilla + notas + velocidades; sin edición |
| `ChannelRackView.qml` | Channel Rack / step sequencer | 8 canales derivados de notas del fixture, 32 pasos agrupados por semicorcheas, toggles M/S, knobs Vol/Pan, Swing, limpiar, recorrido visual de pasos (sin audio), doble clic abre Device Rack |
| `InstrumentsPanel.qml` | Panel inferior Instrumentos | Mini Channel Rack 4×2 con tira de 32 pasos; selección sincronizada |
| `MixerView.qml` | Mixer profesional | 11 tiras (8 pistas + 2 buses + Master), inserts (3 slots), envíos (2 slots), pan, M/S, fader + medidor dBFS con escala opcional y lectura de volumen; toggles Inserts/Envíos; selección/doble clic; anchos fluidos |
| `MixerMiniPanel.qml` | Panel inferior Mixer compacto | Puente de medidores con nombre, medidor, lectura, slider de volumen, M/S |
| `DeviceRackView.qml` | Device Rack | Cadena por pista (o Master en Mastering), tarjetas seleccionables con línea de señal, añadir/mover/bypass/eliminar, preset DEMO, faceplates por tipo, monitor de señal + macros (pantallas altas) |
| `DeviceFaceSynth.qml` | Faceplate sintetizador | Osciladores (Forma/Nivel/Detune/Sub) + mezcla de osciladores, filtro pasa-bajos con curva, envolvente ADSR con gráfica; knobs interactivos locales |
| `DeviceFaceDrums.qml` | Faceplate Drum Machine/Sampler | Pads 2×4, parámetros de voz (Tune, Decay, Tono, Nivel, Pan, Envío, Saturación) |
| `DeviceFaceEQ.qml` | Faceplate EQ / EQ maestro | Curva de respuesta de 4 bandas + knobs Graves/Medios/Agudos/Corte HP |
| `DeviceFaceDynamics.qml` | Faceplate Compresor/Multibanda/Limitador | Curva de transferencia o de limitador con techo; parámetros Umbral/Ratio/Ataque/Liberación o Techo/Lookahead/Liberación/Ganancia |
| `DeviceFaceTime.qml` | Faceplate Delay/Reverb | Visualización de ecos o cola difusa; parámetros Tiempo/Feedback/Mezcla/Filtro o Tamaño/Decaído/Mezcla/Pre-delay |
| `DeviceChainPanel.qml` | Panel inferior cadena de dispositivos | Tiles con conector, estado seleccionado, doble clic demo; altura de tile contenida y centrada |
| `AutomationView.qml` | Editor de automatización | 3 líneas (Master Volumen con puntos del controller, Melodía Volumen, Bajo Corte), curvas y puntos seleccionables, añadir con doble clic, borrar, menú contextual, playhead/valores por línea |
| `AutomationMiniPanel.qml` | Panel inferior Automatización | Curva Master compacta con rejilla, etiquetas dB/compases y playhead |
| `ClipEditorPanel.qml` | Panel inferior Editor de clips | Propiedades del clip seleccionado + vista previa MIDI/waveform; botón Abrir en Piano Roll; estado vacío sin selección |
| `EffectsPanel.qml` | Panel inferior Efectos | Lista de inserts de la pista seleccionada con bypass local y descripciones; botón Abrir Device Rack |
| `RightPanel.qml` | Panel derecho con riel de pestañas | Cabecera con título, maximizar/restaurar y ocultar; riel Inspector/AI/Actividad/Trabajos/Historial/Masterización |
| `InspectorPanel.qml` | Inspector de pista / clip | Identidad, mezcla (Volumen/Pan/M-S), instrumento y cadena, enrutamiento, clip seleccionado; en modo clip: tiempo, contenido con preview, acciones DEMO |
| `AiProducerView.qml` | Consola AI Producer (centro) | Tres columnas con objetivo, plan, operaciones, cambios, agentes, recursos, permisos, aprobaciones, evaluación, actividad, trabajos, historial, errores; modos Manual/Copilot/Autopilot; escalado responsivo 1.0–1.8 |
| `AiSummaryPanel.qml` | Resumen AI Producer en panel derecho | Modo, conexiones, objetivo, plan, aprobaciones, actividad reciente, trabajo en curso, acciones |
| `ActivityPanel.qml` | Actividad de agentes | Filtros Todo/Tutor/Agentes/Trabajos; log de ejemplo con badges y categorías; sin agentes reales |
| `JobsPanel.qml` | Trabajos | Estados en curso/cancelable, en cola, completado y error de ejemplo con código; sin jobs reales |
| `HistoryPanel.qml` | Historial | Entradas de ejemplo, estado vacío al limpiar y restaurar; sin historial real del Dispatcher |
| `MasteringPanel.qml` | Masterización | Objetivo de sonoridad por contexto de entrega (sin sesgo de género), métricas LUFS/True Peak/LRA de ejemplo, cadena master y acciones DEMO |
| `Main.qml` (ayuda) | Popup de ayuda | Guía de atajos/workspaces; apertura F1, cierre Esc/click fuera/botón Cerrar |

> `PSplitView` y `PTextField` se retiraron del prototipo al no usarse (los divisores son propios y los campos de texto usan `PSearchField`/`TextEdit`).

---

## 9. Estados interactivos y accesibilidad

| Estado | Tratamiento visual | Notas |
|---|---|---|
| Normal | Superficie `bg1`/`bg2`, borde `line`, texto `text`/`text2` | Sin doble borde |
| Hover | Fondo `hover`, borde `lineStrong`, tooltip a ~450 ms | Inmediato (sin animación) |
| Pressed | Fondo hacia `bg1`/oscurecido del acento | `PIconButton`, `PButton`, `PSelect` |
| Selected/active | Fondo `accentSoft`, borde/texto `accent` (o color de pista en contextos musicales) | No confundir selección de clip (borde blanco 2 px) con foco |
| Focus | Anillo interior/exterior de 2 px `focus` | Visible en botones, toggles, selects, sliders, knobs, faders; navegación Tab/Shift+Tab |
| Disabled | Opacidad reducida (0.45–0.55), sin hover; tooltip con motivo cuando aporta | Ej.: Deshacer en AI, Eliminar dispositivo en instrumento |
| Error | `red`: borde/barra, badge, texto; en Jobs se muestra código `PERMISSION_DENIED` de ejemplo | Contraste ≥ 5.67:1 |
| Warning/Pending | `yellow`: avisos, aprobaciones pendientes, mute | |
| Success/Hecho | `green`: completado, lectura, permitido | |
| Loading/En cola | Barra de progreso determinista + texto de estado | Sin spinner animado en prototipo |

- **Teclado:** `Tab`/`Shift+Tab` recorren controles focusables; `Space`/`Enter` activan botones/toggles; `←/→/↑/↓`, `Home`, `End`, rueda y `Shift` (×10) en sliders/knobs/faders/segmented/select; `Escape` cierra popups/ayuda; doble clic en knob/fader/slider restablece valor por defecto.
- **Atajos globales del prototipo:** `F1` ayuda, `F2` mostrar/ocultar barra de desarrollo, `Ctrl+Alt+S` guardar workspace, `Ctrl+Alt+R` restablecer workspace, `Escape` cerrar ayuda. No se asignan atajos de transporte en Fase 2A (se definirán en Fase 3).
- **Accesibilidad:** todos los controles principales declaran `Accessible.name`, `role`, `description`/estado y foco; los badges/estados combinan color + texto; los objetivos compactos (M/S 18×18/20×20) están documentados como riesgo para auditoría completa con Narrador/AccScope en Fase 8. `QTest` no ejecuta lector de pantalla.
- **Tooltips:** en botones de icono, toggles, selects, workspace, panel inferior, controles de dispositivo y elementos de transporte.

---

## 10. Reglas de composición y microcopy

1. **Shell:** barra dev (solo prototipo) → top bar de transporte/estado → área de contenido con navegador izquierdo, centro (pestañas + editor + panel inferior) y panel derecho → barra de estado. Los divisores son arrastrables; los paneles se ocultan desde la top bar o sus cabeceras; inferior y derecho se maximizan/restauran.
2. **Paneles = superficies + hairlines, no tarjetas.** Se usan paneles `bg1` con secciones separadas por líneas de 1 px; las «tarjetas» solo aparecen en elementos concretos (tarjeta de dispositivo, cambio propuesto, job, botón/pad) y con radio ≤ 5 px.
3. **El color no decora.** Fondo oscuro neutro; color de pista para identidad musical; acento solo para actividad/selección/playhead/acciones primarias puntuales; semánticos solo para estado. No hay gradientes decorativos ni sombras.
4. **Clips:** MIDI = tinte de pista + cabecera + mini-notas (brillo ∝ velocity); audio = tinte + waveform determinista DEMO; seleccionado = borde blanco 2 px; el playhead es una línea de 1,5 px `playhead` con tirador de 9×7 px.
5. **Piano Roll:** teclas blancas/negras con etiquetas C; filas de tecla negra ligeramente más oscuras; notas con color de pista, opacidad según velocity, borde claro y tirador al seleccionar; rejilla de semicorchea/tiempo/compás; carril de velocidad alineado.
6. **Channel Rack:** pasos agrupados de 4 en 4 con separación entre grupos; activos con color de pista y brillo por velocity; cabecera de columnas alineada; selección por fila.
7. **Mixer:** orden fijo cabecera → inserts (3 slots) → envíos (2) → pan → M/S → fader+medidor → lectura; secciones alineadas entre tiras; Master con escala dB visible; escala visible en tiras anchas.
8. **Device Rack:** cadena horizontal con línea de señal; faceplate = columnas con gráficas + knobs; en pantallas altas se añade monitor de señal + macros (sin audio); nada de controles sin etiqueta o tooltip.
9. **AI Producer:** nunca un chat; consola de control tri-columna con jerarquía de secciones; estados y conexiones siempre visibles; «SIN EJECUCIÓN REAL», «SIN MCP REAL», «Reglas · no LLM», «No conectado» como etiquetas honestas.
10. **DEMO:** el proyecto y badge superior llevan `DEMO`; los datos de audio suplementarios se etiquetan `(DEMO)`; el navegador indica «sin índice real»; AI Producer/Jobs/Historial/Actividad llevan `DEMO`; el fixture real se identifica como «fixture real» y no se modifica.
11. **Microcopy:** frases cortas, sin jerga innecesaria; errores con código y causa cuando aplica; acciones destructivas etiquetadas como tales y en el futuro con confirmación; en el prototipo las acciones sin efecto real usan «— DEMO» / «sin efecto real» / «no se aplica realmente».

---

## 11. Validación visual y adaptación

- **Resoluciones:** capturas reales de las 3 variantes × 6 vistas principales (Arrangement, Piano Roll, Channel Rack, Mixer, Device Rack, AI Producer) en **1280×720, 1920×1080 y 2560×1440** (`docs/qt6-migration/phase2a/captures/<variante>/<vista>/<resolución>.png`, 54 capturas) más estados y DPI.
- **DPI:** capturas a escala **100 / 125 / 150 / 200 %** (`docs/qt6-migration/phase2a/dpi/`); el layout lógico se mantiene y Qt escala fuentes/iconos/controles; se revisaron tamaños físicos resultantes (1280×720, 1600×900, 1920×1080, 2560×1440) sin recortes.
- **Adaptación responsiva:** el Arrangement y Channel Rack reparten la altura disponible entre pistas/filas; el Mixer estira tiras y escala visible; el Piano Roll crece con la rejilla; Device Rack ocupa el alto con faceplate + monitor/macros en pantallas altas; AI Producer escala su consola entre 1.0 y 1.8 y mantiene scroll si falta espacio; el navegador adapta altura de categorías/filas/preview.
- **Revisión crítica aplicada durante Fase 2A:** eliminación de texto de 8 px (suelo 9 px), ajuste de contraste de `text3`, corrección de desbordes en paneles derechos estrechos (Jobs, Mastering, Historial, Actividad), centrado de knobs y gráficos en faceplates, waveform de osciladores en Synth, monitor/macros en Device Rack, escalado de AI Producer y corrección de nombres/etiquetas de audio DEMO.
- **Limitaciones:** auditoría completa con lector de pantalla y zoom de texto del sistema pendiente de Fase 8; pruebas golden con umbral automático no implementadas (revisión visual + manifiesto con SHA-256); rendimiento de frames no medido en prototipo.

---

## 12. Relación con fases y migración

- **Fase 2 (completada):** `Theme.qml` de `Dawai.Studio` y 16 componentes `D*` siguen siendo la base real del shell de validación; no se modificaron. El prototipo `Dawai.DesignPreview` reutiliza los recursos compartidos (Inter, Lucide vía `SvgIcon`, `registerStudioFonts`) y añade componentes `P*` aislados.
- **Fase 2A (esta entrega):** define dirección visual modular (A1/A2/A3), prototipos navegables, workspaces, UX de AI Producer, sistema de diseño v3 y capturas. **No implementa vistas definitivas.**
- **Fase 3+ (tras aprobación del usuario):** los tokens de la variante aprobada se promocionarán al `Theme` de producto; los componentes `P*` evoluciónarán a componentes de producto reutilizables con datos/acciones reales del Dispatcher; el layout de workspaces se trasladará a `WorkspaceState` de producto manteniendo claves/estructura; se añadirán docking avanzado/multiventana solo si se necesita y con evaluación de dependencias.
- **Compatibilidad:** `dawlib`, GUI Win32 (`daw-gui`), CLI, MCP, API y SDK no se modificaron; `dawai-design-preview` es un target de desarrollo no desplegado.

---

## 13. Referencias internas

- `docs/qt6-migration/VISUAL_DESIGN_PROPOSALS.md` — propuestas A1/A2/A3, identidad, alternativas descartadas y recomendación.
- `docs/qt6-migration/UX_WORKFLOWS.md` — flujos, estados, menús, atajos y microcopy.
- `docs/qt6-migration/WORKSPACE_ARCHITECTURE.md` — workspaces, layout, persistencia, docking.
- `docs/qt6-migration/AI_PRODUCER_UX.md` — centro de control IA y UX futura Fase 2B.
- `docs/qt6-migration/LEARNING_GUIDE_PHASE_2A.md` — guía didáctica de QML/C++/Scene Graph.
- `docs/qt6-migration/PHASE_2A_REPORT.md` — informe de ejecución, validación y límites.
- Capturas: `docs/qt6-migration/phase2a/` (manifest en `captures/manifest.json`).
