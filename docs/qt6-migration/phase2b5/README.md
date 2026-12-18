# Evidencia Fase 2B.5 — Routing Grid

- **Fecha:** 2026-12-18
- **Rama:** `feature/qt6-migration`
- **Base:** Fase 2B.4 aprobada (`00817f9`).
- **Estado:** Fase 2B.5 ejecutada, pendiente de revisión/aprobación explícita. No se inicia 2B.6+ ni Fase 3.
- **Informe principal:** `../PHASE_2B5_REPORT.md`
- **Guía didáctica:** `../LEARNING_GUIDE_PHASE_2B5.md`
- **Auditoría inicial:** `../PHASE_2B5_INITIAL_AUDIT.md`
- **Especificaciones:** `../PROJECT_FORMAT_V8_SPECIFICATION.md`, `../PROJECT_V7_TO_V8_MIGRATION.md`, `../ROUTING_COMMANDS_SPECIFICATION.md`, `../ROUTING_GRAPH_ARCHITECTURE.md`, `../ROUTING_RUNTIME_AND_LATENCY.md`, `../ROUTING_GRID_ARCHITECTURE.md`, `../ROUTING_GRID_UX.md`.

## Reproducción

Desde la raíz del repositorio (Windows x64, VS 2022, Qt 6.12.1 en `C:/Qt/6.12.1/msvc2022_64`):

```powershell
# 1) Compilar y probar (core-only + Qt)
cmake --build --preset core-release --parallel 8
cmake --build --preset qt-release --parallel 8

.\build\core-release\Release\tst_routing.exe          # 509 ok
.\build\core-release\Release\tst_routing_live.exe      # 43 ok (WASAPI real)
python tests\python\test_routing_sdk.py --exe-dir build\core-release\Release   # 44 ok

$env:QT_QPA_PLATFORM = "offscreen"
.\build\qt-release\Release\tst_routing_ui.exe -o qt_routing_ui.txt,txt

# 2) Demo real: daemon + Studio (ventana real/OpenGL RHI) + MCP + SDK
python scripts\phase2b5_demo.py --exe-dir build\qt-release\Release

# 3) Benchmark (50/300/20k + routing 16/64/256/1024 + proceso real)
python scripts\phase2b5_bench.py --exe-dir build\qt-release\Release

# 4) Validación completa Release + Debug (CTest, suites, demo/bench opcionales)
python scripts\phase2b5_validate.py --stage all --demo --bench
```

- `tst_routing.exe` imprime `RESULTADO: 509 ok, 0 fallos`.
- `tst_routing_live.exe` imprime `RESULTADO routing live: 43 ok, 0 fallos` con dispositivo WASAPI real (si no hay dispositivo, el test hace skip honesto).
- `phase2b5_demo.py` usa `QT_QPA_PLATFORM=windows` + `QSG_RHI_BACKEND=opengl` para mostrar el canvas Scene Graph real (el renderer software/offscreen no dibuja `QSGGeometryNode` personalizados); escribe `demo_routing.json/.log` y las capturas `routing_grid_*.png`.
- `phase2b5_bench.py` escribe `benchmarks/bench_routing.json` y `benchmarks/bench_routing.log`.
- `phase2b5_validate.py` guarda logs de compilación/CTest/suites/demo/bench en `logs/`.

## Contenido

| Ruta | Contenido |
|---|---|
| `routing_grid_1280x720.png` | Captura real 1280×720 (sin inspector, grafo completo; tema A1, Inter, Lucide, acento naranja). |
| `routing_grid_1920x1080.png` | Captura real 1920×1080 con inspector. |
| `routing_grid_2560x1440.png` | Captura real 2560×1440 (grafo completo, inspector visible sin selección). |
| `routing_grid_node_inspector.png` | Nodo Lead seleccionado; inspector con ganancia/pan/mute/solo/cadena/efectos/color. |
| `routing_grid_playback_meters.png` | Reproducción WASAPI real con niveles por nodo (medidores reales) y métricas de motor/PDC. |
| `routing_grid_topology_live.png` | Cambio de topología durante reproducción (Live Bus + send nuevo), medidores activos, transiciones/retirada. |
| `routing_grid_live_follow.png` | Live Follow navegando/seleccionando una conexión nueva con highlight real. |
| `routing_grid_follow_paused.png` | Seguimiento visual pausado: cambio externo aplicado sin navegar (contexto conservado). |
| `routing_grid_dpi150.png` | DPI 150 % (ventana lógica 1280×720 → captura física 1920×1080) con segundo Studio real. |
| `project/routing_demo.daw.json` | Proyecto v8 guardado por la demo (routing canónico, sin `sends`/`sidechainTrackId` persistidos). |
| `wav/routing_demo_offline.wav` | Render offline real de 2 s (48 kHz estéreo) con la misma topología/PDC. |
| `demo_routing.json`, `demo_routing.log` | Resumen (99 checks, 0 fallos) y log completo de la demo real. |
| `benchmarks/bench_routing.json`, `benchmarks/bench_routing.log` | Benchmarks: referencia 50/300/20k, escala 16/64/256/1024 nodos, proceso Studio/MCP/SDK real, frames/CPU/latencias. |
| `scripts/` | Copias reproducibles de `phase2b5_demo.py`, `phase2b5_bench.py`, `phase2b5_validate.py`. |
| `logs/` | Logs Release/Debug: builds, CTest core/Qt, `daw_tests` (516), `tst_daemon` (251), `tst_sync` (145), `tst_graph` (309), `tst_routing` (509), `tst_routing_live` (43), `tst_routing_ui`, suites Python (34/29/44), `daw-info.json` (180 herramientas, `formatVersion: 8`), smoke/standalone render, consolas de demo/benchmark/validación. |

## Resultados clave (resumen; detalle en `PHASE_2B5_REPORT.md`)

- **Núcleo/daemon/API:** `daw_tests` 516 ok / 37 suites, `tst_daemon` 251, `tst_sync` 145, `tst_graph` 309, `tst_routing` 509, `tst_routing_live` 43, Python SDK 34, Live Follow core 29, Python routing 44.
- **Qt:** `tst_routing_ui` 5 passed, `tst_live_follow` 28 passed, `tst_live_follow_ui` 3 passed; CTest Qt 21/21 Release y Debug; CTest core 9/9 Release y Debug.
- **Demo real:** 99 checks / 0 fallos; latencia de salida 480 muestras (10 ms por lookahead 10 ms a 48 kHz); `callbackOverruns=0`; hot params sin `fullPublications`; topología con crossfade/retirada; guardado v8; rechazo `UNSUPPORTED` de v7 con pérdida; reapertura en sesión nueva idéntica; resync/reconnect; HiDPI.
- **Benchmarks:** ver `benchmarks/bench_routing.json` y la tabla del informe.

## Limitaciones honestas

- Sin E/S hardware multicanal/multicanal I/O ni feedback de audio en routing; sidechain solo a compresores.
- El crossfade de topología (10 ms) no transfiere estado DSP entre planes y no promete inaudibilidad; la latencia de salida puede cambiar con el plan.
- La ruta de plugins VST3/CLAP conserva el código legacy y puede tener asignaciones internas; el test de 0 allocs/frees aplica a la ruta nativa sin plugins.
- La superficie Routing Grid es un shell de validación 2B.5 (no UI final de Fase 3) y el canvas requiere RHI OpenGL en escritorio Windows para dibujar geometría Scene Graph personalizada.
- Los benchmarks son de un host concreto (Windows 11, WASAPI `Headphone (Realtek(R) Audio)` 48 kHz, OpenGL RHI); no representan todas las GPU/plugins/grafos.
