# VOCAL_INTELLIGENCE_ARCHITECTURE — Análisis vocal estructurado (especificación preliminar)

- **Fecha:** 2026-12-18
- **Estado:** **especificación preliminar / línea futura (Fase 9). No implementado en 2B.4.** No existe analizador vocal, detector de pitch, `Vocal Tune` ni herramientas `analysis.*` vocales registradas.
- **Objetivo:** permitir que un agente sin capacidad auditiva analice una voz grabada mediante una representación JSON estructurada, cuantitativa y honesta, localizando observaciones por tiempos y entidades musicales, y comparando antes/después de procesado.

---

## 1. Principios

1. **Local-first y privacidad:** el análisis es local por defecto; el audio vocal no se transmite a servicios externos sin consentimiento explícito. No se infieren características personales sensibles (identidad, salud, emociones, origen, etc.) a partir de la voz.
2. **Medido vs estimado:** distinguir métricas medidas directamente (nivel, clipping, true peak, loudness, duración, silencios) de estimaciones con confianza (f0, notas, vibrato, sibilancia, resonancias). Sin valores inventados; campos no disponibles = `null`/omitidos con motivo.
3. **No juzgar automáticamente desviaciones tonales:** una desviación en cents puede ser vibrato, ornamentación, portamento, blue note o decisión artística. El sistema reporta desviación/curva/confianza; no la etiqueta automáticamente como error.
4. **Referencia explícita:** no inventar una referencia tonal o temporal si no existe. Si se compara con una escala/tonalidad/guía, declararla y registrar su origen/versión; si no, analizar sin referencia o indicarlo.
5. **No sustituir escucha humana:** el informe facilita diagnóstico técnico y comparación; la evaluación estética final requiere escucha humana.

---

## 2. Esquema JSON futuro (`vocalAnalysisSchemaVersion: 1`)

```json
{
  "vocalAnalysisSchemaVersion": 1,
  "analysisId": "va_...",
  "analyzer": {"name": "dawai.vocal_intelligence", "version": "0.x.y"},
  "project": {"projectRevision": 12, "trackId": 5, "takeId": "...", "clipId": 9},
  "source": {
    "kind": "original_take|derived_render|processed_take",
    "originalAudioHash": "sha256:...",
    "analyzedAudioHash": "sha256:...",
    "sampleRate": 48000,
    "channels": 1,
    "durationSeconds": 8.42,
    "processingChain": [{"kind": "vocal_tune", "version": "..."}, {"kind": "eq", "paramsHash": "..."}]
  },
  "dependencies": [{"kind": "audioHash", "value": "sha256:..."}, {"kind": "analyzerVersion", "value": "..."}],
  "config": {
    "pitchRangeHz": [70, 1100],
    "frameSize": 2048,
    "hopSize": 256,
    "expectedKey": null,
    "referenceGuide": null,
    "measureLoudness": true
  },
  "units": {"f0": "Hz", "pitch": "midi_note + cents", "level": "dBFS/LUFS", "time": ["seconds", "samples", "ticks"]},
  "summary": {
    "voicedRatio": 0.71,
    "unvoicedRatio": 0.29,
    "observedRange": {"lowMidi": 48, "highMidi": 67, "lowHz": 130.8, "highHz": 392.0, "confidence": 0.8},
    "loudness": {"integratedLufs": -18.2, "truePeakDbTp": -1.1, "clippedSamples": 0},
    "limitations": ["..."]
  },
  "pitchContour": {
    "frameHopSeconds": 0.0053,
    "representation": "sparse_segments",
    "segments": [
      {"startSample": 0, "endSample": 4800, "startSeconds": 0.0, "endSeconds": 0.1,
       "voiced": true, "f0StartHz": 220.0, "f0EndHz": 221.0, "meanF0Hz": 220.4,
       "medianF0Hz": 220.3, "confidenceMean": 0.93,
       "pitchCurveCents": [{"timeSeconds": 0.0, "midiNoteFloat": 57.0, "centsFromNearestNote": 0.0}],
       "notes": [{"noteId": "vnote_1", "startSeconds": 0.0, "endSeconds": 0.42, "startSample": 0,
                  "endSample": 20160, "midiNote": 57, "medianCentsOffset": 3.0,
                  "stab": 0.9, "vibrato": {"rateHz": 5.4, "extentCents": 18.0, "confidence": 0.7},
                  "voiced": true}]}
    ]
  },
  "segments": {
    "voiced": [{"startSample": 0, "endSample": 20160, "confidence": 0.93}],
    "unvoiced": [{"startSample": 20160, "endSample": 23040, "kindHint": "sibilance|breath|silence|unknown", "confidence": 0.6}]
  },
  "dynamics": {
    "peakDbfs": -3.0,
    "rmsDbfs": -20.1,
    "loudnessIntegratedLufs": -18.2,
    "loudnessMomentaryMaxLufs": -12.0,
    "truePeakDbTp": -1.1,
    "clipping": {"clippedSamples": 0, "clipRegions": []},
    "envelope": {"measure": "rms_20ms", "points": []}
  },
  "spectralAndArticulation": {
    "sibilance": [{"startSeconds": 2.1, "endSeconds": 2.2, "peakHz": 6800, "levelDb": -26, "confidence": 0.7}],
    "plosives": [{"startSeconds": 0.5, "endSeconds": 0.52, "confidence": 0.6}],
    "noiseFloorDbfs": -58.0,
    "breaths": [{"startSeconds": 1.2, "endSeconds": 1.45, "confidence": 0.75}],
    "resonances": [{"freqHz": 850, "gainDb": 3.2, "bandwidthHz": 180, "confidence": 0.5}],
    "spectralFeatures": {"centroidHz": {"mean": 1850, "confidence": 0.8}, "rolloffHz": {"mean": 4200}}
  },
  "timing": {
    "alignmentToReference": {
      "reference": null,
      "offsetsMs": [{"startSeconds": 1.0, "endSeconds": 1.5, "offsetMs": 12.0, "confidence": 0.8}],
      "limitations": ["Sin guía de referencia no se calcula alineación"]
    },
    "onsets": [{"seconds": 0.0, "confidence": 0.9}]
  },
  "keyCompatibility": {
    "expectedKey": null,
    "observedKeyEstimates": [{"value": "A minor", "confidence": 0.55}],
    "noteHistogram": [{"midiNote": 57, "durationWeighted": 1.2}],
    "limitations": ["Estimación breve/ambigua; no prueba intención tonal"]
  },
  "comparison": {
    "baselineAnalysisId": null,
    "changedMetrics": [],
    "beforeAfter": [],
    "limitations": []
  },
  "observations": [
    {"id": "vobs_1", "kind": "technical|estimated", "scope": "note|phrase|clip|track",
     "startSeconds": 0.0, "endSeconds": 0.42, "fact": "...", "confidence": 0.9, "method": "..."}
  ],
  "limitations": ["..."]
}
```

