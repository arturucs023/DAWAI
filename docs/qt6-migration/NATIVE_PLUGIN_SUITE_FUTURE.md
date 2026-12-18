# NATIVE_PLUGIN_SUITE_FUTURE — Suite nativa profesional y procesamiento vocal (futuro)

- **Fecha:** 2026-12-18
- **Estado:** **línea futura / hoja de ruta. No implementado en 2B.4.** En 2B.4 solo existe la base mínima `dawdsp` (`DspPrimitives`) y nodos de referencia de `dawgraph`; no hay suite profesional, Vocal Tune ni plugins nativos exportables.
- **Objetivo futuro:** construir una suite propia de dispositivos nativos de calidad profesional sobre `dawdsp`, contratos universales de parámetros y el runtime de grafos, con paridad programática para agentes. Inspirarse funcionalmente en herramientas profesionales existentes sin copiar código, algoritmos propietarios, marcas, interfaces ni activos.

---

## 1. Dispositivos candidatos (futuro)

| Dispositivo | Capacidades objetivo futuras |
|---|---|
| Parametric EQ | Bandas configurables (frecuencia/Q/ganancia/tipo), respuesta en frecuencia real, automatización, oversampling/calidad según diseño, A/B, bypass. |
| Dynamic EQ | EQ dependiente de nivel con sidechain, threshold/rango/attack/release, respuesta y reducción medidas. |
| Compressor | Threshold, ratio, knee, attack, release, lookahead, makeup, detector RMS/peak, sidechain, GR real, PDC si aplica. |
| Multiband Compressor | Bandas con filtros reales, compresión independiente, suma con fase/PDC coherente. |
| True Peak Limiter | Lookahead real, ceiling true-peak, release, oversampling, latencia declarada/PDC, medición de true peak conforme a método documentado. |
| Saturation / Tape | Modelos/configurables de saturación, drive/mix/tone, control de aliasing/oversampling, compensación de latencia si aplica. |
| De-Esser | Detección de banda(s) sibilante, threshold/rango/ataque/release, modo split/broadband, sidechain opcional. |
| Gate / Expander | Threshold, rango, ataque, hold, release, histéresis, sidechain, reducción suave. |
| Reverb | Algoritmo propio (FDN/convolution con recursos licenciados si se aprueba), predelay, tamaño/decay/damping/width/mix, latencia declarada si aplica. |
| Delay | Tiempo/feedback/mezcla/filtros, sincronización si hay tempo map, creativo (vía seca sin retardo) y/o compensable según modo. |
| Pitch Shifter | Algoritmo propio con preservación de formantes opcional, offline/online, latencia declarada; no copiar implementaciones propietarias. |
| Vocal Tune (provisional) | Corrección tonal monofónica: detección de pitch con confianza, escala/tonalidad, retune speed, correction amount, humanize, preservación de formantes, vibrato/transiciones, modos natural/creativo, offline/baja latencia cuando sea viable, automatización y edición manual (ver `VOCAL_PRODUCTION_ARCHITECTURE.md`). |
| Spectrum Analyzer | FFT real con ventanas/resolución documentadas, agregación temporal fuera de RT, visualización/JSON estructurado; no ejecutar FFT costoso en callback RT. |
| Stereo Analyzer | Correlación, mid/side, balance/width, fase; medición real por bloques/telemetría acotada. |
| Loudness Meter | LUFS momentary/short-term/integrated/LRA y true peak BS.1770 reutilizando/consolidando `Loudness` existente. |
| Oscilloscope | Captura de señal real mediante ring SPSC acotado/decimado, sin bloquear RT. |

---

## 2. Requisitos arquitectónicos futuros

- **Base común `dawdsp`:** procesadores preparables (`prepare`) con buffers preasignados, procesado por muestras/bloques sin allocs/locks/IO en RT, `process`, `reset`, liberación fuera de RT; estado opaco serializable; parámetros con unidades/rangos/escalas y docs.
- **Contrato de parámetros universal:** reutilizar `ParamDescriptor` (unidades, rango, default, enum, normalización, automatizable/modulable, smoothing, safety clamp) y el Parameter Runtime de grafos; no crear controles con números normalizados sin significado.
- **Compatibilidad funcional:** sidechain como puerto/semántica explícita, oversampling/lookahead con latencia declarada y PDC, automatización/modulación, presets versionados, análisis estructurado, comparación A/B, bypass y procesamiento offline.
- **Metodología de coste:** incluir estimación de coste/CPU solo cuando exista medición validada por tipo/tamaño de bloque/sample rate; no inventar métricas.
- **Exportación futura VST3/CLAP:** evaluar/registrar como ampliación futura la exportación de dispositivos encapsulados como plugins VST3/CLAP (reutilizando SDKs vendorizados y revisando licencias/empaquetado). No se implementa ni se promete en 2B.4.
- **Calidad y honestidad:** no afirmar equivalencia con FabFilter, iZotope, Waves, Melodyne, Auto-Tune u otros fabricantes sin pruebas objetivas/escucha; no copiar algoritmos propietarios ni assets; documentar limitaciones y latencias reales.
- **Seguridad/licencias:** plugins de terceros y modelos futuros requieren revisión de licencia, aislamiento/estabilidad y consentimiento; los plugins externos no se consideran RT-safe universalmente.

---

## 3. Fases y relación con el roadmap

- **2B.4 (actual):** `dawdsp` mínimo, `dawgraph` con nodos de referencia, analyzer passthrough Peak/RMS, sin suite profesional.
- **2B.6 / 2B.7 (futuras, requieren aprobación):** consolidar `dawdsp`, migrar efectos/instrumentos necesarios para FX/Sound Grid, nodos reales y polifonía; no suite completa.
- **Fase 9:** Musical/Sound/Vocal Intelligence; análisis estructurado y comparación iterativa.
- **Fase 10:** Native Plugin Suite profesional y procesamiento vocal (Vocal Tune, dinámica/EQ/reverb/delay/etc. y herramientas de análisis).
- **Fases 11–12:** SDK de dispositivos/extensiones, optimización, estabilidad y distribución.
- **Ampliaciones futuras registradas (no autorizadas):** Vocal Pitch Editor, Vocal Alignment, restauración espectral avanzada, comping avanzado, exportación de dispositivos personalizados como plugins.

---

## 4. Pruebas futuras (no ejecutadas en 2B.4)

- Tests de señal conocida por dispositivo (impulsos, senos, barridos, ruido, señales dinámicas) contra valores esperados calculados independientemente, tolerancias justificadas.
- Medición de latencia/PDC, true peak/oversampling, aliasing, respuesta en frecuencia, reducción de ganancia, distorsión, estabilidad con extremos.
- Detección de aliasing/oversampling y comparación A/B; rendimiento por block size/sample rate; cero allocs/locks en RT.
- Vocal Tune: señales sintéticas con frecuencia/vibrato/transiciones conocidas, cents de corrección, preservación de formantes, naturalidad subjetiva con escucha humana.
- Compatibilidad de presets/parámetros, automatización/modulación, sidechain, latencias dinámicas y exportación offline.
- Si se explora exportación VST3/CLAP, pruebas con hosts/fixtures propios; no certificar plugins comerciales.
