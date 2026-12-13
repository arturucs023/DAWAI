# PHASE_4_REPORT — IA completa y SDK

Commits: `def1d2e` B1 bitácora/eventos · `c554bde` B2 jobs ·
`3960ea8` B3 scripting/SDK · `6cce4d6` B4/B5 agentes MCP, aislamiento de
escaneo, estado de plugins y PDC de instrumento. Suite: **348 checks**
(241 heredados + 107 nuevos), verde en Release/Debug/CMake/build.ps1.

## 1. Funcionalidades implementadas y verificadas

| Área | Implementación | Evidencia |
|---|---|---|
| **Scripting Python** | `sdk/python/dawai.py` (cliente) + `runner.py` + modo `daw script` en el CLI. Todo pasa por `serve` → dispatcher (sin atajos) | Test: script crea pista vía `daw.call` y deja marcador |
| **Eventos/suscripciones** | Bitácora única en el dispatcher (seq, actor, categoría, ok/error, duración, stateVersion); `events.subscribe/poll/unsubscribe` con cursor y filtro por categoría; MCP emite `notifications/message` tras cada llamada | Tests de bitácora/eventos; subprocess MCP con notificaciones |
| **Operaciones largas** | `jobs.start/status/cancel/list` (render.wav, render.mp3, analysis.wav) en hilos trabajadores con progreso 0..1 y cancelación cooperativa (render por chunks, encoder MP3 por chunks, LUFS por tramos) | Tests: done con stats reales; cancelación determinista de un render de 200 s con polifonía densa (sin archivo parcial) |
| **SDK de extensiones** | Manifiesto `extension.json` validado (apiVersion=1), registro en sesión, `extensions.load/list/info/unload/call`. La ejecución es un **subproceso Python aislado** conectado por puente TCP al dispatcher anfitrión con permisos efectivos = manifiesto ∩ llamante (timeout 30 s) | Tests: cuantización vía extensión sobre el proyecto anfitrión; extensión sin permiso `delete` denegada y pista intacta; apiVersion 99 rechazada |
| **Seguridad** | Permisos por operación impuestos en el servidor (serve/MCP/puente), rutas acotadas, actor por cliente en bitácora | Test de aislamiento de extensión + MCP sin delete |
| **Agentes por rol** | `examples/mcp_agent.py`: Compositor, Diseño de sonido, Productor y Mezcla — solo MCP, sin permiso delete | Ejecución real: canción renderizada, peak 0.432, 32 notas, −19.54 LUFS medidos |
| **Bitácora** | `activity.list/summary` con filtros por actor/ok y conteos | Tests |
| **Plugins vía IA** | Parámetros (VST3 normalizados, CLAP reales), **estado completo** (`plugin.get_state/save_state/load_state`, capturado de la instancia viva y persistido en formato v5), presets discretos expuestos, automatización `fxParam` | Tests de estado (restaurado exacto tras recarga) y presets |
| **Aislamiento de escaneo** | `plugin.scan` instancia plugins en procesos `daw.exe plugin-scan-worker[-clap]` hijos (timeout 20 s): un crash al cargar código de terceros ya no tumba al anfitrión | Scan real a través del worker en la suite (2 clases VST3 + CLAP) |

## 2. Aceptación principal (agente externo solo-MCP)

`examples/mcp_agent.py` (proceso externo, `daw.exe mcp --no-audio --allow read,edit,export,file`):
109 herramientas enumeradas; crea pistas, clips y 32 notas, instrumento
interno, EQ y compresor, automatización de ganancia, estructura con
marcador/región/duplicados, mezcla, guardado, render WAV y análisis LUFS —
**peak 0.432, sin usar la GUI ni la API JSONL**. Réplica en proceso dentro
de la suite (`testMcpAcceptance`, permiso delete denegado como error MCP).

## 3. Aislamiento de plugins: solución parcial verificada + limitación

- **Resuelto**: el *descubrimiento* (la operación más peligrosa: cargar
  DLLs desconocidas solo para enumerarlas) corre aislado en procesos hijo
  con timeout; un crash se reporta como error de esa entrada.
- **No resuelto (explícito)**: el *procesamiento en tiempo real* sigue
  en proceso (VST3/CLAP cargados en el motor). Un plugin que crashee en
  `process()` tumba el DAW. El aislamiento completo (proceso por plugin con
  IPC de audio por memoria compartida) es la tarea principal pendiente y
  afecta a la estabilidad con plugins de terceros no probados.
- Impacto en agentes: un agente puede escanear sin riesgo para el anfitrión,
  pero cargar un plugin inestable en una pista sigue siendo un riesgo
  operativo hasta que exista hosting aislado.

## 4. Limitaciones

- Extensiones: los permisos acotan las operaciones del DAW, no el SO
  (el Python de una extensión corre como proceso del usuario; sin sandbox
  de SO — documentado en `sdk/README.md`).
- Jobs: el análisis reporta progreso por etapas; la cancelación se chequea
  por tramos (render/MP3 fino, análisis por bloques de 48000 frames).
- Estado CLAP opaco: no capturado (se persisten parámetros del usuario).
- Presets genéricos: solo parámetros discretos (stepCount) del plugin; no
  hay enumeración de presets de fábrica (depende de cada plugin).
- Eventos: retención acotada a 8192 entradas en memoria (sin persistencia).

## 5. Criterios de aceptación

| Criterio | Estado |
|---|---|
| Agente externo no privilegiado produce canción solo por MCP | ✅ probado en proceso y como proceso externo |
| Permisos y aislamiento de extensiones | ✅ denegación verificada |
| Eventos y cancelaciones | ✅ verificados |
| Recuperación ante errores (jobs fallidos/cancelados, scan caído) | ✅ verificada por diseño y tests |
| Bitácora consultable | ✅ actor/comando/resultado/error |
| Suite completa verde + CI | ✅ 348 checks; CI en verde |

Fase 4 cerrada (salvo la limitación de aislamiento en tiempo real, §3).
A la espera de autorización para la Fase 5.
