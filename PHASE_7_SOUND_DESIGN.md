# Fase 7 — Diseño: Sound Intelligence, Groove Humanization, Layering y procesamiento por rol

Fecha: 2026-12-13 · Entrada: `PHASE_7_SOUND_AUDIT.md`. Todo el diseño es **determinista por semilla** y opera vía dispatcher (GUI/API/MCP con paridad). Sin aleatoriedad como sustituto de criterio: cada variación responde a la función rítmica del golpe.

## 1. Sound Intelligence en el motor: `sound.analyze_samples`

Nuevo comando C++ (read) que, por ruta permitida, devuelve por sample:

- `ok`, `format`, `readable`, `durationSeconds`, `sampleRate`, `channels`, `peak`, `rms`, `crestDb`.
- `attackMs` (tiempo hasta el 90 % del pico), `decay20Ms` (del pico al −20 dB).
- Balance espectral por bandas de energía: `lowRatio` (<150 Hz), `midRatio` (150–4 kHz), `highRatio` (>4 kHz) y `centroidHz` (FFT del inicio).
- `zeroCrossingRate` (ruidosidad/textura) y `transientCount` (novedades de energía por ventana de 10 ms sobre umbral relativo).
- `suggestedRole` + `roleConfidence`: clasificación por función (kick/snare/clap/chat/ohat/shaker/perc/crash/bass/fx) combinando **rasgos medidos** (no solo el nombre: el nombre de carpeta/pista sube o baja la confianza, nunca la inventa; si los rasgos contradicen al nombre, manda el rasgo y la confianza baja).

El Productor IA usa el lote para preseleccionar (sus rasgos locales en Python siguen sirviendo de cribado rápido) y para la decisión final entre finalistas, registrando valores medidos en su informe. Nada se afirma sin medir.

## 2. Groove Humanization: `midi.groove_humanize`

Reemplaza al jitter uniforme de `midi.humanize` para batería (que sigue existiendo para melodía). Reglas por función del golpe (posición en el compás):

- **Velocidad por clase de acento:** tiempos fuertes (beat) → objetivo alto (~112); corcheas débiles → ~96; semicorcheas → patrón cíclico de acento [1,00 / 0,78 / 0,88 / 0,70]×objetivo del rol. Se mezcla 50 % con la velocity original del patrón para preservar su carácter.
- **Timing escalado por importancia:** el jitter máximo se multiplica por clase (beat ×0,12 · corchea ×0,5 · semicorchea ×1,0), con `timingTicks` como techo. Los tiempos fuertes quedan prácticamente en su sitio.
- **Variación entre repeticiones:** deriva suave por nº de compás (el 4º compás respira −5 %, los impares +3 %) — variación musical, no ruido.
- **Determinismo:** `mt19937(seed)`; misma semilla ⇒ mismo resultado (verificable en tests).

## 3. Layering Engine (en el Productor IA, sobre primitivas existentes)

Capas solo donde hay razón musical, construidas como pistas sampler additionales vía dispatcher:

- **KickBody:** segundo kick de cola grave/larga bajo el principal (ganancia −7 dB). Alineación de transitorios: se desplaza la capa por la diferencia de `attackMs` medida entre ambos samples (clamp ±120 ticks), para que los ataques sumen en vez de flam-enmascarar.
- **Snare+Clap:** ya presente cuando el patrón del corpus lo trae; se mantiene con clap a −3 dB.
- **Sin capas decorativas:** máximo 1 capa por rol; si no hay segundo candidato con score ≥ umbral, no se capa (declarado en el informe).

## 4. Procesamiento por rol (paleta nativa, ajustes por función)

Cadenas cortas y distintas por instrumento (nunca la misma a todo):

| Rol | Cadena | Razón |
|---|---|---|
| Kick | saturation suave (drive 4 dB, mix 0,25) | cuerpo/armónicos de época sin EDM |
| Snare | transient-shaper (attack +18, sustain −10) | chasquido sin volumen extra |
| Clap | compressor rápido (attack 3 ms) | pega la capa con el snare |
| Hats/Shaker | eq: corte de graves (hpFreq 250) | limpiar la mezcla |
| Bass | compressor (release al tempo) | pegamento sub sin bombeo |
| Chords | chorus (existente) | identidad de época |
| Lead | compressor (existente) | presencia |

Sin "degradación vintage" global: nada de filtros de paso-bajo indiscriminados ni emulación de cinta como disfraz.

## 5. Generaciones comparativas (§8 del encargo)

`reggaeton_producer.py --phase7 {baseline|sound|groove|full}` produce, sobre el mismo arreglo KB y la misma biblioteca:

1. `baseline` — como la entrega anterior (KB + selección local).
2. `sound` — selección final con `sound.analyze_samples` (rasgos del motor) + clasificación por función.
3. `groove` — baseline + `midi.groove_humanize` en pistas de batería (semillas por rol).
4. `full` — sound + groove + capas (KickBody/Snare-Clap reforzado) + procesamiento por rol.

Cada generación guarda WAV, proyecto editable e informe. La comparación se documenta con `music.evaluate`, crest/bandas/transitorios medidos en Python y energía por sección, declarando que las métricas no sustituyen la escucha.

## 6. Compatibilidad

Comandos nuevos son aditivos (`sound.analyze_samples`, `midi.groove_humanize`); no se modifican los existentes ni el corpus. Todo persiste en el proyecto (notas, efectos, ganancias) y es editable en GUI.
