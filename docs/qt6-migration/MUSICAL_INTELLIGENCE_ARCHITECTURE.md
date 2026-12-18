# MUSICAL_INTELLIGENCE_ARCHITECTURE — Musical Intelligence Engine (especificación preliminar)

- **Fecha:** 2026-12-18
- **Estado:** **especificación preliminar / línea futura (Fase 9). No implementado en 2B.4.** No existe todavía ningún motor de inteligencia musical, herramienta `analysis.*` registrada, evaluador de calidad artística ni base de conocimiento por género.
- **Motivación:** permitir que agentes sin capacidad de escuchar audio evalúen la música realmente producida por DAWAI (MIDI, audio renderizado, estructura, armonía, melodía, ritmo, interpretación, mezcla y masterización) mediante informes JSON versionados, estructurados, verificables y honestos.
- **Regla de honestidad:** distinguir siempre **hecho medido en MIDI/audio** de **estimación con confianza** e **inferencia/observación**. No inventar tonalidades, acordes, intenciones musicales ni puntuaciones subjetivas. La escucha humana seguirá siendo una forma importante de validación.

---

## 1. Alcance y no alcance

En alcance futuro:

- Analizar proyecto, pistas, clips, regiones, notas MIDI, audio renderizado, mezcla y master.
- Producir informes JSON con referencias exactas a revisión/hash de proyecto/audio, configuración y versión de analizadores.
- Niveles de profundidad seleccionables para no consumir tokens innecesarios: `Summary`, `Detailed`, `Regional`, `Deep Analysis`.
- Caché local, invalidación por dependencias/revisión/hash y análisis incremental.
- Comparaciones antes/después entre dos snapshots/renders.
- Ciclo iterativo de producción asistido por agentes (render → analizar → corregir → re-render → comparar).

Fuera de alcance de esta especificación:

- Implementar el motor ahora o durante 2B.4.
- Certificar calidad artística o sustituir al oído humano.
- Usar un proveedor LLM concreto como requisito; el motor es local/model-agnostic y devuelve JSON consumible por cualquier agente.
- Analizadores propietarios o datasets/estilos obligatorios.

---

## 2. Capacidades futuras y estado real 2B.4

| Capacidad | Estado 2B.4 | Base reutilizable existente |
|---|---|---|
| Métricas básicas de señal/WAV | **Parcial**: `analysis.passthrough` Peak/RMS en runtime; demo usa `daw::audio::analyzeWav` (pico, RMS, LUFS BS.1770, true peak, FFT dominante, clipping) sobre WAV exportado. | `Loudness.cpp`, `Analysis.cpp`, `Wav.cpp`; primitivas `dawdsp`. |
| Análisis musical desde MIDI | **No implementado como informe estructurado futuro**; existen `music.evaluate`/tutor por reglas heredados, no son este motor. | Modelo `Project`/`MidiClip`/`MidiNote`, automatización, markers/regiones. |
| Armonía/melodía/ritmo/estructura/interpretación | **No implementado.** | Futuro sobre MIDI + audio + tempo map (pendiente). |
| Mezcla/masterización (balance, enmascaramiento, dinámica, loudness, estéreo) | **No implementado como motor**; solo métricas WAV puntuales en demo. | `AudioFile`, `Analysis`, `Loudness`, futuras mediciones en `dawdsp`. |
| Herramientas `analysis.*` | **No registradas** (no hay herramientas ficticias). | Contratos descritos en secciones 6 y 7. |
| Corrección iterativa automática | **No implementada.** | Ciclo documentado en sección 5; requiere herramientas reales y autorización. |

---

## 3. Esquema JSON de informe (futuro `analysisSchemaVersion: 1`)

Un informe debe ser autocontenido y verificable. Campos propuestos (nombres orientativos; se fijarán al implementar Fase 9 con tests de esquema):

