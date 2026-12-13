# Diseño — Productor IA especializado en reggaetón puertorriqueño clásico (2000–2008)

Fecha: 2026-12-13 · Entrada: `AI_MUSIC_PRODUCER_AUDIT.md` · Restricción: sin Fase 7; se reutiliza la arquitectura AI-Native (dispatcher único, MCP/API, permisos, persistencia). Las referencias (Luny Tunes, DJ Nelson, Tainy en esa etapa) se usan como conocimiento de **características generales del estilo**, nunca copiando melodías/grabaciones protegidas.

## 1. Principio rector

El problema auditado no es de herramientas sino de **criterio**. Por tanto la mejora se divide en tres piezas que se refuerzan:

1. **Conocimiento de estilo** (qué suena a reggaetón clásico y por qué).
2. **Evaluación musical en el motor** (métricas MIDI verificables, vía dispatcher, para cualquier agente/GUI).
3. **Agente productor especializado** (fuera del núcleo, por MCP) que planifica por secciones, selecciona samples comparando rasgos reales, compone con coordinación y **corrige en bucle** usando la evaluación — justificando cada decisión con datos del proyecto.

Nada de esto sustituye al dispatcher: todo se ejecuta como comandos reales y persiste en el proyecto.

## 2. Conocimiento de estilo incorporado (resumen)

- **Tempo y feel:** 85–98 BPM (núcleo 90–94). Sensación arrastrada del dembow; la física del patrón viene de la síncopa, no de la velocidad de los hats.
- **Dembow:** la célula manda. El bombo vive en el 1 y en el 3 (con dobles y ghosts según variante); el snare/clap cae **detrás** del tiempo (el "and" del 2 y del 4 en la variante clásica) creando el empuje. Variantes implementadas:
  - `clasico` — K{1,3}, S{2&,4&}: el dembow esencial.
  - `bote` — K{1,2&,3,4-}, S{2,4} recto: bounce más directo tipo himno 2004–2006.
  - `oscuro` — K{1,3&}, S{3} + rimshot fantasma: más huesudo y sincopado.
  - `tresillo` — K{1, 2&, 4&}, S{2,4}: cruzado, para contraste de sección.
- **Roles:** kick = suelo y fraseo; snare/clap = el acento que empuja (capas snare+clap); hat cerrado = textura con **acentos en tiempos y silencios** (nunca 16avos planos: huecos, ghosts y hueco antes del downbeat); open hat = respiro entre frases; shaker = colchón rítmico en 8vos; percusión/palitos = síncopa marcadora en los huecos del kick; crash = frontera de sección.
- **Bajo:** subgraves que **siguen al kick** (misma rítmica) y responden en los huecos del snare; raíz de la progresión por compás (no una sola raíz); octavas/quintas como adorno, no como relleno.
- **Armonía/melodía:** progresiones menores oscuras (Am–F–C–G, Dm–B♭–F–C, Fm–D♭–A♭–E♭…), stabs de sintetizador en contratiempo, melodía por **motivo** (2 compases) con variación en el 4º, tonos del acorde primero y notas de paso después.
- **Secciones:** Intro (hats/shaker + stab) → Verso (base plena) → Coro (full: ghosts, open hats, fills) → Puente (desnuda el clap) → Outro (strip). La **energía** sube/baja por diseño; los fills/recargas cierran cada 4 compases y el redoble final abre el coro.
- **Estética de época:** bombo con cuerpo (sub 50–120 Hz), snare con cuerpo y chasquido, mezcla densa y comprimida pero con el dembow manda. Se persigue con selección de samples por rasgos y limitación final; LUFS es condición técnica, nunca el criterio artístico.

## 3. Evaluación musical en el motor: `music.evaluate` (C++, dispatcher)

Comando nuevo de solo lectura, disponible idéntico en GUI/API/MCP/SDK. Analiza el **MIDI real del proyecto** (no el audio) y, si existe, el último render:

