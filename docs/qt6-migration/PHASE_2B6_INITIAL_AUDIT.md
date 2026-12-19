# Fase 2B.6 - Auditoria inicial (FX Grid)

- **Fecha:** 2026-12-19
- **Rama:** `feature/qt6-migration`
- **Base:** Fase 2B.5 aprobada (`a1817fe`).
- **Alcance:** exclusivamente Fase 2B.6 (FX Grid: entorno modular de efectos). No se inicia 2B.7 Sound Grid, 2B.8 MCP/API modular completo, 2B.9 Human & Agent Control, 2B.10 ni Fase 3.

## Estado de partida (2B.5)

- `dawgraph` (C++20 sin Qt) ya aporta `GraphDocument`, validacion, compilador con PDC, runtime RT con buffers preasignados, feedback causal por bloque, telemetria de analizadores y publicacion con retirada diferida.
- `dawdsp` era minimo (primitivas y unos pocos nodos de prueba); los 18 efectos internos seguian duplicados en `src/audio/Effects.cpp` como procesadores legacy acoplados a `EffectDef`.
- `Project` v8 tenia RoutingGraph canonico, cadenas de efectos por pista y automatizacion, pero no existia un dispositivo de efectos modular insertable, ni grafo FX persistido, ni macros, ni presets versionados de FX.
- El Dispatcher tenia 180 comandos (164 historicos + 16 `routing.*`), sin `fxgrid.*`.
- Routing Grid usaba `GraphCanvasItem`/`GraphCanvas.qml` acoplados a `RoutingController`; no habia editor FX Grid ni Live Follow para `EditorTarget::FxGrid` (`editorTargetAvailable=false`).

## Hallazgos y riesgos

1. **Duplicacion DSP:** los 18 efectos legacy debian migrarse a `dawdsp` sin romper parametros, automatizacion, latencia ni sonido; se requeriria prueba de paridad numerica.
2. **Camino RT:** el nuevo dispositivo no debia introducir asignaciones, locks, JSON, IO, Qt ni destruccion en el hilo de audio. Los parametros calientes debian viajar por cola SPSC ya existente (`GraphRuntime` y `BlockRenderer`).
3. **PDC:** hacia falta declarar latencia real por nodo (lookahead de compresor, predelay de reverb, tape fijo, delay compensation, latencia de plugin) y compensar entre ramas internas, cadenas de pista, master, routing y render offline.
4. **Persistencia:** debia vivir en v8 sin justificar v9, manteniendo lectura v1..v8, migracion determinista, escritura v7 automatica si no hay perdida y rechazo explicito `UNSUPPORTED` si la hay.
5. **Plugins:** `dawgraph` no deben depender de los hosts VST3/CLAP; se necesitaba un puente registrado por `dawlib` y documentar honestamente que la ruta de plugins no garantiza RT-safety ni editor nativo dentro de FX Grid.
6. **UI/Live Follow:** `GraphCanvasItem` estaba acoplado a Routing; habia que generalizarlo y anadir editor FX Grid, macros, inspector, Device Rack y seguimiento semantico (`EditorTarget::FxGrid`) con telemetria real, sin valores simulados.
7. **Compatibilidad:** todas las suites historicas (516 checks `daw_tests`, `tst_routing` 509, `tst_graph` 309, `tst_daemon`, `tst_sync`, Qt/Python) debian seguir verdes y el catalogo crecer de forma aditiva.

## Decisiones de diseno

- `FxGridInstance` en `Project.fxGrids` con `GraphDocument` dominio `Fx`, macros reales, `schemaVersion=1` propio y metadatos visuales.
- Adjunto mediante `EffectDef.kind="fxgrid"` + `fxGridId` unico; cadenas master en `Project.masterEffects`.
- 26 comandos `fxgrid.*` (catalogo total 206) con errores estructurados (`field`, `details`, `projectChanged=false`).
- Presets JSON versionados (`schemaVersion=1`) con dependencias de plugins y compatibilidad declarada.
- Hot params mediante `LiveParamOp::FxGridParam` y binding precomputado por indices; cambios estructurales/publicacion completa con crossfade de 10 ms y sin transferencia de estado DSP (documentado como limite).
- Telemetria atomica real por nodo: Peak L/R, RMS, clipping, GR, actividad, latencia, bypass y waveform de 256 muestras solo para `fx.oscilloscope`; sin espectro ficticio.

## Criterios de aceptacion

- 18 efectos con paridad numerica entre `dawdsp`, `EffectChain` legacy y nodos FX Grid.
- Audio real offline/WASAPI con serie, paralelo, sidechain, PDC, bypass, macros, automatizacion y hot params sin allocs RT.
- v8 roundtrip, rechazo v7 lossy, presets, 8 demos funcionales, UI Qt reutilizando GraphCanvas, Live Follow y evidencias reproducibles.