```json
{
  "analysisSchemaVersion": 1,
  "analysisId": "an_...",
  "analyzer": {"name": "dawai.musical_intelligence", "version": "0.x.y"},
  "project": {"projectId": "...", "projectRevision": 42},
  "audio": {
    "sourceKind": "render|track|clip|region",
    "pathOrHash": "sha256:...",
    "sampleRate": 48000,
    "channels": 2,
    "durationSeconds": 12.345,
    "frames": 592560
  },
  "config": {"depth": "summary|detailed|regional|deep", "analyzers": ["..."], "language": "..."},
  "dependencies": [
    {"kind": "projectRevision", "value": 42},
    {"kind": "track", "id": 2, "hash": "..."},
    {"kind": "clip", "id": 7, "hash": "..."},
    {"kind": "audio", "hash": "sha256:..."},
    {"kind": "tempoMap", "hash": "..."}
  ],
  "units": {"time": ["ticks", "samples", "seconds"], "pitch": ["midi_note", "cents"], "gain": ["dB", "linear"], "loudness": "LUFS"},
  "timebase": {"ppq": 960, "tempoBpmAtStart": 120.0, "sampleRate": 48000},
  "scope": {
    "entities": [{"kind": "track", "trackId": 2}, {"kind": "clip", "trackId": 2, "clipId": 7}],
    "startTick": 0, "endTick": 3840,
    "startSample": 0, "endSample": 96000,
    "startSeconds": 0.0, "endSeconds": 2.0
  },
  "summary": {
    "factual": {},
    "estimates": [],
    "limitations": [],
    "observations": []
  },
  "objectiveMetrics": [
    {"id": "peak_dbfs", "value": -3.2, "unit": "dBFS", "source": "measured_audio", "scope": "master", "confidence": 1.0,
     "method": "sample_peak", "analyzerVersion": "1"}
  ],
  "estimates": [
    {"id": "key", "value": "C major", "source": "estimated_from_midi_and_audio", "confidence": 0.72,
     "alternatives": [{"value": "A minor", "confidence": 0.2}], "method": "...", "limitations": []}
  ],
  "regions": [
    {"id": "region_1", "startTick": 0, "endTick": 3840, "startSeconds": 0.0, "endSeconds": 2.0,
     "metrics": [], "estimates": [], "observations": []}
  ],
  "observations": [
    {"id": "obs_1", "severity": "info|warning|technical", "scope": {"kind": "track", "trackId": 2},
     "time": {"startSeconds": 1.2, "endSeconds": 1.4}, "fact": "...", "confidence": 1.0, "method": "..."}
  ],
  "limitations": ["..."]
}
```

Reglas:

- `projectRevision` y hashes identifican exactamente qué versión se analizó; un informe de una revisión/audio anterior no se considera vigente sin revalidar dependencias.
- Toda métrica incluye unidad, método, procedencia (`measured_audio`, `measured_midi`, `estimated`, `inferred`) y confianza cuando sea estimación.
- Las referencias temporales se expresan consistentemente en ticks, muestras y segundos dentro del mismo `timebase`/`sampleRate`; no se mezclan unidades sin declararlas.
- Las observaciones localizadas usan IDs estables de pista/clip/región/nota y rangos temporales; no índices de fila QML.
- Los campos desconocidos/no disponibles se omiten o se marcan `null` con motivo; nunca se rellenan con valores inventados.

---

## 4. Niveles de profundidad y presupuesto de tokens

1. **Summary:** resumen compacto (unidades, duración, métricas clave, alertas técnicas, limitaciones); pensado para decidir siguientes pasos.
2. **Detailed:** métricas globales y por pista/sección, estimaciones con confianza y observaciones; sin volcar eventos nota a nota.
3. **Regional:** métricas y observaciones por regiones/compases/frases; solo regiones solicitadas o anómalas.
4. **Deep Analysis:** análisis costoso detallado (por nota, espectrograma/bandas, alineación, comparaciones finas) bajo petición explícita y como job cancelable.

Los resultados deben ser paginados/filtrables y compactos por defecto; los agentes piden detalle solo para entidades candidatas.

---

## 5. Caché, invalidación y ciclo de producción iterativa

- **Caché local reconstruible** por clave `(analysisId lógico, analyzerVersion, configHash, dependencyHashes)`. Se puede borrar/regenerar; nunca sustituye a los archivos originales del usuario.
- **Invalidación:** cambio de revisión del proyecto, edición de pista/clip/nota, cambio de tempo map, re-render con hash distinto o cambio de versión/config de analizador invalida las partes dependientes. Un informe caducado debe marcarse como tal, no presentarse como vigente.
- **Análisis incremental:** reutilizar resultados de pistas/clips no modificados; recalcular solo dependencias afectadas.
- **Ciclo de producción asistido (futuro):**
  1. El agente compone o modifica el proyecto (por comandos autorizados, con revisión/undo).
  2. DAWAI renderiza la sección relevante (WAV real; offline).
  3. Los analizadores obtienen información real (MIDI + audio) fuera de hilos GUI/RT.
  4. Se genera un informe JSON estructurado y versionado.
  5. El agente interpreta los resultados (sin necesidad de escuchar; puede razonar sobre métricas/estimaciones con sus limitaciones).
  6. Propone o ejecuta correcciones autorizadas (con dry-run/aprobación según permisos).
  7. DAWAI renderiza de nuevo.
  8. Se comparan resultados (`analysis.compare`, antes/después con mismas condiciones).
  9. El agente decide si continuar, detenerse o pedir escucha humana.
