# Fase 2A — Propuestas visuales (dirección Modular: A1 / A2 / A3)

- **Fecha:** 2026-12-17
- **Dirección aprobada por el usuario para explorar:** **Propuesta A — Modular** (inspirada en la claridad estructural de Bitwig Studio, el step sequencer/pads de FL Studio, la lectura de timeline/mixer de Ableton Live y la organización de inspector de Logic Pro, **sin copiar ninguna interfaz**).
- **Entregable:** tres variantes visuales dentro de la misma arquitectura modular: **A1 Modular Dark**, **A2 Modular Creative** y **A3 Modular Minimal**, implementadas como prototipos reales en Qt 6 + QML (`dawai-design-preview`), no como tres aplicaciones.
- **Importante:** los prototipos usan datos **DEMO** etiquetados y lectura del fixture real `tests/fixtures/phase2_demo.daw.json`; no tocan el Dispatcher, no modifican proyectos del usuario, no reproducen audio ni conectan MCP/LLM. No son vistas definitivas: la elección final (una variante o fusión de elementos) corresponde al usuario antes de la Fase 3.

---

## 1. Resumen ejecutivo

Las tres variantes comparten el mismo shell (barra superior de transporte/estado, navegador izquierdo, pestañas de editores, área central, panel inferior contextual, panel derecho con pestañas, barra de estado y barra dev de prototipo), los mismos componentes `P*` y los mismos workspaces. Cambian únicamente **tokens de color, tipografía base, radios, tratamiento de bordes/tintes y algunos flags de estilo** definidos en `src/design_preview/qml/PTheme.qml`:

| Variante | Personalidad | Superficie / acento | Ideal para | Riesgo principal |
|---|---|---|---|---|
| **A1 · Modular Dark** | Consola oscura neutra, precisa y de alta densidad | Gris azulado neutro `#131418` + naranja `#FF8A1F` | Uso profesional prolongado, máxima legibilidad y jerarquía clara | Puede resultar más «clásica» si se busca una identidad muy cromática |
| **A2 · Modular Creative** | Estudio cálido con matiz ciruela y color funcional más presente | Ciruela oscuro `#15131A` + naranja-rojizo `#FF7A3D` | Usuarios que quieren más color e identidad de pista visible | Mayor carga cromática y tintes de pista en cabeceras/clips |
| **A3 · Modular Minimal** | Mesa de edición fría, silenciosa y de bajo ruido visual | Gris azulado frío `#14161A` + ámbar `#F28C3A` | Foco extremo en el contenido musical, sesiones largas sin fatiga | Menos contraste entre superficies; acentos de estado más sutiles |

**Recomendación razonada:** **A1 · Modular Dark** como base principal para DAWAI Studio, incorporando de forma opcional dos rasgos de las otras variantes que no rompen la arquitectura: el tratamiento sereno de bordes/hairlines de A3 en paneles secundarios y la posibilidad de activar el tinte por pista de A2 como opción de preferencia. A1 ofrece el mejor equilibrio medido de contraste (texto 13–15:1, terciario ≥4,5:1, bordes interactivos ≥3,4:1), la jerarquía más clara entre 3 variantes de estado y la lectura más limpia de pistas/clips sin depender del color. A2 es la alternativa si el usuario quiere una identidad más cálida y cromática; A3 es la alternativa si prefiere máxima calma visual. La decisión final queda abierta.

Capturas reales (1280×720, 1920×1080, 2560×1440) de las tres variantes en `docs/qt6-migration/phase2a/captures/<A1|A2|A3>/<vista>/<resolución>.png`, y estado de workspaces/DPI en `docs/qt6-migration/phase2a/states/` y `dpi/`.

---

## 2. Puntos de referencia y lo que NO se copia

| Referencia de calidad | Qué se toma como inspiración | Qué se evita copiar |
|---|---|---|
| Bitwig Studio | Modularidad de paneles/ dispositivos, densidad de controles, cadena de dispositivos con línea de señal | Su distribución exacta de paneles, su paleta naranja/grafito concreta, su tipografía o iconografía |
| FL Studio | Channel Rack con pasos agrupados, claridad de pads, lectura de patrones por colores | Su aspecto de ventana clásica, disposición de toolbars, nombres o motivos |
| Ableton Live | Claridad del Arrangement, tira de mezcla, navegador lateral y gestión de escenas/clips | Su gris/colores exactos, su tipografía, sus formas de clip o dispositivos |
| Logic Pro | Inspector contextual, organización de biblioteca/mezcla, lectura de canales | Sus controles skeuomórficos, su paleta o su disposición de ventana |

