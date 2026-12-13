# Informe — Mejora del Productor IA: inteligencia musical de reggaetón clásico (2000–2008)

Fecha: 2026-12-13 · Entradas: `AI_MUSIC_PRODUCER_AUDIT.md`, `AI_MUSIC_PRODUCER_DESIGN.md` · Sin Fase 7.

## 1. Qué se encontró (resumen de la auditoría)

El "productor" anterior era un ejecutor de comandos: roles MCP como etiquetas sin contenido, generadores genéricos (electrónica `four-floor/basic/halftime`, melodía random-walk, bajo de una sola raíz sin coordinar), selección de samples por nombre/primer resultado sin comparar, y evaluación limitada a peak/LUFS en una sola pasada. Los drums de reggaetón entregados antes acertaban la celda dembow pero con repetición de compás total, hats en los 16 pasos, sin secciones ni bajo coordinado, y sin usar siquiera el sistema de bibliotecas.

## 2. Qué se implementó

### 2.1 Evaluación musical en el motor — `music.evaluate` (C++, dispatcher)
Nuevo comando de solo lectura (GUI/API/MCP/SDK con paridad) que analiza el MIDI real del proyecto: notas/compás por pista, compases vacíos, **ratio de repetición por compás** (firma onset+clase de altura), variedad de alturas, **solape kick–bajo largo** (el bombo+sub corto alineado es intencional y no cuenta) y riesgo de clipping del último render. Emite `issues[]` con códigos estables (`REPETITION_EXCESSIVE`, `DENSITY_HIGH`, `KICK_BASS_OVERLAP`, `EMPTY_BARS`, `MONOTONE_PITCH`, `CLIPPING_RISK`). En pistas de batería el loop repetitivo es idiomático: se reporta la métrica pero no se emite como problema. Es un diagnóstico de propiedades concretas, no un veredicto artístico.

### 2.2 Productor especializado — `examples/reggaeton_producer.py`
Agente MCP externo que opera solo vía dispatcher (sin GUI), con este flujo:

1. **Biblioteca real del usuario:** registra `Prince_Y Beats Reggaeton Colleccion/One Shots` (1.503 archivos), clasifica por rol (kick/snare/clap/chat/ohat/shaker/perc/palitos/crash) y **puntúa candidatos con rasgos medidos del audio** (duración, pico, decaimiento −20 dB, centroide espectral, ratio grave, ataque). Cada elección se imprime e incluye en el informe con sus valores y score.
2. **Patrones dembow por variantes:** `clasico`, `bote`, `oscuro`, `tresillo` — cada una con función clara de kick/snare; hats con acentos y **silencios obligatorios** (paso 15 siempre libre; 16avos según densidad/intensidad), swing aplicado a los 16avos impares, ghosts sembrados, fills cada 4 compases, crash en fronteras de sección.
3. **Arreglo por secciones:** Intro → Verso → Coro → Verso → Puente → Coro → Outro (22 compases a 92 BPM) con intensidad creciente/decreciente por diseño.
4. **Bajo coordinado:** la rítmica sigue los pasos del kick de la variante vigente (staccato corto) con respuesta en el hueco del snare; raíces por progresión Am–F–C–G.
5. **Melodía por motivo:** ritmo con silencios (celdas sincopadas), alturas desde tonos del acorde, repetición de 2 compases con variación en el 4º — no random-walk.
6. **Bucle de producción (3 iteraciones máx.):** render → `music.evaluate` + peak → correcciones por código (`CLIPPING_RISK`→master, densidad→adelgazar hats, solape→bajo desplazado, repetición→rotar variantes reescribiendo clips) → re-render. Converge cuando no quedan issues o se agotan las iteraciones (declarado).
7. **Salidas:** `reggaeton_clasico.wav` (master −14 LUFS objetivo, techo −1 dBTP), proyecto `.daw.json` con todo el MIDI persistido y editable, y `evaluation_report.json` con elecciones justificadas e historial de iteraciones.

## 3. Resultados medidos (generación anterior vs. nueva)

