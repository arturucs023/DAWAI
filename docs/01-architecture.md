# 01 — Arquitectura (Fase 0)

## Principios (de la especificación §2)

1. **Paridad interfaz/API.** GUI, MCP, API local y CLI despachan sobre el mismo
   `CommandDispatcher`. No existen implementaciones paralelas.
2. **Estado centralizado.** `Project` es la única fuente de verdad. Todo el
   estado musical/mixer/rutas vive en él y se serializa en el formato de proyecto.
3. **Operaciones verificables.** Toda operación valida, informa con códigos de
   error estables, deja el estado consultable y entra en el historial si muta.
4. **Seguridad en tiempo real.** Nada del hilo de audio toca el dispatch, el
   disco, la red ni bloquea (ver §Hilos).
5. **Extensibilidad.** Nuevos instrumentos/efectos/formatos/herra
mientas se añaden
   como módulos detrás de interfaces; el núcleo no se reescribe.

## Subsistemas y estado por fases

| Subsistema | Fase | Estado |
|---|---|---|
| Project Engine (modelo, validación, historial) | 1 | Implementado |
| Audio Engine: WASAPI compartido, transporte, mezcla en vivo | 1 | Implementado* |
| MIDI Engine (modelo + edición por API + reproducción) | 1–2 | Núcleo en Fase 1; piano roll en Fase 2 |
| Rendering Engine (offline WAV, estadísticas) | 1 (base) / 7 | WAV PCM16/24/32f implementado |
| AI Control Layer (dispatch, permisos, MCP stdio, API local JSONL) | 1 | Implementado (subconjunto v1) |
| Arrangement completo (secciones, marcadores visuales, comping) | 4 | Pendiente |
| Plugin Host VST3/CLAP | 3 | Pendiente — **no** se anuncia compatibilidad |
| Mixer avanzado (buses, sends, LUFS) | 4 | Ganancia/pan/mute/solo en Fase 1 |
| Automation Engine | 4 | Pendiente (contrato definido en §02) |
| Recording Engine | 4–5 | Pendiente |
| Analysis Engine | 7 | Estadísticas básicas de render en Fase 1 |
| UI profesional | 5 | Pendiente (el núcleo y la API no dependen de ella) |
| Biblioteca de sonidos | 5 | Pendiente |
| Formato de proyecto | 1 | `.daw.json` v1 (contenedor binario se evalúa en Fase 4) |

\* WASAPI compila y se ejercita en runtime si existe dispositivo; en entorno
sin dispositivo/HAL el arranque degrada con error identificable, nunca cuelga.

## Mapa de módulos (Fase 1)

```
src/json/      JsonValue (DOM), parser estricto, writer determinista
src/core/      Project + entidades, validación, CommandDispatcher,
               historial por snapshots, permisos, dry-run, lotes atómicos
src/audio/     Transport (ticks↔segundos↔muestras), SynthVoice (ADSR),
               MixerRender (offline y por bloques), Wav lector/escritor,
               WasapiEngine (hilo MMCSS, cola SPSC de comandos)
src/ai/        McpServer (JSON-RPC 2.0 sobre stdio), tools/list desde el registro
src/main.cpp   CLI: mcp | serve | render | info | --help
tests/         harness propio (sin dependencias externas)
```

Decisiones: ver ADR en `docs/02-contracts.md` §Decisiones y git history.

## Modelo temporal

- Unidad musical interna: **ticks**, 960 por negra (PPQ 960, divisible por
  2/3/5; compatible con MIDI tipo 1).
- El tempo (BPM) y la signatura son del proyecto; la conversión
  ticks→segundos es exacta por segmentos si el tempo cambiara (Fase 1: tempo
  único por proyecto; cambios de tempo = fase posterior, ya previsto en el
  formato como lista — ver `03-project-format.md`).
- Transporte: posición en ticks; el motor de audio la convierte a muestras
  según la frecuencia del dispositivo, sin redondeos acumulados (la posición
  maestra vive en ticks; los offsets por bloque se calculan desde ella).
- Loop de proyecto: `[0, loopEndTick)` si está activado; si no, el proyecto
  termina en el mayor fin de clip (o en `projectLengthTicks` si se fijó).

## Hilos y tiempo real

| Hilo | Responsabilidad | Prohibido |
|---|---|---|
| Audio (WASAPI, MMCSS «Pro Audio») | Mezclar bloques: notas MIDI→voces, clips de audio precargados, ganancia/pan | Alocar, disco, red, mutex, JSON, IA, GUI |
| Control (MCP/serve/CLI + dispatcher) | Validar y aplicar comandos, historial, guardar | Tocar el grafo de audio en caliente |
| Render offline | Misma pila de mezcla sin dispositivo | — |

- Comunicación control→audio: **cola SPSC sin bloqueos** (anillo) para
  play/stop/set-tempo/set-position y notas (preview). Operaciones de grafo
  (alta de pista/clip) entran por snapshot inmutable: el hilo de control
  construye una copia del proyecto de reproducción y la publica con un
  puntero atómico; el hilo de audio la lee sin mutex. La copia anterior se
  libera en el hilo de control tras un intercambio seguro (doble búfer con
  ref-count atómico simple en Fase 1; se endurecerá en Fase 9 con quiescencia
  por época). **Limitación conocida Fase 1:** durante la publicación puede
  haber una copia extra en memoria (proyectos grandes: copy-on-write futuro).
- El dispatcher jamás se ejecuta en el hilo de audio; los agentes nunca
  bloquean el audio porque toda mutación pasa por validación en control y la
  publicación es un intercambio atómico.

## Persistencia y recuperación

- Guardado: escritura atómica (temporal + `MoveFileEx` con replace) del
  `.daw.json`; nunca se escribe sobre el original si la serialización falla.
- Audio referenciado por ruta (relativa al proyecto si está dentro de su
  carpeta; validación de rutas en capa de permisos, §19 de la especificación).
- Historial en memoria (snapshots JSON, tope 100) para undo/redo en Fase 1.
  La recuperación tras cierre inesperado (autosave/journal) es Fase 4/9 y
  está prevista en el formato (campo `metadata.autosave`).

## Aislamiento de plugins (previsto, Fase 3)

Proceso por plugin o por grupo con IPC de audio por memoria compartida;
fallo ⇒ instancia marcada inválida, proyecto recuperable. No implementado en
Fase 1 y **no** se promete compatibilidad VST3/CLAP hasta pruebas reales (§8).