Principios de identidad propios de DAWAI aplicados en las tres variantes: interfaz oscura de alta densidad, un solo acento funcional, 8 colores fijos de pista, Inter + Lucide, superficies planas con hairlines (sin tarjetas web), microcopy honesto de prototipo, contenido musical como protagonista y widgets propios (`PFader`, `PKnob`, `PMeter`, `PNotePattern`, `PWaveform`).

---

## 3. Variante A1 — Modular Dark

### 3.1 Concepto

«Consola de estudio oscura, neutra y precisa». Es la variante de referencia: gris azulado casi neutro, alta separación entre superficies (`bg0 → bg1 → bg2 → inset`), acento naranja reservado para estado activo/foco/playhead y selección, y colores de pista vibrantes pero controlados que identifican sin decorar. Los clips usan tinte moderado (20 %) con borde de color y cabecera de 34 %; las cabeceras de pista no se tiñen (solo barra lateral de color de 3 px), lo que mantiene la columna izquierda limpia y escaneable.

### 3.2 Ficha visual

- **Paleta:** `bg0 #131418`, `bg1 #191B20`, `bg2 #202329`, `inset #0F1013`, `header #17191E`, `hover #232732`, `line #2B2F38`, `lineSoft #22252D`, `lineStrong #6C7588`, `grid #242832`, `gridStrong #343A47`, `text #E7EAF0`, `text2 #9AA2B3`, `text3 #838A99`, `accent #FF8A1F`, `accentHover #FFA84A`, `accentSoft #382516`, `accentOn #14100B`, `focus #FFB454`, `green #58D08A`, `blue #5AA7F5`, `yellow #F0C24E`, `red #FF6B6B`.
- **Pistas:** naranja `#FF8A1F`, cian `#3EC4C4`, violeta `#A370E0`, verde `#60CD78`, azul `#5AA7F5`, rosa `#EB78A5`, amarillo `#EEC64E`, turquesa `#6EDCCD`.
- **Tipografía:** Inter 12 px cuerpo, 13 título, 15 cabecera, 11 caption, 10 micro, 20 display; cabeceras de sección en mayúsculas con `letterSpacing 0.7`; números tabulares (`tnum`). Teclado de Piano Roll: teclas blancas `#B4BAC7`, negras `#1B1E25`, texto `#14161B`.
- **Formas:** radios 4/3/3 px (panel/control/clip), bordes de panel de 1 px, separadores de 1 px, sin sombras ni gradientes.
- **Motion:** sin animaciones decorativas; hover inmediato; toast con fundido de 110 ms.
- **Rasgo distintivo:** chip/barra de pista + cabeceras de sección en mayúsculas + contraste alto + acento naranja clásico de DAWAI.

### 3.3 Racional y evaluación

- **Fortalezas:** máxima legibilidad (texto principal 13,1–15,3:1; secundario 6,1–7,2:1; terciario 4,5–5,3:1; foco 8,9–10,4:1); neutro y versátil para cualquier género; el acento naranja no compite con los colores de pista; la jerarquía por superficies es clara incluso en pantallas pequeñas; los clips mantienen identidad de pista sin saturar.
- **Compromisos:** menor «personalidad cromática» que A2; la barra lateral de color de pista en A1 ocupa 3 px y es más sobria que los chips de A3; requiere disciplina para no abusar del naranja (en el prototipo el acento se limita a selección, playhead, focos, badge DEMO, botones primarios concretos y estados activos).
- **Riesgos mitigados:** los colores de pista se usan en texto/iconos sobre fondos oscuros (contraste mínimo 4,46:1) y nunca como único indicador de estado.

**Capturas A1:** `captures/A1/arrangement/1280x720.png`, `captures/A1/pianoRoll/…`, `captures/A1/rack/…`, `captures/A1/mixer/…`, `captures/A1/devices/…`, `captures/A1/ai/…` y sus equivalentes 1920×1080 y 2560×1440.