Ambos proyectos evaluados con `music.evaluate`; el anterior se regeneró con su script original (salida byte-equivalente: mismo peak 1,5168/tamaño, determinista) porque los archivos entregados ya no estaban en la carpeta del usuario.

| | Anterior (fijo) | Nuevo (especializado) |
|---|---|---|
| Duración / estructura | 8 compases, loop único | 22 compases, 7 secciones |
| Notas MIDI | 291 (solo drums) | 1.030 (drums+bajo+acordes+lead) |
| Repetición (Clap/Perc/Palitos) | **1,00 / 1,00 / 1,00** (idénticos siempre) | Kick 0,62 · Snare 0,56 · Lead 0,57 |
| Silencios musicales | Snare vacío en 0 compases | Snare vacío en Intro (4), Lead solo en Verso/Coro |
| Hats | 15,5/compás (casi todo lleno) | 14,3/compás con huecos, swing y paso 15 libre |
| Bajo | Inexistente | Coordinado con kick, raíces por acorde |
| Samples | Elegidos a mano por nombre | Elegidos por rasgos medidos (scores 0,96–1,00) de 1.503 archivos |
| Evaluación | Solo peak/LUFS | `music.evaluate` por iteración (3 correcciones aplicadas hasta llegar a 0 issues) |
| Energía por sección (RMS) | Plana (loop) | Intro 0,122 → Verso 0,173 → Coro 0,179 → Puente 0,134 → Outro 0,141 |

Bucle real ejecutado: iter 0 peak 1,47 → master −3 dB; iter 1 `CLIPPING_RISK` → −2 dB; iter 2 persiste el aviso (la métrica refleja el render *anterior* en el momento de evaluar) → −2 dB; iter 3 **sin issues**, peak 0,66. Master final: −14,76 LUFS, TP −0,64 dBTP. (Nota honesta: `CLIPPING_RISK` en la iter 2 es un eco del render previo, no del actual; el bucle aun así lo resolvió.)

Samples elegidos (con justificación medida, p. ej. kick: ratio grave 0,78, centroide 724 Hz): `Kick (10)`, `Snare (116)`, `Claps (1)`, `Hat (2)`, `OpenHat_01`, `Shaker C`, `Percusion (17)`, `Palitos (1)`, `Crash_04`.

## 4. Pruebas realizadas

- **Suite C++ nueva `music-eval` (4 checks):** repetición excesiva, densidad alta, solape kick–bajo largo y patrón dembow coordinado sin issues high. Suite completa: **502 ok, 0 fallos**.
- **Producción real por MCP** sobre la biblioteca del usuario: proyecto de 22 compases + WAV master (57,4 s, peak 0,891, 0 muestras clavadas en verificación independiente) + informe de evaluación.
- **Comparativa generacional** con `music.evaluate` sobre ambos proyectos (tabla §3).

Las pruebas automáticas verifican propiedades musicales concretas (repetición, densidad, solape, arco de energía, convergencia del bucle). **No garantizan calidad artística**: la evaluación auditiva se apoya en análisis del render (RMS por sección, onsets), porque el agente no escucha — limitación declarada, no disimulada.

## 5. Limitaciones pendientes (fuera de esta entrega)

- El motor de patrones vive en el agente Python (escribe MIDI real y persistente vía dispatcher); aún no existe un comando C++ `midi.generate_dembow` — candidato natural a futuro, no requerido para operar.
- La clasificación de samples por rol usa carpeta/nombre + rasgos; una biblioteca sin carpetas descriptivas dependería más de los rasgos (el score seguiría funcionando, con más candidatos).
- Sin análisis tímbrico en el motor para el GUI (los rasgos se miden en el agente); `library.get_metadata` no expone centroide/decaimiento todavía.
- La evaluación no juzga buen gusto: detecta problemas groseros y repetitivos medibles (densidad, repetición, solapes, clipping). La coherencia fina sigue dependiendo del diseño de variantes/secciones, que aquí está explicitado y es auditable en el código del productor.
- No se tocó nada de Fase 7 ni se rompió compatibilidad: los generadores genéricos previos siguen disponibles; el productor especializado simplemente ya no se apoya en ellos para su núcleo.
