# 03 — Formato de proyecto `.daw.json` (v1)

## Principios

- Versionado explícito: `formatVersion` entero en la raíz. Migraciones
  `vN → vN+1` puras y probadas con fixtures; un lector nunca escribe un
  formato mayor que el suyo (`PARSE_ERROR`/`UNSUPPORTED`).
- IDs enteros monótonos estables y persistidos (`nextId`); nunca se reutiliza
  un id dentro de un proyecto aunque se borren entidades.
- Estado de plugins: campo reservado por instancia (`pluginStateBase64`,
  `pluginId`, `format`) desde v1 para no romper compatibilidad en Fase 3.
- Referencias de audio por ruta relativa cuando el archivo está dentro de la
  carpeta del proyecto; absoluta en caso contrario (validada por permisos).
- Escritura atómica: serializar → escribir `*.tmp` → `MoveFileEx(REPLACE_EXISTING)`.
  Un fallo a mitad nunca deja el proyecto anterior corrupto.

## Esquema v1 (extracto)

```json
{
  "formatVersion": 1,
  "project": {
    "id": 1, "name": "Demo", "nextId": 42,
    "tempoBpm": 120.0, "timeSignature": {"numerator": 4, "denominator": 4},
    "sampleRate": 48000, "ppq": 960, "loopEndTick": 15360,
    "tracks": [
      {"id": 2, "kind": "midi", "name": "Bajo", "gainDb": -3.0, "pan": 0.0,
       "mute": false, "solo": false, "color": "#3f7fbf",
       "midiClips": [{"id": 3, "name": "Patrón 1", "startTick": 0, "lengthTicks": 3840,
                      "notes": [{"id": 4, "pitch": 45, "startTick": 0, "lengthTicks": 480, "velocity": 100, "channel": 0}]}],
       "audioClips": [], "instrument": {"kind": "builtin.synth", "preset": "sine"}},
      {"id": 5, "kind": "audio", "name": "Voz", "gainDb": 0.0, "pan": 0.0,
       "mute": false, "solo": false, "midiClips": [],
       "audioClips": [{"id": 6, "name": "toma.wav", "startTick": 0, "lengthTicks": 960,
                       "sourcePath": "audio/toma.wav", "offsetTicks": 0}], "instrument": null}
    ],
    "markers": []
  }
}
```

Entidades completas y validación: `src/core/Project.hpp`. Campos no
reconocidos de una versión menor ⇒ error (sin pérdida silenciosa de datos);
campos de versión mayor ⇒ `UNSUPPORTED`.

## Evolución prevista

- v2 (Fase 4): automation lanes, buses/sends, regiones/secciones.
- Contenedor: se evaluará ZIP/DAW-package con manifiesto JSON cuando el
  audio embebido lo justifique; `.daw.json` v1 ya es migrable a él.
- Autosave/journal (recuperación tras crash): Fase 4/9, campo preparado
  en `metadata` sin uso aún (no se simula).