---

## 4. Variante A2 — Modular Creative

### 4.1 Concepto

«Estudio modular con calidez y color funcional». Mantiene la estructura de A1 pero desplaza las superficies hacia un ciruelo/gris cálido, usa un acento naranja-rojizo más cálido y sube la presencia del color de pista: las cabeceras se tiñen sutilmente con el color de la pista (≈7 %), los clips tienen más relleno (32 %), borde más marcado (0,95) y cabecera más coloreada (58 %), los waveforms son más visibles (72 %) y las curvas/controles usan radios ligeramente mayores (5/4/4). Las secciones no van en mayúsculas, lo que da un tono más cercano y menos «consola».

### 4.2 Ficha visual

- **Paleta:** `bg0 #15131A`, `bg1 #1C1924`, `bg2 #25212F`, `inset #100E15`, `header #191621`, `hover #2B2637`, `line #363045`, `lineSoft #282334`, `lineStrong #766D92`, `grid #2B2639`, `gridStrong #413A55`, `text #F1EDF7`, `text2 #ADA4BD`, `text3 #8D869C`, `accent #FF7A3D`, `accentHover #FF9C6B`, `accentSoft #40261F`, `accentOn #170D08`, `focus #FFB38A`, `green #5BD6A0`, `blue #6EA8FF`, `yellow #F4C95D`, `red #FF6F7D`.
- **Pistas:** `#FF8B3D`, `#2ED3C6`, `#A57BFF`, `#5FE08B`, `#5B9BFF`, `#FF6FB5`, `#FFD04A`, `#4FE3D0`.
- **Tipografía:** Inter 12/13/15/11/10/20; cabeceras sin mayúsculas forzadas, `letterSpacing 0.2`; teclas `#AAB1BF`/`#1D2029`/`#15171C`.
- **Formas:** radios 5/4/4 px; `tintedTrackHeaders = true`; clips y waveforms más presentes; `rowAccent` con barra de 3 px; `panelBorderWidth = 1`.
- **Motion:** igual que A1.

### 4.3 Racional y evaluación

- **Fortalezas:** identidad más cálida y reconocible; excelente lectura de identidad de pista en Arrangement y Channel Rack; los clips se distinguen entre sí con más facilidad; el acento naranja-rojizo armoniza con el fondo ciruela; contrastes medidos excelentes (texto 13,6–16:1; terciario 4,5–5,3:1; foco 9,0–10,6:1; pistas ≥5,14:1).
- **Compromisos:** más color en pantalla (cabeceras + clips + waveforms) puede cansar en sesiones muy largas o con proyectos de muchas pistas; el ciruela es una elección de identidad más fuerte que un neutro, lo que puede encajar peor con futuros temas claros o con capturas de marca; la diferenciación con A1 depende sobre todo de matiz y color, no de estructura.
- **Riesgos mitigados:** los tintes de cabecera son muy suaves (≈7 %) y los bordes de clip no llegan a saturar; los estados semánticos mantienen su significado.

**Capturas A2:** `captures/A2/<vista>/<resolución>.png`.

---

## 5. Variante A3 — Modular Minimal

### 5.1 Concepto

«Mesa de edición fría, silenciosa y centrada en el contenido». Reduce el ruido visual al mínimo: superficies gris-azuladas frías, paneles sin borde (`panelBorderWidth = 0`, solo hairlines), cabeceras sin tinte, marcas de pista como chips finos en lugar de barras, clips casi planos (relleno 13 %, borde 55 %, cabecera 20 %), waveforms al 45 %, colores de pista más apagados/terrosos (8 tonos desaturados), cuerpo 13 px y controles ligeramente más altos (26 px), sin mayúsculas en secciones. El acento es un ámbar `#F28C3A` más contenido.

### 5.2 Ficha visual