- El ciclo no se implementa en 2B.4; no se registran herramientas `analysis.*` hasta que existan analizadores reales y contratos probados (Fase 9/2B.8+).

---

## 6. Herramientas futuras (propuestas, NO registradas)

`analysis.project`, `analysis.track`, `analysis.clip`, `analysis.region`, `analysis.melody`, `analysis.harmony`, `analysis.rhythm`, `analysis.structure`, `analysis.performance`, `analysis.spectrum`, `analysis.dynamics`, `analysis.mix`, `analysis.compare`, `analysis.reference`.

Requisitos de contrato futuro:

- JSON Schema versionado; unidades, confianza, procedencia, limitaciones.
- Entrada por IDs estables (`trackId`, `clipId`, etc.) y revisión esperada; nunca coordenadas de UI.
- Lectura con permiso `read`; análisis de archivos/exportaciones respeta grants de rutas existentes.
- Jobs cancelables para análisis profundos; caché y resultados compactos/paginados.
- Simulación/dry-run cuando una operación pudiera derivar en cambios; ninguna herramienta de análisis muta el proyecto por sí sola.
- Comparaciones antes/después con el mismo `analyzerVersion`, configuración y condiciones de render; diferencias atribuibles a cambios reales.

---

## 7. Separación entre técnica y arte

- **Problemas técnicos medibles:** clipping, true peak, exceso de dinámica/LUFS fuera de objetivo, silencios no deseados, notas fuera de rango, solapamientos de voces, desalineación temporal, problemas de latencia/PDC, bandas enmascaradas medibles, inconsistencias de tempo/compás, etc. Se reportan con método y unidades.
- **Preferencias musicales/artísticas:** estilo, emoción, originalidad, adecuación de un acorde o timbre, calidad de una interpretación. No se reducen a una puntuación arbitraria ni se presentan como verdad objetiva. Si se ofrecen observaciones subjetivas, deben etiquetarse como opiniones/estimaciones y la decisión final queda en el usuario/agente.
- **Sin capacidad auditiva:** el agente puede razonar sobre los informes, pero el sistema debe declarar limitaciones (p. ej. un informe MIDI no prueba cómo suena un plugin, una estimación tonal puede ser ambigua) y fomentar validación con render/escucha humana.

---

## 8. Integración futura con grafos y Sound Grid

- Los grafos `dawgraph` (2B.4) aportan medición real ligera (`analysis.passthrough`: peak/RMS por bloque) y podrán alojar analizadores más ricos en Sound Grid/Fase 9.
- Los datos RT pesados (FFT, LUFS, detección de pitch, embeddings) no deben ejecutarse en el callback de audio: el nodo publica tramas/buffers acotados y el análisis costoso corre en workers/jobs.
- El informe debe identificar el grafo/revisión de dispositivo cuando el sonido provenga de un grafo modular.
- El Musical Intelligence Engine no se considera implementado por la existencia de `analysis.passthrough` ni del informe WAV de la demo 2B.4.

---

## 9. Pruebas de validación de producto futuras (registradas, NO realizadas en 2B.4)

### 9.1 DAWAI Piano Challenge

Composición original de piano solo de aproximadamente tres minutos, producida de forma autónoma por un agente externo usando las herramientas reales de DAWAI (cuando existan las capacidades de Fase 3/9/10). Debe evaluar: melodía, armonía, desarrollo, fraseo, dinámica, interpretación, pedal (CC64/sustain/half-pedal cuando exista), tempo variable/tempo map, realismo del instrumento, corrección iterativa mediante análisis reales, y exportación final verificada (sin clipping, true peak/limitador explícito si aplica). Requiere recursos de piano realistas con licencias compatibles o síntesis física y no debe simular capacidades inexistentes (p. ej. `dawai.piano` básico actual no basta para afirmar realismo profesional).

### 9.2 DAWAI Vocal Production Challenge

El usuario proporciona o graba una voz original (con permisos explícitos de micrófono y preservación de originales). El agente debe poder producir o adaptar la instrumental, editar la voz (tomas/comping/limpieza), corregir afinación cuando sea necesario (Vocal Tune futuro), alineación temporal, procesarla (EQ/dinámica/de-esser/saturación/reverb/delay), mezclarla y masterizarla, manteniendo todo editable y con paridad programática. Debe evaluar el ciclo render→Vocal Intelligence→corrección→re-render→comparación y la escucha humana final; no se presenta como superado ni se reduce a una puntuación automática.

**Estado 2B.4:** ninguna de estas dos pruebas se ha realizado ni se presenta como realizada; quedan registradas como criterios futuros de validación de producto.
