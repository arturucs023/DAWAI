# FX Grid - Presets versionados y macros reales

## Esquema de preset (`schemaVersion=1`)

```json
{
  "schemaVersion": 1,
  "presetId": "preset.parallel_compressor",
  "name": "Parallel Compressor",
  "description": "...",
  "category": "Dynamics",
  "tags": ["fxgrid", "2b6", "parallel_compressor"],
  "graph": { "schemaVersion": 1, "domain": "fx", "graphId": "...", "nodes": [], "connections": [] },
  "macros": [ { "id": "macro.compression", "name": "Compression", "value": 0.5,
                "minValue": 0.0, "maxValue": 1.0, "defaultValue": 0.0,
                "mappings": [ { "nodeId": "comp", "paramId": "thresholdDb",
                                "minValue": -40.0, "maxValue": -10.0,
                                "invert": false, "curve": 1.0 } ] } ],
  "metadata": {},
  "dependencies": [],
  "compatibility": { "minProjectFormat": 8, "graphSchemaVersion": 1, "fxGridSchemaVersion": 1 }
}
```

- La carga valida esquema, grafo, macros, rangos y dependencias. Un `schemaVersion` desconocido devuelve `UNSUPPORTED`; un JSON mal formado `PARSE_ERROR`.
- Si el grafo contiene `fx.plugin`, `dependencies` lista `{type:"plugin", format, path, classId?}`. Al cargar se verifica que la ruta exista; si falta -> `FXGRID_PLUGIN_DEPENDENCY_MISSING` con `details`.
- Cargar con `trackId` crea una instancia nueva adjunta a la pista (0=Master); cargar con `instanceId` reemplaza el grafo/macros conservando el id estable y elimina lanes de proyecto del FX Grid anterior para evitar referencias colgantes.
- Escritura atomica (`.tmp` + `MoveFileExW`); `overwrite=false` por defecto devuelve `FILE_EXISTS` si existe.
- Los presets no modifican el formato de proyecto (`Project` sigue en v8).

## Macros

- Una instancia admite hasta 32 macros; cada macro hasta 64 mappings.
- Rango del macro (`minValue..maxValue`, normalmente 0..1) se normaliza a `t in [0,1]`.
- Cada mapping define `minValue`/`maxValue` reales dentro del rango del parametro, `invert` y `curve` (`pow(t, curve)` con `curve` 0.05..8).
- Solo se mapean parametros Float/Integer no estructurales; mapear un enum/boolean/estructural devuelve `FXGRID_MAPPING_UNSUPPORTED_PARAM` o `FXGRID_MAPPING_STRUCTURAL_PARAM`.
- `fxgrid.set_macro` valida rango y aplica `applyFxMacrosToGraph`, actualizando parametros reales del grafo.
- En runtime, la automatizacion `fxgridMacro` recalcula los parametros mapeados por bloque; los cambios de valor de macro tambien originan actualizaciones hot.

## Automatizacion

- `automation.create`: `target="fxgridParam"`, `key="nodo/paramId"` o `target="fxgridMacro"`, `key="macroId"`, con `effectId` del dispositivo y `trackId` (0 para Master).
- Valores normalizados 0..1. La lane se aplica por bloque en `Render.cpp` y prevalece sobre el parametro base; la modulacion de puerto `mod` se suma despues y se limita al rango.
- Al eliminar un nodo o recargar un preset se limpian las lanes del proyecto que apuntaban a claves eliminadas.

## 8 presets de demostracion

Generados y validados con `scripts/phase2b6_presets.py` mediante comandos reales `fxgrid.*`; archivos en `docs/qt6-migration/phase2b6/presets/`:

| Preset | Grafo / caracteristica | Macro | Latencia |
|---|---|---|---|
| `parallel_compressor` | Splitter -> dry + compresor (-25 dB, 6:1, makeup 6) -> mixer | `Compression` (threshold + makeup) | 0 |
| `stereo_delay` | `fx.stereo_delay` L300/R450 ms, feedback 0.35, cross 0.2, mix 0.35 | `Echo` (mix + feedback) | 0 |
| `warm_saturation` | High-pass 80 -> saturation drive 12 mode 0 mix 0.85 -> low-pass 9 kHz | `Warmth` (drive + output) | 0 |
| `vocal_processing_chain` | HPF 90 -> compresor -> EQ 3 bandas -> de-esser -> limiter | `De-Ess` (threshold) | 0 |
| `modulated_filter` | Low-pass resonante con LFO (triangle) conectado a `mod` | `Sweep` (rate + cutoff) | 0 |
| `mid_side_processing` | High-pass 30 -> `fx.mid_side` width 1.4 | `Width` | 0 |
| `dry_wet_reverb` | Splitter -> reverb (predelay 20 ms) + dry -> dry/wet | `Space` (mix + damping invertido) | 960 (20 ms) |
| `sidechain_dynamics` | `fx.sidechain_input` -> compresor (ducking) -> limitador | `Duck` (threshold + ratio) | 0 |

Cada preset se valida (`valid=true`), tiene grafo/macros reales y se usa en la demo 2B.6 (carga en dispositivos, reproduccion, capturas, render offline y reapertura v8).