- **Paleta:** `bg0 #14161A`, `bg1 #191C21`, `bg2 #1F232A`, `inset #111317`, `header #171A1F`, `hover #242933`, `line #262B33`, `lineSoft #1E2229`, `lineStrong #667182`, `grid #1F242C`, `gridStrong #2C323D`, `text #E8ECF2`, `text2 #98A1B0`, `text3 #848A97`, `accent #F28C3A`, `accentHover #FFB077`, `accentSoft #2E241D`, `accentOn #15110D`, `focus #FFB680`, `green #6ACB9A`, `blue #7DA9E8`, `yellow #DDBF6A`, `red #F07878`.
- **Pistas:** `#E59A5B`, `#5FB8B8`, `#9E86D9`, `#6FBF8A`, `#6E9EDB`, `#D984AC`, `#D4B765`, `#6CC4BA`.
- **Tipografía:** cuerpo 13, título 13, cabecera 15, caption 11, micro 10, display 20; sin mayúsculas forzadas, `letterSpacing 0.1`; teclas `#9FA6B3`/`#1D2026`/`#121418`.
- **Formas:** radios 4/4/3 px; `panelBorderWidth = 0`; `rowAccent = false` (chip de 3 px y marca de 2 px al seleccionar); clips planos; `clipRadius = 3`; `sectionUppercase = false`.
- **Motion:** igual que A1.

### 5.3 Racional y evaluación

- **Fortalezas:** el contenido musical (notas, waveforms, curvas) domina sin competir con marcos; la paleta fría y los colores de pista apagados reducen la fatiga en sesiones largas; los estados activos destacan con poco acento; contrastes siguen siendo sólidos (texto 13,3–15,3:1; terciario 4,55–5,23:1; foco 9,2–10,6:1; pistas ≥5,15:1).
- **Compromisos:** al reducir tintes y bordes, los clips comparten más espacio visual y la selección depende más del borde blanco/acento; los estados hover/selected son más sutiles y pueden requerir más atención en pantallas de bajo contraste o con luz ambiental alta; el cuerpo 13 px reduce ligeramente la densidad horizontal (algunas etiquetas se eliden antes en 1280 px, por ejemplo nombres largos en Mixer).
- **Riesgos mitigados:** se mantienen barras de color de pista en cabeceras de clip/notas y waveforms con contraste suficiente; `lineStrong` y `focus` cumplen sus umbrales.

**Capturas A3:** `captures/A3/<vista>/<resolución>.png`.

---

## 6. Identidad visual propia (provisional DAWAI)

- **Logotipo/wordmark provisional:** tile cuadrado de 22 px con radio de control relleno en `accent` y letra «D» en `accentOn` (Inter Bold) + wordmark `DAWAI` en Inter Bold 12 px con tracking 0,8. Se usa en la barra superior y en la ayuda. No se cambia el nombre ni se introduce un símbolo definitivo en Fase 2A; la marca está centralizada en el shell y los recursos para facilitar un futuro renombrado (ver `PRODUCT_ARCHITECTURE_PRINCIPLES.md §3`).
- **Marca de aplicación:** el ejecutable de prototipo se identifica como «DAWAI Design Preview»; el shell de producto usaría «DAWAI Studio».
- **Paleta semántica:** acento = actividad/selección/playhead/primaria puntual; verde = éxito/ok/niveles sanos/lectura; azul = MIDI/información/tutor-reglas; amarillo = aviso/aprobación pendiente/mute; rojo = error/peligro/clipping/eliminar; colores de pista = identidad musical (8 fijos). El color nunca es el único portador de significado.
- **Iconografía Lucide curada:** 90 iconos SVG en el módulo compartido (48 de Fase 2 + 42 añadidos en Fase 2A), trazo uniforme, tamaños 11–15 px, emparejados con tooltips/accesibilidad. Sin emojis ni iconos de sistema mezclados.
- **Ilustración/estados vacíos:** `PEmptyState` con icono Lucide en círculo `bg2` de 34 px, título Inter DemiBold y descripción secundaria; usado en navegador sin resultados, historial vacío, inspector sin selección/clip. Sin ilustraciones decorativas ni arte generativo.
- **Tono de microcopy:** español directo y honesto; los datos que no son reales se marcan `DEMO`/«sin audio real»/«sin efecto real»; las acciones sin implementar muestran estado deshabilitado con motivo o aviso de prototipo; los errores muestran código y origen (ejemplo `PERMISSION_DENIED` en Trabajos) para preparar la UX de Fase 3+.
- **Feedback visual:** cambios de estado inmediatos; toasts informativos de 2,4 s con icono info; tooltips ~450 ms; sin sonidos en el prototipo. En producto, los toasts de éxito/error durarán 2,5 s y los errores incluirán código según `DESIGN_SYSTEM.md` §6/§9.

