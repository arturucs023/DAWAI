# FX Grid - Pruebas y evidencia reproducible (Fase 2B.6)

## Suites automatizadas

| Suite | Que cubre | Resultado Release |
|---|---|---|
| `tests/tst_fxgrid.cpp` | Modelo/validacion, CRUD/adjuntos, grafo/feedback, audio serie/bypass, paralelo/dry-wet, PDC/latencia, macros/automatizacion, presets, v8/v7, undo/redo/visual-only/simulate/permisos/batch, hot params con preservacion de estado, paridad numerica 18 efectos, sidechain, telemetria/analizador, plugins VST3/CLAP, ChangeSets/sesion, RT 0 allocs/frees (Release y Debug) | 592 ok, 0 fallos |
| `tests/qt/tst_fxgrid_ui.cpp` | `FxGridController`, `FxGridSurface`, GraphCanvas reutilizado, edicion real, Live Follow `EditorTarget::FxGrid`, pausa/reanudar, resoluciones 1280/1920/2560, telemetria honesta, presets/macros, modulacion real (`LFO -> gain.mod`) y automatizacion real (`automation.create fxgridParam`) reflejadas en el inspector | 6 passed |
| `tests/python/test_fxgrid_sdk.py` | CLI (`daw info` 206/26), API standalone + render/preset, SDK daemon, errores/opId/STALE_REVISION/undo/redo/batch, permisos, macros, presets, v8/v7, reapertura, MCP tools/list+describe+set_parameter+validate | 70 ok, 0 fail |
| Suites historicas | `daw_tests` 516, `tst_daemon`, `tst_sync`, `tst_graph` 309, `tst_routing` 509, `tst_routing_live`, suites Python SDK/live-follow/routing, Qt `tst_live_follow`, `tst_live_follow_ui`, `tst_routing_ui`, CTest Release/Debug | preservadas verdes |

## Demo real (`scripts/phase2b6_demo.py`)

- Daemon real `dawai-core.exe` con WASAPI (`Headphone (Realtek(R) Audio)` 48 kHz), Studio real (Qt 6.12.1/QML, RHI OpenGL, plataforma windows), MCP conectado y SDK como segundo cliente.
- Carga los 8 presets demo como dispositivos insertados, anade una instancia de telemetria (`fx.oscilloscope` + `fx.peak_meter`), valida todos, comprueba PDC reverb 960, inspect de plan paralelo, reproduccion real con Peak L/R/RMS/GR/clipping y waveform real de 256 muestras.
- Hot params durante reproduccion sin incrementar `fullPublications`; Live Follow FX Grid (nodo nuevo, pausa, cambio externo, reanudar); Device Rack; guardado v8; rechazo v7 `UNSUPPORTED`; render offline WAV; reapertura en sesion nueva; resync/reconnect; capturas HiDPI 150%.
- Resultado en `phase2b6/demo_fxgrid.json`: **62 checks, 0 fallos, 21 capturas reales**.

## 21 capturas reales

Incluidas en `docs/qt6-migration/phase2b6/`:

- `fxgrid_1920x1080_parallel_compressor.png`, `fxgrid_1280x720_parallel_compressor.png`, `fxgrid_2560x1440_parallel_compressor.png`, `fxgrid_dpi150.png`.
- `fxgrid_vocal_processing_chain.png`, `fxgrid_vocal_compressor_inspector.png`, `fxgrid_vocal_eq_inspector.png`, `fxgrid_macros_panel.png`, `fxgrid_modulated_filter_lfo.png`, `fxgrid_mid_side_processing.png`, `fxgrid_dry_wet_reverb.png`, `fxgrid_sidechain_dynamics.png`, `fxgrid_stereo_delay.png`, `fxgrid_warm_saturation.png`.
- `fxgrid_meters_oscilloscope_offline.png`, `fxgrid_playback_meters.png`, `fxgrid_playback_oscilloscope.png`, `fxgrid_bypass_active.png`.
- `fxgrid_live_follow_node.png`, `fxgrid_follow_paused.png`, `fxgrid_device_rack_entry.png`.