Notas:

- La representación de la curva de pitch puede ser densa o segmentada/sparse según profundidad y presupuesto de tokens; toda muestra/segmento conserva referencias temporales (seconds/samples, ticks si hay tempo map válido).
- Las notas detectadas incluyen `noteId` estable para referenciar edición manual/corrección; `medianCentsOffset`, `stab` y vibrato son estimaciones con confianza.
- `source.originalAudioHash` y `source.analyzedAudioHash` permiten verificar que el análisis corresponde exactamente al audio original o procesado; `processingChain` describe qué se aplicó entre ambos.
- Los campos `expectedKey`, `referenceGuide` y `alignmentToReference` son `null` si no se proporcionaron; el informe debe indicar que no se calculó alineación/afinación contra referencia.

---

## 3. Ámbitos de análisis y granularidad

- **Por nota vocal:** pitch/f0, desviación en cents, vibrato, duración, onset/offset, dinámica, alineación con guía si existe.
- **Por frase:** contorno de pitch, rango, dinámica, respiraciones, sibilantes, legibilidad técnica, comparación antes/después.
- **Por clip:** resumen de toma, regiones voiced/unvoiced, clipping, noise floor, loudness/true peak, compatibilidad tonal estimada.
- **Por pista:** agregado de tomas/comping, consistencia de nivel/tono, solapamientos, problemas técnicos recurrentes.

Cada observación debe localizarse en el ámbito mínimo posible con tiempos/entidades musicales (no párrafos vagos sin localización).

---

## 4. Comparación antes/después

- `comparison.baselineAnalysisId` referencia el análisis original con mismo `analyzerVersion`/config (o declara diferencias).
- `beforeAfter` incluye métricas objetivas (cents de desviación, rango de vibrato, loudness, true peak, sibilancia, ruido) y limitaciones.
- Las diferencias se calculan tras verificar hashes/dependencias; si el audio cambió por otra causa no registrada, se invalida la comparación.
- No se declara “mejor” automáticamente: se reportan cambios medidos; la valoración artística corresponde al usuario/agente con contexto.

---

## 5. Caché, invalidación y rendimiento

- Análisis costosos (pitch tracking, FFT, formantes, alineación) se ejecutan fuera de los hilos GUI/RT, como jobs cancelables con progreso y caché local reconstruible por `(audioHash, analyzerVersion, configHash)`.
- Invalidación por cambio de audio original, cadena de procesado, versión de analizador o configuración.
- El resultado para agentes es paginado/compacto por defecto (Summary/Detailed/Regional/Deep); Deep Analysis solo bajo petición.
- No se implementa nada de esto en 2B.4; se documenta como contrato futuro de Fase 9.

---

## 6. Relación con Vocal Tune y producción vocal

- `Vocal Tune` (futuro, Fase 10) usará detección de pitch/curvas/notas y edición manual; el análisis de Vocal Intelligence sirve para validar antes/después, no para imponer una corrección automática.
- Una desviación de afinación observada puede ser artística; Vocal Tune debe ofrecer control (amount/speed/humanize/preservar vibrato) y no forzar corrección total por defecto.
- El editor avanzado de afinación vocal (Vocal Pitch Editor) y alineación/restauración espectral avanzada quedan como líneas futuras; no se implementan en 2B.4.
- No se usan algoritmos, modelos, datasets ni activos propietarios de terceros; cualquier futuro modelo local/licenciado deberá revisarse en licencias y privacidad.
