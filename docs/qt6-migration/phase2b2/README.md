# Evidencia Fase 2B.2 (2026-12-17)

Directorio de logs, capturas y resultados de rendimiento de la Fase 2B.2. Todo se genero con procesos reales en Windows 11 x64 (MSVC 2022, Qt 6.12.1, C++20) mediante `scripts/phase2b2_validate.py`, `scripts/phase2b2_musical_test.py`, `scripts/phase2b2_bench.py`, `scripts/phase2b2_studio_process_demo.py`, `tests/bench_2b2.cpp` y `tests/qt/bench_shared_session.cpp`.

## Resultados y capturas

- `core-tests-core-release.json` / `core-tests-qt-release.json`: suites previas `daw_tests` (516 ok / 37 suites).
- `perf_results.json`: benchmark daemon/SDK (stress 50 pistas / 300 clips / 20,000 notas, snapshot, latencia, ChangeSets, playback, reconnect, idle CPU/memoria).
- `perf_studio.json`: benchmark capa Qt conectada (IPC Studio, latencia MCP->GUI, actualizacion visual, resets, reconnect/resync, idle Studio).
- `perf_render_block.json`: analisis del pico float >1.0 vs clipping PCM16/Float32 en `phase2_demo.daw.json` y coste `BlockRenderer::init`/render en stress.
- `musical_piano_test.log`: prueba musical preliminar con `dawai.piano` (MCP + SDK + WASAPI real + WAV + persistencia + matriz honesta de capacidades).
- `studio_live_mcp_updates.png`: captura real de `dawai-studio.exe` conectado tras crear MCP una pista/clip/notas sin recarga manual.
- `studio_reopen_persisted.png`: captura real de `dawai-studio.exe` reabierto contra la misma sesion tras editar MCP con Studio cerrado.

## Logs (`logs/`)

- `configure-*` / `build-*`: configuracion y compilacion core-release, qt-release, core-debug, qt-debug.
- `core-tests-*.txt`: salida del runner `scripts/run_tests.py --level full` (516 ok, 37/37 suites).
- `tst_daemon-*.txt`: suite 2B.1 preservada (251 ok).
- `tst_sync-*.txt`: suite nueva 2B.2 de sincronizacion (145 ok).
- `tst_shared_session-release.txt` (`logs/`): salida detallada QtTest de los 4 tests y los 22 pasos de la demo (audio real, persistencia, render).
- `tst-python-sdk-*.txt`: pruebas SDK Python + CLI + MCP/API conectados (34 ok).
- `ctest-core-release.txt`, `ctest-release.txt`, `ctest-core-debug.txt`, `ctest-debug.txt`: CTest por configuracion.
- `dawai-studio-smoke.txt`, `gui-win32-smoke.txt`, `daw-render-standalone.txt`, `daw-info.json`, `dawai-core-version.txt`, `dawai-client-help.txt`.
- `studio-live-demo.log`: demo con proceso real `dawai-studio.exe` + MCP + daemon.
- `perf-session.log`: log de `phase2b2_bench.py`.
- `perf-studio.log`: log de `bench_studio_shared` (mismos datos que `perf_studio.json`).

## Reproducir

```powershell
python scripts\phase2b2_validate.py --stage release   # builds + tests + demos + benchmarks Release
python scripts\phase2b2_validate.py --stage debug     # builds + CTest Debug
python scripts\phase2b2_musical_test.py --exe-dir build\core-release\Release
python scripts\phase2b2_bench.py --exe-dir build\core-release\Release
python scripts\phase2b2_studio_process_demo.py --exe-dir build\qt-release\Release
```

Nota: estos resultados corresponden a este entorno local; GitHub Actions no se ejecuto desde aqui. La configuracion MCP para OpenCode es reproducible pero OpenCode no se ejecuto end-to-end en esta fase (solo `daw.exe mcp --connect` con JSON-RPC real).


Nota 2B.3: las capturas `studio_live_mcp_updates.png` y `studio_reopen_persisted.png` se regeneraron el 2026-12-17 tras corregir el parseo de `--session` en `dawai-studio` y anadir Live Follow en la shell de validacion; ver `PHASE_2B3_REPORT.md` y `phase2b3/logs/phase2b2-studio-demo-rerun.txt`.
