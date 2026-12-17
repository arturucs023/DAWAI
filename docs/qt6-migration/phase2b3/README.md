# Evidencia Fase 2B.3 (2026-12-17)

Directorio de capturas, logs, resultados de rendimiento y demos de la Fase 2B.3 (Live Agent Follow). Generado con procesos reales en Windows 11 x64 (MSVC 2022, Qt 6.12.1, C++20) mediante `scripts/phase2b3_validate.py`, `scripts/phase2b3_live_follow_demo.py`, `scripts/phase2b3_bench.py`, `scripts/phase2b3_opencode_check.py`, `tests/qt/bench_live_follow.cpp`, `tests/qt/bench_shared_session.cpp` y `scripts/phase2b2_bench.py` / `phase2b2_studio_process_demo.py` / `phase2b2_musical_test.py` (repeticion y correccion 2B.2).

## Capturas reales de `dawai-studio.exe` (offscreen, con estado confirmado antes de capturar)

- `live_follow_track_created.png`: pista creada por MCP Agent seguida en Arrangement con highlight `+ Creado`.
- `live_follow_midi_notes.png`: Piano Roll con 5 notas reales (`MidiPreviewItem`) y highlight agregado.
- `live_follow_batch_highlight.png`: lote atomico de 200 notas (`LOTE x200`, `200 notas creadas en Piano 01`, un solo highlight).
- `live_follow_device_context.png`: Device Rack con `dawai.piano`/Grand y parametros reales.
- `live_follow_mixer_context.png`: Mixer con gain/pan/master reales y highlight de mezcla.
- `overview_mode.png`: Overview sin conmutar editor/seleccion tras cambio externo.
- `free_navigation_mode.png`: Free Navigation conservando contexto del usuario mientras entra una pista nueva.
- `follow_suspended.png`: pausa visual manual; cambio externo en actividad sin navegacion ni highlights.
- `multiple_clients.png`: MCP Agent + SDK Agent, cliente SDK seleccionado y seguido.
- `real_playback.png`: reproduccion real WASAPI en Piano Roll con notas y medidor activo.
- `reconnect_restored_project.png`: Studio #2 adjuntado con `--session`; proyecto/notas restaurados, historial marcado, resync sin highlights inventados.

## Resultados y logs principales

- `demo_live_follow.json` / `demo_live_follow.log` (y `logs/live-follow-demo-console.txt`): demo real de 30 pasos, **OK 65 checks / 0 fallos**.
- `perf_live_follow.json`: `bench_live_follow` (50 pistas/300 clips/20.000 notas, ChangeSet→highlight, navegacion, agrupacion, CPU/memoria).
- `perf_live_follow_process.json`: `phase2b3_bench.py` (Studio real: idle/rafaga 400 updates, poll UI, cola, resync/reconnect).
- `perf_2b2_repeat.json`, `perf_studio_2b2_repeat.json`, `perf_render_block_repeat.json`: repeticion de benchmarks 2B.2 (stress 20k notas, coste ~30 ms, playback real).
- `opencode_e2e.json` / `opencode_e2e.log`: OpenCode CLI real v2.5.0 usando `daw.exe mcp --connect` (`session.status` + `track.create`, pista `"OpenCode Track"` creada).
- `core-tests-core-release.json`, `core-tests-qt-release.json`: nucleo 516 ok / 37 suites.
- `phase2b2_screenshot_fix.log`: regeneracion de capturas 2B.2 (fix `--session` y notas visibles).
- `logs/`: configuracion/compilacion Release y Debug, `core-tests-*.txt`, `tst_daemon-*.txt` (251), `tst_sync-*.txt` (145), `tst-python-*` (SDK 34, live follow core 29, studio reopen OK), `tst_live_follow.txt` (28 passed), `tst_live_follow_ui.txt` (3 passed), `ctest-core-release.txt` (5/5), `ctest-release.txt` (16/16), `ctest-core-debug.txt` (5/5), `ctest-debug.txt` (16/16), smoke/render/version/help/info, demos y benchmarks.
- Capturas 2B.2 regeneradas en `../phase2b2/` (`studio_live_mcp_updates.png`, `studio_reopen_persisted.png`).

## Reproducir

```powershell
python scripts\phase2b3_validate.py --stage release
python scripts\phase2b3_validate.py --stage debug
python scripts\phase2b3_live_follow_demo.py --exe-dir build\qt-release\Release
python scripts\phase2b3_bench.py --exe-dir build\qt-release\Release
python scripts\phase2b3_opencode_check.py --exe-dir build\qt-release\Release
```

Nota: los resultados corresponden a este entorno local (Windows 11, MSVC 2022, Qt 6.12.1, dispositivo WASAPI `Headphone (Realtek(R) Audio)`); GitHub Actions no se ejecuto desde aqui. OpenCode se probo puntualmente con el proveedor ya configurado en este entorno; no se afirma compatibilidad con todos los modelos/proveedores.