---

## 7. Alternativas evaluadas y descartadas

| Alternativa / idea | Motivo de descarte en Fase 2A |
|---|---|
| **Tres aplicaciones independientes** (una por variante) | Triplicaría mantenimiento, impediría comparar la misma UX y contradecía el objetivo de compartir arquitectura de componentes y distribución. Se eligió un único prototipo con tokens reactivos (`PTheme.variant`). |
| **Tema claro o «cinematic minimal» con fondos claros** | El tema claro de DAWAI está pendiente de validación (Fase 8); partir de superficies claras habría exigido otra pasada de contraste y no encajaba con la dirección modular oscura aprobada. Se pospone. |
| **Acento multicolor / color como decoración** | Saturaría la lectura musical y rompería la semántica de color de pista; se mantuvo un solo acento funcional y semánticos reservados a estado. |
| **Tarjetas web con sombras, radios grandes y gradientes** | Producen aspecto administrativo/dashboard y roban espacio a clips/notas/curvas; se sustituyeron por superficies planas y hairlines. |
| **Botones grandes tipo aplicación web** | Reducen densidad y se alejan de una herramienta profesional; se fijaron controles compactos (24–28 px) con foco visible y tooltips. |
| **Noveno color de pista o paleta generada aleatoriamente** | Rompe la identidad estable entre sesiones y accesibilidad; se mantienen 8 slots fijos por variante. |
| **Dependencia de librería de docking (ADS/KDDockWidgets/Qt Widgets)** | Añade peso y licencias/riesgos de integración QML para un shell que aún se está diseñando; se evaluó y se optó por divisores propios + workspaces persistentes (detalle en `WORKSPACE_ARCHITECTURE.md §8`). Se reevaluará en Fase 3 si se necesita multiventana/undocking. |
| **Layouts con `QtQuick.Layouts` para el shell** | En la versión Qt 6.12.1 del entorno se detectó un comportamiento anómalo de layouts anidados (`ColumnLayout` con `RowLayout` cuyos hijos no declaran `Layout.*`), que descolocaba el shell; se eligieron anchors + divisores propios para control pixel-perfect y previsibilidad. Documentado en la guía de aprendizaje. |
| **Chat conversacional para AI Producer** | El producto es una infraestructura de producción operable por agentes, no un chat; la UX debía mostrar objetivo, plan, operaciones, aprobaciones, recursos, permisos, trabajos, evaluación, historial y errores. Ver `AI_PRODUCER_UX.md`. |
| **Simular conexión MCP/LLM, audio o render** | Contradice los principios de honestidad y las reglas de la fase; todo lo no real se etiqueta DEMO y las conexiones muestran «No conectado»/«Ninguno (opcional)». |
| **Tema A1 con naranja como fondo o acento dominante** | Se limitó el acento a estado/acción puntual; el resto es neutro con color de pista. |

---

## 8. Recomendación y decisión solicitada

1. **Recomendación principal: A1 · Modular Dark.** Mejor equilibrio de contraste, jerarquía, legibilidad a 1280×720 y comportamiento genérico para cualquier género. Transmite profesionalidad y densidad de DAW moderno sin parecer una copia de Bitwig/Ableton/FL/Logic.
2. **Fusiones opcionales si el usuario quiere un matiz híbrido:** adoptar de A3 la reducción de bordes en paneles secundarios y el tratamiento sereno de clips cuando no están seleccionados; ofrecer el tinte de cabecera por pista de A2 como preferencia (no por defecto) o como segundo tema.
3. **Alternativas:** A2 si se prioriza identidad cálida y color de pista más visible; A3 si se prioriza máxima calma visual y el contenido por encima de todo.
4. **Decisión del usuario:** aprobar **A1**, **A2**, **A3** o una **fusión concreta** de elementos. Hasta esa aprobación no se implementan vistas definitivas ni se promocionan tokens al `Theme` de producto (Fase 3). Las propuestas y capturas están pensadas para revisarse en `docs/qt6-migration/phase2a/`.
