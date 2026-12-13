# Fase 7 — Auditoría inicial de sonido (antes de modificar código)

Fecha: 2026-12-13 · Entradas: `examples/reggaeton_producer.py` (motor KB + fallback), `src/core/Commands.cpp` (humanize/generadores), corpus `reggaeton_classic_knowledge`, biblioteca Prince_Y, y los WAV generados en validación. Se separa lo **confirmado** (código o medición), las **hipótesis** y lo que **requiere evaluación auditiva**.

## Mediciones de las generaciones existentes

| Generación | Duración | Crest factor | Onsets aprox. | Bandas L/M/H (% energía) |
|---|---|---|---|---|
| Fija anterior (`old_gen`) | 20,9 s | 16,2 dB | 111 | 10/45/45 |
| Motor propio sin KB (`reggaeton_out`) | 57,4 s | 14,8 dB | 243 | 19/47/35 |
| Con KB (`reggaeton_kb_out`) | 47,0 s | 13,7 dB | 224 | 17/52/30 |

## Problemas confirmados (código o medición)

1. **Velocidades clavadas por patrón.** Los patrones del corpus fijan velocity por instrumento (kick 112, snare 104, hat 62 en DEM-01) y el productor solo escala por sección. Ninguna repetición suena distinta a la anterior en intensidad: es la definición de "robótico" a nivel de interpretación.
2. **Timing a rejilla perfecta.** El corpus declara explícitamente "Sin swing: rejilla recta". El productor añade un swing constante (+18 ticks) a los hats impares: desplazamiento uniforme = otro andamiaje mecánico, no groove. `midi.humanize` existe pero es jitter uniforme sin respetar acentos (mueve igual un downbeat que un ghost) y ningún productor lo aplicaba a la batería completa.
3. **Mismo sample, mismo pitch, cada golpe.** Cada rol usa un sampler con todas las notas a pitch 60: cada repetición reproduce la *misma* forma de onda con igual timbre. Sin round-robin ni variación de pitch por golpe, el oído percibe la copia literal (en grabaciones reales ningún golpe se repite idéntico).
4. **Selección de samples con rasgos pobres y sin comparación tímbrica fina.** El productor mide en Python duración/pico/ataque/decaimiento/centroide/ratio grave — útil pero insuficiente: no mide transitorios (nº, fuerza), contenido armónico, crest factor propio, ni balance por bandas más allá del grave. La clasificación por rol depende sobre todo de la carpeta/nombre. No hay capa de Sound Intelligence reutilizable desde el motor (GUI/API/MCP): el criterio vive solo en el script.
5. **Capas solo accidentales.** La única capa real es snare+clap cuando el patrón DEM-03 lo trae. No hay refuerzo de cuerpo de kick, ni control de fase/ataque entre capas, ni criterio de compatibilidad (dos capas con el mismo ataque y rango se cancelan/suman sin control).
6. **Procesamiento casi inexistente en batería.** Solo chorus en acordes y compresor en lead. Kick/snare/hats van directos del sampler a la mezcla: sin saturación controlada (carácter de época), sin transient shaping por rol, sin EQ correctiva. El resultado es el sample "tal cual", mezcla de librería sin identidad.
7. **La evaluación no mira el sonido.** `music.evaluate` es MIDI (correcto para composición); nadie medía crest/densidad de transitorios/balance por bandas ni comparaba generaciones en lo sonoro. LUFS≈−14 se usaba como semáforo único.
8. **Arreglo de samples**: con 1.503 archivos en biblioteca y 28 candidatos por rol muestreados uniformemente, la selección es razonable pero no explota el catálogo (p. ej. capas de kick con cuerpo distinto al transitorio).

## Hipótesis (plausibles, no verificadas sin escucha)

- La "roboticidad" percibida proviene en ≈ mitades de (a) repetición literal de forma de onda y rejilla de timing, y (b) ausencia de pegamento de época (saturación suave, compresión con release que respira, reverb corta de habitación en snare): las producciones 2000–2008 rara vez eran samples secos en fila.
- Los hats en corcheas del corpus (62 de velocidad constante) suenan planos sin acentuación por función; tresillo/síncopa bien ejecutados se beneficiarían más de dinámica que de más notas.
- El kick elegido (ratio grave 0,78) es correcto en peso pero quizá demasiado corto (0,11 s) para el bombo "con cuerpo" de la época; una capa de cuerpo sub de cola más larga podría compensarlo sin cambiar el transitorio.

## Requiere evaluación auditiva (no se puede dirimir con métricas)

- Si el balance L/M/H medido (≈17/52/30) suena oscuro o correcto para estándares de la época.
- Cuánto swing/humanización es "groove" y cuánto es "descuido" en cada rol.
- Si las capas propuestas (cuerpo de kick, saturación) aportan carácter o enturbian.
- La comparación lado a lado de las 4 generaciones (§8 del encargo) debe escucharse; este proyecto deja los WAV y las métricas como apoyo, sin declarar ganador por números.

## Conclusión de la auditoría

Lo que falta no es aleatoriedad: es (1) **interpretación** (velocidad/timing con reglas por función rítmica, determinista por semilla), (2) **sound intelligence** en el motor (medir samples de verdad: transitorios, bandas, crest, decaimiento, y clasificar por función con confianza declarada), (3) **layering con control** (ataques alineados, ganancia de capa, sin duplicar rango), y (4) **procesamiento por rol** con la paleta nativa existente, sin disfraces "vintage" globales. El diseño está en `PHASE_7_SOUND_DESIGN.md`.
