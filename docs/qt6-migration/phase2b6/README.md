# Evidencia Fase 2B.6 - FX Grid

- **Fecha:** 2026-12-19
- **Rama:** `feature/qt6-migration`
- **Base:** Fase 2B.5 aprobada (`a1817fe`).
- **Estado:** Fase 2B.6 ejecutada, pendiente de revision/aprobacion explicita. No se inicia 2B.7+ ni Fase 3.
- **Informe:** `../PHASE_2B6_REPORT.md`
- **Guia:** `../LEARNING_GUIDE_PHASE_2B6.md`
- **Auditoria inicial:** `../PHASE_2B6_INITIAL_AUDIT.md`
- **Documentacion:** `../FX_GRID_ARCHITECTURE.md`, `../FX_GRID_RUNTIME_AND_LATENCY.md`, `../FX_GRID_COMMANDS_SPECIFICATION.md`, `../FX_GRID_NODE_LIBRARY.md`, `../FX_GRID_DSP_PARITY.md`, `../FX_GRID_PRESETS_AND_MACROS.md`, `../FX_GRID_RT_SAFETY.md`, `../FX_GRID_UX.md`, `../PLUGIN_GRID_INTEGRATION.md`, `../FX_GRID_TESTING_AND_EVIDENCE.md`.

## Reproduccion

Desde la raiz del repositorio (Windows x64, VS 2022, Qt 6.12.1 en `C:/Qt/6.12.1/msvc2022_64`):

```powershell
cmake --build --preset core-release --parallel 8
cmake --build --preset qt-release --parallel 8

.\build\core-release\Release\tst_fxgrid.exe                  # 592 ok
python tests\python\test_fxgrid_sdk.py --exe-dir build\core-release\Release  # 70 ok

$env:PATH = "C:\Qt\6.12.1\msvc2022_64\bin;$env:PATH"
$env:QT_QPA_PLATFORM = "offscreen"
.\build\qt-release\Release\tst_fxgrid_ui.exe -o build\fxui.txt,txt             # 6 passed

python scripts\phase2b6_presets.py --exe-dir build\core-release\Release
python scripts\phase2b6_demo.py --exe-dir build\qt-release\Release
python scripts\phase2b6_bench.py --exe-dir build\qt-release\Release
python scripts\phase2b6_validate.py --stage all --demo --bench
```

La demo usa `QT_QPA_PLATFORM=windows` + `QSG_RHI_BACKEND=opengl` para dibujar el canvas Scene Graph real en ventana real.

## Contenido

| Ruta | Contenido |
|---|---|
| `fxgrid_1920x1080_parallel_compressor.png`, `fxgrid_1280x720_parallel_compressor.png`, `fxgrid_2560x1440_parallel_compressor.png` | Capturas reales multiresolucion del preset Parallel Compressor (tema A1, Inter, Lucide, acento naranja). |
| `fxgrid_dpi150.png` | DPI 150% (ventana logica 1280x720 -> captura fisica 1920x1080). |
| `fxgrid_vocal_processing_chain.png`, `fxgrid_vocal_compressor_inspector.png`, `fxgrid_vocal_eq_inspector.png`, `fxgrid_macros_panel.png` | Cadena vocal, inspector de parametros reales, EQ y panel de macros. |
| `fxgrid_modulated_filter_lfo.png`, `fxgrid_mid_side_processing.png`, `fxgrid_dry_wet_reverb.png`, `fxgrid_sidechain_dynamics.png`, `fxgrid_stereo_delay.png`, `fxgrid_warm_saturation.png` | Los 8 presets demo cargados como dispositivos reales. |
| `fxgrid_meters_oscilloscope_offline.png` | Nodo oscilloscope/peak meter sin motor (estado honesto). |
| `fxgrid_playback_meters.png`, `fxgrid_playback_oscilloscope.png` | Reproduccion WASAPI real con medidores Peak L/R/RMS/GR y waveform real de 256 muestras. |
| `fxgrid_bypass_active.png` | Bypass del dispositivo activo. |
| `fxgrid_live_follow_node.png`, `fxgrid_follow_paused.png` | Live Follow FX Grid con nodo nuevo y pausa visual conservando contexto. |
| `fxgrid_device_rack_entry.png` | Entrada FX Grid en Device Rack con botones Abrir/Crear. |
| `presets/*.fxgrid.json` | 8 presets reales versionados (`schemaVersion=1`) + `presets_manifest.json`. |
| `project/fxgrid_demo.daw.json` | Proyecto v8 guardado por la demo con 9 FX Grid y adjuntos en pistas. |
| `wav/fxgrid_demo_offline.wav` | Render offline real 48 kHz estereo de la demo. |
| `demo_fxgrid.json`, `demo_fxgrid.log` | Resumen (62 checks, 0 fallos, 21 capturas) y log completo. |
| `benchmarks/bench_fxgrid.json`, `.log`, `bench-daemon.log` | Escalado 16/64/256/1024 nodos, presets, 8 instancias y proceso real. |
| `scripts/` | Copias de `phase2b6_presets.py`, `phase2b6_demo.py`, `phase2b6_bench.py`, `phase2b6_validate.py`. |
| `logs/` | Builds, CTest core/Qt Release/Debug, suites C++/Qt/Python, `daw-info` (206 herramientas / 26 fxgrid / v8), smoke, render standalone, estado final Studio. |

## Resultados clave

- `tst_fxgrid` 592 ok / 0 fallos en Release y Debug (0 allocs/frees RT en ambos); `tst_fxgrid_ui` 6 passed (incluye inspeccion de modulacion y automatizacion reales); `test_fxgrid_sdk.py` 70 ok / 0 fail; suites historicas preservadas (516/509/309/...); CTest core 11/11 y Qt 24/24 Release y Debug.
- 26 comandos `fxgrid.*` (206 totales); 80 tipos de nodo reales; 18 efectos con paridad numerica legacy/FX Grid.
- Demo real: 62 checks / 0 fallos; 9 dispositivos FX Grid; PDC reverb 960; telemetria y waveform reales; hot params sin `fullPublications`; v8 roundtrip; rechazo v7 `UNSUPPORTED`; WAV offline.
- RT: 0 allocs/frees en procesamiento FX Grid nativo, hot params, `BlockRenderer` y `stageLiveOps`.

## Limitaciones honestas

- Cambios estructurales recompilan plan con crossfade 10 ms sin transferir estado DSP interno; hot params si preservan estado.
- Feedback solo causal por bloque; delays creativos no compensados por PDC.
- `fx.plugin` usa hosts in-process VST3/CLAP; sin garantia RT estricta de plugins de terceros ni editor nativo dentro de FX Grid 2B.6.
- UI shell de validacion 2B.6 (no UI final Fase 3); drag de conexiones usa puerto primario/primera entrada libre.
- Benchmarks de un host concreto (Windows 11, Realtek WASAPI 48 kHz, OpenGL RHI). El benchmark de proceso acumula 20 dispositivos FX Grid (incluida la cadena sintetica de 1024 nodos) y registra overruns de callback bajo ese stress (~43.6 ms maximo); la demo funcional de 9 dispositivos reales registra `callbackOverruns=0` en 1312 callbacks (`maxCallbackUs=1903.9`). La cadena de 1024 nodos es un limite de escalado documentado, no un caso realtime tipico.
