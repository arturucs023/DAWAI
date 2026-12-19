# MODULAR_DSP_ARCHITECTURE — Infraestructura DSP compartida (Fase 2B.4)

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Fecha:** 2026-12-18
- **Estado:** base mínima `dawdsp` implementada y usada por los nodos nativos de `dawgraph`. **No** se han migrado los 18 efectos internos, `EffectChain`, los instrumentos nativos ni los hosts VST3/CLAP. La suite nativa profesional y Vocal Tune son líneas futuras (Fase 10).
- **Código:** `src/dsp/DspPrimitives.{hpp,cpp}`, consumido por `src/graph/BuiltinNodes.cpp`.

---

## 1. Objetivo y principio de no duplicación

La Fase 2B.4 necesitaba validar el motor de grafos con DSP real sin reescribir el motor legacy ni duplicar la implementación de los efectos existentes. Por eso:

- `dawdsp` contiene solo **primitivas acotadas** que el runtime de grafos necesita y que no existían como unidades independientes reutilizables: conversión dB↔lineal, saneado de muestras no finitas/subnormales, línea de retardo circular preasignada, oscilador senoidal, suavizado exponencial de parámetro y medición de bloque Peak/sumSquares.
- Los 18 efectos de `src/audio/Effects.*` siguen intactos en el camino legacy (`EffectChain`, `BlockRenderer`). No se afirma paridad numérica ni equivalencia con ellos; su extracción/adaptación a `dawdsp` corresponde a 2B.6/Fase 10.
- Los nodos de grafo implementan únicamente su lógica mínima específica (ganancia, mezcla, delay creativo con feedback, delay de latencia, adaptadores, fuentes, eventos, analyzer passthrough) sobre esas primitivas.

---

## 2. Primitivas implementadas

| Primitiva | Contrato | Uso en nodos | Notas RT |
|---|---|---|---|
| `dbToLinear(db)` / `linearToDb(linear)` | Conversión determinista; `dbToLinear` devuelve 0 para no finito. | `dsp.gain` | Sin estado. |
| `sanitizeSample(float&)` | NaN/Inf → 0 (devuelve `true`); subnormal → 0 (devuelve `true`); finito normal intacto. | Inputs, adaptadores, ganancia, mixer, delay, analyzer | No recorta ni oculta clipping o crecimiento finito. |
| `DelayLine` | `prepare(maxDelay, channels)` asigna; `read(ch, delay)` / `write(ch, value)` / `advance()` / `reset()`. Retardo causal ≥1 muestra. | `dsp.delay`, `dsp.lookahead_gain`, líneas de PDC del runtime | Buffer circular preasignado; sin allocs en lectura/escritura. |
| `SineOscillator` | Fase en ciclos, `prepare(sr, phaseInicial)`, `next(freqHz)`, `reset()`. | `signal.sine` | Estado de fase mutable; se reinicia en `reset()`/nuevo plan. |
| `SmoothedValue` | `configure(sr, smoothingMs)` calcula `alpha = 1 - exp(-1/(tau*sr))`; `process(target)` aplica un polo por muestra y hace snap cuando la diferencia es despreciable. | Parameter Runtime de `dsp.gain`, `control.lfo.depth` | Evita saltos; `smoothingMs=0` es directo. |
| `measureBlock` | Peak, suma de cuadrados, muestras y no finitos de un bloque interleaved sin modificar la señal. | Utilidad de análisis/verificación | No asigna memoria. |

## 3. Procesadores de nodo construidos sobre `dawdsp`

