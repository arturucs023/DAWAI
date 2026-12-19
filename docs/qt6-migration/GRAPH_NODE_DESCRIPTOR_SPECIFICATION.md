# GRAPH_NODE_DESCRIPTOR_SPECIFICATION — Puertos, parámetros y descriptores (Fase 2B.4)

> **Actualizacion Fase 2B.6 (2026-12-19):** FX Grid implementado y pendiente de aprobacion explicita: 26 comandos `fxgrid.*` (206 totales), dispositivo insertable con grafo `dawgraph` dominio Fx, 18 efectos migrados a `dawdsp` con paridad, PDC, macros, presets v1, UI Qt reutilizando GraphCanvas, Live Follow `EditorTarget::FxGrid`, evidencia en `PHASE_2B6_REPORT.md`, `FX_GRID_*.md` y `phase2b6/`. Las afirmaciones anteriores de este documento sobre FX Grid como contrato futuro quedan supersedidas por esta addenda. Sound Grid (2B.7), 2B.8-2B.10 y Fase 3 siguen sin iniciar.

- **Fecha:** 2026-12-18
- **Estado:** implementado en `src/graph/NodeRegistry.{hpp,cpp}`, `src/graph/BuiltinNodes.cpp` y `src/graph/GraphApi.cpp`.
- **Regla de seguridad:** los descriptores son **datos puros**. Un JSON de grafo/preset/descriptor nunca registra tipos, no ejecuta código y no carga plugins/librerías. El único punto de registro C++ es `NodeRegistry::registerDescriptor()`; un descriptor externo sin runtime real (`runtimeAvailable=false`) es rechazado por la validación (`GRAPH_RUNTIME_TYPE_UNSUPPORTED`).

---

## 1. Tipos de señal y puertos

`SignalType`: `AudioMono`, `AudioStereo`, `AudioMulti`, `Midi`, `MusicalEvent`, `Gate`, `Trigger`, `Pitch`, `Control`, `Modulation`.

Clasificación:

- **Audio/continuas**: `AudioMono` (1 canal), `AudioStereo` (2), `AudioMulti` (`channels` explícito), `Control`, `Modulation`, `Pitch` (1 valor continuo).
- **Discretas/evento**: `Midi`, `MusicalEvent`, `Gate`, `Trigger` (sin buffer float por muestra; los eventos de audio/MIDI usan listas acotadas).

Campos de `PortDescriptor`:

| Campo | Significado |
|---|---|
| `portId`, `name` | Identificador estable dentro del nodo y etiqueta legible. |
| `direction` | `input` / `output`. |
| `signalType` | Uno de los tipos anteriores. |
| `channels` | Canales de audio (`1`/`2`/`N`); `0` en señales no-audio. |
| `unit`, `minValue`, `maxValue` | Unidad y rango nominal/descriptivo (p.ej. `linear_amplitude`, `normalized`). Para audio el rango es informativo: no se recorta la señal. |
| `polarity` | `none`, `unipolar`, `bipolar`. |
| `rate` | `audio_rate`, `control_rate`, `event_rate`. |
| `scope` | `global` o `per_voice` (este último reservado para futuros grafos por voz/MPE; ningún nodo nativo 2B.4 lo usa). |
| `updateDivisor` | Frecuencia de actualización relativa (1 = por muestra/bloque; >1 reservado para subcontrol futuro). |
| `multiConnection` | `true` permite varias conexiones al mismo puerto de entrada (solo `event.*_sink` en 2B.4). |
| `defaultValue` | Valor por defecto si el puerto no está conectado y la política es `default_value`. |
| `unconnectedBehavior` | `silence` (audio → 0), `zero` (control/mod/evento → 0/vacío), `disabled`, `error` (entrada requerida), `default_value`. |
| `semantic` | Función semántica, p.ej. `"sidechain"` (`PortDescriptor::sidechain()`), sin alterar el tipo ni permitir conversiones implícitas. En 2B.4 no hay nodo sidechain de audio implementado; el contrato queda preparado. |

### 1.1 Compatibilidad (sin conversiones ambiguas)

`checkPortCompatibility(outPort, inPort)`:

- Debe ser `output → input`.
- Mismo `SignalType` y mismo número de canales de audio (`AudioMulti` exige igual `channels`).
- Cualquier otro caso devuelve `IncompatibleType` o `IncompatibleChannels` y el validador emite `GRAPH_INCOMPATIBLE_PORTS` con detalles de tipos/canales.

**No hay conversión automática.** Los casos compatibles habituales se resuelven con adaptadores explícitos y documentados:

| Adaptador | Conversión determinista |
|---|---|
| `adapter.mono_to_stereo` | `outL = outR = in` a unidad. |
| `adapter.stereo_to_mono` | `out = 0.5 * (L + R)`. |
| `adapter.control_to_modulation` | `out = 2 * clamp(in, 0, 1) - 1`; sin conexión usa `0.5` → `0`. |

`AudioMulti` está representado y validado en el modelo/registro; no existe todavía nodo nativo multicanal. `Gate`/`Trigger`/`Pitch` existen como tipos de puerto y contrato de scope/frecuencia; no hay nodos nativos que los emitan/consuman en 2B.4.

---

## 2. Parámetros universales

`ParamDescriptor`:

| Campo | Significado |
|---|---|
| `paramId`, `name` | Identificador/etiqueta. |
| `type` | `float`, `integer`, `boolean`, `enum`. |
| `unit` | Unidad física/semántica: `dB`, `Hz`, `ms`, `cycles`, `linear_amplitude`, `normalized`, `samples`, `midi_note`, `velocity`, `channel`, etc. |
| `minValue`, `maxValue` | Rango físico real (inclusive). |
| `defaultValue` | Valor tipado (`number`/`integer`/`boolean`/`string`). |
| `step` | Paso sugerido (los parámetros continuos pueden usar 0). |
| `scale` | `linear` o `logarithmic` (log exige `min>0` y `max>min`). |
| `enumValues` | Lista `{value,label}` para enums. |
| `automatable` | Permite lane de automatización. |
| `modulable` | Permite entrada de modulación en el nodo. |
| `modulationDepth` | Unidades reales sumadas por una señal `Modulation` normalizada en `[-1,1]`. |
| `smoothingMs` | Constante de tiempo del suavizado exponencial por muestra (0 = directo). |
| `requiresRecompile` | Parámetro estructural: cambiarlo en caliente se rechaza; requiere recompilar/publicar. |

### 2.1 Normalización y clamp

- **Float/Integer:** `t = clamp(real, min, max)`; lineal `(t-min)/(max-min)`; logarítmico `log(t/min)/log(max/min)`. La inversa aplica la fórmula opuesta y clamp; en enteros redondea al entero más próximo.
- **Boolean:** normalizado `0/1`; `denormalize(n) = n >= 0.5`.
- **Enum:** índice `0..N-1`; normalizado `idx/(N-1)`, inverso `round(n*(N-1))`.
- **Validación:** tipo debe coincidir; NaN/Inf → `GRAPH_NON_FINITE_PARAMETER`; fuera de rango → `GRAPH_PARAMETER_OUT_OF_RANGE`; enum desconocido → `GRAPH_INVALID_ENUM_VALUE`.
- Los valores se almacenan y muestran en **unidades físicas** (no solo normalizados); los agentes pueden consultar unidad, rango, defecto y escala en el descriptor JSON.

### 2.2 Valor base, automatización, modulación, valor efectivo y suavizado

Orden de combinación en `GraphRuntime` (`Context::paramReal`):

1. `base`: último valor explícito (modelo o cola SPSC aplicada en frontera de bloque).
2. `automated`: si existe lane no vacía para ese parámetro, sustituye a `base`; interpolación lineal o `step` evaluada en la muestra absoluta.
3. `preMod = automated` si hay lane, si no `base`.
4. `modulation`: si `modulable` y el nodo pasa una señal normalizada `m`, `preMod + clamp(m,-1,1) * modulationDepth`.
5. `target = clamp(..., minValue, maxValue)` (en el tipo del parámetro).
6. **Suavizado:** si `smoothingMs > 0`, `SmoothedValue` aplica un polo por muestra con `alpha = 1 - exp(-1/(tau*sr))`, con snap cuando la diferencia es despreciable; si es 0, salida directa.
7. Ese valor suavizado es el **valor efectivo** devuelto al nodo.

La automatización y la modulación se evalúan **por muestra** para los parámetros que el nodo consulta por muestra (p.ej. `gainDb` en `dsp.gain`). Los parámetros estructurales (`requiresRecompile`) no son automatizables/modulables y se leen una vez al preparar. Los cambios enviados por `stageParameterChange` se aplican en la frontera del siguiente bloque y luego pasan por el suavizado del parámetro. No se afirma precisión sample-accurate para parámetros que un nodo evalúe solo por bloque.

### 2.3 Restricciones de seguridad

- Clamp obligatorio al rango del descriptor.
- Modulación solo en parámetros `modulable` con `modulationDepth >= 0`; los no-numéricos no son modulables.
- `requiresRecompile` rechaza cambios en caliente con `GRAPH_PARAM_REQUIRES_RECOMPILE`.
- Los valores de automatización se validan en carga/validación (finitos, rango, orden temporal estricto).

---

## 3. Descriptor de nodo y JSON versionado

`NodeDescriptor`:

- `typeId` estable (p.ej. `dsp.gain`), `version` (`typeVersion`), `name`, `category`, `description`.
- `ports[]` (`PortDescriptor`), `parameters[]` (`ParamDescriptor`).
- `capabilities[]`: p.ej. `audio`, `events`, `source`, `sink`, `realtime`, `offline`, `automation`, `modulation`, `bypass`, `pdc`, `latency`, `analyzer`, `passthrough`, `telemetry`, `adapter`.
- `supportsBypass`, `bypassBehavior` (`not_supported`, `pass_through_primary_input_to_output`, `pass_through_zero_latency`).
- `latency`: `{mode: fixed_zero | param_latency_samples, paramId, fixedSamples, unit:"samples"}`.
- `requirements`, `restrictions`, `runtimeAvailable` (siempre `true` para los 23 tipos nativos; `false` para descriptores externos sin runtime).
- `estimatedCost`: `null`. No se publica una estimación de coste porque 2B.4 no tiene una metodología validada por nodo; los benchmarks reales están en evidencia.

Representación JSON (`descriptorSchemaVersion: 1`):

```json
{
  "descriptorSchemaVersion": 1,
  "typeId": "dsp.gain",
  "typeVersion": 1,
  "name": "Gain",
  "category": "DSP",
  "description": "...",
  "ports": [
    {"portId":"in","name":"In","direction":"input","signalType":"audio_stereo","channels":2,
     "unit":"linear_amplitude","minValue":-1,"maxValue":1,"polarity":"bipolar","rate":"audio_rate",
     "scope":"global","updateDivisor":1,"multiConnection":false,"defaultValue":0,
     "unconnectedBehavior":"silence","semantic":""},
    {"portId":"gainMod","direction":"input","signalType":"modulation","channels":0,"unit":"normalized",
     "minValue":-1,"maxValue":1,"polarity":"bipolar","rate":"control_rate",
     "unconnectedBehavior":"zero"},
    {"portId":"out","direction":"output","signalType":"audio_stereo","channels":2}
  ],
  "parameters": [
    {"paramId":"gainDb","name":"Gain","type":"float","unit":"dB","minValue":-60,"maxValue":24,
     "defaultValue":0,"step":0,"scale":"linear","enumValues":[],
     "automatable":true,"modulable":true,"modulationDepth":12,"smoothingMs":5,"requiresRecompile":false}
  ],
  "capabilities": ["audio","realtime","offline","automation","modulation","bypass"],
  "supportsBypass": true,
  "bypassBehavior": "pass_through_primary_input_to_output",
  "latency": {"mode":"fixed_zero","paramId":"","fixedSamples":0,"unit":"samples"},
  "requirements": [],
  "restrictions": [],
  "runtimeAvailable": true,
  "estimatedCost": null
}
```

### 3.1 Consulta programática

- C++: `NodeRegistry::find(typeId, version)`, `list()`, `listJson(offset, limit, totalOut)`, `describeJson(typeId, version)`.
- API JSON de lectura: `graph.list_types` (paginado, `limit` máx. 100), `graph.describe_type`.
- `graph.describe` devuelve documento + recuentos + validación; `graph.validate`, `graph.compile` y `graph.inspect` ejecutan realmente validación/compilación/inspección. Ver `GraphApi.cpp`.

---

## 4. Catálogo de tipos nativos 2B.4 (23)

Todas las entradas están registradas con `version=1` y `runtimeAvailable=true`.

