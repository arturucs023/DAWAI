# Fase 7 — Informe: Sound Intelligence, Groove Humanization e identidad sonora clásica

Fecha: 2026-12-13 · Entradas: `PHASE_7_SOUND_AUDIT.md`, `PHASE_7_SOUND_DESIGN.md` · Suite completa: **513 ok, 0 fallos**.

## 1. Nuevas herramientas programáticas (dispatcher = GUI/API/MCP)

- **`sound.analyze_samples {paths[]}`** (nuevo): rasgos **medidos** por sample — pico/RMS/crest, `attackMs`, `decay20Ms`, balance por bandas (<150 Hz / 150–4 k/L >4 k), centroide (FFT), zero-crossing rate, `transientCount` (novedad de energía) y `suggestedRole`+`roleConfidence` (kick/snare/clap/chat/ohat/shaker/perc/crash/bass) donde mandan los rasgos y el nombre solo ajusta la confianza. Errores por entrada, sin romper el lote (máx. 500 rutas). Esto corrige el hueco auditado: el criterio tímbrico ahora vive en el motor, no solo en un script externo.
- **`midi.groove_humanize`** (nuevo): humanización por **función del golpe** — acentos de velocidad por clase (tiempo/corchea/semicorchea con ciclo [1,00/0,78/0,88/0,70]), timing escalado (beat ×0,12: casi fijo; semicorchea ×1,0), deriva por compás (4º respira −5 %, impares +3 %), mezcla 50 % con la velocity original del patrón. Determinista por semilla. El `humanize` uniforme previo sigue disponible para melodía.

## 2. Productor IA v3 (`examples/reggaeton_producer.py --phase7`)

- **sound**: re-puntúa los 3 finalistas por rol con los rasgos del motor (el motor cambió el clap a `Claps (11)` y el chat a `HiHat_02` frente al baseline; el kick coincide pero queda reclasificado por rasgos con sus valores archivados: crest 8,7 dB, rol sugerido discrepante declarado).
- **groove**: aplica `midi.groove_humanize` por rol (kick suave 0,35/12 ticks; hats 0,8/24) tras escribir y tras cada reescritura del bucle.
- **full**: sound + groove + **layering** (KickBody: segundo kick a −9 dB con offset calculado por diferencia de `attackMs` medidos, clampeado ±120 ticks) + **procesamiento por rol** (kick: saturation drive 4/mix .25/out −1,5 dB; snare: transient-shaper +18/−10; clap: compresor ataque 3 ms; hats/shaker: EQ hp 250 Hz; bass: compresor release 120 ms). Nada de disfraz vintage global.

## 3. Comparativa de generaciones (mismo arreglo KB y biblioteca)

| | 1 baseline | 2 sound | 3 groove | 4 full |
|---|---|---|---|---|
| Crest factor | 13,7 dB | 13,7 dB | 13,7 dB | **16,4 dB** |
| Onsets aprox. | 224 | 222 | 211 | **253** |
| Bandas L/M/H | .17/.52/.30 | .18/.52/.31 | .16/.52/.31 | .12/.54/.35 |
| Vel. SD hats | 9,9 | 9,9 | **14,0** | 14,0 |
| Vel. SD snare | 9,2 | 9,2 | 10,4 | 10,4 |
| Clipping (muestras) | 0 | 0 | 0 | 0 |
| Peak final | 0,891 | 0,891 | 0,891 | 0,891 |
| Master | −14,07 LUFS | −14,05 | −14,07 | −15,65 (ver nota) |

Lectura honesta: **sound** cambia selecciones (clap/chat) con impacto espectral pequeño pero real (H .30→.31, L .17→.18); **groove** aumenta mediblemente la varianza dinámica de hats/snare sin tocar tiempos fuertes (verificado también en el test C++: downbeats ≤3 ticks); **full** es el salto grande: +2,7 dB de crest, +13 % de onsets (capas + transient shaping) y desplazamiento de bandas — a cambio la mezcla previa salía muy caliente (peak 2,62) y el bucle necesitó 5 iteraciones y −12 dB de master acumulado, aterrizando en −15,65 LUFS (el limiter de techo −1 dBTP no deja llegar a −14 sin reventar): declarado, no maquillado. Ninguna generación clipa en el WAV final.

**Las métricas no prueban calidad musical.** Son evidencia de que hay más dinámica, más transitorios y variación interpretativa real; si eso *suena* a reggaetón clásico o a otra cosa se dirime escuchando. Por eso se conservan los 4 WAV + proyectos editables para comparación auditiva:

- `build/validation/reggaeton_kb_out/` (1 baseline)
- `build/validation/p7_sound/` (2 sound)
- `build/validation/p7_groove/` (3 groove)
- `build/validation/p7_full/` (4 full)

(cada uno con `reggaeton_clasico.wav`, `reggaeton_clasico.daw.json` y `evaluation_report.json`; en disco local, no versionados por tamaño).

## 4. Pruebas

- Suite C++ nueva **`sound-intel` (11 checks)**: seno 100 Hz (centroide <300 Hz, ratio grave >0,4) vs ruido (centroide >2500 Hz, ZCR >5000), ruta ausente sin romper el lote, groove determinista por semilla, downbeats ≤3 ticks, acentos tiempo > semicorchea. Suite completa: **513 ok, 0 fallos**.
- Producción real por MCP de las 4 generaciones sobre la biblioteca Prince_Y + corpus KB; comparativa anterior con verificación independiente de WAV (pico/RMS/bandas/onsets/clipping) y de velocities desde los proyectos.

## 5. Limitaciones honestas

- `suggestedRole` es heurístico por rasgos: acierta en la mayoría, pero un kick muy "clicky" se clasifica perc (confianza y discrepancia quedan registradas en el informe; el productor combina score local + motor y puede corregir).
- `transientCount` es una estimación por novedad de energía (ventanas 10/5 ms), no detección de onset musical fina.
- La capa KickBody se alinea por `attackMs` global del sample; no hay correlación de fase muestra a muestra (el offset clampea a ±120 ticks y la ganancia es conservadora −9 dB).
- El groove actúa sobre clips de batería completos; no distingue ghost de acento más allá de la clase por posición (suficiente para el patrón dembow).
- La identidad de época se persigue con selección + capas + procesamiento por rol; no hay emulación "vintage" por degradación (decisión explícita del diseño).
- Calidad auditiva final: pendiente de escucha del usuario con los 4 WAV. Las métricas muestran cambios reales y en la dirección buscada (dinámica, transitorios, variación), pero no los certifican como "mejor música".