| Nodo | Implementación efectiva |
|---|---|
| `dsp.gain` / `dsp.gain_mono` | Ganancia lineal `dbToLinear(gainDb)` con modulación opcional en puerto `gainMod` (señal `Modulation`), suavizado de 5 ms por parámetro e implementación de bypass pass-through. Fast path cuando el parámetro es estable en el bloque. |
| `dsp.delay` | `DelayLine` estéreo de capacidad 2000 ms + 1 al `sampleRate` de `prepare`; mezcla dry/wet, feedback acotado 0..0.95; vía seca sin retardo (latencia PDC 0); bypass pass-through. `delayMs=0` se resuelve al mínimo causal de 1 muestra en la vía húmeda. |
| `dsp.lookahead_gain` | `DelayLine` estéreo del tamaño exacto `latencySamples` (0..4800, estructural) + ganancia; declara latencia efectiva (0 en bypass) para PDC. |
| `dsp.mixer` / `dsp.mixer_mono` | Suma determinista de hasta 4 entradas; entradas sin conexión = silencio; suma en double y convierte a float con saneado. |
| `dsp.splitter` / `dsp.splitter_mono` | Copia idéntica a dos salidas. |
| `signal.sine` | `SineOscillator` con frecuencia/amplitud automatizables y fase inicial estructural; salida estéreo (mismo valor en L/R). |
| `signal.constant` | Nivel DC estéreo con parámetro `value` automatizable. |
| `control.source` | Señal `Control` normalizada [0,1] constante/automatizable. |
| `control.lfo` | LFO senoidal con `rateHz`, `depth` (suavizado 10 ms) y fase inicial estructural; emite `Modulation` bipolar [-1,1]. |
| Adaptadores | `mono_to_stereo` (duplica), `stereo_to_mono` (0.5·(L+R)), `control_to_modulation` (2·clamp(x,0,1)−1, sin conexión 0.5→0). |
| `analysis.passthrough` | Copia exacta de señal finita normal; calcula Peak y RMS acumulados en átomos por bloque para telemetría fuera del camino de audio. No es un analizador FFT/loudness/estéreo completo. |
| Nodos de evento | No usan `dawdsp`; generan/consumen `MidiEvent` con offsets de muestra y recuperación de NoteOff en overflow. |

---

## 4. Requisitos RT y responsabilidades futuras

- Toda asignación de memoria de un procesador ocurre en `prepare()` o en `GraphRuntime::prepare()` (fuera del callback). `reset()`/`process()` no asignan.
- El callback del runtime no toma locks; el estado compartido con control usa la cola SPSC de parámetros y `SnapshotChannel` para planes.
- Los nodos no abren archivos, no cargan librerías, no hacen JSON/strings/IPC ni esperan otros hilos.
- La medición real de asignaciones en 2B.4 se realizó sobrescribiendo `operator new/delete` en `tst_graph` y `dawgraph-demo` y activando el contador por hilo alrededor de `poll()`/`process()`: resultado **0 asignaciones / 0 liberaciones** en los escenarios medidos.
- **No se afirma que WASAPI real haya ejecutado este callback en 2B.4:** la validación usa un callback simulado en hilo de test/demo. La integración con el motor de audio en vivo pertenece a 2B.5+ y requerirá medir de nuevo.

## 5. Deuda y hoja de ruta DSP (no implementada en 2B.4)

- Extraer biquads/EQ/dinámica/delay/reverb/modulación/saturación/FFT/Loudness de `Effects.cpp` a `dawdsp` conservando paridad con tests (2B.6/Fase 10).
- Adaptar `EffectChain` y el renderer legacy para reutilizar los mismos procesadores sin romper el formato v7.
- Añadir primitivas de oversampling/PolyBLEP/filtros de estado variable para Sound Grid (2B.7).
- Implementar analizadores completos (FFT, LUFS, true peak, estéreo, pitch, transients) en `dawdsp`/módulos de análisis fuera de RT; en 2B.4 solo existe Peak/RMS ligero del analyzer passthrough y se reutiliza `Analysis`/`Loudness`/`Wav` existentes para la evidencia.
- No se ha copiado ni reimplementado ningún algoritmo propietario; la futura Native Plugin Suite se inspirará funcionalmente sin copiar código, marcas ni activos (ver `NATIVE_PLUGIN_SUITE_FUTURE.md`).

---

## Actualizacion Fase 2B.6 (2026-12-19)

Los 18 efectos legacy fueron migrados a `dawdsp` (`src/dsp/EffectsDsp.*`) y son usados por `EffectChain` y por los nodos `fx.*`; paridad numerica verificada en `tests/tst_fxgrid.cpp`.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