| `typeId` | Categoría | Puertos (E/S) | Parámetros (unidad, rango, defecto, notas) |
|---|---|---|---|
| `io.audio_input` | I/O | `out: AudioStereo` | — |
| `io.audio_input_mono` | I/O | `out: AudioMono` | — (si no hay entrada mono, usa canal izquierdo de la estéreo) |
| `io.audio_output` | I/O | `in: AudioStereo` | — (varias salidas se suman en el master del runtime) |
| `signal.sine` | Source | `out: AudioStereo` | `frequencyHz` Hz 1..20000 (440, log, automatizable); `amplitude` 0..1 (0.5, automatizable); `phase` cycles 0..1 (0, estructural) |
| `signal.constant` | Source | `out: AudioStereo` | `value` linear_amplitude -1..1 (0, automatizable) |
| `dsp.gain` | DSP | E `in: AudioStereo`, `gainMod: Modulation` (zero); S `out: AudioStereo` | `gainDb` dB -60..24 (0, automatizable, modulable, depth 12 dB, smoothing 5 ms) |
| `dsp.gain_mono` | DSP | E `in: AudioMono`, `gainMod`; S `out: AudioMono` | igual que `dsp.gain` |
| `dsp.mixer` | DSP | E `in1..in4: AudioStereo` (silencio); S `out: AudioStereo` | — |
| `dsp.mixer_mono` | DSP | E `in1..in4: AudioMono`; S `out: AudioMono` | — |
| `dsp.splitter` | DSP | E `in: AudioStereo`; S `a,b: AudioStereo` | — |
| `dsp.splitter_mono` | DSP | E `in: AudioMono`; S `a,b: AudioMono` | — |
| `dsp.delay` | DSP/Time | E `in`; S `out: AudioStereo` | `delayMs` ms 0..2000 (250, automatizable); `feedback` 0..0.95 (0.3, automatizable); `mix` 0..1 (0.3, automatizable); latencia PDC 0; bypass pass-through |
| `dsp.lookahead_gain` | DSP/Latency | E `in`; S `out: AudioStereo` | `gainDb` dB -60..24 (0, automatizable, smoothing 0); `latencySamples` samples 0..4800 (64, entero, estructural); latencia dinámica por parámetro; bypass elimina latencia |
| `analysis.passthrough` | Analysis | E `in`; S `out: AudioStereo` | —; Peak/RMS reales por bloque en telemetría ligera; bypass copia sin analizar |
| `control.source` | Control | S `out: Control` [0,1] | `value` normalized 0..1 (0.5, automatizable) |
| `control.lfo` | Modulation | S `out: Modulation` [-1,1] | `rateHz` Hz 0.01..100 (1, log, automatizable); `depth` 0..1 (1, automatizable, smoothing 10 ms); `phase` cycles 0..1 (0, estructural) |
| `adapter.mono_to_stereo` | Adapter | E `in: AudioMono`; S `out: AudioStereo` | — |
| `adapter.stereo_to_mono` | Adapter | E `in: AudioStereo`; S `out: AudioMono` | — |
| `adapter.control_to_modulation` | Adapter | E `in: Control` (default 0.5); S `out: Modulation` | — |
| `event.midi_source` | Event | S `midi: Midi` | `intervalSamples` int 2..192000 (480); `gateSamples` int 1..192000 (240, se limita a interval-1 en runtime); `note` int 0..127 (60); `velocity` int 1..127 (100); `channel` int 0..15 (0); todos estructurales |
| `event.musical_source` | Event | S `events: MusicalEvent` | mismos parámetros estructurales que `event.midi_source` |
| `event.midi_sink` | Event | E `midi: Midi` (`multiConnection=true`) | —; buffer acotado, política overflow observable y recuperación de NoteOff |
| `event.musical_sink` | Event | E `events: MusicalEvent` (`multiConnection=true`) | — |

**Nota:** `event.*` son parámetros estructurales: cambiarlos en caliente mediante `stageParameterChange` devuelve `GRAPH_PARAM_REQUIRES_RECOMPILE`; se cambian editando el modelo y publicando un nuevo plan. `signal.sine.phase`, `control.lfo.phase` y `dsp.lookahead_gain.latencySamples` también son estructurales.

---

## 5. Limitaciones y extensiones previstas

- No hay todavía descriptores para efectos nativos existentes (EQ, compresor, reverb...), plugins VST3/CLAP, sidechain/audio multi, polifonía ni síntesis avanzada. Se incorporarán en 2B.6/2B.7 con implementación real y pruebas; no se publican descriptores vacíos.
- Los contratos MPE/expresión por nota se preparan con `scope: per_voice` e IDs estables de nodo/puerto/parámetro; no hay soporte MPE completo en 2B.4.
- Los descriptores JSON de agentes podrán crecer de forma aditiva con nuevos campos versionados; un consumidor debe ignorar campos desconocidos que no comprenda y comprobar `descriptorSchemaVersion`.

---

## Actualizacion Fase 2B.6 (2026-12-19)

Los descriptores FX incluyen latencia declarada (`fixedLatencyMs`, `latencyParamIsMilliseconds`), `description` semantica por parametro, `enumValues` y `restrictions`; `fxgrid.describe_node_type` los publica completos.

- Evidencia principal: `PHASE_2B6_REPORT.md`, `PHASE_2B6_INITIAL_AUDIT.md`, `LEARNING_GUIDE_PHASE_2B6.md`, `FX_GRID_ARCHITECTURE.md`, `FX_GRID_COMMANDS_SPECIFICATION.md`, `FX_GRID_RUNTIME_AND_LATENCY.md`, `FX_GRID_DSP_PARITY.md`, `FX_GRID_PRESETS_AND_MACROS.md`, `FX_GRID_NODE_LIBRARY.md`, `FX_GRID_UX.md`, `FX_GRID_RT_SAFETY.md`, `PLUGIN_GRID_INTEGRATION.md`, `FX_GRID_TESTING_AND_EVIDENCE.md` y `phase2b6/`.