- Métricas por pista MIDI: notas, notas/compás, compases vacíos, **ratio de repetición** (firma rítmica por compás: onsets relativos + clases de altura; fracción de compases adyacentes idénticos), variedad de clases de altura.
- **Coordinación kick–bajo:** pistas identificadas por nombre/instrumento (kick/bom*, bajo/bass/sub*); cuenta onsets de **bajo sostenido sin hueco** (>800 ticks) simultáneos al kick (|Δt| ≤ 60) — enmascaramiento de graves. El bombo+sub corto alineado es intencional en el estilo y no cuenta.
- **Riesgo de clipping** si el último render superó 0 dBFS.
- Emite `issues[]` con código estable, severidad (`high`/`warning`) y pista afectada:
  `REPETITION_EXCESSIVE` (ratio > 0,8 con ≥4 compases), `DENSITY_HIGH`
  (>48 notas/compás en pista no-sampler), `KICK_BASS_OVERLAP` (≥4 choques),
  `EMPTY_BARS` (>50 % de compases vacíos), `MONOTONE_PITCH` (≤2 clases de
  altura con >16 notas), `CLIPPING_RISK`.
- Es **diagnóstico**, no veredicto artístico: los umbrales son detectores de problemas groseros y repetitivos, documentados como tales.

## 4. Agente productor especializado (`examples/reggaeton_producer.py`)

Cliente MCP externo (como los ejemplos previos) con motor musical propio en Python que opera **solo** vía dispatcher:

1. **Selección de samples por rasgos reales.** Registra la biblioteca del usuario (`library.add`), enumera entradas por rol (categoría por carpeta/ nombre: Kicks, Snare, Claps, Hat, Shaker, Percusion…) y puntúa candidatos con rasgos medidos del audio (duración, pico, tiempo de decaimiento al −20 dB, centroide espectral, ratio de energía grave/aguda, tiempo de ataque) con criterios por rol (p. ej. kick: decaimiento 0,12–0,5 s y peso grave alto; hat cerrado: <0,2 s y centroide alto). **Imprime la justificación** (sample elegido + valores) y si no hay candidato razonable usa la drum-machine nativa (honesto, sin inventar).
2. **Motor de patrones por variantes y secciones.** Plantillas dembow parametrizadas (variante × intensidad de sección) con: huecos obligatorios en hats, ghosts con probabilidad sembrada, acentos por rol, fills cada 4 compases y redoble de cierre. Semilla explícita ⇒ reproducible y comparable entre generaciones.
3. **Bajo coordinado:** la rítmica del bajo se deriva de los pasos del kick de la misma sección; las respuestas ocupan los huecos del snare. Progresión por compases con raíces reales.
4. **Melodía por motivo:** ritmo de frase (celdas sincopadas con silencios) + alturas = tonos del acorde actual con pasos de escala; el motivo se repite y varía en el 4º compás (secuencia), en vez de random-walk continuo.
5. **Bucle de producción (máx. 3 iteraciones):** render → `music.evaluate` + `analysis.wav`/transitorios → correcciones concretas por código de issue (`REPETITION_EXCESSIVE`→cambia variante de varias secciones reescribiendo clips; `DENSITY_HIGH`→adelgaza hats; `KICK_BASS_OVERLAP`→baja el modo de coordinación del bajo; clipping→baja master) → re-render. Para cuando no queden issues `high` o se agoten las iteraciones (declarado en el informe).
6. **Salida:** WAV masterizado (vía `render.master`), proyecto `.daw.json` editable con todo el MIDI persistido, e `evaluation_report.json` con muestras elegidas y su justificación, issues por iteración y correcciones aplicadas.

## 5. Qué NO se toca

- Sin comandos nuevos de generación en C++ salvo `music.evaluate` (diagnóstico): el motor de patrones vive en el agente y escribe MIDI real con comandos existentes (`midi.add_note`, `midi.clear_clip`, `midi.humanize`…). Así no se duplica la caja de herramientas y la GUI puede abrir/editar cualquier resultado.
- Los generadores genéricos (`generate_drums` electrónico, random-walk) permanecen para compatibilidad, pero el productor especializado no los usa en su núcleo.
- Sin Fase 7: nada de lo auditado como "pendiente de fases posteriores" se aborda aquí.

## 6. Validación

- Suite C++: nueva suite `music-eval` con proyectos sintéticos que disparan cada código de issue y un patrón dembow correcto que no los dispara.
- Comparación generacional: `music.evaluate` sobre el proyecto anterior (`dembow_2000s_drums.daw.json`, patrón fijo) vs. el nuevo (variantes+secciones): repetición, densidad y solapamientos antes/después.
- Producción real sobre la biblioteca del usuario (Prince_Y Beats): WAV final + análisis independiente (duración, pico, energía por sección, transitorios).
- Honestidad: las métricas verifican propiedades musicales concretas; la "evaluación auditiva" se apoya en análisis del render (energía por sección y densidad de onsets), porque el agente no escucha — y así se declara.
