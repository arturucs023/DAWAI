# DATA_MODEL — modelo de proyecto, formato y crecimiento

> Base: el modelo actual implementado y verificado. Lo «objetivo» está
> marcado como tal; ningún campo futuro se da por existente.

## 1. Entidades actuales (formato v2, verificado)

Proyecto (id, nombre, tempo 20–300, signatura, sampleRate, ppq 960,
loopEnd) con: Tracks (audio/midi/bus; gainDb, pan, mute, solo, color,
groupId, sends[], instrument{kind, preset, pluginStateBase64, params[]},
midiClips[], audioClips[]), Markers, AutomationLanes (target gainDb|pan;
puntos ordenados con curva linear|smooth), Regions, Groups.
Notas MIDI: pitch 0–127, velocity 1–127, canal 0–15, ticks relativos al clip.
Ids: enteros monótonos persistidos (`nextId`), nunca reutilizados.
Tiempo musical en ticks (960/negra); conversión exacta a segundos/muestras.

## 2. Invariantes (validadas en cada mutación)

- Rangos de todos los parámetros; nota dentro de su clip; send solo a bus
  existente (y no a sí misma); lane con puntos ordenados y valores en rango
  del target; región end>start; referencias íntegras (grupo/bus/pista);
  `nextId` mayor que todo id. Violación ⇒ error con código, sin mutar.

## 3. Formato en disco

- Hoy: documento JSON versionado (`formatVersion`), escritura atómica
  (tmp+replace) con rotación `.bak` de la versión anterior.
- Migraciones: lector acepta v1 (campos nuevos = defecto) y v2; v1→v2
  verificado con fixture. Formato futuro desconocido ⇒ `UNSUPPORTED`
  (jamás pérdida silenciosa). Campos desconocidos ⇒ error de parseo.
- Objetivo: contenedor (manifiesto JSON + recursos) cuando audio embebido
  o versiones lo exijan; journal de autosave para recuperación tras crash;
  versiones de proyecto con diff (quién/cuándo/qué cambió, sobre el
  historial de comandos sanitizado).

## 4. Crecimiento previsto del modelo (por fases del roadmap)

| Fase | Añade al modelo |
|---|---|
| Plugin Host VST3 | Instancias con cadena de efectos por pista, estado opaco, latencia reportada (PDC) |
| Recording | Tomas, takes preferidos, regiones de comping, rutas de grabación |
| Automation completa | Targets de parámetros de plugin/MIDI por id estable |
| Analysis/Mastering | Referencias A/B, mediciones guardadas por render (LUFS real) |
| Learning System | **Fuera** del proyecto: progreso por usuario (ver ONBOARDING §5) |
| SDK/Extensiones | Manifiesto de extensión con permisos declarados(guardado en preferencias, no en el proyecto) |

Regla: toda adición es migración versionada con test de fixture vN→vN+1;
nada se borra sin migración destructiva explícita y justificada.