Todas son capturas de ventana real generadas con `QSG_RHI_BACKEND=opengl` y `QT_QPA_PLATFORM=windows`; no hay mockups ni imagenes offscreen vacias. `fxgrid_modulated_filter_lfo.png` selecciona el nodo `lp` para mostrar la tarjeta real `MODULACION / AUTOMATIZACION` con `LFO -> mod`; `fxgrid_vocal_compressor_inspector.png`/`fxgrid_playback_oscilloscope.png` muestran tambien la tarjeta y las etiquetas `MOD`/`AUTO`.

## Benchmarks (`scripts/phase2b6_bench.py`)

Salida en `phase2b6/benchmarks/bench_fxgrid.json` y `.log`:

- Escalado de grafo FX Grid real con total 16 / 64 / 256 / 1024 nodos (incluye Audio Input/Output): creacion (validada en cada paso), validate, inspect/compile, describe paginado, set_parameter hot, render offline 480 ticks.
- 1024 nodos (total real del grafo, incluidos Audio Input/Output): creacion por lotes ~55.4 s (validacion incremental O(N^2) al anadir cada nodo), validate ~114 ms, inspect ~210 ms, describe ~310 ms, hot param ~122 ms, render 12000 frames ~782 ms, memoria estimada del plan ~1.18 MB.
- Presets: guardar cadena de 64 nodos ~106 ms; cargar 8 instancias ~354 ms de media; 8 presets demo disponibles.
- Proceso real daemon+Studio+MCP+SDK: ~12.2 fps de shell con 1911 nodos y 20 dispositivos, CPU/memoria de ambos procesos, reproduccion con telemetria FX Grid (6 nodos con peak >0), latencia MCP->GUI, render offline 2 s ~5.6 s y guardado v8.
- **Stress honesto del benchmark:** durante el benchmark de proceso el proyecto acumula 20 dispositivos FX Grid (incluida la cadena sintetica de 1024 nodos) y se somete a publicaciones completas continuas; en ese escenario sintetico el motor registro `callbackOverruns=322` de 322 callbacks con `maxCallbackUs=43563.2` (presupuesto de callback 10 ms a 48 kHz/480 frames). En la demo funcional real de 9 dispositivos reales el mismo motor registro `callbackOverruns=0` de 1312 callbacks y `maxCallbackUs=1903.9`. La cadena de 1024 nodos no es un caso de uso realtime tipico y se documenta como limite de escalado, no se oculta.

## Scripts reproducibles

Copias en `docs/qt6-migration/phase2b6/scripts/` y fuente en `scripts/`:

- `phase2b6_presets.py` (genera los 8 presets reales)
- `phase2b6_demo.py` (demo/evidencia real con capturas)
- `phase2b6_bench.py` (benchmarks)
- `phase2b6_validate.py` (Release/Debug builds, suites, CTest, catalogo, demo/bench opcionales)

## Logs

En `phase2b6/logs/`: consolas de build, CTest core/Qt Release/Debug, suites C++/Qt/Python, `daw-info.json/txt`, versiones, smoke, render standalone, demo/bench y `studio-final-state.json`.

## Comandos de reproduccion

```powershell
cmake --build --preset core-release --parallel 8
cmake --build --preset qt-release --parallel 8
.\build\core-release\Release\tst_fxgrid.exe
python tests\python\test_fxgrid_sdk.py --exe-dir build\core-release\Release
$env:PATH="C:\Qt\6.12.1\msvc2022_64\bin;$env:PATH"; $env:QT_QPA_PLATFORM="offscreen"
.\build\qt-release\Release\tst_fxgrid_ui.exe -o build\fxui.txt,txt
python scripts\phase2b6_presets.py --exe-dir build\core-release\Release
python scripts\phase2b6_demo.py --exe-dir build\qt-release\Release
python scripts\phase2b6_bench.py --exe-dir build\qt-release\Release
python scripts\phase2b6_validate.py --stage all --demo --bench
```
